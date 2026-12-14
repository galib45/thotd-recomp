/*
 * thotd_recomp on Linux - House of the Dead (1998), static recompilation.
 *
 * The lifted code runs on pcrecomp's win32hle (Win32 on libc, POSIX and SDL2).
 * The platform-neutral parts (finding the exe, the game's paths, the PE entry
 * point, the gamebios logic) are in src/common; this file is the Linux boot.
 *
 * Boot sequence:
 *   1. recomp_host_init: register every win32hle shim module.
 *   2. Map thotd_nocd.exe at 0x00400000 (the CD check patched to accept a
 *      hard-drive install) and bind its IAT: its four gamebios.dll imports
 *      resolve to the shims in gamebios.c, everything else to win32hle shims,
 *      and anything nobody implements gets a self-naming stub.
 *   3. chdir to the exe's directory and map C: to it: the game opens its data
 *      files (art/, sound/, cam/, evt/, *.pal, *.tbl, thotd.cfg) through C:\,
 *      and GetDriveTypeA answers FIXED for C: so the patched CD check accepts.
 *   4. Enter at the PE entry with a Windows-style entry stack via hle_call_guest.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "recomp_trace.h"
#include "win32hle.h"
#include "pe_loader.h"
#include "host.h"
#include "game_files.h"
#include "trace.h"
#include "cdmusic.h"

extern const uint32_t recomp_entry_va;   /* the lifted image's entry point (generated: scripts/lifter/run_lift.py) */
void hk_linux_install(void);              /* hotkeys.c: F11, F10 and Ctrl+G */

/* The CD music host (music.c). Its mciSendStringA shim is in music_shims. */
const cdmusic_host_t *linux_music_host(void);

int thotd_fix_watcom_sections(const char *path, const pe_image *img);   /* watcom_sections.c */
void framedump_install(void);                                           /* framedump.c: THOTD_DUMP=<folder> */
void replay_install(void);                                              /* replay.c: THOTD_REPLAY=<script> */
void capture_install(void);                                             /* capture.c: THOTD_CAPDIR=<dir> */
void nx_install(void);                                                  /* nxrender.c: THOTD_NATIVE=<N> */
extern const win32hle_shim gamebios_shims[];
void linux_register_shims(void);                   /* host_shims.c: our shims, ordered before pcrecomp's */

/* Imports resolve by bare name: win32hle shims first (gamebios.dll's imports
 * are among them), then a stub that names itself when first called. */
static uint32_t resolve(const char *name) {
    return hle_resolve_or_stub(name);
}

static int map_and_bind(const char *path, pe_image *img) {
    if (recomp_pe_map(path, img) != 0) {
        fprintf(stderr, "[host] cannot map %s\n", path);
        return 1;
    }
    if (thotd_fix_watcom_sections(path, img) != 0) return 1;
    recomp_pe_bind(img, resolve);
    return 0;
}

/* This program's own folder (for finding game/ beside the binary). */
static void self_dir(char *out, size_t n) {
    char self[1024];
    ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
    if (k <= 0) {
        snprintf(out, n, ".");
        return;
    }
    self[k] = 0;
    thotd_dirname(self, out, n);
}

int main(int argc, char **argv) {
    char dir_self[1024], exe_path[1024];
    self_dir(dir_self, sizeof dir_self);
    if (thotd_find_exe(argc > 1 ? argv[1] : NULL, dir_self, exe_path, sizeof exe_path)) {
        fprintf(stderr, "[host] %s/%s not found (see README: game/ folder)\n", THOTD_GAME_DIR, THOTD_GAME_EXE);
        return 2;
    }

    linux_register_shims();   /* must come before recomp_host_init(): see host_shims.c */
    recomp_host_init();
    thotd_trace_install();
    /* gamebios.dll is not loaded: its four imports are host shims. */
    win32hle_register(gamebios_shims);

    pe_image exe;
    if (map_and_bind(exe_path, &exe)) return 2;

    /* Module registry for GetModuleFileNameA / the exe path. The guest path
     * is resolved against the cwd now, so do this before the chdir. */
    char guest[1024];
    hle_guest_path(exe_path, guest, sizeof guest);
    hle_module_add(guest, exe.base, exe.resource_rva, exe.resource_size, 1);

    /* The game reads its data files from its own directory. */
    char game_dir[1024];
    thotd_dirname(exe_path, game_dir, sizeof game_dir);

    /* The game's CD music: tracks 2..N from game/Music/TrackNN.wav (the launcher makes them). */
    {
        char music_dir[1100];
        snprintf(music_dir, sizeof music_dir, "%s/Music", game_dir);
        /* absolute: the host changes folder to the exe's below, and a relative path would stop finding the tracks */
        char *real = realpath(music_dir, NULL);
        cdmusic_bind(linux_music_host(), real ? real : music_dir);
        free(real);
    }
    if (chdir(game_dir) != 0) fprintf(stderr, "[host] chdir(%s): %m (continuing)\n", game_dir);

    /* C: is the game's directory: a hard-drive install. GetDriveTypeA("C:\\")
     * then answers DRIVE_FIXED(3), which the patched CD check requires
     * (thotd.exe cmp eax,3 after the GetDriveTypeA call). A: stays unmapped,
     * so it answers REMOVABLE like a real empty floppy drive. */
    hle_set_drive('C', ".");

    /* -cd_nocheck: the game's own switch, which skips its search for the CD (the files are on disk) */
    hle_set_command_line("thotd.exe -cd_nocheck");

    /* The display. Without this no SDL window is ever created: the guest's
     * CreateWindowEx and DirectDraw calls all succeed, but nothing shows the
     * primary surface (screen.c is the presenter and the pump hook). */
    hk_linux_install();   /* F11, F10 and Ctrl+G (src/linux/hotkeys.c), before the window */
    /* Diagnostics (--calltrace FILE ...): only in a build with -DRECOMP_TRACE; the options are
     * ignored otherwise (see recomp_trace.h). After hk_linux_install: the frame hook chains. */
    for (int i = 1; i < argc; i++) {
        int n = recomp_trace_arg(argc, argv, i);
        if (n) i += n - 1;
    }
    framedump_install();        /* THOTD_DUMP=<folder>: reference frames (src/linux/framedump.c) */
    replay_install();           /* THOTD_REPLAY=<script>: virtual clock and scripted input (src/linux/replay.c) */
    capture_install();          /* THOTD_CAPDIR=<dir>: one frame's primitives on SIGUSR1 (src/linux/capture.c) */
    nx_install();               /* THOTD_NATIVE=<N>: the polygons re-rendered at N x (src/linux/nxrender.c) */
    if (hle_screen_open("The House of the Dead", 0, 0) != 0)
        fprintf(stderr, "[host] hle_screen_open failed: no display\n");

    /* Windows entry stack: hle_call_guest pushes args so args[0] lands at
     * [esp+4] (argc), args[1] at [esp+8] (argv[0]); the fresh stack above is
     * zeros, i.e. the argv terminator and an empty environment. */
    uint32_t args[2];
    args[0] = 1;
    args[1] = hle_guest_strdup("thotd.exe");
    /* The code that runs is the lifted build's: its entry point (scripts/lifter/run_lift.py). The
     * exe loaded above is for its resources; a different build still runs. */
    if (exe.entry != recomp_entry_va)
        fprintf(stderr, "[host] %s is not the build the code was lifted from (its entry %08X, the lifted %08X): "
                "running the lifted code with its resources\n", exe_path, exe.entry, recomp_entry_va);
    uint32_t rc = hle_call_guest(recomp_entry_va, 2, args);

    fprintf(stderr, "[host] exited with %u\n", rc);
    return (int)rc;
}
