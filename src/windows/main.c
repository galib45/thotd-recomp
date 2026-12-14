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
 * Display: windowed by default, the display left alone (ddraw_window.c).
 * --fullscreen runs it as it was made, in DirectDraw's exclusive 640x480x8;
 * the desktop's mode and the other windows' places are read before the game
 * runs and put back on the way out (display.c), however the run ends.
 *
 * Arguments: [--windowed | --fullscreen] [--calltrace FILE ...] [path\to\thotd_nocd.exe]
 *   --calltrace and pcrecomp's other trace options (recomp_trace.c) need a build configured with
 *   -DRECOMP_TRACE=ON; otherwise they are read and say so.
 * Environment:
 *   THOTD_FULLSCREEN=1      as --fullscreen (THOTD_WINDOWED=0 too)
 *   THOTD_TRACE_IMPORTS=1   log every import the game calls, with its result
 *   THOTD_NATIVE=<N>        the polygons re-rendered at N x (2..4; 1: the timing line only)
 *   THOTD_DUMP=<folder>     every Nth frame's 8-bit picture (THOTD_DUMP_EVERY, default 60)
 *   THOTD_CAPDIR=<folder>   F8 writes the next frame's polygons and pixels there
 *   THOTD_REPLAY=<script>   a virtual clock and scripted input (src/windows/input.c)
 *   THOTD_OVERLAY_FONT=     the F10 box's and the F9 panel's font: a face name, or "bitmap"
 * The windowed presenter (the default) has the host keys, the F9 panel, Native and the F10 box;
 * under --fullscreen the game owns the display and none of them is there.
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
#include "recomp_trace.h"
#include "game_files.h"
#include "display.h"
#include "cdmusic.h"
#include "ddraw_window.h"
#include "capcore.h"
#include "framedump.h"
#include "hostmenu.h"
#include "nxcore.h"
#include "winhost.h"

#define GAME_BASE 0x00400000u

extern native32_shim_t gamebios_shims_win[];   /* gamebios.c */
extern const int gamebios_shim_count;
extern int native32_trace_native;              /* native32's per-call log */
extern const uint32_t recomp_entry_va;         /* the lifted image's entry point (generated: scripts/lifter/run_lift.py) */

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
 * The CD music. The game's MCI "cdaudio" command strings are answered by
 * cdmusic.c; a track's WAV file plays through the system's own player (once;
 * cdmusic asks again when it wants the track to loop, as a CD does).
 * ------------------------------------------------------------------------- */
static int win_music_start(const char *path) { return PlaySoundA(path, NULL, SND_FILENAME | SND_ASYNC) ? 0 : -1; }
static void win_music_stop(void) { PlaySoundA(NULL, NULL, 0); }
static uint32_t win_music_now(void) { return (uint32_t)GetTickCount(); }
static DWORD __stdcall mci_send_string_a(LPCSTR cmd, LPSTR ret, UINT retn, HWND callback) {
    (void)callback;
    return cdmusic_command(cmd, ret, retn);
}

/* ---------------------------------------------------------------------------
 * The game's own exit and message boxes, logged before they happen: the
 * reason a run stops is in these lines.
 * ------------------------------------------------------------------------- */
static void __stdcall log_exit_process(UINT code) {
    fprintf(stderr, "[host] ExitProcess(%u)\n", code);
    display_restore("the game exited");
    ExitProcess(code);
}

/* Ctrl+C, Ctrl+Break, the console closed: the desktop's mode back first. */
static BOOL WINAPI console_ctrl(DWORD type) {
    (void)type;
    display_restore("console closed or interrupted");
    return FALSE;   /* then Windows' default: end the process */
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

/* Windowed: the game's DirectDrawCreate (stdcall, three arguments on the guest
 * stack). The real one, then the windowed hooks into the object it made:
 * Windows' colour-mitigation layer rewrites the vtable on each object, over
 * the hooks ddw_install placed (ddraw_window.c). Bound in place of native32's
 * own DirectDrawCreate, whose hooks (present callbacks, system-memory
 * fallback) the windowed surfaces do not need. */
static void shim_windowed_direct_draw_create(void) {
    typedef HRESULT (WINAPI *create_t)(void *, void **, void *);
    static create_t real;
    if (!real) real = (create_t)GetProcAddress(LoadLibraryA("ddraw.dll"), "DirectDrawCreate");
    uint32_t *a = (uint32_t *)(uintptr_t)(g_esp + 4);
    void **out = (void **)(uintptr_t)a[1];
    g_eax = real ? (uint32_t)real((void *)(uintptr_t)a[0], out, (void *)(uintptr_t)a[2]) : 0x80004005u;
    if ((HRESULT)g_eax >= 0 && out) ddw_hook_object(*out);
    g_esp += 4 + 4 * 3;
}

/* THOTD_PRESENTTRACE=1: once a second, the guest's presented frames per second
 * and the longest gap between them. The presenter on Linux logs the same, but
 * the Windows build shows through real DirectDraw, so its Flip is the only
 * place that sees what the player does. Menus are cheap; gameplay is the number
 * that matters. */
static int g_windowed;
static void present_trace(void *surface, int version) {
    (void)surface;
    (void)version;
    /* Under --fullscreen the windowed presenter does not run, so the replay's frames are counted
     * here (windowed, ddraw_window.c counts them). */
    if (!g_windowed) in_frame();
    static int on = -1;
    static uint64_t start, last;
    static unsigned frames, worst_ms;
    if (on < 0) on = getenv("THOTD_PRESENTTRACE") != NULL;
    if (!on) return;
    uint64_t now = GetTickCount64();
    if (!start) start = last = now;
    if (last) {
        unsigned gap = (unsigned)(now - last);
        if (gap > worst_ms) worst_ms = gap;
    }
    last = now;
    ++frames;
    if (now - start >= 1000) {
        fprintf(stderr, "[present] %u frames/s, longest gap %u ms\n",
                (unsigned)(frames * 1000 / (now - start)), worst_ms);
        frames = 0, worst_ms = 0, start = now;
    }
}

/* The program is a Windows-subsystem one (CMakeLists.txt): it has no console
 * of its own. Started from a shell it writes its log to that shell's console
 * (AttachConsole on the parent), so the lines show there and no window opens. */
static void attach_parent_console(void) {
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;
    HANDLE out = CreateFileA("CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (out == INVALID_HANDLE_VALUE) return;
    SetStdHandle(STD_OUTPUT_HANDLE, out);   /* the native32 children inherit these */
    SetStdHandle(STD_ERROR_HANDLE, out);
    freopen("CONOUT$", "w", stdout);
    freopen("CONOUT$", "w", stderr);
}

int main(int argc, char **argv) {
    /* THOTD_LOG=<file>: the host's stderr (and the import trace) appended to a file,
     * for runs started without a console (a test driver). */
    const char *log = getenv("THOTD_LOG");
    if (log && *log) freopen(log, "a", stderr);
    else attach_parent_console();

    /* This program's folder, for game\ beside it. */
    char self[MAX_PATH], self_dir[MAX_PATH] = ".";
    DWORD self_len = GetModuleFileNameA(NULL, self, sizeof self);
    if (self_len > 0 && self_len < sizeof self) thotd_dirname(self, self_dir, sizeof self_dir);

    /* Windowed by default: the game in a window, the display left alone
     * (ddraw_window.c). --fullscreen (or THOTD_FULLSCREEN=1, or THOTD_WINDOWED=0)
     * runs it full screen, as it was made. The first other argument is the
     * exe's path. The relaunches below keep the command line and environment,
     * so the children see the same choice. */
    int windowed = 1;
    if (getenv("THOTD_WINDOWED")) windowed = strcmp(getenv("THOTD_WINDOWED"), "0") != 0;
    if (getenv("THOTD_FULLSCREEN") && strcmp(getenv("THOTD_FULLSCREEN"), "0")) windowed = 0;
    const char *exe_arg = NULL;
    for (int i = 1; i < argc; i++) {
        int t = recomp_trace_arg(argc, argv, i);   /* --calltrace FILE and the other trace options */
        if (t) { i += t - 1; continue; }
        if (!_stricmp(argv[i], "--windowed")) windowed = 1;
        else if (!_stricmp(argv[i], "--fullscreen")) windowed = 0;
        else if (!exe_arg) exe_arg = argv[i];
    }

    char exe[MAX_PATH];
    if (thotd_find_exe(exe_arg, self_dir, exe, sizeof exe)) {
        fprintf(stderr, "[host] %s\\%s not found (see README: game/ folder)\n", THOTD_GAME_DIR, THOTD_GAME_EXE);
        return 2;
    }

    /* The desktop's mode, read before anything can change it, and put back on
     * every way out (display.c). */
    display_save();
    SetConsoleCtrlHandler(console_ctrl, TRUE);

    /* Full screen: the game's exclusive mode needs DirectDraw's 8/16-bit modes,
     * which a 32-bit desktop does not have, so native32 relaunches under
     * Windows' reduced-colour layer. Returns -1 when no relaunch happened (carry
     * on). Windowed, no mode is set and the surfaces are the host's, so no
     * layer is wanted. */
    if (!windowed) {
        int rc = native32_require_color_depth(16);
        if (rc != -1) {        /* relaunched: this process only waited for the child, which ran the game */
            display_restore("the game's processes ended");
            return rc;
        }
    }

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

    /* -cd_nocheck: the game's own switch, which skips its search for the CD. The
     * files are on disk; the lifted exe's CD check is patched too (scripts/lifter/patch_nocd.py),
     * but the second check, which looks for a file on the drive, needs this. */
    native32_set_command_line("thotd.exe -cd_nocheck");
    native32_trace_native = getenv("THOTD_TRACE_IMPORTS") != NULL;
    native32_init();
    native32_on_present(present_trace);

    /* Windowed: DirectDraw's vtables hooked before the game makes its object. */
    if (windowed && !ddw_install()) {
        fprintf(stderr, "[host] windowed DirectDraw unavailable: full screen\n");
        windowed = 0;
    }

    /* The host's features. Native N x, the F9 panel and the F10 box are drawn by the windowed
     * presenter; under the exclusive full screen nothing would show the N x picture, and the game's
     * own writers must keep drawing, so Native stays off there. */
    g_windowed = windowed;
    framedump_init();                  /* THOTD_DUMP=<folder> */
    if (cap_enabled()) fprintf(stderr, "[capture] armed by F8; output in %s\n", getenv("THOTD_CAPDIR"));
    if (windowed) {
        hm_load();                     /* the saved settings, applied at the first present */
        nx_init();                     /* THOTD_NATIVE=<N> */
        fprintf(stderr, "[keys] F11 fullscreen, F10 overlay (FPS), F9 host settings panel, Ctrl+G mouse grab\n");
    } else if (getenv("THOTD_NATIVE")) {
        fprintf(stderr, "[native] off: --fullscreen has no presenter of ours to show it\n");
    }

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
    native32_redirect("mciSendStringA", (void *)mci_send_string_a);
    in_install();   /* the input the game sees: the F9 panel's block, THOTD_REPLAY (input.c) */

    /* The CD music: Music\TrackNN.wav beside the game's exe (the launcher makes them). */
    {
        static const cdmusic_host_t music = { win_music_start, win_music_stop, win_music_now };
        char music_dir[MAX_PATH + 16];
        snprintf(music_dir, sizeof music_dir, "%s\\Music", g_game_dir);
        cdmusic_bind(&music, music_dir);
    }

    /* One bind with every shim (gamebios.dll's four). DirectSound is the real one. */
    static native32_shim_t all_shims[64];
    int n_all = 0;
    for (int i = 0; i < gamebios_shim_count; i++) all_shims[n_all++] = gamebios_shims_win[i];
    if (windowed)
        all_shims[n_all++] = (native32_shim_t){ "DirectDrawCreate", (recomp_func_t)shim_windowed_direct_draw_create, 0 };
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
    /* The code that runs is the lifted build's: its entry point (scripts/lifter/run_lift.py),
     * not this exe's. A different exe still runs, for its resources; say so. */
    g_entry = recomp_entry_va;
    if (GAME_BASE + entry_rva != g_entry)
        fprintf(stderr, "[host] %s is not the build the code was lifted from (its entry %08X, the lifted %08X): "
                "running the lifted code with its resources\n", exe, GAME_BASE + entry_rva, g_entry);
    HANDLE t = CreateThread(NULL, GAME_THREAD_STACK, game_thread, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (!t) {
        fprintf(stderr, "[host] cannot start the game thread (error %lu)\n", GetLastError());
        return 8;
    }
    WaitForSingleObject(t, INFINITE);
    DWORD rc_game = 0;
    GetExitCodeThread(t, &rc_game);
    display_restore("the game returned");
    return (int)rc_game;
}
