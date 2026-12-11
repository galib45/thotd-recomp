/*
 * framedump.c (linux) - reference frames for the native-2x work.
 *
 * With THOTD_DUMP=<folder> set, every Nth shown frame is written as the game's own picture:
 * the 8-bit colour indices, one byte per pixel, plus a text header line. Palette-dependent
 * comparisons need the same palette, which is the case for the same build and the same input.
 * N is THOTD_DUMP_EVERY (default 60). Off by default; it costs nothing when unset.
 *
 * Files: <folder>/frame_<n>.idx  (header "THOTD-IDX w h pitch bpp n\n", then w*h bytes, rows of
 * the picture's own width). The comparison tool (tools/frame_diff.py) reads these files.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "win32hle.h"

static const char *g_dir;
static int g_every = 60;
static long g_count;

static void dump_frame(const uint8_t *px, int w, int h, int pitch, int bpp) {
    if (bpp != 8 || w <= 0 || h <= 0 || !px) return;
    char path[1200];
    snprintf(path, sizeof path, "%s/frame_%06ld.idx", g_dir, g_count);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "THOTD-IDX %d %d %d %d %ld\n", w, h, pitch, bpp, g_count);
    for (int y = 0; y < h; y++) fwrite(px + (size_t)y * (size_t)pitch, 1, (size_t)w, f);
    fclose(f);
}

/* hle_screen_frame_hook: called for each frame the presenter shows (screen.c). The FPS
 * counter (hotkeys.c) owns the same hook, so this one calls the previous hook first. */
static void (*g_prev_frame_hook)(const uint8_t *px, int w, int h, int pitch, int bpp);

static void frame_hook(const uint8_t *px, int w, int h, int pitch, int bpp) {
    static long shown;
    if (g_prev_frame_hook) g_prev_frame_hook(px, w, h, pitch, bpp);
    shown++;
    if (shown % g_every) return;
    g_count = shown / g_every;
    dump_frame(px, w, h, pitch, bpp);
}

void framedump_install(void) {
    g_dir = getenv("THOTD_DUMP");
    if (!g_dir || !*g_dir) return;
    const char *every = getenv("THOTD_DUMP_EVERY");
    if (every && atoi(every) > 0) g_every = atoi(every);
    g_prev_frame_hook = hle_screen_frame_hook;
    hle_screen_frame_hook = frame_hook;
    fprintf(stderr, "[framedump] frames to %s every %d\n", g_dir, g_every);
}
