/*
 * hotkeys.h - the keys the host answers itself, shared by the Windows and Linux hosts.
 *
 *   F11         fullscreen on / off
 *   F10         on-screen overlay (FPS) on / off
 *   Ctrl+G      mouse grab on / off (the mouse is held in the game window)
 *
 * The keys are mapped per platform (src/windows/ddraw_window.c, src/linux/hotkeys.c).
 * This file keeps the state, the FPS count and the overlay's text, and draws the text
 * with a 5x7 pixel font through a plot callback, so each host draws it into its own
 * pixels.
 */
#ifndef THOTD_HOTKEYS_H
#define THOTD_HOTKEYS_H

#include <stdint.h>

/* The overlay's state (it starts off) and the mouse grab's (it starts on, as the
 * presenters hold the mouse in the window by default). Each toggle returns the new state. */
int hk_overlay_on(void);
int hk_toggle_overlay(void);
int hk_grab_on(void);
int hk_toggle_grab(void);

/* Call once per presented frame with the host's millisecond clock. */
void hk_fps_frame(uint32_t now_ms);
float hk_fps(void);

/* The overlay's lines for the current state: up to three, NUL-terminated (24 bytes each).
 * Returns how many lines there are. */
#define HK_OVERLAY_LINES 3
int hk_overlay_lines(char lines[HK_OVERLAY_LINES][24], int fullscreen);

/* Text in the 5x7 font, drawn at an integer scale: plot(ctx, x, y) is called for each
 * lit pixel. Returns the text's width in pixels. Glyphs: A B D F G I L N O P R S U W,
 * digits, '.', space; any other character is a space. */
int hk_text(const char *s, int x, int y, int scale, void (*plot)(void *ctx, int x, int y), void *ctx);

/* Each overlay line's height in pixels at a scale (the glyph plus one pixel of space). */
#define HK_LINE_H(scale) (8 * (scale))

/* The overlay's box, in the game's 640x480 picture: its top-left corner and size. Its text
 * is drawn at scale HK_OVERLAY_SCALE, 4 pixels in from the corner. */
#define HK_BOX_X 8
#define HK_BOX_Y 8
#define HK_BOX_W 128
#define HK_BOX_H 56
#define HK_OVERLAY_SCALE 2

#endif
