/*
 * framedump.c - reference frames for the native N x work (framedump.h). Palette-dependent
 * comparisons need the same palette, which is the case for the same build and the same input.
 * Off by default; it costs nothing when THOTD_DUMP is unset.
 */
#include "framedump.h"

#include <stdio.h>
#include <stdlib.h>

static const char *g_dir;
static int g_every = 60;
static long g_shown;

int framedump_init(void) {
    g_dir = getenv("THOTD_DUMP");
    if (!g_dir || !*g_dir) { g_dir = NULL; return 0; }
    const char *every = getenv("THOTD_DUMP_EVERY");
    if (every && atoi(every) > 0) g_every = atoi(every);
    fprintf(stderr, "[framedump] frames to %s every %d\n", g_dir, g_every);
    return 1;
}

void framedump_frame(const uint8_t *px, int w, int h, int pitch, int bpp) {
    if (!g_dir) return;
    g_shown++;
    if (g_shown % g_every) return;
    long n = g_shown / g_every;
    if (bpp != 8 || w <= 0 || h <= 0 || !px) return;
    char path[1200];
    snprintf(path, sizeof path, "%s/frame_%06ld.idx", g_dir, n);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "THOTD-IDX %d %d %d %d %ld\n", w, h, pitch, bpp, n);
    for (int y = 0; y < h; y++) fwrite(px + (size_t)y * (size_t)pitch, 1, (size_t)w, f);
    fclose(f);
}
