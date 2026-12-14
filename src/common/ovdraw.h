/*
 * ovdraw.h - the F10 overlay box and the F9 settings panel, drawn into an ARGB buffer that each host
 * puts over its window's top-left corner (at OV_X, OV_Y, in window pixels):
 *   Linux, Android  src/linux/overlay.c (an SDL texture, before SDL_RenderPresent)
 *   Windows         src/windows/ddraw_window.c (blended into the window's frame)
 *
 * Text goes through the host's font (the ovt_* functions below: SDL_ttf on Linux, GDI on Windows).
 * When the host has none, the built-in 5x7 font (src/common/hotkeys.c) is used.
 */
#ifndef THOTD_OVDRAW_H
#define THOTD_OVDRAW_H

#include <stdint.h>

#define OV_X 16                  /* the box's place in the window, in pixels */
#define OV_Y 16
#define OV_TEX_W 600             /* the buffer holds either box; a box is its top-left w x h */
#define OV_TEX_H 346             /* the panel with three rows (ovdraw.c checks it) */

/* The faces (font sizes): the F10 box, the panel's items, the panel's descriptions. */
enum { OV_F_OVERLAY, OV_F_ITEM, OV_F_SMALL, OV_F_COUNT };
extern const int ov_cap[OV_F_COUNT];     /* each face's cap height in pixels */

/* The buffer: OV_TEX_W x OV_TEX_H pixels of 0xAARRGGBB, straight (not premultiplied) alpha. */
uint32_t *ov_pixels(void);
/* Source-over of one ARGB pixel onto the buffer (for a host's glyphs). */
void ov_blend(int x, int y, uint32_t argb);

/* Draw the F10 box (its lines from src/common/hotkeys.c) or the panel into the buffer. Each returns
 * the box's size; the rest of the buffer is clear. */
void ov_build_overlay(int fullscreen, int *w, int *h);
void ov_build_panel(int *w, int *h);

/* Provided by the host. ovt_width: a line's width in pixels, or -1 when the host has no font for the
 * face (the bitmap font is used). ovt_draw: draws white text with ov_blend so that its capital
 * letters' tops are at cap_top; returns 0 when it has no font. */
int ovt_width(int face, const char *s);
int ovt_draw(int face, const char *s, int x, int cap_top);

#endif
