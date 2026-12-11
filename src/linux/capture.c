/*
 * capture.c (linux) - the renderer writers' primitive records (docs/research/native-2x-review.md).
 *
 * The five writers are wrapped at link time (CMakeLists.txt, -Wl,--wrap=sub_...). Every call to
 * them comes from another translation unit (recomp_0024.c, the dispatch tables), so every call
 * reaches the wrapper. The wrapper always calls the original. With nothing set it only counts.
 *
 * THOTD_CAPLOG=1    statistics: calls per writer, and how many vertex x/y floats carry a
 *                   fractional part (sub-pixel precision) before the writer rounds them (Gate 0).
 * THOTD_CAPDIR=<d>  one-frame capture: send SIGUSR1 to the process, and the next whole frame is
 *                   written to <d>/frame_cap_NN.bin (numbered from 00): for each writer call, its record and exactly the
 *                   pixels that call changed (the 640x480 buffer compared before and after the
 *                   original runs); then the texture pages used, the palette and the final frame.
 *                   tools/cap_render.py reads it.
 *
 * Record layout (Gate 0, run): vertex count at +0x18; per vertex i: x float +0x2C+4i,
 * y float +0x4C+4i, +0x6C+4i (1.0 on the title: likely 1/z), u +0x8C+4i, v +0xAC+4i; texture page
 * index at +0x14 (page address = [0x12E27D4] + (page << 16), 256x256 8-bit) (read).
 */
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "recomp_types.h"
#include "win32hle.h"

#define NW 5
static const uint32_t k_va[NW] = { 0x0058830Du, 0x005894ECu, 0x00589E40u, 0x0058AB88u, 0x0058B5ACu };
static long g_calls[NW];
static long g_vals[NW], g_frac[NW], g_xfrac[NW];   /* vertex floats seen, and those with a fraction */
static int g_on = -1;

static float as_float(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

static void stats(int w) {
    if (g_on < 0) g_on = getenv("THOTD_CAPLOG") != NULL;
    g_calls[w]++;
    if (!g_on) return;
    uint32_t rec = MEM32(g_esp + 4);
    uint32_t n = MEM32(rec + 0x18);
    if (n >= 3 && n <= 8) {
        for (uint32_t i = 0; i < n; i++) {
            float y = as_float(MEM32(rec + 0x4C + 4 * i));
            if (!isfinite(y)) continue;
            g_vals[w]++;
            if (y != floorf(y)) g_frac[w]++;
            float x = as_float(MEM32(rec + 0x2C + 4 * i));
            if (isfinite(x) && x != floorf(x)) g_xfrac[w]++;
        }
    }
    long total = 0;
    for (int i = 0; i < NW; i++) total += g_calls[i];
    if (total % 20000 == 0)
        for (int i = 0; i < NW; i++)
            fprintf(stderr, "[cap-sum] sub_%08X calls %ld vertices %ld y-fractional %ld x-fractional %ld\n", k_va[i],
                    g_calls[i], g_vals[i], g_frac[i], g_xfrac[i]);
}

/* ---- one-frame capture ---- */
#define FB_W 640
#define FB_H 480
#define REC_BYTES 0x100
static volatile sig_atomic_t g_armed;
static int g_active;                       /* capturing the current frame */
static FILE *g_out;
static uint8_t g_before[FB_W * FB_H];
static uint8_t g_rec[REC_BYTES];        /* the record as the writer received it (it edits it in place) */
static uint8_t g_pages_used[256];
static long g_prims;

static void on_usr1(int sig) { (void)sig; g_armed = 1; }

static int fb(uint8_t **px, int *pitch) {
    uint32_t base = MEM32(0xC64CDC);
    int p = (int)MEM32(0xC65380);
    if (!base || p < FB_W) return 0;
    *px = (uint8_t *)ADDR(base), *pitch = p;
    return 1;
}

static void cap_before(uint32_t rec) {
    memcpy(g_rec, (const void *)ADDR(rec), REC_BYTES);
    uint8_t *px; int pitch;
    if (!fb(&px, &pitch)) return;
    for (int y = 0; y < FB_H; y++) memcpy(g_before + y * FB_W, px + (size_t)y * pitch, FB_W);
}

static void cap_after(int w, uint32_t rec) {
    uint8_t *px; int pitch;
    if (!fb(&px, &pitch)) return;
    uint32_t changed = 0;
    for (int y = 0; y < FB_H; y++)
        for (int x = 0; x < FB_W; x++)
            if (px[(size_t)y * pitch + x] != g_before[y * FB_W + x]) changed++;
    uint8_t tag = 'P', id = (uint8_t)w;
    fwrite(&tag, 1, 1, g_out), fwrite(&id, 1, 1, g_out);
    fwrite(g_rec, 1, REC_BYTES, g_out);
    fwrite(&changed, 4, 1, g_out);
    for (int y = 0; y < FB_H; y++)
        for (int x = 0; x < FB_W; x++) {
            uint8_t v = px[(size_t)y * pitch + x];
            if (v == g_before[y * FB_W + x]) continue;
            uint32_t off = (uint32_t)(y * FB_W + x);
            fwrite(&off, 4, 1, g_out), fwrite(&v, 1, 1, g_out);
        }
    uint32_t page;
    memcpy(&page, g_rec + 0x14, 4);
    if (page < 256) g_pages_used[page] = 1;
    g_prims++;
}

static void cap_finish(const uint8_t *shown, int sw, int sh, int spitch) {
    uint32_t tbase = MEM32(0x12E27D4);
    for (int p = 0; p < 256; p++) {
        if (!g_pages_used[p] || !tbase) continue;
        uint8_t tag = 'T'; uint32_t page = (uint32_t)p;
        fwrite(&tag, 1, 1, g_out), fwrite(&page, 4, 1, g_out);
        fwrite((const void *)ADDR(tbase + ((uint32_t)p << 16)), 1, 65536, g_out);
    }
    const uint8_t *px; int w, h, pitch, bpp; const uint32_t *pal = NULL;
    if (hle_dd_frame(&px, &w, &h, &pitch, &bpp, &pal, NULL) && pal) {
        uint8_t tag = 'L';
        fwrite(&tag, 1, 1, g_out), fwrite(pal, 4, 256, g_out);
    }
    if (shown && sw == FB_W && sh == FB_H) {    /* the frame just shown: the captured frame, finished */
        uint8_t tag = 'F';
        fwrite(&tag, 1, 1, g_out);
        for (int y = 0; y < FB_H; y++) fwrite(shown + (size_t)y * spitch, 1, FB_W, g_out);
    }
    fclose(g_out);
    g_out = NULL;
    fprintf(stderr, "[capture] frame written: %ld primitives\n", g_prims);
}

static void (*g_prev_frame_hook)(const uint8_t *px, int w, int h, int pitch, int bpp);

static void frame_hook(const uint8_t *px, int w, int h, int pitch, int bpp) {
    if (g_prev_frame_hook) g_prev_frame_hook(px, w, h, pitch, bpp);
    if (g_active) { cap_finish(bpp == 8 ? px : NULL, w, h, pitch); g_active = 0; }
    if (g_armed) {
        g_armed = 0;
        char path[1100];
        static int seq;
        snprintf(path, sizeof path, "%s/frame_cap_%02d.bin", getenv("THOTD_CAPDIR"), seq++);
        g_out = fopen(path, "wb");
        if (!g_out) { fprintf(stderr, "[capture] cannot open %s\n", path); return; }
        fwrite("THOTDCAP1", 1, 9, g_out);
        memset(g_pages_used, 0, sizeof g_pages_used);
        g_prims = 0;
        g_active = 1;
        fprintf(stderr, "[capture] capturing the next frame to %s\n", path);
    }
}

void capture_install(void) {
    const char *dir = getenv("THOTD_CAPDIR");
    if (!dir || !*dir) return;
    signal(SIGUSR1, on_usr1);
    g_prev_frame_hook = hle_screen_frame_hook;
    hle_screen_frame_hook = frame_hook;
    fprintf(stderr, "[capture] armed by SIGUSR1; output in %s\n", dir);
}

void nx_record(uint32_t rec);               /* nxrender.c: the polygon for the N x picture */
int nx_skip_original(void);                 /* nxrender.c: native mode draws it; the game's writer is skipped */

static void around(int w, void (*real)(void)) {
    stats(w);
    nx_record(MEM32(g_esp + 4));
    if (!g_active && nx_skip_original()) {
        /* As the writer's own `leave; ret` would: pop the return address RECOMP_CALL pushed. The
         * writers save and restore every register they use, and the caller pops the argument. */
        g_esp += 4;
        return;
    }
    if (!g_active) { real(); return; }
    uint32_t rec = MEM32(g_esp + 4);      /* read before the call: the writer may change esp */
    cap_before(rec);
    real();
    cap_after(w, rec);
}

#define WRAP(i, name)             \
    void __real_##name(void);     \
    void __wrap_##name(void) { around(i, __real_##name); }
WRAP(0, sub_0058830D)
WRAP(1, sub_005894EC)
WRAP(2, sub_00589E40)
WRAP(3, sub_0058AB88)
WRAP(4, sub_0058B5AC)
