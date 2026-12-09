/*
 * thotd_launcher - sets up the game folder from a PC CD image (.cue + .bin).
 *
 *   thotd_launcher <HOTD.cue> [--game <folder>] [--force] [--no-music]
 *
 * The game folder defaults to game\ beside this program, which is where the
 * game looks for its files. It gets the disc's data files (the game's own
 * THOTD.EXE among them, as game\thotd.exe) and the CD audio as
 * Music\TrackNN.wav. A file already there is kept unless --force is given, so
 * a folder that already works is never damaged by running this again.
 *
 * Exit status: 0 done, 1 a problem (the reason is printed), 2 bad arguments.
 */
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#define _POSIX_C_SOURCE 200809L
#include <unistd.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "disc.h"

static void print_line(void *ctx, const char *line)
{
    (void)ctx;
    printf("%s\n", line);
}

/* The folder this program is in, with a trailing separator. */
static void program_dir(char *out, size_t n)
{
    snprintf(out, n, "./");
#if defined(_WIN32)
    char exe[1024];
    DWORD len = GetModuleFileNameA(NULL, exe, sizeof exe);
    if (len == 0 || len >= sizeof exe) return;
    char *slash = strrchr(exe, '\\');
    if (slash) slash[1] = 0, snprintf(out, n, "%s", exe);
#else
    char exe[1024];
    ssize_t len = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (len <= 0) return;
    exe[len] = 0;
    char *slash = strrchr(exe, '/');
    if (slash) slash[1] = 0, snprintf(out, n, "%s", exe);
#endif
}

static void usage(const char *prog)
{
    fprintf(stderr,
            "usage: %s <HOTD.cue> [--game <folder>] [--force] [--no-music]\n"
            "  Sets up the game folder (default: game\\ beside this program) from the\n"
            "  disc image named by the .cue. Existing files are kept unless --force.\n",
            prog);
}

int main(int argc, char **argv)
{
    const char *cue = NULL, *game = NULL;
    int force = 0, music = 1;
    char def[1024], err[512];

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--game") && i + 1 < argc) game = argv[++i];
        else if (!strcmp(argv[i], "--force")) force = 1;
        else if (!strcmp(argv[i], "--no-music")) music = 0;
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) { usage(argv[0]); return 0; }
        else if (argv[i][0] == '-') { usage(argv[0]); return 2; }
        else if (!cue) cue = argv[i];
        else { usage(argv[0]); return 2; }
    }
    if (!cue) { usage(argv[0]); return 2; }

    if (!game) {
        char dir[1024];
        program_dir(dir, sizeof dir);
        snprintf(def, sizeof def, "%sgame", dir);
        game = def;
    }

    disc_t d;
    if (disc_open(cue, &d, err, sizeof err)) {
        fprintf(stderr, "thotd_launcher: %s\n", err);
        return 1;
    }
    printf("disc: %s (%u frames, %d tracks)\n", d.bin, d.frames, d.ntracks);
    printf("game folder: %s\n", game);

    char game_slash[1100];
    snprintf(game_slash, sizeof game_slash, "%s/", game);    /* disc_mkdirs makes the folders of a path: this one too */
    if (disc_mkdirs(game_slash) || disc_extract_data(&d, game, force, print_line, NULL, err, sizeof err) < 0) {
        fprintf(stderr, "thotd_launcher: %s\n", err[0] ? err : "cannot make the game folder");
        return 1;
    }
    if (music) {
        char music_dir[1100];
        snprintf(music_dir, sizeof music_dir, "%s/Music/", game);
        if (disc_mkdirs(music_dir) || disc_extract_audio(&d, music_dir, force, print_line, NULL, err, sizeof err) < 0) {
            fprintf(stderr, "thotd_launcher: %s\n", err);
            return 1;
        }
    }
    printf("done: the game folder is ready. Run thotd_recomp beside it.\n");
    return 0;
}
