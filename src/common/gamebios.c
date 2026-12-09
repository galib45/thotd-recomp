/*
 * gamebios.c - the gamebios.dll answers (gamebios.h), from the host's input.
 */
#include "gamebios.h"

#define VK_LBUTTON 0x01
#define VK_RBUTTON 0x02

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

/* THOTD_TRACE_GUN=1: once a second, how many position / button queries the game
 * made and the last position, to see how the game reads its pointer. */
static void trace_gun(const char *what, int x, int y) {
    static int on = -1;
    static unsigned pos_calls, btn_calls;
    static clock_t last;
    if (on < 0) on = getenv("THOTD_TRACE_GUN") != NULL;
    if (!on) return;
    if (what[0] == 'p') pos_calls++; else btn_calls++;
    clock_t now = clock();
    if (!last) last = now;
    if ((now - last) * 1000 / CLOCKS_PER_SEC >= 1000) {
        fprintf(stderr, "[gun] last second: %u position queries, %u button queries, last position %d,%d\n",
                pos_calls, btn_calls, x, y);
        pos_calls = btn_calls = 0;
        last = now;
    }
}

uint32_t thotd_gb_get_cursor_position(uint32_t dev, int *x, int *y) {
    (void)dev;
    int sx = 0, sy = 0;
    thotd_host_cursor(&sx, &sy);
    *x = sx;
    *y = sy;
    trace_gun("position", sx, sy);
    return GB_OK;
}

uint32_t thotd_gb_get_button_status(uint32_t dev) {
    int vk = dev == 0 ? VK_LBUTTON : dev == 1 ? VK_RBUTTON : 0;
    trace_gun("button", 0, 0);
    return vk && thotd_host_key_down(vk) ? 1u : 0u;
}
