/*
 * nxrender.c (linux) - the Linux and Android glue of the N x renderer (src/common/nxcore.c).
 *
 *   flip     win32hle's hle_dd_flip_hook: the game's frame and palette go to nx_flip.
 *   present  Just before SDL_RenderPresent (overlay.c's wrap) the newest picture is uploaded (only
 *            when it changed) and drawn in the presenter's 4:3 rectangle. pcrecomp is not changed.
 */
#include <SDL2/SDL.h>
#include <stdint.h>

#include "nxcore.h"
#include "recomp_types.h"
#include "ddraw_int.h"
#include "win32hle.h"

static SDL_Texture *g_tex;
static SDL_Renderer *g_tex_for;
static int g_tex_n;                       /* the scale the texture was made for */
static void (*g_prev_flip_hook)(surf_t *front, surf_t *back);

double nx_host_ms(void) {
    return (double)SDL_GetPerformanceCounter() * 1000.0 / (double)SDL_GetPerformanceFrequency();
}

static void flip_hook(surf_t *front, surf_t *back) {
    if (g_prev_flip_hook) g_prev_flip_hook(front, back);
    const uint8_t *px = NULL;
    int w = 0, h = 0, pitch = 0, bpp = 0;
    const uint32_t *pal = NULL;
    if (!hle_dd_frame(&px, &w, &h, &pitch, &bpp, &pal, NULL)) px = NULL;
    nx_flip(px, w, h, pitch, bpp, pal);
}

/* overlay.c's SDL_RenderPresent wrap calls this first: the N x picture over the game's. */
void nx_draw(SDL_Renderer *r) {
    if (nx_current_scale() < 2 || !r) return;
    double t0 = nx_host_ms();
    nx_pic p;
    nx_pic_lock(&p);
    const int pn = p.n;
    nx_pic_unlock(0);
    if (pn < 2) return;
    const int W2 = NX_GW * pn, H2 = NX_GH * pn;
    if (!g_tex || g_tex_for != r || g_tex_n != pn) {
        if (g_tex) SDL_DestroyTexture(g_tex);
        g_tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, W2, H2);
        g_tex_for = r, g_tex_n = pn;
        if (!g_tex) return;
        SDL_SetTextureScaleMode(g_tex, SDL_ScaleModeLinear);
        nx_pic_refresh();                          /* a new texture needs the picture again */
    }
    nx_pic_lock(&p);
    int have = p.have, taken = 0;
    if (p.fresh && p.n == pn) {                    /* upload only a new picture; the worker writes the other one */
        SDL_UpdateTexture(g_tex, NULL, p.px, W2 * 4);
        taken = 1;
    }
    nx_pic_unlock(taken);
    if (!have) return;
    int ow, oh;
    SDL_GetRendererOutputSize(r, &ow, &oh);
    SDL_Rect d;                                    /* the presenter's 4:3 fit (screen.c) */
    if ((long long)ow * NX_GH > (long long)oh * NX_GW) d.h = oh, d.w = (int)((long long)oh * NX_GW / NX_GH);
    else d.w = ow, d.h = (int)((long long)ow * NX_GH / NX_GW);
    d.x = (ow - d.w) / 2, d.y = (oh - d.h) / 2;
    (void)H2;
    SDL_RenderCopy(r, g_tex, NULL, &d);
    nx_note_draw(nx_host_ms() - t0);
}

void nx_install(void) {
    g_prev_flip_hook = hle_dd_flip_hook, hle_dd_flip_hook = flip_hook;
    nx_init();
}
