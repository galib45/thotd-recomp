/*
 * gamebios.c - the gamebios.dll answers (gamebios.h), from the host's input.
 */
#include "gamebios.h"

#define VK_LBUTTON 0x01
#define VK_RBUTTON 0x02

uint32_t thotd_gb_get_cursor_position(uint32_t dev, int *x, int *y) {
    (void)dev;
    int sx = 0, sy = 0;
    thotd_host_cursor(&sx, &sy);
    *x = sx;
    *y = sy;
    return GB_OK;
}

uint32_t thotd_gb_get_button_status(uint32_t dev) {
    int vk = dev == 0 ? VK_LBUTTON : dev == 1 ? VK_RBUTTON : 0;
    return vk && thotd_host_key_down(vk) ? 1u : 0u;
}
