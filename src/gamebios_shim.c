/*
 * gamebios_shim.c - the four gamebios.dll imports The House of the Dead's exe
 * calls, as host shims. With these the shipped build needs no gamebios.dll
 * (no file, no rebase, no lift).
 *
 * gamebios.dll is the driver for a light-gun interface board: its functions
 * read the board's state through I/O ports (`in al, dx`). Each import is a
 * thunk `jmp [IAT]` in the exe, called cdecl (the caller pops the arguments).
 * The host has no board, so:
 *
 *   gbInitDeviceDriver()             -> 0. The DLL always returns 0.
 *   gblGetCursorPosition(dev,&x,&y)  -> 0x4F, with the host cursor as the gun's
 *                                       position (the same screen coordinates
 *                                       GetCursorPos reports). The DLL returns
 *                                       -1 without writing when no board is
 *                                       there; the host always has a cursor.
 *   gblGetButtonStatus(dev)          -> 1 while the trigger is held, else 0.
 *                                       Device 0 is the left mouse button,
 *                                       device 1 the right. ASSUMPTION: the
 *                                       DLL's 2-bit field reads 1 for pressed;
 *                                       confirm in play.
 *   gblSetScreenMode(mode)           -> 0x4F, the DLL's success result. The DLL
 *                                       only keeps the mode for itself.
 */
#include <stdint.h>
#include "win32hle.h"

#define GB_OK        0x4Fu     /* the DLL's success result */
#define VK_LBUTTON   0x01u
#define VK_RBUTTON   0x02u

static void gb_init_device_driver(void) { RET(0, 0); }

static void gb_get_cursor_position(void) {
    int sx = 0, sy = 0;
    hle_input_position(&sx, &sy);
    if (A32(1)) MEM32(A32(1)) = (uint32_t)sx;
    if (A32(2)) MEM32(A32(2)) = (uint32_t)sy;
    RET(GB_OK, 0);
}

static void gb_get_button_status(void) {
    uint32_t dev = A32(0);
    uint32_t vk = dev == 0 ? VK_LBUTTON : dev == 1 ? VK_RBUTTON : 0;
    int down = vk && (hle_input_vk(vk) & 0x80);
    RET(down ? 1u : 0u, 0);
}

static void gb_set_screen_mode(void) { RET(GB_OK, 0); }

const win32hle_shim gamebios_shims[] = {
    { "gbInitDeviceDriver",    gb_init_device_driver },
    { "gblGetCursorPosition",  gb_get_cursor_position },
    { "gblGetButtonStatus",    gb_get_button_status },
    { "gblSetScreenMode",      gb_set_screen_mode },
    { NULL, NULL },
};
