/*
 * capcore.h - the renderer writers' interception, statistics and one-frame capture, shared by the
 * hosts (docs/research/native-2x-review.md). Each host routes the five writers through
 * cap_writer:
 *   Linux, Android  src/linux/capture.c: -Wl,--wrap=sub_... (CMakeLists.txt).
 *   Windows         src/windows/writers.c: the generated files that call the writers are compiled
 *                   with -Dsub_X=nx_sub_X (CMakeLists.txt), so their calls reach nx_sub_X.
 *
 * THOTD_CAPLOG=1    statistics: calls per writer, and how many vertex x/y floats carry a fractional
 *                   part before the writer rounds them.
 * THOTD_CAPDIR=<d>  one-frame capture: when armed (cap_arm: SIGUSR1 on Linux, F8 on Windows), the
 *                   next whole frame is written to <d>/frame_cap_NN.bin: for each writer call, its
 *                   record and exactly the pixels that call changed; then the texture pages used,
 *                   the palette and the final frame.
 */
#ifndef THOTD_CAPCORE_H
#define THOTD_CAPCORE_H

#include <stdint.h>

/* The writers, in the order of their index (0..4). */
#define CAP_WRITERS 5
extern const uint32_t cap_writer_va[CAP_WRITERS];

/* The body of each writer's wrapper: statistics, the N x record, then the original (real) or not
 * (native mode skips it), with the capture around it. */
void cap_writer(int index, void (*real)(void));

/* THOTD_CAPDIR set: returns 1 and the folder. */
int cap_enabled(void);
/* Capture the next whole frame (safe from a signal handler). */
void cap_arm(void);
/* Each presented frame: px is the frame just shown (8-bit, NULL if not), pal the 256 palette entries
 * (PALETTEENTRY layout) or NULL. Finishes a capture in progress, and starts an armed one. */
void cap_frame(const uint8_t *px, int w, int h, int pitch, int bpp, const uint32_t *pal);

#endif
