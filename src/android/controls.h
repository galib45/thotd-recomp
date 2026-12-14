#ifndef THOTD_ANDROID_CONTROLS_H
#define THOTD_ANDROID_CONTROLS_H

/* The on-screen controls (Compose, Ui.kt) as the game's mouse and keys (controls.c). */

void controls_install(void);                 /* once, after hk_linux_install (it chains the panel's event filter) */
void controls_aim(int phase, float x, float y); /* a finger on the picture: 0 down, 1 move, 2 up; 0..1 across it; any thread */
void controls_button(int id, int down);      /* BTN_* of Native.kt; any thread */
void controls_setting_step(int row, int dir);/* a settings change, done on the game's thread */
void controls_type(int c);                   /* a typed character (8 Backspace, 13 Enter); any thread */
void controls_set_aim_relative(int on);       /* Drag (1, the default) or Touch point (0); any thread */
int controls_mode(void);                     /* -1 not started, 0 a menu (or paused), 1 a stage */

#endif
