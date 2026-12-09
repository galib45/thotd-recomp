/*
 * thotd_recomp on Windows - House of the Dead (1998), static recompilation.
 *
 * The lifted game runs on pcrecomp's native32 host, so its Win32 calls
 * (DirectDraw, DirectSound, DirectInput, the mouse, the files) go to the real
 * Windows. The platform-neutral parts (finding the exe, the game's paths, the PE
 * entry point, the gamebios logic) are in src/common; this file is the Windows boot.
 *
 * Boot:
 *   1. Find game\thotd_nocd.exe. The game is 1998 and wants 640x480x16:
 *      native32 may relaunch the process with Windows' 16-bit colour layer first.
 *   2. The game's folder becomes the cwd. Its paths are C:\..., so C:\ is
 *      rewritten to that folder in the file calls (guest_path below).
 *   3. native32_init, map the exe at its ImageBase 0x00400000, bind its imports
 *      (gamebios.dll's four are the shims in gamebios.c; the rest are the real
 *      DLL exports), run the PE entry point on the guest stack.
 *
 * Environment:
 *   THOTD_TRACE_IMPORTS=1   log every import the game calls, with its result
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "native32.h"
#include "recomp_types.h"
#include "game_files.h"

#define GAME_BASE 0x00400000u

extern native32_shim_t gamebios_shims_win[];   /* gamebios.c */
extern const int gamebios_shim_count;
extern int native32_trace_native;              /* native32's per-call log */

/* The lifted code's fallbacks (generated dispatch first, then these). */
recomp_func_t recomp_lookup_manual(uint32_t va) { (void)va; return NULL; }
void recomp_not_lifted(uint32_t va) {
    fprintf(stderr, "[host] not lifted: %08X\n", va);
    ExitProcess(9);
}

/* ---------------------------------------------------------------------------
 * Resources. The guest's hInstance is its image base (0x00400000), and native32
 * hands the game the host process's handle instead, so LoadStringA finds no
 * strings (the window class name is one of them). The game's exe is opened as
 * a data file, and that handle answers those calls.
 * ------------------------------------------------------------------------- */
static char g_exe_path[MAX_PATH];
static HMODULE g_resources;

static HMODULE resource_module(HINSTANCE h) {
    if (h && (uintptr_t)h != GAME_BASE && h != GetModuleHandleA(NULL)) return (HMODULE)h;
    if (!g_resources) g_resources = LoadLibraryExA(g_exe_path, NULL, LOAD_LIBRARY_AS_DATAFILE);
    return g_resources;
}
static int __stdcall res_load_string_a(HINSTANCE h, UINT id, LPSTR buf, int max) {
    return LoadStringA(resource_module(h), id, buf, max);
}

/* ---------------------------------------------------------------------------
 * Files. The game's paths are C:\..., the install it was made for: game_files'
 * thotd_guest_path rewrites them to the game's folder (g_game_dir).
 * ------------------------------------------------------------------------- */
static char g_game_dir[MAX_PATH];

static HANDLE __stdcall rf_create_file_a(LPCSTR name, DWORD acc, DWORD share, LPSECURITY_ATTRIBUTES sa,
                                         DWORD disp, DWORD flags, HANDLE tmpl) {
    char buf[MAX_PATH];
    return CreateFileA(thotd_guest_path(g_game_dir, name, buf, sizeof buf), acc, share, sa, disp, flags, tmpl);
}
static DWORD __stdcall rf_get_file_attributes_a(LPCSTR name) {
    char buf[MAX_PATH];
    return GetFileAttributesA(thotd_guest_path(g_game_dir, name, buf, sizeof buf));
}
static BOOL __stdcall rf_delete_file_a(LPCSTR name) {
    char buf[MAX_PATH];
    return DeleteFileA(thotd_guest_path(g_game_dir, name, buf, sizeof buf));
}
static BOOL __stdcall rf_move_file_a(LPCSTR from, LPCSTR to) {
    char b1[MAX_PATH], b2[MAX_PATH];
    return MoveFileA(thotd_guest_path(g_game_dir, from, b1, sizeof b1),
                     thotd_guest_path(g_game_dir, to, b2, sizeof b2));
}
static HMMIO __stdcall rf_mmio_open_a(LPSTR name, LPMMIOINFO info, DWORD flags) {
    char buf[MAX_PATH];
    return mmioOpenA((LPSTR)thotd_guest_path(g_game_dir, name, buf, sizeof buf), info, flags);
}

/* ---------------------------------------------------------------------------
 * The game's own exit and message boxes, logged before they happen: the
 * reason a run stops is in these lines.
 * ------------------------------------------------------------------------- */
static void __stdcall log_exit_process(UINT code) {
    fprintf(stderr, "[host] ExitProcess(%u)\n", code);
    fflush(stderr);
    ExitProcess(code);
}
static int __stdcall log_message_box_a(HWND w, LPCSTR text, LPCSTR caption, UINT type) {
    (void)w;
    fprintf(stderr, "[host] MessageBoxA \"%s\" / \"%s\" (type %08X)\n",
            text ? text : "", caption ? caption : "", type);
    fflush(stderr);
    return IDOK;
}

#define GAME_THREAD_STACK (16u << 20)
static uint32_t g_entry;
static uint32_t g_image_end;   /* GAME_BASE + SizeOfImage */

/* The thread the lifted game runs on (see the end of main). */
static DWORD WINAPI game_thread(LPVOID unused) {
    (void)unused;
    ULONG_PTR lo = 0, hi = 0;
    GetCurrentThreadStackLimits(&lo, &hi);
    if (lo < g_image_end && hi > GAME_BASE) {
        fprintf(stderr, "[host] the game thread's stack %08lX-%08lX overlaps the image %08X-%08X: not starting\n",
                (unsigned long)lo, (unsigned long)hi, GAME_BASE, g_image_end);
        return 8;
    }
    fprintf(stderr, "[host] entering the game at %08X\n", g_entry);
    native32_call_guest(g_entry, 0, NULL);
    fprintf(stderr, "[host] the game returned (eax %08X)\n", g_eax);
    return g_eax;
}

int main(int argc, char **argv) {
    /* This program's folder, for game\ beside it. */
    char self[MAX_PATH], self_dir[MAX_PATH] = ".";
    DWORD self_len = GetModuleFileNameA(NULL, self, sizeof self);
    if (self_len > 0 && self_len < sizeof self) thotd_dirname(self, self_dir, sizeof self_dir);

    char exe[MAX_PATH];
    if (thotd_find_exe(argc > 1 ? argv[1] : NULL, self_dir, exe, sizeof exe)) {
        fprintf(stderr, "[host] %s\\%s not found (see README: game/ folder)\n", THOTD_GAME_DIR, THOTD_GAME_EXE);
        return 2;
    }

    /* 640x480x16 exclusive needs a 16-bit DirectDraw mode, which a 32-bit
     * desktop does not have: native32 relaunches with Windows' reduced-colour
     * layer. Returns -1 when no relaunch happened (carry on). */
    int rc = native32_require_color_depth(16);
    if (rc != -1) return rc;   /* relaunched: this process only waited for the child, which ran the game */

    /* the exe's full path first: the cwd is about to change */
    if (GetFullPathNameA(exe, sizeof exe, exe, NULL) == 0) {
        fprintf(stderr, "[host] cannot resolve %s\n", exe);
        return 2;
    }
    snprintf(g_exe_path, sizeof g_exe_path, "%s", exe);
    thotd_dirname(exe, g_game_dir, sizeof g_game_dir);

    uint32_t entry_rva = 0;
    if (thotd_pe_entry_rva(exe, &entry_rva)) {
        fprintf(stderr, "[host] %s is not a PE image\n", exe);
        return 8;
    }

    /* The guest's own stack (the game's pushes): 4 MB below 1 GB, away from the
     * image and from the host's thread stacks. Before native32_hold_image (which
     * reserves it in the relaunched process) and native32_init. */
    native32_guest_stack(0x40000000u, 4u << 20);

    /* Keep the image's range 0x00400000.. free from process start. With a small
     * main-thread stack, Windows' own start-up allocations land at 0x00400000;
     * native32_hold_image starts this program again suspended with the range
     * reserved, and this process exits with its exit code. The colour relaunch
     * above ran first: Windows strips __COMPAT_LAYER from the child's environment,
     * so it is set again here for the held process to get 16-bit DirectDraw too. */
    {
        char layer[256];
        if (GetEnvironmentVariableA("PCRECOMP_COLOR_CHILD", layer, sizeof layer))
            SetEnvironmentVariableA("__COMPAT_LAYER", layer);
    }
    if (!native32_hold_image(exe, GAME_BASE))
        fprintf(stderr, "[host] could not hold 0x%08X from process start (continuing)\n", GAME_BASE);

    /* The game's folder is the cwd from here on: after the relaunches, which
     * start this program again and must find game\ the same way. */
    if (!SetCurrentDirectoryA(g_game_dir))
        fprintf(stderr, "[host] cannot enter %s (continuing)\n", g_game_dir);

    native32_set_command_line("thotd.exe");
    native32_trace_native = getenv("THOTD_TRACE_IMPORTS") != NULL;
    native32_init();

    uint32_t span = native32_map(exe, GAME_BASE);
    if (!span) {
        fprintf(stderr, "[host] cannot map %s at %08X\n", exe, GAME_BASE);
        return 8;
    }
    g_image_end = GAME_BASE + span;

    native32_redirect("ExitProcess", (void *)log_exit_process);
    native32_redirect("MessageBoxA", (void *)log_message_box_a);
    native32_redirect("LoadStringA", (void *)res_load_string_a);
    native32_redirect("CreateFileA", (void *)rf_create_file_a);
    native32_redirect("GetFileAttributesA", (void *)rf_get_file_attributes_a);
    native32_redirect("DeleteFileA", (void *)rf_delete_file_a);
    native32_redirect("MoveFileA", (void *)rf_move_file_a);
    native32_redirect("mmioOpenA", (void *)rf_mmio_open_a);

    /* One bind with every shim (gamebios.dll's four). DirectSound is the real one. */
    static native32_shim_t all_shims[64];
    int n_all = 0;
    for (int i = 0; i < gamebios_shim_count; i++) all_shims[n_all++] = gamebios_shims_win[i];
    int unresolved = native32_bind(GAME_BASE, all_shims, n_all);
    if (unresolved)
        fprintf(stderr, "[host] %d import(s) unresolved (see [bind] lines above)\n", unresolved);

    /* The game's single-instance check: a global atom "TheHouseOfTheDead" that
     * the game adds and removes on a clean exit. A run that ended otherwise
     * (a crash, a test kill) leaves it, and the next start then thinks another
     * copy is running and exits. Remove the leftovers before the game looks. */
    for (int i = 0; i < 64 && GlobalFindAtomA("TheHouseOfTheDead"); i++)
        GlobalDeleteAtom(GlobalFindAtomA("TheHouseOfTheDead"));


    /* The lifted code runs on its own thread with a large stack: the lifted C
     * functions have big frames and the game's call graph is deep. It must not
     * be the main thread's stack: that is placed before main() runs, bottom-up,
     * and a 16 MB one sat at 0x00400000-0x01400000, the game image's own range.
     * The host's C frames then overwrote the game's .bss lists and its import
     * table (.idata at 0x01390000): the gameplay freeze. The main thread has a
     * small stack (/STACK in CMakeLists.txt, below 0x00400000); this thread's
     * stack is reserved now, after the image is mapped, so it cannot land there. */
    g_entry = GAME_BASE + entry_rva;
    HANDLE t = CreateThread(NULL, GAME_THREAD_STACK, game_thread, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (!t) {
        fprintf(stderr, "[host] cannot start the game thread (error %lu)\n", GetLastError());
        return 8;
    }
    WaitForSingleObject(t, INFINITE);
    DWORD rc_game = 0;
    GetExitCodeThread(t, &rc_game);
    return (int)rc_game;
}
