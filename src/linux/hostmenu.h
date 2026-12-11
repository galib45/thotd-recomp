/*
 * hostmenu.h (linux) - the host's own settings panel (F9), hostmenu.c.
 */
#ifndef THOTD_HOSTMENU_H
#define THOTD_HOSTMENU_H

#define HM_MAX_LINES 6

void hm_toggle(void);                       /* F9 */
int hm_is_open(void);
int hm_key(int sdl_scancode, int down);     /* 1 when the panel took the key (the game then gets none) */
int hm_lines(char lines[][40], int max);    /* the panel's text, for overlay.c to draw */

#endif
