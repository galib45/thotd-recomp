/*
 * gamebios.c (windows) - gamebios.dll's four imports as native32 shims. The
 * logic is src/common/gamebios.c; this file is the native32 calling convention
 * (arguments read from the guest stack at g_esp, the return popped with RET)
 * and the host's input (the mouse, through Win32).
 *
 * A shim runs inside the lifted model: the return address is at [g_esp], the
 * arguments above it. The exe calls each import as cdecl, so argc is 0.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>

#include "native32.h"
#include "recomp_types.h"
#include "gamebios.h"

/* The game's own window (its class name, from RegisterClass). */
static HWND find_game_window(void) {
    static HWND w;
    if (!w || !IsWindow(w)) w = FindWindowA("The House Of The Dead", NULL);
    return w;
}

/* The host's input for the common gun logic. The game aims in its own 640x480
 * picture (the win32hle host reports window-client coordinates of that picture),
 * so the cursor is taken relative to the game window and scaled to 640x480. A
 * screen cursor reported as is runs off the game's tables: the gun's position
 * indexes them. */
int thotd_host_cursor(int *x, int *y) {
    POINT p = { 0, 0 };
    if (!GetCursorPos(&p)) return 0;
    HWND w = find_game_window();
    if (w) {
        RECT rc;
        ScreenToClient(w, &p);
        GetClientRect(w, &rc);
        LONG cw = rc.right - rc.left, ch = rc.bottom - rc.top;
        if (cw > 0 && ch > 0) {
            p.x = p.x * 640 / cw;
            p.y = p.y * 480 / ch;
        }
    }
    if (p.x < 0) p.x = 0;
    if (p.x > 639) p.x = 639;
    if (p.y < 0) p.y = 0;
    if (p.y > 479) p.y = 479;
    *x = (int)p.x;
    *y = (int)p.y;
    return 1;
}
int thotd_host_key_down(int vk) {
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

/* argument i of the import, above the return address */
#define ARG(i) MEM32(g_esp + 4u + 4u * (uint32_t)(i))

/* return value, and the argument bytes the shim pops (cdecl: 0) */
#define RET(v, argc) do { g_eax = (uint32_t)(v); g_esp += 4u + 4u * (uint32_t)(argc); return; } while (0)

static void gb_init_device_driver(void) { RET(0, 0); }

static void gb_get_cursor_position(void) {
    int x = 0, y = 0;
    uint32_t r = thotd_gb_get_cursor_position(ARG(0), &x, &y);
    if (ARG(1)) MEM32(ARG(1)) = (uint32_t)x;
    if (ARG(2)) MEM32(ARG(2)) = (uint32_t)y;
    RET(r, 0);
}

static void gb_get_button_status(void) { RET(thotd_gb_get_button_status(ARG(0)), 0); }

static void gb_set_screen_mode(void) { RET(GB_OK, 0); }

native32_shim_t gamebios_shims_win[] = {
    { "gbInitDeviceDriver",   (recomp_func_t)gb_init_device_driver,  0 },
    { "gblGetCursorPosition", (recomp_func_t)gb_get_cursor_position, 0 },
    { "gblGetButtonStatus",   (recomp_func_t)gb_get_button_status,   0 },
    { "gblSetScreenMode",     (recomp_func_t)gb_set_screen_mode,     0 },
};
const int gamebios_shim_count = (int)(sizeof gamebios_shims_win / sizeof gamebios_shims_win[0]);
