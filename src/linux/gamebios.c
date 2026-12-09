/*
 * gamebios.c (linux) - gamebios.dll's four imports as win32hle shims. The logic
 * is src/common/gamebios.c; this file is the win32hle calling convention
 * (arguments through A32, the return through RET) and the host's input.
 *
 * The exe calls each import as cdecl (the caller pops the arguments), so RET
 * pops only the return address.
 */
#include <stdint.h>
#include "win32hle.h"
#include "gamebios.h"

/* the host's input for the common gun logic */
int thotd_host_cursor(int *x, int *y) {
    hle_input_position(x, y);
    return 1;
}
int thotd_host_key_down(int vk) {
    return (hle_input_vk((uint32_t)vk) & 0x80) != 0;
}

static void gb_init_device_driver(void) { RET(0, 0); }

static void gb_get_cursor_position(void) {
    int x = 0, y = 0;
    uint32_t r = thotd_gb_get_cursor_position(A32(0), &x, &y);
    if (A32(1)) MEM32(A32(1)) = (uint32_t)x;
    if (A32(2)) MEM32(A32(2)) = (uint32_t)y;
    RET(r, 0);
}

static void gb_get_button_status(void) { RET(thotd_gb_get_button_status(A32(0)), 0); }

static void gb_set_screen_mode(void) { RET(GB_OK, 0); }

const win32hle_shim gamebios_shims[] = {
    { "gbInitDeviceDriver",   gb_init_device_driver },
    { "gblGetCursorPosition", gb_get_cursor_position },
    { "gblGetButtonStatus",   gb_get_button_status },
    { "gblSetScreenMode",     gb_set_screen_mode },
    { NULL, NULL },
};
