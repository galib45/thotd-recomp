/*
 * replaycore.c - the script, the frame count and the virtual clock of the replay harness
 * (replaycore.h).
 *
 * Limits (stated, not hidden): the game's worker threads (audio, video, its multimedia timer) still
 * run in real time, so their timing is not replayed. Two runs with the same script are expected to
 * produce the same frames.
 */
#include "replaycore.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { long frame; int kind; int a, b, c, d; } ev_t;   /* kind: 0 key, 1 motion, 2 button */

static int g_on = -1;
static uint64_t g_frame_ns;             /* virtual monotonic time, ns */
static const uint64_t FRAME_NS = 16666667ull;
static ev_t *g_ev;
static int g_nev, g_next;
static long g_shown;                    /* shown frames so far */
static replay_sink g_sink;

int replay_on(void) {
    if (g_on < 0) {
        const char *p = getenv("THOTD_REPLAY");
        g_on = p && *p;
    }
    return g_on;
}

uint64_t replay_ns(void) { return g_frame_ns; }

void replay_frame(void) {
    if (!replay_on()) return;
    g_shown++;
    g_frame_ns += FRAME_NS;
    while (g_next < g_nev && g_ev[g_next].frame <= g_shown) {
        ev_t *v = &g_ev[g_next++];
        switch (v->kind) {
        case 0: if (g_sink.key) g_sink.key(v->a, v->b); break;
        case 1: if (g_sink.motion) g_sink.motion(v->a, v->b); break;
        case 2: if (g_sink.button) g_sink.button(v->a, v->b, v->c, v->d); break;
        }
    }
}

static int parse_line(const char *s, ev_t *v) {
    char what[16];
    long frame;
    if (sscanf(s, "%ld %15s", &frame, what) != 2) return 0;
    v->frame = frame;
    if (!strcmp(what, "key")) {
        int sc; char dir[8];
        if (sscanf(s, "%*d %*s %d %7s", &sc, dir) != 2) return 0;
        v->kind = 0, v->a = sc, v->b = !strcmp(dir, "down");
        return 1;
    }
    if (!strcmp(what, "motion")) {
        int x, y;
        if (sscanf(s, "%*d %*s %d %d", &x, &y) != 2) return 0;
        v->kind = 1, v->a = x, v->b = y;
        return 1;
    }
    if (!strcmp(what, "button")) {
        int x, y; char which[8], dir[8];
        if (sscanf(s, "%*d %*s %7s %7s %d %d", which, dir, &x, &y) != 4) return 0;
        v->kind = 2;
        v->a = !strcmp(which, "right") ? REPLAY_BUTTON_RIGHT : !strcmp(which, "middle") ? REPLAY_BUTTON_MIDDLE
                                                                                        : REPLAY_BUTTON_LEFT;
        v->b = !strcmp(dir, "down"), v->c = x, v->d = y;
        return 1;
    }
    return 0;
}

int replay_init(const replay_sink *sink) {
    if (!replay_on()) return 0;
    const char *path = getenv("THOTD_REPLAY");
    if (sink) g_sink = *sink;
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "[replay] cannot open %s\n", path); return 1; }
    g_ev = calloc(4096, sizeof *g_ev);
    char line[256];
    while (g_ev && fgets(line, sizeof line, f) && g_nev < 4096) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        if (parse_line(line, &g_ev[g_nev])) g_nev++;
        else fprintf(stderr, "[replay] skipped: %s", line);
    }
    fclose(f);
    fprintf(stderr, "[replay] %d events from %s; virtual clock on\n", g_nev, path);
    return 1;
}
