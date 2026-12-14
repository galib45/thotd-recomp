/*
 * overlay.c (linux) - the F10 overlay and the F9 settings panel on the window, just before each present.
 *
 * pcrecomp's screen layer (third_party/pcrecomp/runtime/win32hle/screen.c) calls
 * SDL_RenderPresent itself, once per frame, after it has copied the game's picture
 * to the renderer. The link adds --wrap=SDL_RenderPresent (CMakeLists.txt), so that
 * call comes here first: the N x picture, then the box or the panel (laid out by
 * src/common/ovdraw.c) as a texture, then the real SDL_RenderPresent. pcrecomp is not
 * changed, and the game's memory is not touched.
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
#include <string.h>

#include "hostmenu.h"
#include "hostpanel.h"
#include "hotkeys.h"
#include "app_icon.h"
#include "ovdraw.h"
#include "win32hle.h"

void __real_SDL_RenderPresent(SDL_Renderer *r);
void nx_draw(SDL_Renderer *r);   /* nxrender.c: the N x picture, under the overlay */

static SDL_Texture *g_tex;
static SDL_Renderer *g_tex_for;

static char g_font_path[1024];
static int g_path_state;                 /* 0 not looked up, 1 found, -1 none */
static TTF_Font *g_font[OV_F_COUNT];
static int g_font_tried[OV_F_COUNT];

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
    g_font[face] = open_sized(g_font_path, ov_cap[face]);
    if (g_font[face]) fprintf(stderr, "[overlay] font %s, cap %d\n", g_font_path, ov_cap[face]);
    else fprintf(stderr, "[overlay] cannot open %s: the bitmap font\n", g_font_path);
    return g_font[face];
}

int ovt_width(int face, const char *s) {
    TTF_Font *f = face_font(face);
    if (!f) return -1;
    int w = 0, h = 0;
    TTF_SizeUTF8(f, s, &w, &h);
    return w;
}

int ovt_draw(int face, const char *s, int x, int cap_top) {
    TTF_Font *f = face_font(face);
    if (!f) return 0;
    int y = cap_top + ov_cap[face] - TTF_FontAscent(f);      /* the baseline is cap below the cap top */
    SDL_Color white = { 255, 255, 255, 255 };
    SDL_Surface *surf = TTF_RenderUTF8_Blended(f, s, white);  /* ARGB, straight alpha */
    if (!surf) return 1;
    SDL_Surface *argb = SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_ARGB8888, 0);
    SDL_FreeSurface(surf);
    if (!argb) return 1;
    if (SDL_LockSurface(argb) == 0) {
        for (int yy = 0; yy < argb->h; yy++) {
            const uint32_t *row = (const uint32_t *)((const uint8_t *)argb->pixels + (size_t)yy * argb->pitch);
            for (int xx = 0; xx < argb->w; xx++) ov_blend(x + xx, y + yy, row[xx]);
        }
        SDL_UnlockSurface(argb);
    }
    SDL_FreeSurface(argb);
    return 1;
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

/* Uploads the buffer and draws its w x h box at (OV_X, OV_Y) of the window. */
static void upload_and_copy(SDL_Renderer *r, int w, int h) {
    SDL_UpdateTexture(g_tex, NULL, ov_pixels(), OV_TEX_W * (int)sizeof(uint32_t));
    SDL_Rect src = { 0, 0, w, h };
    SDL_Rect dst = { OV_X, OV_Y, w, h };
    SDL_RenderCopy(r, g_tex, &src, &dst);
}

/* The link redirects screen.c's SDL_RenderPresent calls here. */
void __wrap_SDL_RenderPresent(SDL_Renderer *r) {
    /* The game's window shows our icon, not the game's own (pcrecomp sets the game's at creation). */
    static int icon_set;
    if (!icon_set && r) {
        SDL_Window *w = SDL_RenderGetWindow(r);
        if (w) {
            SDL_Surface *ic = SDL_CreateRGBSurfaceWithFormatFrom((void *)APP_ICON_RGBA, APP_ICON_SIZE, APP_ICON_SIZE,
                                                                 32, APP_ICON_SIZE * 4, SDL_PIXELFORMAT_RGBA32);
            if (ic) SDL_SetWindowIcon(w, ic), SDL_FreeSurface(ic);
            icon_set = 1;
        }
    }
    nx_draw(r);
    hm_apply_saved();                        /* the saved settings, once the window exists */
    hp_frame();                              /* the panel's input, kept by its event filter */
    if (r && (hp_is_open() || hk_overlay_on()) && ensure_tex(r)) {
        int w = 0, h = 0;
        if (hp_is_open()) {                  /* while open, the panel takes the F10 box's place */
            ov_build_panel(&w, &h);
        } else {
            int bars = 0, fullscreen = 0;
            hle_screen_settings(&bars, &fullscreen);
            ov_build_overlay(fullscreen, &w, &h);
        }
        upload_and_copy(r, w, h);
    }
    __real_SDL_RenderPresent(r);
}
