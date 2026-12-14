/*
 * overlay.c (linux) - the F10 overlay and the F9 settings panel, drawn on the window just before each present.
 *
 * pcrecomp's screen layer (third_party/pcrecomp/runtime/win32hle/screen.c) calls
 * SDL_RenderPresent itself, once per frame, after it has copied the game's picture
 * to the renderer. The link adds --wrap=SDL_RenderPresent (CMakeLists.txt), so that
 * call comes here first: we draw the overlay on the renderer, then call the real
 * SDL_RenderPresent. pcrecomp is not changed, and the game's memory is not touched.
 *
 * The F9 settings panel (hostpanel.c) is drawn here too, in the place of the F10 box. Its item text is
 * larger than the F10 box's, and each item has a smaller description line under it. Its layout and its
 * hit test (hp_hit) are in this file.
 *
 * Android draws its own screens in Compose (android/.../Ui.kt): nothing here is shown there.
 *
 * Text. The system's sans-serif font, found with fontconfig (fc-match), through SDL_ttf (already
 * linked for the launcher). Nothing is bundled and no font path is written in the code. Each size is
 * measured, so its capital H has the cap height the layout assumes.
 *   THOTD_OVERLAY_FONT=<file.ttf>  use this font instead.
 *   THOTD_OVERLAY_FONT=bitmap      use the built-in 5x7 font (also used when fc-match finds nothing).
 */
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

#include "hostmenu.h"
#include "hostpanel.h"
#include "hotkeys.h"
#include "win32hle.h"

void __real_SDL_RenderPresent(SDL_Renderer *r);
void nx_draw(SDL_Renderer *r);   /* nxrender.c: the N x picture, under the overlay */

#define OV_X 16
#define OV_Y 16
#define OV_PAD 16                 /* margin inside the box, in pixels */
#define LINE 28                  /* the F10 box's line step, in pixels */
#define CORNER 6                 /* corner radius, in pixels */
#define BOX_ALPHA 0xC0           /* the box's opacity, as in the overlay's first version */

/* The faces (font sizes): the F10 box, the panel's items, the panel's descriptions. */
enum { F_OVERLAY, F_ITEM, F_SMALL, F_COUNT };
static const int k_cap[F_COUNT] = { 14, 18, 11 };      /* the cap height of each, in pixels */
static const int k_bmp[F_COUNT] = { 2, 2, 1 };         /* the built-in 5x7 font's scale: its cap is 7 * scale */

/* The settings panel. Items are P_LINE tall; the description under each is P_SUB tall. Columns are
 * pixels from the box's left edge. */
#define P_LINE 36
#define P_SUB 22
#define P_GAP 10
#define P_ARROW_W 26
#define P_COL_LEFT 236           /* the "<" button */
#define P_COL_VALUE 288          /* the row's value */
#define P_COL_RIGHT 456          /* the ">" button */
#define P_CLOSE_W 120
#define P_CLOSE_H 40
#define P_HINT_H 22
#define P_ROW_TOP(i) (OV_PAD + P_LINE + (i) * (P_LINE + P_SUB + P_GAP))   /* row i's item line */
#define P_CLOSE_TOP(n) P_ROW_TOP(n)                    /* after n rows */
#define P_HINT_TOP(n) (P_CLOSE_TOP(n) + P_CLOSE_H + 12)
#define PANEL_W (2 * OV_PAD + 480)
#define PANEL_H_N(n) (P_HINT_TOP(n) + P_HINT_H + OV_PAD)
#define PANEL_H PANEL_H_N(3)                           /* the most rows (the desktop's three) */

#define OV_TEX_W 600             /* the texture holds any box; the box is cropped from it */
#define OV_TEX_H PANEL_H         /* the panel is the taller of the two boxes */

static uint32_t g_px[OV_TEX_W * OV_TEX_H];
static SDL_Texture *g_tex;
static SDL_Renderer *g_tex_for;

static char g_font_path[1024];
static int g_path_state;                 /* 0 not looked up, 1 found, -1 none */
static TTF_Font *g_font[F_COUNT];
static int g_font_tried[F_COUNT];

/* The system font's file name from fontconfig, or the override. */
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

static int have_font_path(void) {
    if (g_path_state) return g_path_state > 0;
    if (!system_font_path(g_font_path, sizeof g_font_path)) {
        fprintf(stderr, "[overlay] no system font (fc-match) and no THOTD_OVERLAY_FONT: the bitmap font\n");
        g_path_state = -1;
        return 0;
    }
    g_path_state = 1;
    return 1;
}

/* The TrueType size whose capital H is cap pixels high (measured, not guessed). */
static TTF_Font *open_sized(const char *path, int cap) {
    TTF_Font *best = NULL;
    int best_err = 1 << 30, best_pt = 0;
    for (int pt = 8; pt <= 32; pt++) {
        TTF_Font *f = TTF_OpenFont(path, pt);
        if (!f) return NULL;
        int minx, maxx, miny, maxy, adv;
        if (TTF_GlyphMetrics(f, 'H', &minx, &maxx, &miny, &maxy, &adv) == 0) {
            int err = abs((maxy - miny) - cap);
            if (err < best_err) { best_err = err; best_pt = pt; }
        }
        TTF_CloseFont(f);
    }
    if (best_pt) best = TTF_OpenFont(path, best_pt);
    return best;
}

/* The font of one face, or NULL for the bitmap font. Loaded on first use. */
static TTF_Font *face_font(int face) {
    if (g_font_tried[face]) return g_font[face];
    g_font_tried[face] = 1;
    const char *want = getenv("THOTD_OVERLAY_FONT");
    if (want && !strcmp(want, "bitmap")) return NULL;
    if (TTF_Init() != 0) { fprintf(stderr, "[overlay] TTF_Init: %s\n", TTF_GetError()); return NULL; }
    if (!have_font_path()) return NULL;
    g_font[face] = open_sized(g_font_path, k_cap[face]);
    if (g_font[face]) fprintf(stderr, "[overlay] font %s, cap %d\n", g_font_path, k_cap[face]);
    else fprintf(stderr, "[overlay] cannot open %s: the bitmap font\n", g_font_path);
    return g_font[face];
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

/* Width in pixels of one line, in a face. */
static int text_width(int face, const char *s) {
    TTF_Font *f = face_font(face);
    if (!f) return (int)strlen(s) * 6 * k_bmp[face] - k_bmp[face];   /* the bitmap's last gap is not ink */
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

/* One line of text in a face, in a line box of line_h pixels whose top is line_top: the cap top
 * sits (line_h - cap) / 2 below line_top. */
static void text_at(int face, const char *s, int x, int line_top, int line_h) {
    TTF_Font *f = face_font(face);
    if (f) {
        int cap = k_cap[face];
        int cap_top = line_top + (line_h - cap) / 2;
        draw_line_ttf(f, s, x, cap_top + cap - TTF_FontAscent(f));   /* the baseline is cap below the cap top */
    } else {
        int bcap = 7 * k_bmp[face];
        hk_text(s, x, line_top + (line_h - bcap) / 2, k_bmp[face], bitmap_plot, NULL);
    }
}

/* The text centred in a button of width w. */
static void text_centred(int face, const char *s, int x, int w, int line_top, int line_h) {
    text_at(face, s, x + (w - text_width(face, s)) / 2, line_top, line_h);
}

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

/* A translucent white rectangle over the box (a button's or a row's highlight). It keeps the box's
 * own opacity: the result's alpha is the source's over the destination's. */
static void tint_rect(int x, int y, int w, int h, uint32_t argb) {
    uint32_t a = argb >> 24;
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++) {
            if (xx < 0 || yy < 0 || xx >= OV_TEX_W || yy >= OV_TEX_H) continue;
            uint32_t *d = &g_px[(size_t)yy * OV_TEX_W + xx];
            uint32_t da = *d >> 24;
            uint32_t r = ((argb >> 16 & 0xFF) * a + (*d >> 16 & 0xFF) * (255 - a)) / 255;
            uint32_t g = ((argb >> 8 & 0xFF) * a + (*d >> 8 & 0xFF) * (255 - a)) / 255;
            uint32_t b = ((argb & 0xFF) * a + (*d & 0xFF) * (255 - a)) / 255;
            uint32_t na = a + da * (255 - a) / 255;
            *d = na << 24 | r << 16 | g << 8 | b;
        }
}

static int ensure_tex(SDL_Renderer *r) {
    if (!g_tex || g_tex_for != r) {
        if (g_tex) SDL_DestroyTexture(g_tex);
        g_tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, OV_TEX_W, OV_TEX_H);
        if (!g_tex) return 0;
        SDL_SetTextureBlendMode(g_tex, SDL_BLENDMODE_BLEND);
        g_tex_for = r;
    }
    return 1;
}

/* Uploads the buffer and draws its w x h box at (x, y) of the window. */
static void upload_and_copy(SDL_Renderer *r, int w, int h, int x, int y) {
    SDL_UpdateTexture(g_tex, NULL, g_px, OV_TEX_W * (int)sizeof(uint32_t));
    SDL_Rect src = { 0, 0, w, h };
    SDL_Rect dst = { x, y, w, h };
    SDL_RenderCopy(r, g_tex, &src, &dst);
}

/* A box of text lines, drawn for the F10 overlay: the box is as wide as its
 * widest line and as tall as its lines, with rounded corners. */
static void draw_box(SDL_Renderer *r, char (*lines)[40], int n) {
    int text_w = 0;
    for (int i = 0; i < n; i++) {
        int w = text_width(F_OVERLAY, lines[i]);
        if (w > text_w) text_w = w;
    }
    int box_w = 2 * OV_PAD + text_w, box_h = 2 * OV_PAD + n * LINE;   /* each line has (LINE-CAP)/2 above and below */
    if (box_w > OV_TEX_W) box_w = OV_TEX_W;
    if (box_h > OV_TEX_H) box_h = OV_TEX_H;
    fill_box(box_w, box_h);
    for (int i = 0; i < n; i++) text_at(F_OVERLAY, lines[i], OV_PAD, OV_PAD + i * LINE, LINE);
    upload_and_copy(r, box_w, box_h, OV_X, OV_Y);
}

static void draw_overlay(SDL_Renderer *r) {
    if (!ensure_tex(r)) return;
    char l[HK_OVERLAY_LINES][24], lines[HK_OVERLAY_LINES][40];
    int fullscreen = 0, bars = 0;
    hle_screen_settings(&bars, &fullscreen);
    int n = hk_overlay_lines(l, fullscreen);
    for (int i = 0; i < n; i++) snprintf(lines[i], 40, "%s", l[i]);
    draw_box(r, lines, n);
}

/* The settings panel: a title, a row for each setting (its item, its arrows, and a one-line description
 * under it), a Close button, and a line of keys. The selected row is highlighted. */
static void draw_panel(SDL_Renderer *r) {
    if (!ensure_tex(r)) return;
    int rows = hm_row_count();
    fill_box(PANEL_W, PANEL_H_N(rows));
    text_at(F_ITEM, "Host settings", OV_PAD, OV_PAD, P_LINE);
    int sel = hp_selected();
    for (int i = 0; i < rows && i < 3; i++) {
        int top = P_ROW_TOP(i);
        char value[64], help[160];
        hm_row_value(i, value, sizeof value);
        hm_row_help(i, help, sizeof help);
        if (i == sel) tint_rect(OV_PAD - 6, top, PANEL_W - 2 * (OV_PAD - 6), P_LINE + P_SUB, 0x26FFFFFFu);
        tint_rect(P_COL_LEFT, top + 5, P_ARROW_W, P_LINE - 10, 0x40FFFFFFu);
        tint_rect(P_COL_RIGHT, top + 5, P_ARROW_W, P_LINE - 10, 0x40FFFFFFu);
        text_at(F_ITEM, hm_row_title(i), OV_PAD, top, P_LINE);
        text_centred(F_ITEM, "<", P_COL_LEFT, P_ARROW_W, top, P_LINE);
        text_centred(F_ITEM, ">", P_COL_RIGHT, P_ARROW_W, top, P_LINE);
        text_at(F_ITEM, value, P_COL_VALUE, top, P_LINE);
        text_at(F_SMALL, help, OV_PAD, top + P_LINE, P_SUB);
    }
    tint_rect(OV_PAD, P_CLOSE_TOP(rows), P_CLOSE_W, P_CLOSE_H, sel == rows ? 0x66FFFFFFu : 0x40FFFFFFu);
    text_centred(F_ITEM, "Close", OV_PAD, P_CLOSE_W, P_CLOSE_TOP(rows), P_CLOSE_H);
    text_at(F_SMALL, "Escape or F9 closes   Up/Down choose   Left/Right change", OV_PAD, P_HINT_TOP(rows), P_HINT_H);
    upload_and_copy(r, PANEL_W, PANEL_H_N(rows), OV_X, OV_Y);
}

/* What a window pixel is over in the panel: a row (and its part), or the Close button (row == the
 * number of rows). Returns 0 outside the panel and its controls. */
int hp_hit(int x, int y, int *row, int *part) {
    int bx = x - OV_X, by = y - OV_Y;
    int rows = hm_row_count();
    if (bx < 0 || by < 0 || bx >= PANEL_W || by >= PANEL_H_N(rows)) return 0;
    if (bx >= OV_PAD && bx < OV_PAD + P_CLOSE_W && by >= P_CLOSE_TOP(rows) && by < P_CLOSE_TOP(rows) + P_CLOSE_H) {
        *row = rows;
        *part = HP_HIT_LABEL;
        return 1;
    }
    for (int i = 0; i < rows && i < 3; i++) {
        int top = P_ROW_TOP(i);
        if (by < top || by >= top + P_LINE + P_SUB) continue;
        *row = i;
        *part = HP_HIT_LABEL;
        if (by < top + P_LINE) {                  /* the item line: its arrows */
            if (bx >= P_COL_LEFT && bx < P_COL_LEFT + P_ARROW_W) *part = HP_HIT_LEFT;
            else if (bx >= P_COL_RIGHT && bx < P_COL_RIGHT + P_ARROW_W) *part = HP_HIT_RIGHT;
        }
        return 1;
    }
    return 0;
}

/* The link redirects screen.c's SDL_RenderPresent calls here. */
void __wrap_SDL_RenderPresent(SDL_Renderer *r) {
    nx_draw(r);
    hm_apply_saved();                        /* the saved settings, once the window exists */
    hp_frame();                              /* the panel's input, kept by its event filter */
    if (r && hp_is_open()) draw_panel(r);    /* while open, the panel takes the F10 box's place */
    else if (r && hk_overlay_on()) draw_overlay(r);
    __real_SDL_RenderPresent(r);
}
