/*
 * input.c (windows) - the game's view of the keyboard, the mouse and the gun.
 *
 * The game reads input three ways on Windows: DirectInput (the keyboard and the relative mouse; the
 * real dinput.dll, with native32's hooks in its device vtable), the Win32 calls it imports
 * (GetAsyncKeyState, GetKeyboardState), and the gun, which is gamebios.dll (src/windows/gamebios.c:
 * the cursor and the mouse buttons). Each of them comes through here:
 *
 *   normal       the real devices.
 *   F9 panel     while the panel is open the game sees nothing: native32's synthetic DirectInput is
 *                switched on (its devices then read our idle state, not the hardware), the redirected
 *                Win32 calls answer "no key down", and the gun keeps its last position with no button.
 *                The game's own ClipCursor calls are ignored, so the pointer can reach the panel.
 *   THOTD_REPLAY the script (src/common/replaycore.c) drives all of them, and GetTickCount and
 *                timeGetTime are a virtual clock that advances 1000/60 ms per shown frame. The
 *                script's keys are SDL scancodes, as on Linux; they are turned into DirectInput codes
 *                and virtual keys here. Motion is in the game's 640x480 picture: the gun gets the
 *                position, DirectInput the difference from the last one.
 *
 * Limits: the game's multimedia timer (timeSetEvent), its sound and the CD music keep real time. Keys
 * the table below does not know are skipped with a message.
 */
#include "winhost.h"

#include <mmsystem.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "hostpanel.h"
#include "native32.h"
#include "replaycore.h"

/* SDL scancode (USB HID usage), DirectInput key code (DIK_*), virtual key. */
typedef struct { unsigned char sdl, dik, vk; } keymap_t;
static const keymap_t k_keys[] = {
    { 4, 0x1E, 'A' }, { 5, 0x30, 'B' }, { 6, 0x2E, 'C' }, { 7, 0x20, 'D' }, { 8, 0x12, 'E' }, { 9, 0x21, 'F' },
    { 10, 0x22, 'G' }, { 11, 0x23, 'H' }, { 12, 0x17, 'I' }, { 13, 0x24, 'J' }, { 14, 0x25, 'K' }, { 15, 0x26, 'L' },
    { 16, 0x32, 'M' }, { 17, 0x31, 'N' }, { 18, 0x18, 'O' }, { 19, 0x19, 'P' }, { 20, 0x10, 'Q' }, { 21, 0x13, 'R' },
    { 22, 0x1F, 'S' }, { 23, 0x14, 'T' }, { 24, 0x16, 'U' }, { 25, 0x2F, 'V' }, { 26, 0x11, 'W' }, { 27, 0x2D, 'X' },
    { 28, 0x15, 'Y' }, { 29, 0x2C, 'Z' },
    { 30, 0x02, '1' }, { 31, 0x03, '2' }, { 32, 0x04, '3' }, { 33, 0x05, '4' }, { 34, 0x06, '5' },
    { 35, 0x07, '6' }, { 36, 0x08, '7' }, { 37, 0x09, '8' }, { 38, 0x0A, '9' }, { 39, 0x0B, '0' },
    { 40, 0x1C, VK_RETURN }, { 41, 0x01, VK_ESCAPE }, { 42, 0x0E, VK_BACK }, { 43, 0x0F, VK_TAB },
    { 44, 0x39, VK_SPACE }, { 45, 0x0C, VK_OEM_MINUS }, { 46, 0x0D, VK_OEM_PLUS },
    { 58, 0x3B, VK_F1 }, { 59, 0x3C, VK_F2 }, { 60, 0x3D, VK_F3 }, { 61, 0x3E, VK_F4 }, { 62, 0x3F, VK_F5 },
    { 63, 0x40, VK_F6 }, { 64, 0x41, VK_F7 }, { 65, 0x42, VK_F8 }, { 66, 0x43, VK_F9 }, { 67, 0x44, VK_F10 },
    { 68, 0x57, VK_F11 }, { 69, 0x58, VK_F12 },
    { 72, 0xC5, VK_PAUSE }, { 73, 0xD2, VK_INSERT }, { 74, 0xC7, VK_HOME }, { 75, 0xC9, VK_PRIOR },
    { 76, 0xD3, VK_DELETE }, { 77, 0xCF, VK_END }, { 78, 0xD1, VK_NEXT },
    { 79, 0xCD, VK_RIGHT }, { 80, 0xCB, VK_LEFT }, { 81, 0xD0, VK_DOWN }, { 82, 0xC8, VK_UP },
    { 88, 0x9C, VK_RETURN },
    { 224, 0x1D, VK_LCONTROL }, { 225, 0x2A, VK_LSHIFT }, { 226, 0x38, VK_LMENU },
    { 228, 0x9D, VK_RCONTROL }, { 229, 0x36, VK_RSHIFT }, { 230, 0xB8, VK_RMENU },
};

static volatile uint8_t g_vk[256];          /* the replay's keys and buttons, by virtual key */
static int g_cx = 320, g_cy = 240;          /* the replay's gun position */
static int g_last_x = 320, g_last_y = 240;  /* the gun's last real position (kept while the panel is open) */

/* The generic Shift, Control and Alt follow either side. */
static void set_vk(int vk, int down) {
    g_vk[vk & 255] = (uint8_t)(down != 0);
    if (vk == VK_LSHIFT || vk == VK_RSHIFT) g_vk[VK_SHIFT] = g_vk[VK_LSHIFT] | g_vk[VK_RSHIFT];
    if (vk == VK_LCONTROL || vk == VK_RCONTROL) g_vk[VK_CONTROL] = g_vk[VK_LCONTROL] | g_vk[VK_RCONTROL];
    if (vk == VK_LMENU || vk == VK_RMENU) g_vk[VK_MENU] = g_vk[VK_LMENU] | g_vk[VK_RMENU];
}

static void r_key(int sc, int down) {
    for (size_t i = 0; i < sizeof k_keys / sizeof k_keys[0]; i++) {
        if (k_keys[i].sdl != sc) continue;
        native32_input_key(k_keys[i].dik, down);
        set_vk(k_keys[i].vk, down);
        return;
    }
    fprintf(stderr, "[replay] key with SDL scancode %d is not in the Windows table: skipped\n", sc);
}

static void r_motion(int x, int y) {
    native32_input_mouse(x - g_cx, y - g_cy, 0);
    g_cx = x, g_cy = y;
}

static void r_button(int which, int down, int x, int y) {
    r_motion(x, y);
    int b = which == REPLAY_BUTTON_RIGHT ? 1 : which == REPLAY_BUTTON_MIDDLE ? 2 : 0;
    native32_input_button(b, down);
    set_vk(b == 1 ? VK_RBUTTON : b == 2 ? VK_MBUTTON : VK_LBUTTON, down);
}

/* ---- the redirected imports (stdcall, called by native32's bridge like the real ones) ---- */
#define VCLOCK_BASE 1000000u                /* a fixed start, so two replays see the same times */

static DWORD WINAPI v_get_tick_count(void) {
    return replay_on() ? VCLOCK_BASE + (DWORD)(replay_ns() / 1000000u) : GetTickCount();
}
static DWORD WINAPI v_time_get_time(void) {
    return replay_on() ? VCLOCK_BASE + (DWORD)(replay_ns() / 1000000u) : timeGetTime();
}
static SHORT WINAPI v_get_async_key_state(int vk) {
    if (replay_on()) return g_vk[vk & 255] ? (SHORT)0x8000 : 0;
    if (hp_is_open()) return 0;
    return GetAsyncKeyState(vk);
}
static BOOL WINAPI v_get_keyboard_state(PBYTE keys) {
    if (!keys) return FALSE;
    if (replay_on()) {
        for (int i = 0; i < 256; i++) keys[i] = g_vk[i] ? 0x80 : 0;
        return TRUE;
    }
    if (hp_is_open()) { memset(keys, 0, 256); return TRUE; }
    return GetKeyboardState(keys);
}
static BOOL WINAPI v_clip_cursor(const RECT *r) {
    if (hp_is_open()) return TRUE;           /* the pointer stays free for the panel */
    return ClipCursor(r);
}

void in_update_synthetic(void) { native32_input_synthetic(hp_is_open() || replay_on()); }

void in_frame(void) { replay_frame(); }

void in_install(void) {
    static const replay_sink sink = { r_key, r_motion, r_button };
    if (replay_init(&sink)) {
        native32_redirect("GetTickCount", (void *)v_get_tick_count);
        native32_redirect("timeGetTime", (void *)v_time_get_time);
    }
    native32_redirect("GetAsyncKeyState", (void *)v_get_async_key_state);
    native32_redirect("GetKeyboardState", (void *)v_get_keyboard_state);
    native32_redirect("ClipCursor", (void *)v_clip_cursor);
    in_update_synthetic();
}

/* The game's window when the windowed presenter has none (--fullscreen): found by its class. */
static HWND game_window(void) {
    HWND w = ddw_window();
    static HWND found;
    if (w) return w;
    if (!found || !IsWindow(found)) found = FindWindowA("The House Of The Dead", NULL);
    return found;
}

int in_cursor(int *x, int *y) {
    if (replay_on()) {
        *x = g_cx < 0 ? 0 : g_cx > 639 ? 639 : g_cx;
        *y = g_cy < 0 ? 0 : g_cy > 479 ? 479 : g_cy;
        return 1;
    }
    if (hp_is_open()) { *x = g_last_x, *y = g_last_y; return 1; }
    POINT p = { 0, 0 };
    if (!GetCursorPos(&p)) return 0;
    HWND w = game_window();
    if (w) {
        RECT pr;
        ScreenToClient(w, &p);
        /* The picture's own rectangle (4:3, bars beside it in a window of another shape); the
         * whole client area when the presenter has none. */
        if (!ddw_picture_rect(&pr)) GetClientRect(w, &pr);
        LONG pw = pr.right - pr.left, ph = pr.bottom - pr.top;
        if (pw > 0 && ph > 0) {
            p.x = (p.x - pr.left) * 640 / pw;
            p.y = (p.y - pr.top) * 480 / ph;
        }
    }
    if (p.x < 0) p.x = 0;
    if (p.x > 639) p.x = 639;
    if (p.y < 0) p.y = 0;
    if (p.y > 479) p.y = 479;
    *x = g_last_x = (int)p.x;
    *y = g_last_y = (int)p.y;
    return 1;
}

int in_vk_down(int vk) {
    if (replay_on()) return g_vk[vk & 255] != 0;
    if (hp_is_open()) return 0;
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}
