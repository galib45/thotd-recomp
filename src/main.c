/*
 * thotd_recomp - House of the Dead (1998), static recompilation, host entry.
 *
 * Boot sequence:
 *   1. recomp_host_init: register every win32hle shim module.
 *   2. Map the rebased gamebios.dll at its base (0x02000000) and bind its
 *      IAT to shims. The DLL's code is lifted and sits in the dispatch
 *      table, so it runs as recompiled C - nothing here is interpreted.
 *   3. Map thotd_nocd.exe at 0x00400000 (the CD check patched to accept a
 *      hard-drive install) and bind its IAT: its four gamebios.dll imports
 *      resolve to the lifted gamebios VAs by bare name (gamebios_exports.h),
 *      everything else to win32hle shims, and anything nobody implements gets
 *      a self-naming stub so the run reaches the first real gap instead of
 *      dying at boot (permissive).
 *   4. chdir to the exe's directory and map C: to it: the game opens its
 *      data files (art/, sound/*.rbh, cam/, evt/, *.pal, *.tbl, thotd.cfg)
 *      relative to the cwd, and GetDriveTypeA answers FIXED for C: so the
 *      patched CD check accepts the install.
 *   5. Enter at the PE entry with a Windows-style entry stack
 *      ([esp]=retaddr sentinel, argc, argv[0], then zeros for the argv
 *      terminator and empty environment) via hle_call_guest.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libgen.h>
#include <unistd.h>

#include "win32hle.h"
#include "pe_loader.h"
#include "host.h"
#include "trace.h"

/* Imports resolve by bare name: gamebios.dll's exports first (lifted guest
 * code, found in the dispatch table), then the win32hle shims, then a stub
 * that names itself when first called. */
static uint32_t resolve(const char *name) {
    return hle_resolve_or_stub(name);   /* gamebios.dll's imports are shims: gamebios_shim.c */
}

int thotd_fix_watcom_sections(const char *path, const pe_image *img);  /* watcom_sections.c */

static int map_and_bind(const char *path, pe_image *img) {
    if (recomp_pe_map(path, img) != 0) {
        fprintf(stderr, "[host] cannot map %s\n", path);
        return 1;
    }
    if (thotd_fix_watcom_sections(path, img) != 0) return 1;
    recomp_pe_bind(img, resolve);
    return 0;
}

extern const win32hle_shim gamebios_shims[];   /* gamebios_shim.c */

/* A game file: first beside the binary (the shipped layout, game/ next to
 * thotd_recomp), then relative to the working directory (a development run
 * from the project root, where the binary is in build/). */
static void game_file(const char *rel, char *out, size_t n) {
    char self[1024];
    ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
    if (k > 0) {
        self[k] = 0;
        snprintf(out, n, "%s/%s", dirname(self), rel);
        if (access(out, R_OK) == 0) return;
    }
    snprintf(out, n, "%s", rel);
}

int main(int argc, char **argv) {
    char def_exe[1024];
    game_file("game/thotd_nocd.exe", def_exe, sizeof def_exe);
    const char *exe_path = argc > 1 ? argv[1] : def_exe;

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
    char dirbuf[1024];
    snprintf(dirbuf, sizeof dirbuf, "%s", exe_path);
    char *dir = dirname(dirbuf);
    if (chdir(dir) != 0) fprintf(stderr, "[host] chdir(%s): %m (continuing)\n", dir);

    /* C: is the game's directory: a hard-drive install. GetDriveTypeA("C:\\")
     * then answers DRIVE_FIXED(3), which the patched CD check requires
     * (thotd.exe cmp eax,3 after the GetDriveTypeA call). A: stays unmapped,
     * so it answers REMOVABLE like a real empty floppy drive. */
    hle_set_drive('C', ".");

    hle_set_command_line("thotd.exe");

    /* The display. Without this no SDL window is ever created: the guest's
     * CreateWindowEx and DirectDraw calls all succeed, but nothing shows the
     * primary surface (screen.c is the presenter and the pump hook). */
    if (hle_screen_open("The House of the Dead", 0, 0) != 0)
        fprintf(stderr, "[host] hle_screen_open failed: no display\n");

    /* Windows entry stack: hle_call_guest pushes args so args[0] lands at
     * [esp+4] (argc), args[1] at [esp+8] (argv[0]); the fresh stack above is
     * zeros, i.e. the argv terminator and an empty environment. */
    uint32_t args[2];
    args[0] = 1;
    args[1] = hle_guest_strdup("thotd.exe");
    uint32_t rc = hle_call_guest(exe.entry, 2, args);

    fprintf(stderr, "[host] exited with %u\n", rc);
    return (int)rc;
}