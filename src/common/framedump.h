/*
 * framedump.h - reference frames: with THOTD_DUMP=<folder>, every Nth shown frame (N is
 * THOTD_DUMP_EVERY, default 60) is written as the game's own 8-bit picture:
 *   <folder>/frame_<n>.idx   header "THOTD-IDX w h pitch bpp n\n", then w*h bytes (rows of the
 *                            picture's own width).
 * Each host calls framedump_frame for every frame it shows (src/linux/framedump.c,
 * src/windows/ddraw_window.c).
 */
#ifndef THOTD_FRAMEDUMP_H
#define THOTD_FRAMEDUMP_H

#include <stdint.h>

/* Reads THOTD_DUMP and THOTD_DUMP_EVERY. Returns 1 when dumping is on. */
int framedump_init(void);
void framedump_frame(const uint8_t *px, int w, int h, int pitch, int bpp);

#endif
