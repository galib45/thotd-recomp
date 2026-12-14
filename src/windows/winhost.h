/*
 * winhost.h - what the Windows host's files ask of each other.
 *
 *   ddraw_window.c  the windowed presenter: the window, its picture rectangle, F11, the filter.
 *   hostpanel.c     the F9 panel's state and keys.
 *   hostmenu.c      the settings (src/common/hostmenu.h).
 *   input.c         the game's view of the keyboard, mouse and gun: real, blocked while the panel
 *                   is open, or the replay's (THOTD_REPLAY).
 *   writers.c       the renderer writers' entry points (nx_sub_*).
 */
#ifndef THOTD_WINHOST_H
#define THOTD_WINHOST_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

/* ddraw_window.c */
HWND ddw_window(void);
int ddw_picture_rect(RECT *r);         /* the 4:3 picture in the client area; 0 if no window */
int ddw_is_fullscreen(void);           /* F11's borderless full screen */
void ddw_set_fullscreen(int on);
int ddw_filter(void);                  /* 0 nearest, 1 smooth */
void ddw_set_filter(int smooth);
void ddw_panel_changed(int open);      /* the pointer shown and released while the panel is open */

/* hostpanel.c: a key for the panel (WM_KEYDOWN / WM_KEYUP); 1 when the panel took it. */
int hp_key(int vk, int down);

/* input.c */
void in_install(void);                 /* once, after native32_map, before native32_bind: the redirects */
void in_update_synthetic(void);        /* DirectInput synthetic while the panel is open or a replay runs */
void in_frame(void);                   /* once per shown frame: the replay's clock and events */
int in_cursor(int *x, int *y);         /* the gun's position in the game's 640x480 */
int in_vk_down(int vk);                /* a key or mouse button, as the game should see it */

#endif
