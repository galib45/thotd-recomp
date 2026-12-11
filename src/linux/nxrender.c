/*
 * nxrender.c (linux) - the game's polygons re-rendered at N x (native resolution), live.
 *
 * THOTD_NATIVE=<N>   N = 2..4: on. N = 1: hooks and the timing line only (a baseline).
 * THOTD_NATIVE_KEEP1X=1   also run the game's own 1x writers (for comparisons; costs about 60% of the
 *                         game thread, docs/research/performance.md). Default: they are skipped.
 * Design and evidence: docs/research/native-2x-review.md, docs/research/performance.md.
 *
 *   record   The five renderer writers are wrapped at link time (capture.c). Each call copies its
 *            polygon into the frame's list. In native mode the original writer is then skipped
 *            (nx_skip_original): our renderer draws the polygon instead, so the game's software
 *            rasterizer, about 60% of its frame time, no longer runs.
 *   flip     At the game's Flip (hle_dd_flip_hook) the list is complete. It is handed, with the
 *            palette and a copy of the game's 1x frame, to a worker thread, and the game carries on.
 *   render   The worker rasterizes the list at N x (rows split across band threads) into a back
 *            picture and publishes it. A frame with no polygons (a movie) shows the game's 1x frame;
 *            pixels no polygon covered are black.
 *   present  Just before SDL_RenderPresent (overlay.c's wrap) the newest picture is uploaded (only
 *            when it changed) and drawn in the presenter's 4:3 rectangle. pcrecomp is not changed;
 *            mouse and gun stay in the game's 640x480 coordinates.
 *
 * Polygon modes (+0x08, run): 0x80 textured (else flat colour +0x07); 0x800 perspective (u/z, v/z,
 * z at +0x8C/+0xAC/+0x6C); 0x400 texel 0 transparent. Texture: 256x256 8-bit pages at
 * [0x12E27D4] + (page << 16), page at +0x14.
 *
 * Known limits: within one texel of the game on about 97% of pixels at 1x, not bit-exact. The worker
 * reads texture pages while the game runs, so a page the game rewrites mid-frame can show one frame
 * late. The picture is one frame behind the game's buffer.
 */
#include <SDL2/SDL.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "recomp_types.h"
#include "ddraw_int.h"
#include "win32hle.h"

#define GW 640
#define GH 480
#define MAXV 8
#define MAXP 16384
#define NBANDS 4

typedef struct {
    uint32_t mode, page;
    uint8_t flat;
    int n;
    float x[MAXV], y[MAXV], q[MAXV], a[MAXV], b[MAXV];
} prim_t;

/* A frame handed from the game thread to the worker. */
typedef struct {
    prim_t *prims;
    int count;
    uint32_t lut[256];                    /* the palette as ARGB, as it was at the Flip */
    uint8_t game[GW * GH];                /* the game's 1x frame (movies; frames without polygons) */
} frame_t;

static int g_scale;                       /* 0: off; 2..4 the native scale (THOTD_NATIVE or the host menu) */
static int g_pic_n;                       /* the scale the published picture was made at */
static int g_measure_only, g_keep1x;
static frame_t *g_rec;                    /* being recorded by the game thread */
static frame_t *g_pending;                /* finished, waiting for the worker (or NULL) */
static frame_t *g_spare;                  /* free */
static frame_t *g_work;                   /* the worker's */
static uint8_t *g_idx, *g_cov;            /* N x colour indices and coverage (worker) */
static uint32_t *g_pic[2];                /* N x pictures: [g_back] being made, the other published */
static int g_back, g_fresh, g_have_picture;
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
static SDL_Texture *g_tex;
static SDL_Renderer *g_tex_for;
static int g_tex_n;                       /* the scale the texture was made for */
static void (*g_prev_flip_hook)(surf_t *front, surf_t *back);

/* timing, every 120 game frames (stderr) */
static double g_flip_ms, g_raster_ms, g_draw_ms;
static int g_flips, g_rasters, g_draws;
static uint64_t g_last_flip;
static double ms_since(uint64_t t0) { return (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency(); }

/* floor for texel coordinates (|x| < 1e6): floorf is a library call at the default x86-64 target */
static inline int ffloor(float x) { return (int)(x + 1048576.0f) - 1048576; }
static float f32(uint32_t va) { uint32_t u = MEM32(va); float f; memcpy(&f, &u, 4); return f; }

/* capture.c: skip the game's own writer (our renderer draws the polygon). */
int nx_skip_original(void) { return g_scale >= 2 && !g_keep1x; }

/* capture.c's wrapper, before the writer would run: the record as the writer receives it. */
void nx_record(uint32_t rec) {
    if (g_scale < 2 || !g_rec || g_rec->count >= MAXP) return;
    uint32_t n = MEM32(rec + 0x18);
    if (n < 3 || n > MAXV) return;
    prim_t *p = &g_rec->prims[g_rec->count++];
    p->mode = MEM32(rec + 0x08), p->page = MEM32(rec + 0x14), p->flat = MEM8(rec + 0x07), p->n = (int)n;
    for (uint32_t i = 0; i < n; i++) {
        p->x[i] = f32(rec + 0x2C + 4 * i), p->y[i] = f32(rec + 0x4C + 4 * i);
        p->q[i] = f32(rec + 0x6C + 4 * i);
        p->a[i] = f32(rec + 0x8C + 4 * i), p->b[i] = f32(rec + 0xAC + 4 * i);
    }
}

static void timing_line(void) {
    if (g_flips < 120) return;
    if (!g_measure_only && g_scale < 2) { g_flip_ms = g_draw_ms = 0, g_flips = g_draws = 0; return; }  /* native off: silent */
    pthread_mutex_lock(&g_mx);
    double rms = g_rasters ? g_raster_ms / g_rasters : 0.0;
    int rn = g_rasters;
    g_raster_ms = 0, g_rasters = 0;
    pthread_mutex_unlock(&g_mx);
    fprintf(stderr, "[native] %.1f game frames/s (%.2f ms between flips); rasterize %.2f ms x %d (worker); "
            "upload+draw %.2f ms x %d\n", 1000.0 * g_flips / g_flip_ms, g_flip_ms / g_flips, rms, rn,
            g_draws ? g_draw_ms / g_draws : 0.0, g_draws);
    g_flip_ms = g_draw_ms = 0, g_flips = g_draws = 0;
}

/* The game flipped: its frame is finished. Hand it to the worker and start a new list. */
static void flip_hook(surf_t *front, surf_t *back) {
    if (g_prev_flip_hook) g_prev_flip_hook(front, back);
    uint64_t now = SDL_GetPerformanceCounter();
    if (g_last_flip) g_flip_ms += (double)(now - g_last_flip) * 1000.0 / (double)SDL_GetPerformanceFrequency(), g_flips++;
    g_last_flip = now;
    timing_line();
    if (g_measure_only || g_scale < 2 || !g_rec) return;
    frame_t *f = g_rec;
    const uint8_t *px; int w, h, pitch, bpp; const uint32_t *pal = NULL;
    if (hle_dd_frame(&px, &w, &h, &pitch, &bpp, &pal, NULL) && pal && bpp == 8 && w == GW && h == GH) {
        for (int i = 0; i < 256; i++) {
            uint32_t e = pal[i];                       /* PALETTEENTRY: red, green, blue, flags */
            f->lut[i] = 0xFF000000u | (e & 0xFF) << 16 | (e & 0xFF00) | (e >> 16 & 0xFF);
        }
        for (int y = 0; y < GH; y++) memcpy(f->game + y * GW, px + (size_t)y * pitch, GW);
    } else {
        f->count = 0;                                  /* not a frame we can show */
        return;
    }
    pthread_mutex_lock(&g_mx);
    frame_t *old = g_pending;                          /* the worker did not take the last one: drop it */
    g_pending = f;
    g_rec = old ? old : g_spare;
    if (!old) g_spare = NULL;
    g_rec->count = 0;
    pthread_cond_signal(&g_cv);
    pthread_mutex_unlock(&g_mx);
}

/* An attribute as a plane v = A*x + B*y + C through three of the polygon's (scaled) vertices. */
static int plane3(const float *xs, const float *ys, const float *v, int n, double out[3]) {
    for (int k = 2; k < n; k++) {
        double x0 = xs[0], y0 = ys[0], x1 = xs[1], y1 = ys[1], x2 = xs[k], y2 = ys[k];
        double det = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
        if (fabs(det) < 1e-9) continue;
        double v0 = v[0], v1 = v[1], v2 = v[k];
        out[0] = ((v1 - v0) * (y2 - y0) - (v2 - v0) * (y1 - y0)) / det;
        out[1] = ((x1 - x0) * (v2 - v0) - (x2 - x0) * (v1 - v0)) / det;
        out[2] = v0 - out[0] * x0 - out[1] * y0;
        return 1;
    }
    return 0;
}

static void raster(const prim_t *p, int N, int band_y0, int band_y1) {
    const int W2 = GW * N;
    float xs[MAXV], ys[MAXV], r[MAXV];
    int persp = (p->mode & 0x800) != 0, key = (p->mode & 0x400) != 0, flat = (p->mode & 0x80) == 0;
    float ymin = 1e30f, ymax = -1e30f;
    for (int i = 0; i < p->n; i++) {
        xs[i] = p->x[i] * N, ys[i] = p->y[i] * N;
        r[i] = p->q[i] != 0.0f ? 1.0f / p->q[i] : 0.0f;
        if (!isfinite(xs[i]) || !isfinite(ys[i])) return;
        if (ys[i] < ymin) ymin = ys[i];
        if (ys[i] > ymax) ymax = ys[i];
    }
    double PA[3], PB[3], PR[3];
    const uint8_t *page = NULL;
    if (!flat) {
        if (!plane3(xs, ys, p->a, p->n, PA) || !plane3(xs, ys, p->b, p->n, PB)) return;
        if (persp && !plane3(xs, ys, r, p->n, PR)) return;
        uint32_t tbase = MEM32(0x12E27D4);
        if (!tbase || p->page > 255) return;
        page = (const uint8_t *)ADDR(tbase + (p->page << 16));
    }
    int y0 = (int)ceilf(ymin - 0.5f), y1 = (int)ceilf(ymax - 0.5f);
    if (y0 < band_y0) y0 = band_y0;
    if (y1 > band_y1) y1 = band_y1;
    for (int py = y0; py < y1; py++) {
        float sy = py + 0.5f, xl = 1e30f, xr = -1e30f;
        for (int k = 0; k < p->n; k++) {
            int k2 = (k + 1) % p->n;
            float ya = ys[k], yb = ys[k2];
            if (ya == yb) continue;
            if ((ya <= sy && sy < yb) || (yb <= sy && sy < ya)) {
                float x = xs[k] + (sy - ya) * (xs[k2] - xs[k]) / (yb - ya);
                if (x < xl) xl = x;
                if (x > xr) xr = x;
            }
        }
        if (xl > xr) continue;
        int x0 = (int)ceilf(xl - 0.5f), x1 = (int)ceilf(xr - 0.5f);
        if (x0 < 0) x0 = 0;
        if (x1 > W2) x1 = W2;
        if (x1 <= x0) continue;
        uint8_t *row = g_idx + (size_t)py * W2, *cov = g_cov + (size_t)py * W2;
        if (flat) {
            memset(row + x0, p->flat, (size_t)(x1 - x0)), memset(cov + x0, 1, (size_t)(x1 - x0));
            continue;
        }
        /* the attributes at the first pixel's centre, stepped by their x slopes; perspective is
         * divided every SUB pixels and linear in between (the original divides every 16) */
        float cx = x0 + 0.5f;
        float u = (float)(PA[0] * cx + PA[1] * sy + PA[2]), du = (float)PA[0];
        float v = (float)(PB[0] * cx + PB[1] * sy + PB[2]), dv = (float)PB[0];
        if (!persp) {
            for (int px = x0; px < x1; px++, u += du, v += dv) {
                uint8_t val = page[(ffloor(v) & 255) * 256 + (ffloor(u) & 255)];
                if (key && val == 0) continue;
                row[px] = val, cov[px] = 1;
            }
            continue;
        }
        float z = (float)(PR[0] * cx + PR[1] * sy + PR[2]), dz = (float)PR[0];
        enum { SUB = 8 };
        float iz = z != 0.0f ? 1.0f / z : 0.0f, tu = u * iz, tv = v * iz;
        for (int px = x0; px < x1;) {
            int run = x1 - px < SUB ? x1 - px : SUB;
            float u2 = u + du * run, v2 = v + dv * run, z2 = z + dz * run;
            float iz2 = z2 != 0.0f ? 1.0f / z2 : 0.0f, tu2 = u2 * iz2, tv2 = v2 * iz2;
            float stu = (tu2 - tu) / run, stv = (tv2 - tv) / run;
            for (int k = 0; k < run; k++, px++, tu += stu, tv += stv) {
                uint8_t val = page[(ffloor(tv) & 255) * 256 + (ffloor(tu) & 255)];
                if (key && val == 0) continue;
                row[px] = val, cov[px] = 1;
            }
            u = u2, v = v2, z = z2, tu = tu2, tv = tv2;
        }
    }
}

/* One band of output rows of the worker's frame: every polygon clipped to it (painter order kept per
 * pixel), then composed into the back picture. */
typedef struct { int y0, y1, n; const frame_t *f; uint32_t *out; } band_t;

static void *band_work(void *arg) {
    const band_t *b = arg;
    const int N = b->n, W2 = GW * N;
    const frame_t *f = b->f;
    if (f->count == 0) {                           /* no polygons (a movie): the game's own frame */
        for (int Y = b->y0; Y < b->y1; Y++) {
            const uint8_t *g = f->game + (Y / N) * GW;
            uint32_t *o = b->out + (size_t)Y * W2;
            for (int x = 0, X = 0; x < GW; x++)
                for (int k = 0; k < N; k++) o[X++] = f->lut[g[x]];
        }
        return NULL;
    }
    memset(g_cov + (size_t)b->y0 * W2, 0, (size_t)(b->y1 - b->y0) * W2);
    for (int i = 0; i < f->count; i++) raster(&f->prims[i], N, b->y0, b->y1);
    const uint32_t black = 0xFF000000u;           /* opaque black: pixels no polygon covered */
    for (int Y = b->y0; Y < b->y1; Y++) {
        const uint8_t *g = f->game + (Y / N) * GW;
        const uint8_t *c = g_cov + (size_t)Y * W2, *ix = g_idx + (size_t)Y * W2;
        uint32_t *o = b->out + (size_t)Y * W2;
        if (g_keep1x) {                            /* the game's pixels where we drew nothing */
            for (int x = 0, X = 0; x < GW; x++) {
                uint32_t game = f->lut[g[x]];
                for (int k = 0; k < N; k++, X++) o[X] = c[X] ? f->lut[ix[X]] : game;
            }
        } else {
            for (int X = 0; X < W2; X++) o[X] = c[X] ? f->lut[ix[X]] : black;
        }
    }
    return NULL;
}

static void *worker(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&g_mx);
        while (!g_pending) pthread_cond_wait(&g_cv, &g_mx);
        frame_t *f = g_pending;                    /* take the newest finished frame */
        g_pending = NULL;
        if (g_work) g_spare = g_work;              /* the frame drawn last time is free again */
        g_work = f;
        int back = g_back;
        const int N = g_scale;                     /* this frame's scale: a change applies from the next one */
        pthread_mutex_unlock(&g_mx);
        if (N < 2) {                               /* native turned off: nothing to publish */
            pthread_mutex_lock(&g_mx);
            if (g_work) g_spare = g_work, g_work = NULL;
            pthread_mutex_unlock(&g_mx);
            continue;
        }
        const int H2 = GH * N;

        uint64_t t0 = SDL_GetPerformanceCounter();
        band_t bands[NBANDS];
        pthread_t th[NBANDS];
        for (int t = 0; t < NBANDS; t++)
            bands[t].y0 = H2 * t / NBANDS, bands[t].y1 = H2 * (t + 1) / NBANDS, bands[t].f = f,
            bands[t].out = g_pic[back], bands[t].n = N;
        for (int t = 1; t < NBANDS; t++)
            if (pthread_create(&th[t], NULL, band_work, &bands[t]) != 0) th[t] = 0, band_work(&bands[t]);
        band_work(&bands[0]);
        for (int t = 1; t < NBANDS; t++) if (th[t]) pthread_join(th[t], NULL);
        double ms = ms_since(t0);

        pthread_mutex_lock(&g_mx);
        g_back = 1 - back;                         /* publish: the picture just made is shown next */
        g_pic_n = N;
        g_fresh = 1, g_have_picture = 1;
        g_raster_ms += ms, g_rasters++;
        if (!g_spare) g_spare = g_work, g_work = NULL;   /* the flip hook may need a free list */
        pthread_mutex_unlock(&g_mx);
    }
    return NULL;
}

/* overlay.c's SDL_RenderPresent wrap calls this first: the N x picture over the game's. */
void nx_draw(SDL_Renderer *r) {
    if (g_scale < 2 || !r) return;
    uint64_t t0 = SDL_GetPerformanceCounter();
    const int pn = g_pic_n ? g_pic_n : g_scale;
    const int W2 = GW * pn, H2 = GH * pn;
    if (!g_tex || g_tex_for != r || g_tex_n != pn) {
        if (g_tex) SDL_DestroyTexture(g_tex);
        g_tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, W2, H2);
        g_tex_for = r, g_tex_n = pn;
        if (!g_tex) return;
        SDL_SetTextureScaleMode(g_tex, SDL_ScaleModeLinear);
        pthread_mutex_lock(&g_mx);
        g_fresh = g_have_picture;                  /* a new texture needs the picture again */
        pthread_mutex_unlock(&g_mx);
    }
    pthread_mutex_lock(&g_mx);
    int have = g_have_picture;
    if (g_fresh) {                                 /* upload only a new picture; the worker writes the other one */
        SDL_UpdateTexture(g_tex, NULL, g_pic[1 - g_back], W2 * 4);
        g_fresh = 0;
    }
    pthread_mutex_unlock(&g_mx);
    if (!have) return;
    int ow, oh;
    SDL_GetRendererOutputSize(r, &ow, &oh);
    SDL_Rect d;                                    /* the presenter's 4:3 fit (screen.c) */
    if ((long long)ow * GH > (long long)oh * GW) d.h = oh, d.w = (int)((long long)oh * GW / GH);
    else d.w = ow, d.h = (int)((long long)ow * GH / GW);
    d.x = (ow - d.w) / 2, d.y = (oh - d.h) / 2;
    (void)H2;
    SDL_RenderCopy(r, g_tex, NULL, &d);
    g_draw_ms += ms_since(t0), g_draws++;
}

/* Buffers for the largest scale (4x), and the worker thread: made the first time native is on. */
static int ensure_buffers(void) {
    static int ready;
    if (ready) return 1;
    frame_t *fr[3];
    for (int i = 0; i < 3; i++) {
        fr[i] = calloc(1, sizeof(frame_t));
        if (fr[i]) fr[i]->prims = calloc(MAXP, sizeof(prim_t));
        if (!fr[i] || !fr[i]->prims) return 0;
    }
    size_t px4 = (size_t)GW * 4 * GH * 4;
    g_idx = malloc(px4), g_cov = malloc(px4);
    g_pic[0] = calloc(px4, 4), g_pic[1] = calloc(px4, 4);
    if (!g_idx || !g_cov || !g_pic[0] || !g_pic[1]) return 0;
    g_keep1x = getenv("THOTD_NATIVE_KEEP1X") != NULL;
    g_rec = fr[0], g_spare = fr[1], g_work = fr[2];
    pthread_t t;
    if (pthread_create(&t, NULL, worker, NULL) != 0) return 0;
    pthread_detach(t);
    ready = 1;
    return 1;
}

/* The native scale: 0 off (the game's own picture, its writers run), or 2..4. Safe to call from any
 * thread; takes effect from the next frame. */
void nx_set_scale(int n) {
    if (n != 0 && (n < 2 || n > 4)) return;
    if (n >= 2 && !ensure_buffers()) { fprintf(stderr, "[native] no memory: native stays off\n"); return; }
    pthread_mutex_lock(&g_mx);
    g_scale = n;
    if (n == 0) g_have_picture = 0;
    pthread_mutex_unlock(&g_mx);
    fprintf(stderr, "[native] %s\n", n ? (n == 2 ? "2x" : n == 3 ? "3x" : "4x") : "off");
}

int nx_current_scale(void) { return g_scale; }

void nx_install(void) {
    g_prev_flip_hook = hle_dd_flip_hook, hle_dd_flip_hook = flip_hook;
    const char *s = getenv("THOTD_NATIVE");
    int n = s ? atoi(s) : 0;
    if (n == 1) {                                  /* measurement only: the same hook, no re-rendering */
        g_measure_only = 1;
        fprintf(stderr, "[native] measuring only (THOTD_NATIVE=1)\n");
        return;
    }
    if (n >= 2 && n <= 4) nx_set_scale(n);
}
