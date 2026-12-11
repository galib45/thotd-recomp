/*
 * replay.c (linux) - a deterministic harness: a virtual clock and scripted input, keyed to frames.
 *
 * Off unless THOTD_REPLAY=<script> is set. Two parts, both driven by the frame count:
 *
 *   Virtual clock. clock_gettime and time() are wrapped at link time (CMakeLists.txt,
 *   -Wl,--wrap=...). With the harness on, the game sees a clock that advances 1000/60 ms per shown
 *   frame, so the game's timing no longer depends on how fast this machine runs. Calls the
 *   harness does not model fall through to the real functions.
 *
 *   Scripted input. The script has one event per line, at a frame number (the count of shown
 *   frames, from 1):
 *       <frame> key <scancode> down|up
 *       <frame> motion <x> <y>
 *       <frame> button <left|right|middle> down|up <x> <y>
 *   Lines starting with # are comments. Events are pushed to SDL's queue from the frame hook, so
 *   the game reads them in the same order every run.
 *
 * Limits (stated, not hidden): the game's worker threads (audio, video) still run in real time,
 * so their timing is not replayed. Two runs with the same script are expected to produce the same
 * frames; tools/frame_diff.py checks that.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <SDL2/SDL.h>

#include "win32hle.h"

/* The virtual clock: 1000/60 ms per shown frame, starting at a fixed epoch. */
static int g_vclock_on = -1;
static uint64_t g_frame_ns;             /* virtual monotonic time, ns */
static const uint64_t FRAME_NS = 16666667ull;
static const time_t EPOCH = 1767139200; /* 2025-12-31T00:00:00Z, a fixed wall-clock base */

static int vclock_on(void) {
    if (g_vclock_on < 0) g_vclock_on = getenv("THOTD_REPLAY") != NULL;
    return g_vclock_on;
}

int __real_clock_gettime(clockid_t clk, struct timespec *ts);
time_t __real_time(time_t *t);

int __wrap_clock_gettime(clockid_t clk, struct timespec *ts) {
    if (!vclock_on() || !ts) return __real_clock_gettime(clk, ts);
    if (clk == CLOCK_REALTIME) {
        uint64_t ns = (uint64_t)EPOCH * 1000000000ull + g_frame_ns;
        ts->tv_sec = (time_t)(ns / 1000000000ull), ts->tv_nsec = (long)(ns % 1000000000ull);
        return 0;
    }
    if (clk == CLOCK_MONOTONIC) {
        ts->tv_sec = (time_t)(g_frame_ns / 1000000000ull), ts->tv_nsec = (long)(g_frame_ns % 1000000000ull);
        return 0;
    }
    return __real_clock_gettime(clk, ts);
}

time_t __wrap_time(time_t *t) {
    time_t now = vclock_on() ? (time_t)(EPOCH + g_frame_ns / 1000000000ull) : __real_time(NULL);
    if (t) *t = now;
    return now;
}

/* The script: a list of events, read once, sorted as they appear (the frame numbers are
 * non-decreasing by convention; events for the same frame run in file order). */
typedef struct { long frame; int kind; int a, b, c, d; } ev_t;   /* kind: 0 key, 1 motion, 2 button */
static ev_t *g_ev;
static int g_nev, g_next;
static long g_shown;                    /* shown frames so far */
static void (*g_prev_frame_hook)(const uint8_t *px, int w, int h, int pitch, int bpp);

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

static void frame_hook(const uint8_t *px, int w, int h, int pitch, int bpp) {
    if (g_prev_frame_hook) g_prev_frame_hook(px, w, h, pitch, bpp);
    g_shown++;
    g_frame_ns += FRAME_NS;
    while (g_next < g_nev && g_ev[g_next].frame <= g_shown) {
        ev_t *v = &g_ev[g_next++];
        switch (v->kind) {
        case 0: push_key(v->a, v->b); break;
        case 1: push_motion(v->a, v->b); break;
        case 2: push_button(v->a, v->b, v->c, v->d); break;
        }
    }
}

static int parse_line(const char *s, ev_t *v) {
    char what[16], arg[16];
    long frame;
    if (sscanf(s, "%ld %15s", &frame, what) != 2) return 0;
    v->frame = frame;
    if (!strcmp(what, "key")) {
        int sc; char dir[8];
        if (sscanf(s, "%*ld %*s %d %7s", &sc, dir) != 2) return 0;
        v->kind = 0, v->a = sc, v->b = !strcmp(dir, "down");
        return 1;
    }
    if (!strcmp(what, "motion")) {
        int x, y;
        if (sscanf(s, "%*ld %*s %d %d", &x, &y) != 2) return 0;
        v->kind = 1, v->a = x, v->b = y;
        return 1;
    }
    if (!strcmp(what, "button")) {
        int x, y; char which[8], dir[8];
        if (sscanf(s, "%*ld %*s %7s %7s %d %d", which, dir, &x, &y) != 4) return 0;
        v->kind = 2;
        v->a = !strcmp(which, "right") ? SDL_BUTTON_RIGHT : !strcmp(which, "middle") ? SDL_BUTTON_MIDDLE : SDL_BUTTON_LEFT;
        v->b = !strcmp(dir, "down"), v->c = x, v->d = y;
        return 1;
    }
    (void)arg;
    return 0;
}

void replay_install(void) {
    const char *path = getenv("THOTD_REPLAY");
    if (!path || !*path) return;
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "[replay] cannot open %s\n", path); return; }
    g_ev = calloc(4096, sizeof *g_ev);
    char line[256];
    while (fgets(line, sizeof line, f) && g_nev < 4096) {
        if (line[0] == '#' || line[0] == '\n') continue;
        if (parse_line(line, &g_ev[g_nev])) g_nev++;
        else fprintf(stderr, "[replay] skipped: %s", line);
    }
    fclose(f);
    g_prev_frame_hook = hle_screen_frame_hook;
    hle_screen_frame_hook = frame_hook;
    fprintf(stderr, "[replay] %d events from %s; virtual clock on\n", g_nev, path);
}
