/* The desktop's display modes, kept across the game's (display.c). */
#pragma once

/* Every attached monitor's current mode, read now: before the game's
 * SetDisplayMode(640, 480, 8) changes one. */
void display_save(void);
/* Each monitor whose mode is no longer the saved one gets it back. Safe to
 * call more than once and from any exit path; `why` is logged. */
void display_restore(const char *why);
