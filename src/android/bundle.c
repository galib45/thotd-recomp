/*
 * bundle.c - the game data packed in the APK (scripts/build_android.py, default).
 *
 * An APK's assets are entries in a zip, not files, and the game opens its data with
 * ordinary file calls (through win32hle). So the data is unpacked once into the app's
 * internal storage, <internal>/game, and the game runs from there as from a folder.
 *
 * assets/game.list (written by the build script):
 *   stamp <sha256 of the listing>
 *   <size> <path under game/>          one line per file
 * The stamp is written to <internal>/game/.bundle_stamp after the last file, so an
 * unpack that was interrupted runs again, and so does an APK with different data.
 * Files the game writes to (*.cfg: settings, scores) are copied only when missing:
 * a new APK does not reset them.
 */
#include "bundle.h"
#include "bridge.h"

#include <SDL2/SDL.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define CHUNK (1u << 20)

static void progress(uint64_t done, uint64_t total) {
    char text[96];
    snprintf(text, sizeof text, "Unpacking the game data (first start only)");
    bridge_progress(total ? (double)done / (double)total : 0, text);
}

static int mkdirs(const char *path) {   /* every folder of path, not its last part */
    char p[1200];
    snprintf(p, sizeof p, "%s", path);
    for (char *s = p + 1; *s; s++) {
        if (*s != '/') continue;
        *s = 0;
        if (mkdir(p, 0755) != 0 && errno != EEXIST) return -1;
        *s = '/';
    }
    return 0;
}

static int ends_with(const char *s, const char *tail) {
    size_t a = strlen(s), b = strlen(tail);
    return a >= b && strcasecmp(s + a - b, tail) == 0;
}

static int copy_asset(const char *rel, const char *dst, uint64_t *done, uint64_t total,
                      char *err, size_t errn) {
    char asset[1200];
    snprintf(asset, sizeof asset, "game/%s", rel);
    SDL_RWops *in = SDL_RWFromFile(asset, "rb");
    if (!in) { snprintf(err, errn, "%s is not in the APK: %s", asset, SDL_GetError()); return -1; }
    if (mkdirs(dst) != 0) { snprintf(err, errn, "cannot make the folders of %s: %s", dst, strerror(errno)); SDL_RWclose(in); return -1; }
    FILE *out = fopen(dst, "wb");
    if (!out) { snprintf(err, errn, "cannot write %s: %s", dst, strerror(errno)); SDL_RWclose(in); return -1; }
    static unsigned char buf[CHUNK];
    size_t n;
    int rc = 0;
    while ((n = SDL_RWread(in, buf, 1, sizeof buf)) > 0) {
        if (fwrite(buf, 1, n, out) != n) { snprintf(err, errn, "writing %s: %s", dst, strerror(errno)); rc = -1; break; }
        *done += n;
        progress(*done, total);
    }
    if (fclose(out) != 0 && rc == 0) { snprintf(err, errn, "writing %s: %s", dst, strerror(errno)); rc = -1; }
    SDL_RWclose(in);
    return rc;
}

/* The listing from the APK, whole (a few KB), or NULL when the APK carries no data. */
static char *read_list(void) {
    SDL_RWops *rw = SDL_RWFromFile("game.list", "rb");
    if (!rw) return NULL;
    Sint64 n = SDL_RWsize(rw);
    char *s = n > 0 ? malloc((size_t)n + 1) : NULL;
    if (s && SDL_RWread(rw, s, 1, (size_t)n) != (size_t)n) { free(s); s = NULL; }
    if (s) s[n] = 0;
    SDL_RWclose(rw);
    return s;
}

/* The game's thotd.exe is in place, with the size the listing gives and the DOS header. An earlier
 * unpack can leave a damaged copy behind (the stamp says it is whole), and the game cannot start
 * from one; a damaged copy is unpacked again. */
static int exe_intact(const char *game_dir, const char *list) {
    char exe[1200];
    snprintf(exe, sizeof exe, "%s/thotd.exe", game_dir);
    uint64_t want = 0;
    for (const char *l = strchr(list, '\n'); l && l[1]; l = strchr(l + 1, '\n')) {
        char *end;
        uint64_t size = strtoull(l + 1, &end, 10);
        if (*end == ' ' && strncmp(end + 1, "thotd.exe", 9) == 0 && (end[10] == '\r' || end[10] == '\n' || end[10] == 0)) {
            want = size;
            break;
        }
    }
    struct stat st;
    if (want == 0 || stat(exe, &st) != 0 || (uint64_t)st.st_size != want) return 0;
    FILE *f = fopen(exe, "rb");
    if (!f) return 0;
    char magic[2] = { 0, 0 };
    size_t got = fread(magic, 1, 2, f);
    fclose(f);
    return got == 2 && magic[0] == 'M' && magic[1] == 'Z';
}

int bundle_prepare(const char *internal, char *game_dir, size_t n,
                   char *err, size_t errn) {
    char *list = read_list();
    if (!list) return 0;

    char stamp[128] = "";
    if (sscanf(list, "stamp %127s", stamp) != 1) { snprintf(err, errn, "game.list in the APK has no stamp"); free(list); return -1; }
    snprintf(game_dir, n, "%s/game", internal);

    char stamp_path[1200], have[128] = "";
    snprintf(stamp_path, sizeof stamp_path, "%s/.bundle_stamp", game_dir);
    FILE *f = fopen(stamp_path, "r");
    if (f) { if (!fgets(have, sizeof have, f)) have[0] = 0; fclose(f); }
    have[strcspn(have, "\r\n")] = 0;
    if (strcmp(have, stamp) == 0 && exe_intact(game_dir, list)) { free(list); return 1; }   /* unpacked already */

    /* the total, for the space check and the bar */
    uint64_t total = 0;
    for (char *l = strchr(list, '\n'); l && l[1]; l = strchr(l + 1, '\n'))
        total += strtoull(l + 1, NULL, 10);
    struct statvfs vs;
    if (statvfs(internal, &vs) == 0) {
        uint64_t avail = (uint64_t)vs.f_bavail * vs.f_frsize;
        if (avail < total + (64u << 20)) {
            snprintf(err, errn, "Not enough free space to unpack the game data: it needs %llu MB, %llu MB are free.",
                     (unsigned long long)((total >> 20) + 64), (unsigned long long)(avail >> 20));
            free(list);
            return -1;
        }
    }
    fprintf(stderr, "[bundle] unpacking %llu MB into %s (stamp %s, had %s)\n",
            (unsigned long long)(total >> 20), game_dir, stamp, have[0] ? have : "none");
    unlink(stamp_path);

    progress(0, total);
    uint64_t done = 0;
    int rc = 1;
    Uint32 t0 = SDL_GetTicks();
    for (char *l = strchr(list, '\n'); l && l[1]; l = strchr(l + 1, '\n')) {
        char *end;
        uint64_t size = strtoull(l + 1, &end, 10);
        if (*end != ' ') continue;
        char rel[1024];
        size_t k = strcspn(end + 1, "\r\n");
        if (k == 0 || k >= sizeof rel) continue;
        memcpy(rel, end + 1, k), rel[k] = 0;
        char dst[1200];
        snprintf(dst, sizeof dst, "%s/%s", game_dir, rel);
        if (ends_with(rel, ".cfg") && access(dst, F_OK) == 0) { done += size; continue; }   /* the player's */
        if (copy_asset(rel, dst, &done, total, err, errn) != 0) { rc = -1; break; }
    }
    if (rc == 1) {
        f = fopen(stamp_path, "w");
        if (!f || fprintf(f, "%s\n", stamp) < 0 || fclose(f) != 0) {
            snprintf(err, errn, "cannot write %s", stamp_path);
            rc = -1;
        } else {
            progress(total, total);
            fprintf(stderr, "[bundle] unpacked in %.1f s\n", (SDL_GetTicks() - t0) / 1000.0);
        }
    }
    free(list);
    return rc;
}
