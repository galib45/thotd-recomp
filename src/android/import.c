/*
 * import.c - the game from the player's own disc image (import.h).
 *
 * The desktop launcher's first step on the phone: src/launcher/disc.c reads the .cue and .bin and
 * writes the data track's files and the CD audio as Music/TrackNN.wav. The lift is not done here (it
 * is built into the APK) and the exe is not patched: the code that runs is the lifted code, already
 * patched; the disc's thotd.exe is mapped for its resources only.
 *
 * It runs on SDL_main's thread while the Compose launcher shows the progress (bridge_progress).
 * <game>/.import_done is written last, so an import cut short is done again.
 */
#include "import.h"
#include "bridge.h"
#include "disc.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <unistd.h>

static void marker_path(const char *internal, char *out, size_t n) {
    snprintf(out, n, "%s/game/.import_done", internal);
}

int import_done(const char *internal) {
    char m[1100];
    marker_path(internal, m, sizeof m);
    return access(m, F_OK) == 0;
}

typedef struct {
    uint64_t done, total;   /* bytes of the .bin covered so far, and all of it */
} job_t;

/* disc.c's lines: "wrote  <file> (N bytes)" and "wrote  TrackNN.wav (S seconds)" give the progress. */
static void on_line(void *ctx, const char *line) {
    job_t *j = ctx;
    unsigned v;
    const char *p = strstr(line, "(");
    if (p && sscanf(p, "(%u bytes)", &v) == 1) j->done += (uint64_t)v * DISC_FRAME / 2048;   /* its frames on the disc */
    else if (p && sscanf(p, "(%u seconds)", &v) == 1) j->done += (uint64_t)v * 75 * DISC_FRAME;
    double f = j->total ? (double)j->done / (double)j->total : 0;
    bridge_progress(f > 0.99 ? 0.99 : f, line);
    fprintf(stderr, "[import] %s\n", line);
}

int import_disc(const char *internal, const char *cue, char *err, size_t errn) {
    disc_t *d = calloc(1, sizeof *d);
    if (!d) { snprintf(err, errn, "out of memory"); return -1; }
    if (disc_open(cue, d, err, errn) != 0) { free(d); return -1; }
    fprintf(stderr, "[import] disc: %u frames, %d tracks\n", d->frames, d->ntracks);

    struct statvfs vs;
    uint64_t need = (uint64_t)d->bin_bytes + (64u << 20);
    if (statvfs(internal, &vs) == 0 && (uint64_t)vs.f_bavail * vs.f_frsize < need) {
        snprintf(err, errn, "Not enough free space: the game needs about %llu MB, %llu MB are free.",
                 (unsigned long long)(need >> 20), (unsigned long long)(((uint64_t)vs.f_bavail * vs.f_frsize) >> 20));
        free(d);
        return -1;
    }

    char game[1100], music[1100], slash[1200], m[1100];
    snprintf(game, sizeof game, "%s/game", internal);
    snprintf(music, sizeof music, "%s/game/Music/", internal);
    snprintf(slash, sizeof slash, "%s/", game);
    marker_path(internal, m, sizeof m);
    unlink(m);                                   /* a new import: done again if it is cut short */

    job_t j = { 0, d->bin_bytes };
    Uint32 t0 = SDL_GetTicks();
    bridge_progress(0, "Reading the disc image...");
    int rc = 0;
    /* force: a file a cut-short import left behind may be short */
    if (disc_mkdirs(slash) || disc_extract_data(d, game, 1, on_line, &j, err, errn) < 0) {
        if (!err[0]) snprintf(err, errn, "cannot make %s", game);
        rc = -1;
    } else if (disc_mkdirs(music) || disc_extract_audio(d, music, 0, on_line, &j, err, errn) < 0) {
        if (!err[0]) snprintf(err, errn, "cannot make %s", music);
        rc = -1;
    }
    free(d);
    if (rc == 0) {
        FILE *f = fopen(m, "w");
        if (!f || fputs("done\n", f) < 0 || fclose(f) != 0) { snprintf(err, errn, "cannot write %s", m); return -1; }
        bridge_progress(1.0, "Done.");
        fprintf(stderr, "[import] done in %.1f s\n", (SDL_GetTicks() - t0) / 1000.0);
    }
    return rc;
}
