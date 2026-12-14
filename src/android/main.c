/*
 * thotd_recomp on Android - the entry point SDL's Java activity calls (SDL_main).
 *
 * The game itself boots exactly as on Linux: src/linux/main.c is compiled into
 * libmain.so with its main() renamed thotd_host_main (CMakeLists.txt). This file
 * only does what Android needs first:
 *   - stdout and stderr go nowhere in an app, so both are piped into logcat
 *     (tag "thotd"); every [host], [screen], [native] line stays readable there.
 *   - the launcher: the host's screens are Compose (android/.../Ui.kt). This waits for its
 *     requests (bridge.c): an import of the player's .cue/.bin (import.c), Play, or Quit. The
 *     game's files are, in order: packed in the APK (--with-data, bundle.c), an earlier import
 *     (<internal>/game), or <app external files>/game (scripts/android_push_game.sh).
 *   - the settings go to the app's internal files folder, and the overlay uses a
 *     system font: both through the environment variables the Linux host already
 *     reads (XDG_CONFIG_HOME, THOTD_OVERLAY_FONT), so the shared files are unchanged.
 */
#include <SDL2/SDL.h>   /* on Android SDL_main.h renames main to SDL_main */
#include <android/log.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bundle.h"
#include "import.h"
#include "bridge.h"

int thotd_host_main(int argc, char **argv);   /* src/linux/main.c */

static int g_log_fd[2];

static void *log_pump(void *arg) {
    (void)arg;
    char buf[1024], line[1024];
    size_t used = 0;
    ssize_t n;
    while ((n = read(g_log_fd[0], buf, sizeof buf)) > 0) {
        for (ssize_t i = 0; i < n; i++) {
            if (buf[i] == '\n' || used == sizeof line - 1) {
                line[used] = 0;
                __android_log_write(ANDROID_LOG_INFO, "thotd", line);
                used = 0;
                if (buf[i] == '\n') continue;
            }
            line[used++] = buf[i];
        }
    }
    return NULL;
}

static void log_to_logcat(void) {
    if (pipe(g_log_fd) != 0) return;
    setvbuf(stdout, NULL, _IOLBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    dup2(g_log_fd[1], STDOUT_FILENO);
    dup2(g_log_fd[1], STDERR_FILENO);
    pthread_t t;
    if (pthread_create(&t, NULL, log_pump, NULL) == 0) pthread_detach(t);
}

static int file_exists(const char *p) { return access(p, R_OK) == 0; }

int main(int argc, char *argv[]) {
    (void)argc, (void)argv;
    log_to_logcat();

    const char *ext = SDL_AndroidGetExternalStoragePath();
    const char *internal = SDL_AndroidGetInternalStoragePath();
    if (!internal) {
        fprintf(stderr, "[android] no internal files folder: %s\n", SDL_GetError());
        return 2;
    }

    /* Landscape only. Without the hint SDL lets a resizable window (pcrecomp makes one) take
     * any orientation, which overrides the manifest's sensorLandscape: the game showed in a
     * strip across a portrait screen. */
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");

    setenv("XDG_CONFIG_HOME", internal, 0);       /* hostmenu.c: <internal>/thotd-recomp/settings.conf */
    setenv("HOME", internal, 0);
    if (!getenv("THOTD_OVERLAY_FONT")) {          /* overlay.c: no fontconfig on Android */
        static const char *fonts[] = {
            "/system/fonts/Roboto-Regular.ttf", "/system/fonts/NotoSans-Regular.ttf",
            "/system/fonts/DroidSans.ttf", NULL };
        for (int i = 0; fonts[i]; i++)
            if (file_exists(fonts[i])) { setenv("THOTD_OVERLAY_FONT", fonts[i], 1); break; }
    }

    /* Where the game's files are, in order: packed in the APK (--with-data: unpacked now, with
     * its progress on the launcher), an earlier import, the folder android_push_game.sh fills. */
    char exe[1100], game_dir[1100], err[600] = "", pushed[1100];
    snprintf(pushed, sizeof pushed, "%s/game/thotd.exe", ext ? ext : "/nonexistent");
    const char *note = "";
    int ready = 0;
    int b = bundle_prepare(internal, game_dir, sizeof game_dir, err, sizeof err);
    if (b > 0) {
        snprintf(exe, sizeof exe, "%s/thotd.exe", game_dir), ready = 1;
        note = "The game's data came with this APK.";
    } else if (import_done(internal)) {
        snprintf(exe, sizeof exe, "%s/game/thotd.exe", internal), ready = 1;
        note = "Imported from your disc image.";
    } else if (file_exists(pushed)) {
        snprintf(exe, sizeof exe, "%s", pushed), ready = 1;
        note = "From the game folder copied to the device.";
    } else {
        note = b < 0 ? err : "Import your disc image (.cue and .bin) to play.";
    }

    /* The launcher (Compose, Ui.kt): the game starts when Play is pressed, as on the desktop. */
    bridge_launcher(ready, note);
    for (;;) {
        char arg[1100];
        int r = bridge_wait_request(arg, sizeof arg);
        if (r == REQ_QUIT) return 0;
        if (r == REQ_IMPORT) {
            err[0] = 0;
            int ok = import_disc(internal, arg, err, sizeof err) == 0;
            if (ok) snprintf(exe, sizeof exe, "%s/game/thotd.exe", internal), ready = 1;
            else fprintf(stderr, "[android] import failed: %s\n", err);
            bridge_import_done(ok, err);
            if (ok) bridge_launcher(1, "Imported from your disc image.");
        } else if (r == REQ_PLAY && ready) {
            if (file_exists(exe)) break;
            bridge_launcher(0, "The game's files are incomplete (thotd.exe is missing): import again.");
            ready = 0;
        }
    }

    fprintf(stderr, "[android] game %s, settings %s\n", exe, internal);
    bridge_game_started();
    char *args[] = { "thotd_recomp", exe, NULL };
    return thotd_host_main(2, args);
}
