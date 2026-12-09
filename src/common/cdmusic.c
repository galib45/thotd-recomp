/*
 * cdmusic.c - answers the game's MCI "cdaudio" command strings (cdmusic.h).
 *
 * Timing: a track's length is its file's length (frames of 2352 bytes, 75 a
 * second), and it counts as playing until that much host time has passed
 * since the host started it. So the module needs nothing from the host but
 * start, stop and a clock.
 */
#include "cdmusic.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WAV_HEADER 44u
#define FRAME_BYTES 2352u
#define FRAMES_A_SECOND 75u
#define MCI_UNRECOGNIZED 263u
#define MAX_TRACKS 99

static cdmusic_host_t g_host;
static char g_dir[1024];
static int g_bound;

static int g_track;          /* the track playing, 0 none */
static uint32_t g_started;   /* host clock when it started */
static uint32_t g_frames;    /* its length */

static void track_path(int n, char *out, size_t size)
{
    snprintf(out, size, "%s/Track%02d.wav", g_dir, n);
}

/* A track's length in frames, from its file (0: no file). */
static uint32_t track_frames(int n)
{
    char path[1200];
    long bytes;
    FILE *f;
    if (n < 1 || n > MAX_TRACKS || !g_bound) return 0;
    track_path(n, path, sizeof path);
    f = fopen(path, "rb");
    if (!f) return 0;
    bytes = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    fclose(f);
    if (bytes <= (long)WAV_HEADER) return 0;
    return (uint32_t)(bytes - (long)WAV_HEADER) / FRAME_BYTES;
}

static int playing(uint32_t now)
{
    if (!g_track) return 0;
    uint64_t length_ms = (uint64_t)g_frames * 1000u / FRAMES_A_SECOND;
    return (uint64_t)(now - g_started) < length_ms;
}

static void stop_track(void)
{
    if (g_track && g_host.stop) g_host.stop();
    g_track = 0;
}

static void play_track(int n)
{
    char path[1200];
    stop_track();
    if (!g_bound || !g_host.start) return;
    g_frames = track_frames(n);
    if (!g_frames) return;                 /* no file: silence, and the mode says stopped */
    track_path(n, path, sizeof path);
    if (g_host.start(path) != 0) return;
    g_track = n;
    g_started = g_host.now_ms ? g_host.now_ms() : 0;
}

/* MCI's TMSF: minutes:seconds:frames, 75 frames a second. */
static void tmsf(uint32_t frames, char *out, size_t size)
{
    snprintf(out, size, "%02u:%02u:%02u", (unsigned)(frames / (60 * FRAMES_A_SECOND)),
             (unsigned)((frames / FRAMES_A_SECOND) % 60), (unsigned)(frames % FRAMES_A_SECOND));
}

void cdmusic_bind(const cdmusic_host_t *host, const char *music_dir)
{
    g_host = *host;
    snprintf(g_dir, sizeof g_dir, "%s", music_dir);
    g_bound = 1;
    if (getenv("THOTD_MUSIC_TRACE"))
        fprintf(stderr, "[music] folder %s, track 2 %s\n", g_dir, track_frames(2) ? "found" : "not found");
}

/* Words of a command, lowercased, at most 12. */
static int split(const char *cmd, char words[][32], int max)
{
    int n = 0;
    const char *p = cmd;
    while (*p && n < max) {
        size_t k = 0;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        while (*p && *p != ' ' && *p != '\t' && k + 1 < 32) {
            char c = *p++;
            words[n][k++] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
        }
        while (*p && *p != ' ' && *p != '\t') p++;   /* a word too long: the rest is dropped */
        words[n][k] = 0;
        n++;
    }
    return n;
}

static int word_is(const char *w, const char *s) { return strcmp(w, s) == 0; }

static uint32_t number_of_tracks(void)
{
    int last = 1;
    for (int n = 2; n <= MAX_TRACKS; n++)
        if (track_frames(n)) last = n;
    return (uint32_t)last;                 /* the data track 1 and the music after it */
}

static uint32_t command(const char *cmd, char *ret, size_t retn);

/* THOTD_MUSIC_TRACE=1: each command the game sends, and the answer. */
uint32_t cdmusic_command(const char *cmd, char *ret, size_t retn)
{
    static int trace = -1;
    uint32_t rc = command(cmd, ret, retn);
    if (trace < 0) trace = getenv("THOTD_MUSIC_TRACE") != NULL;
    if (trace) {
        const char *answer = ret && retn && ret[0] ? ret : "";
        fprintf(stderr, "[music] %s -> %u%s%s\n", cmd ? cmd : "(null)", (unsigned)rc,
                answer[0] ? " answer " : "", answer);
    }
    return rc;
}

static uint32_t command(const char *cmd, char *ret, size_t retn)
{
    char w[12][32];
    int n;
    uint32_t now = g_host.now_ms ? g_host.now_ms() : 0;
    if (ret && retn) ret[0] = 0;
    if (!cmd) return MCI_UNRECOGNIZED;
    n = split(cmd, w, 12);
    if (n < 2 || !word_is(w[1], "cdaudio")) return MCI_UNRECOGNIZED;

    if (word_is(w[0], "open") || word_is(w[0], "set") || word_is(w[0], "pause") || word_is(w[0], "resume"))
        return 0;                          /* the time format is always TMSF here; no pause: a track plays out */
    if (word_is(w[0], "stop") || word_is(w[0], "close")) {
        stop_track();
        return 0;
    }
    if (word_is(w[0], "play")) {
        int track = 2;                     /* "play cdaudio" with no track: the first music track */
        for (int i = 2; i + 1 < n; i++)
            if (word_is(w[i], "from")) { track = atoi(w[i + 1]); break; }
        if (track < 1 || track > MAX_TRACKS) return MCI_UNRECOGNIZED;
        play_track(track);
        return 0;
    }
    if (word_is(w[0], "status") && n >= 3) {
        char out[64];
        if (word_is(w[2], "number")) {
            snprintf(out, sizeof out, "%u", (unsigned)number_of_tracks());
        } else if (word_is(w[2], "length")) {
            int track = 0;
            for (int i = 3; i + 1 < n; i++)
                if (word_is(w[i], "track")) { track = atoi(w[i + 1]); break; }
            tmsf(track_frames(track), out, sizeof out);
        } else if (word_is(w[2], "mode")) {
            snprintf(out, sizeof out, "%s", playing(now) ? "playing" : "stopped");
        } else if (word_is(w[2], "position")) {
            uint32_t at = 0;
            if (g_track && playing(now)) {
                uint64_t f = (uint64_t)(now - g_started) * FRAMES_A_SECOND / 1000u;
                at = f < g_frames ? (uint32_t)f : g_frames;
            }
            tmsf(at, out, sizeof out);     /* from the start of the track playing (or of the disc when none) */
        } else {
            return MCI_UNRECOGNIZED;
        }
        if (ret && retn) snprintf(ret, retn, "%s", out);
        return 0;
    }
    return MCI_UNRECOGNIZED;
}
