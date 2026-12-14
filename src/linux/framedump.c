/*
 * framedump.c (linux) - THOTD_DUMP=<folder>: the Linux glue of src/common/framedump.c. Each frame
 * the presenter shows (hle_screen_frame_hook, chained after the FPS counter's) is passed on.
 */
#include <stdint.h>

#include "framedump.h"
#include "win32hle.h"

static void (*g_prev_frame_hook)(const uint8_t *px, int w, int h, int pitch, int bpp);

static void frame_hook(const uint8_t *px, int w, int h, int pitch, int bpp) {
    if (g_prev_frame_hook) g_prev_frame_hook(px, w, h, pitch, bpp);
    framedump_frame(px, w, h, pitch, bpp);
}

void framedump_install(void) {
    if (!framedump_init()) return;
    g_prev_frame_hook = hle_screen_frame_hook;
    hle_screen_frame_hook = frame_hook;
}
