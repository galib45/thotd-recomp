/*
 * hostpanel.c (windows) - the F9 host settings panel's state and keys (src/common/hostpanel.h). It is
 * drawn inside the game window by the presenter (ddraw_window.c, through src/common/ovdraw.c), in
 * the place of the F10 box, so it is not a second window.
 *
 * Input. The window procedure (ddraw_window.c) gives the panel the window's keys and clicks while it
 * is open, and does not pass them to the game. The game also reads DirectInput and the gun, which do
 * not go through the window: input.c blocks those while the panel is open.
 *
 * Keys: Up and Down move through the rows and the Close button; Left changes a row back, Right, Enter
 * and Space change it forward; Escape or F9 closes the panel. Escape, and Enter or Space on Close,
 * close it when the key is released: the game sees the keys again once the panel is closed, and it
 * must not find them still held.
 * Mouse: click "<" or ">" to change a row, a row's label to select it, or Close to close the panel.
 */
#include "winhost.h"

#include <stdio.h>

#include "hostmenu.h"
#include "hostpanel.h"

static int g_open;
static int g_sel;

void hp_install(void) {}

int hp_is_open(void) { return g_open; }

int hp_selected(void) { return g_sel; }

void hp_frame(void) {}

void hp_toggle(void) {
    g_open = !g_open;
    in_update_synthetic();             /* the game's DirectInput reads nothing while the panel is open */
    ddw_panel_changed(g_open);
    fprintf(stderr, "[panel] %s (F9)\n", g_open ? "open" : "closed");
}

void hp_click(int x, int y) {
    int close = hm_row_count();
    int row = 0, part = 0;
    if (!g_open || !hp_hit(x, y, &row, &part)) return;
    g_sel = row;
    if (row == close) { hp_toggle(); return; }
    if (part == HP_HIT_LEFT) hm_step(row, -1);
    else if (part == HP_HIT_RIGHT) hm_step(row, +1);
}

int hp_key(int vk, int down) {
    if (!g_open) return 0;
    int close = hm_row_count();          /* the index of the Close button */
    int items = close + 1;
    if (down) {
        switch (vk) {
        case VK_UP:    g_sel = (g_sel + items - 1) % items; break;
        case VK_DOWN:  g_sel = (g_sel + 1) % items; break;
        case VK_LEFT:  if (g_sel != close) hm_step(g_sel, -1); break;
        case VK_RIGHT: if (g_sel != close) hm_step(g_sel, +1); break;
        case VK_RETURN:
        case VK_SPACE: if (g_sel != close) hm_step(g_sel, +1); break;
        default:       break;
        }
    } else {
        if (vk == VK_ESCAPE) hp_toggle();
        else if ((vk == VK_RETURN || vk == VK_SPACE) && g_sel == close) hp_toggle();
    }
    return 1;                            /* every key is the panel's while it is open */
}
