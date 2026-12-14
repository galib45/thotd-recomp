/*
 * nxcore.h - the game's polygons re-rendered at N x (native resolution): the platform-independent
 * part (recording, the rasterizer, the worker thread). Each host adds the glue: where the game's
 * Flip is seen, and how the picture is shown.
 *   Linux and Android: src/linux/nxrender.c (win32hle's flip hook, an SDL texture).
 *   Windows:           src/windows/ddraw_window.c (the windowed presenter's Flip, GDI).
 * Design and measurements: docs/research/performance.md.
 *
 * THOTD_NATIVE=<N>        N = 2..4: on. N = 1: the timing line only (a baseline).
 * THOTD_NATIVE_KEEP1X=1   also run the game's own 1x writers, and show their pixels where no polygon
 *                         of ours landed (for comparisons; costs about 60% of the game thread).
 */
#ifndef THOTD_NXCORE_H
#define THOTD_NXCORE_H

#include <stdint.h>

#define NX_GW 640
#define NX_GH 480

/* The renderer writers' wrapper (capcore.c), before the writer would run: the polygon record as the
 * writer receives it. */
void nx_record(uint32_t rec);
/* 1 when the game's own writer is skipped (native mode draws the polygon). */
int nx_skip_original(void);

/* The scale: 0 off (the game's own picture), or 2..4. Safe from any thread; applies from the next
 * frame. */
void nx_set_scale(int n);
int nx_current_scale(void);

/* Once at start-up: THOTD_NATIVE and THOTD_NATIVE_KEEP1X. */
void nx_init(void);

/* The game's Flip: its frame is finished. px is the 8-bit frame (NULL when the frame is not one the
 * renderer can show), pal the 256 palette entries as PALETTEENTRY (red, green, blue, flags bytes).
 * Prints the timing line every 120 flips while native (or the baseline) is on. */
void nx_flip(const uint8_t *px, int w, int h, int pitch, int bpp, const uint32_t *pal);

/* The newest published picture, under the renderer's lock: nx_pic_lock fills it and holds the lock
 * until nx_pic_unlock, so the worker cannot reuse the buffer while the host reads it. The picture is
 * (NX_GW * n) x (NX_GH * n) pixels of 0xAARRGGBB, rows tightly packed. */
typedef struct {
    const uint32_t *px;
    int n;          /* the scale the picture was made at */
    int have;       /* a picture has been published since native was turned on */
    int fresh;      /* published since the host last took it (nx_pic_unlock(1)) */
} nx_pic;
void nx_pic_lock(nx_pic *p);
void nx_pic_unlock(int taken);   /* taken: the host has the picture; fresh is cleared */
void nx_pic_refresh(void);       /* the host lost its copy (a new texture): the next lock is fresh */

/* The host's present cost, for the timing line. */
void nx_note_draw(double ms);

/* Provided by the host: a monotonic clock in milliseconds (not the replay's virtual one). */
double nx_host_ms(void);

#endif
