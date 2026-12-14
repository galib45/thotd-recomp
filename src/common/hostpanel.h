/*
 * hostpanel.h - the F9 host settings panel. It is drawn inside the game window, in the place of the
 * F10 box (src/common/ovdraw.c lays it out and answers hp_hit). Each host keeps its state and routes
 * its input:
 *   Linux, Android  src/linux/hostpanel.c (an SDL event filter)
 *   Windows         src/windows/hostpanel.c (the window procedure, and native32's synthetic input)
 */
#ifndef THOTD_HOSTPANEL_H
#define THOTD_HOSTPANEL_H

/* What a click hit in a row. */
enum { HP_HIT_LABEL = 1, HP_HIT_LEFT = 2, HP_HIT_RIGHT = 3 };

void hp_install(void);                             /* once, before the window opens */
void hp_toggle(void);                              /* F9: open or close the panel */
int hp_is_open(void);
int hp_selected(void);                             /* the row the keys act on */
void hp_frame(void);                               /* once per present, on the video thread: the kept input */
int hp_hit(int x, int y, int *row, int *part);     /* ovdraw.c: the row and part under a window pixel; 0 if none */
void hp_click(int x, int y);                       /* a click at a window pixel */

#endif
