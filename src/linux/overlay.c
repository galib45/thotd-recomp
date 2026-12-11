/*
 * overlay.c (linux) - the F10 overlay, drawn on the window just before each present.
 *
 * pcrecomp's screen layer (third_party/pcrecomp/runtime/win32hle/screen.c) calls
 * SDL_RenderPresent itself, once per frame, after it has copied the game's picture
 * to the renderer. The link adds --wrap=SDL_RenderPresent (CMakeLists.txt), so that
 * call comes here first: we draw the overlay on the renderer, then call the real
 * SDL_RenderPresent. pcrecomp is not changed, and the game's memory is not touched.
 *
 * Text. The system's sans-serif font, found with fontconfig (fc-match), through SDL_ttf (already
 * linked for the launcher). Nothing is bundled and no font path is written in the code.
 *   THOTD_OVERLAY_FONT=<file.ttf>  use this font instead.
 *   THOTD_OVERLAY_FONT=bitmap      use the built-in 5x7 font (also used when fc-match finds nothing).
 * Both fonts are drawn with the same cap height (CAP px) and the same line step (LINE px), and the
 * box is as wide as its widest line.
 */
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

#include "hostmenu.h"
#include "hotkeys.h"
#include "win32hle.h"

void __real_SDL_RenderPresent(SDL_Renderer *r);
void nx_draw(SDL_Renderer *r);   /* nxrender.c: the N x picture, under the overlay */

#define OV_TEX_W 400             /* the texture holds any box; the box is cropped from it */
#define OV_TEX_H (2 * OV_PAD + HM_MAX_LINES * LINE)   /* room for the panel's lines at LINE each */
#define OV_X 16
#define OV_Y 16
#define OV_PAD 16                 /* margin inside the box, in pixels */
#define CAP 14                   /* cap height of both fonts, in pixels */
#define LINE 28                  /* line step of both fonts, in pixels */
#define BMP_SCALE 2              /* the bitmap font at this scale has a cap height of 7 * 2 = 14 */
#define BMP_ADV (6 * BMP_SCALE)  /* the bitmap font's advance per character */

static uint32_t g_px[OV_TEX_W * OV_TEX_H];
static SDL_Texture *g_tex;
static SDL_Renderer *g_tex_for;

static TTF_Font *g_font;
static int g_font_tried;

/* The system font's file name from fontconfig, or the override. Empty if there is none. */
static int system_font_path(char *out, size_t n) {
    const char *env = getenv("THOTD_OVERLAY_FONT");
    if (env && *env) { snprintf(out, n, "%s", env); return 1; }
    FILE *p = popen("fc-match -f '%{file}' sans 2>/dev/null", "r");
    if (!p) return 0;
    int ok = fgets(out, (int)n, p) != NULL;
    pclose(p);
    if (ok) out[strcspn(out, "\r\n")] = 0;
    return ok && out[0];
}

/* The TrueType size whose capital H is CAP pixels high (measured, not guessed). */
static TTF_Font *open_sized(const char *path) {
    TTF_Font *best = NULL;
    int best_err = 1 << 30, best_pt = 0;
    for (int pt = 8; pt <= 32; pt++) {
        TTF_Font *f = TTF_OpenFont(path, pt);
        if (!f) return NULL;
        int minx, maxx, miny, maxy, adv;
        if (TTF_GlyphMetrics(f, 'H', &minx, &maxx, &miny, &maxy, &adv) == 0) {
            int err = abs((maxy - miny) - CAP);
            if (err < best_err) { best_err = err; best_pt = pt; }
        }
        TTF_CloseFont(f);
    }
    if (best_pt) best = TTF_OpenFont(path, best_pt);
    return best;
}

static TTF_Font *font(void) {
    if (g_font_tried) return g_font;
    g_font_tried = 1;
    const char *want = getenv("THOTD_OVERLAY_FONT");
    if (want && !strcmp(want, "bitmap")) return NULL;
    if (TTF_Init() != 0) { fprintf(stderr, "[overlay] TTF_Init: %s\n", TTF_GetError()); return NULL; }
    char path[1024];
    if (!system_font_path(path, sizeof path)) {
        fprintf(stderr, "[overlay] no system font (fc-match) and no THOTD_OVERLAY_FONT: the bitmap font\n");
        return NULL;
    }
    g_font = open_sized(path);
    if (g_font) fprintf(stderr, "[overlay] font: %s\n", path);
    else fprintf(stderr, "[overlay] cannot open %s: the bitmap font\n", path);
    return g_font;
}

/* Source-over blend of one ARGB pixel onto the overlay's buffer. */
static void blend(uint32_t *dst, uint32_t src) {
    uint32_t a = src >> 24;
    if (!a) return;
    uint32_t d = *dst;
    uint32_t r = ((src >> 16 & 0xFF) * a + (d >> 16 & 0xFF) * (255 - a)) / 255;
    uint32_t g = ((src >> 8 & 0xFF) * a + (d >> 8 & 0xFF) * (255 - a)) / 255;
    uint32_t b = ((src & 0xFF) * a + (d & 0xFF) * (255 - a)) / 255;
    *dst = 0xFF000000u | r << 16 | g << 8 | b;
}

static void bitmap_plot(void *c, int x, int y) {
    (void)c;
    if (x >= 0 && y >= 0 && x < OV_TEX_W && y < OV_TEX_H) g_px[(size_t)y * OV_TEX_W + x] = 0xFFFFFFFFu;
}

/* Width in pixels of one line, in the font in use. */
static int line_width(TTF_Font *f, const char *s) {
    if (!f) return (int)strlen(s) * BMP_ADV - BMP_SCALE;   /* the bitmap's last gap is not ink */
    int w = 0, h = 0;
    TTF_SizeUTF8(f, s, &w, &h);
    return w;
}

static void draw_line_ttf(TTF_Font *f, const char *s, int x, int y) {
    SDL_Color white = { 255, 255, 255, 255 };
    SDL_Surface *surf = TTF_RenderUTF8_Blended(f, s, white);      /* ARGB, straight alpha */
    if (!surf) return;
    SDL_Surface *argb = SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_ARGB8888, 0);
    SDL_FreeSurface(surf);
    if (!argb) return;
    if (SDL_LockSurface(argb) == 0) {
        for (int yy = 0; yy < argb->h; yy++) {
            const uint32_t *row = (const uint32_t *)((const uint8_t *)argb->pixels + (size_t)yy * argb->pitch);
            for (int xx = 0; xx < argb->w; xx++) {
                int px = x + xx, py = y + yy;
                if (px >= 0 && py >= 0 && px < OV_TEX_W && py < OV_TEX_H) blend(&g_px[(size_t)py * OV_TEX_W + px], row[xx]);
            }
        }
        SDL_UnlockSurface(argb);
    }
    SDL_FreeSurface(argb);
}

#define CORNER 6                 /* corner radius, in pixels */
#define BOX_ALPHA 0xC0           /* the box's opacity, as in the overlay's first version */

/* The translucent black box with rounded corners, antialiased over one pixel at the edge. Pixels
 * outside the box are clear. Written before the text, which is drawn over it. */
static void fill_box(int w, int h) {
    for (int y = 0; y < OV_TEX_H; y++)
        for (int x = 0; x < OV_TEX_W; x++) {
            uint32_t a = 0;
            if (x < w && y < h) {
                double cx = x < CORNER ? CORNER : x >= w - CORNER ? w - CORNER : x + 0.5;
                double cy = y < CORNER ? CORNER : y >= h - CORNER ? h - CORNER : y + 0.5;
                double d = sqrt((x + 0.5 - cx) * (x + 0.5 - cx) + (y + 0.5 - cy) * (y + 0.5 - cy));
                double cover = CORNER + 0.5 - d;             /* inside the circle: 1; a pixel-wide edge */
                if (cover < 0) cover = 0;
                if (cover > 1) cover = 1;
                a = (uint32_t)(BOX_ALPHA * cover + 0.5);
            }
            g_px[(size_t)y * OV_TEX_W + x] = a << 24;       /* black, with the box's alpha */
        }
}

/* A box of text lines, drawn as the F10 overlay and the host panel are: the box is as wide as its
 * widest line and as tall as its lines, with rounded corners. */
static void draw_box(SDL_Renderer *r, char (*lines)[40], int n) {
    TTF_Font *f = font();
    int text_w = 0;
    for (int i = 0; i < n; i++) {
        int w = line_width(f, lines[i]);
        if (w > text_w) text_w = w;
    }
    int box_w = 2 * OV_PAD + text_w, box_h = 2 * OV_PAD + n * LINE;   /* each line has (LINE-CAP)/2 above and below */
    if (box_w > OV_TEX_W) box_w = OV_TEX_W;
    if (box_h > OV_TEX_H) box_h = OV_TEX_H;
    fill_box(box_w, box_h);

    for (int i = 0; i < n; i++) {
        int line_top = OV_PAD + i * LINE;
        if (f) {                                     /* cap top at (LINE-CAP)/2; the baseline is CAP below it */
            int top = line_top + (LINE - CAP) / 2 + CAP - TTF_FontAscent(f);
            draw_line_ttf(f, lines[i], OV_PAD, top);
        } else {
            int y = line_top + (LINE - CAP) / 2;     /* the bitmap's cap top, centred in the line */
            hk_text(lines[i], OV_PAD, y, BMP_SCALE, bitmap_plot, NULL);
        }
    }

    SDL_UpdateTexture(g_tex, NULL, g_px, OV_TEX_W * (int)sizeof(uint32_t));
    SDL_Rect src = { 0, 0, box_w, box_h };
    SDL_Rect dst = { OV_X, OV_Y, box_w, box_h };
    SDL_RenderCopy(r, g_tex, &src, &dst);
}

static void draw_overlay(SDL_Renderer *r) {
    if (!g_tex || g_tex_for != r) {
        if (g_tex) SDL_DestroyTexture(g_tex);
        g_tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, OV_TEX_W, OV_TEX_H);
        if (!g_tex) return;
        SDL_SetTextureBlendMode(g_tex, SDL_BLENDMODE_BLEND);
        g_tex_for = r;
    }
    char lines[HM_MAX_LINES][40];
    int n;
    if (hm_is_open()) {
        n = hm_lines(lines, HM_MAX_LINES);
    } else {
        char l[HK_OVERLAY_LINES][24];
        int fullscreen = 0, bars = 0;
        hle_screen_settings(&bars, &fullscreen);
        n = hk_overlay_lines(l, fullscreen);
        for (int i = 0; i < n; i++) snprintf(lines[i], 40, "%s", l[i]);
    }
    draw_box(r, lines, n);
}

/* The link redirects screen.c's SDL_RenderPresent calls here. */
void __wrap_SDL_RenderPresent(SDL_Renderer *r) {
    nx_draw(r);
    if ((hk_overlay_on() || hm_is_open()) && r) draw_overlay(r);
    __real_SDL_RenderPresent(r);
}
