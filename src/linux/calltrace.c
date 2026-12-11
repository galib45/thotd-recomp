/*
 * calltrace.c (linux) - the --calltrace diagnostic for the lifted code.
 *
 * pcrecomp's runtime/recomp32/recomp_trace.c is the full set of diagnostics, but it
 * includes <windows.h> and does not build on Linux. This file provides the part a Linux
 * target needs: the hooks RECOMP_ENTER calls (in a -DRECOMP_TRACE build) and the one option
 * used here, `--calltrace FILE`, which writes every lifted function entry as a hex VA, one
 * per line. Without -DRECOMP_TRACE the entry hook is never called, so a normal build pays
 * nothing except the argument check in main.c.
 *
 * Usage (trace build only): build-trace/thotd_recomp game/thotd.exe --calltrace /tmp/ct.txt
 */
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "recomp_types.h"
#include "recomp_trace.h"
#include "win32hle.h"

#ifdef RECOMP_TRACE
uint32_t g_enter_trace[RECOMP_ENTER_SIZE];
uint32_t g_enter_idx;
#endif

void (*recomp_trace_extra)(uint32_t va);   /* g_cur_import is defined by win32hle/host_lite.c */

static FILE *g_calltrace;

#ifdef RECOMP_TRACE
void recomp_trace_enter(uint32_t va) {
    g_enter_trace[g_enter_idx++ & (RECOMP_ENTER_SIZE - 1)] = va;
    if (g_calltrace) fprintf(g_calltrace, "%08X\n", va);
    if (recomp_trace_extra) recomp_trace_extra(va);
}
#endif

/* A "#FRAME n" line at each frame the presenter shows, so the calls of one frame can be
 * separated from the next. Chained on the frame hook (framedump and the FPS counter use it too). */
static void (*g_prev_frame_hook)(const uint8_t *px, int w, int h, int pitch, int bpp);
static long g_frames;

static void frame_mark(const uint8_t *px, int w, int h, int pitch, int bpp) {
    if (g_prev_frame_hook) g_prev_frame_hook(px, w, h, pitch, bpp);
    if (g_calltrace) fprintf(g_calltrace, "#FRAME %ld\n", ++g_frames);
}

int recomp_trace_arg(int argc, char **argv, int i) {
    if (!strcmp(argv[i], "--calltrace") && i + 1 < argc) {
        g_calltrace = fopen(argv[i + 1], "w");
        if (!g_calltrace) fprintf(stderr, "[calltrace] cannot open %s\n", argv[i + 1]);
        else {
            setvbuf(g_calltrace, NULL, _IOFBF, 1 << 20);
            g_prev_frame_hook = hle_screen_frame_hook;
            hle_screen_frame_hook = frame_mark;
        }
        return 2;
    }
    return 0;
}

void recomp_trace_flush(void) {
    if (g_calltrace) fflush(g_calltrace);
}

void recomp_trace_help(void) {
    fprintf(stderr, "  --calltrace FILE   every lifted function entry (trace build, -DRECOMP_TRACE)\n");
}
