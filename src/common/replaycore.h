/*
 * replaycore.h - a deterministic harness: a virtual clock and scripted input, keyed to frames.
 * Shared by the hosts; each supplies the clock's consumers and the input sink:
 *   Linux, Android  src/linux/replay.c: clock_gettime and time() wrapped at link time; SDL events.
 *   Windows         src/windows/replay.c: GetTickCount and timeGetTime redirected; synthetic
 *                   DirectInput (native32) and the gun's cursor and buttons.
 *
 * Off unless THOTD_REPLAY=<script> is set. The script has one event per line, at a frame number (the
 * count of shown frames, from 1):
 *     <frame> key <scancode> down|up            scancode: SDL's (USB HID usage), on every host
 *     <frame> motion <x> <y>                    Linux: SDL's window coordinates, as pushed;
 *                                               Windows: the game's 640x480 picture
 *     <frame> button <left|right|middle> down|up <x> <y>
 * Lines starting with # are comments. The virtual clock advances 1000/60 ms per shown frame.
 */
#ifndef THOTD_REPLAYCORE_H
#define THOTD_REPLAYCORE_H

#include <stdint.h>

#define REPLAY_BUTTON_LEFT 1        /* SDL's numbers: SDL_BUTTON_LEFT, _MIDDLE, _RIGHT */
#define REPLAY_BUTTON_MIDDLE 2
#define REPLAY_BUTTON_RIGHT 3
#define REPLAY_EPOCH 1767139200     /* 2025-12-31T00:00:00Z, the virtual wall clock's base */

typedef struct {
    void (*key)(int scancode, int down);
    void (*motion)(int x, int y);
    void (*button)(int which, int down, int x, int y);
} replay_sink;

/* THOTD_REPLAY set (the virtual clock is on). Cheap: the answer is kept. */
int replay_on(void);
/* Reads the script. Returns 1 when the replay is on. */
int replay_init(const replay_sink *sink);
/* The virtual monotonic time in nanoseconds (0 at start). */
uint64_t replay_ns(void);
/* Once per shown frame: the clock advances and the frame's events go to the sink. */
void replay_frame(void);

#endif
