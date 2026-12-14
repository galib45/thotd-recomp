/*
 * replay.c (linux) - the Linux and Android glue of the replay harness (src/common/replaycore.c).
 *
 *   Virtual clock. clock_gettime and time() are wrapped at link time (CMakeLists.txt,
 *   -Wl,--wrap=...). With the harness on, the game sees a clock that advances 1000/60 ms per shown
 *   frame. Calls the harness does not model fall through to the real functions.
 *
 *   Scripted input. Each event is pushed to SDL's queue from the frame hook, so the game reads them
 *   in the same order every run.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <SDL2/SDL.h>

#include "replaycore.h"
#include "win32hle.h"

int __real_clock_gettime(clockid_t clk, struct timespec *ts);
time_t __real_time(time_t *t);

int __wrap_clock_gettime(clockid_t clk, struct timespec *ts) {
    if (!replay_on() || !ts) return __real_clock_gettime(clk, ts);
    uint64_t vns = replay_ns();
    if (clk == CLOCK_REALTIME) {
        uint64_t ns = (uint64_t)REPLAY_EPOCH * 1000000000ull + vns;
        ts->tv_sec = (time_t)(ns / 1000000000ull), ts->tv_nsec = (long)(ns % 1000000000ull);
        return 0;
    }
    if (clk == CLOCK_MONOTONIC) {
        ts->tv_sec = (time_t)(vns / 1000000000ull), ts->tv_nsec = (long)(vns % 1000000000ull);
        return 0;
    }
    return __real_clock_gettime(clk, ts);
}

time_t __wrap_time(time_t *t) {
    time_t now = replay_on() ? (time_t)(REPLAY_EPOCH + replay_ns() / 1000000000ull) : __real_time(NULL);
    if (t) *t = now;
    return now;
}

static void push_key(int sc, int down) {
    SDL_Event e;
    memset(&e, 0, sizeof e);
    e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    e.key.keysym.scancode = (SDL_Scancode)sc;
    SDL_PushEvent(&e);
}

static void push_motion(int x, int y) {
    SDL_Event e;
    memset(&e, 0, sizeof e);
    e.type = SDL_MOUSEMOTION;
    e.motion.x = x, e.motion.y = y;
    SDL_PushEvent(&e);
}

static void push_button(int which, int down, int x, int y) {
    SDL_Event e;
    memset(&e, 0, sizeof e);
    e.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
    e.button.button = (Uint8)which;
    e.button.state = down ? SDL_PRESSED : SDL_RELEASED;
    e.button.x = x, e.button.y = y;
    SDL_PushEvent(&e);
}

static void (*g_prev_frame_hook)(const uint8_t *px, int w, int h, int pitch, int bpp);

static void frame_hook(const uint8_t *px, int w, int h, int pitch, int bpp) {
    if (g_prev_frame_hook) g_prev_frame_hook(px, w, h, pitch, bpp);
    replay_frame();
}

void replay_install(void) {
    static const replay_sink sink = { push_key, push_motion, push_button };
    if (!replay_init(&sink)) return;
    g_prev_frame_hook = hle_screen_frame_hook;
    hle_screen_frame_hook = frame_hook;
}
