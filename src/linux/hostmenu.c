/*
 * hostmenu.c (linux) - the host's own settings panel, opened with F9 (not part of the game).
 *
 * Rows (Up and Down move, Left and Right change, Esc or F9 close):
 *   Window    1x, 2x, 3x, 4x of 640x480, or Fullscreen. Applied at once: the SDL window is resized
 *             and centred (pcrecomp's presenter fits the picture to it), or F11's fullscreen is set.
 *   Native    the game's polygons re-rendered at Off, 2x, 3x or 4x (nxrender.c). Applied at once.
 *   Filter    the scaling of the game's own picture (sharp, smooth, crt, nearest, integer), used when
 *             Native is Off. With Native on, the native picture covers it, so the filter is kept
 *             for when it is turned off again.
 *
 * While the panel is open it takes every key (so the game does not see the arrows or Esc). Nothing
 * is saved yet: the settings last until the game exits.
 */
#include <SDL2/SDL.h>
#include <stdio.h>
#include <string.h>

#include "hostmenu.h"
#include "win32hle.h"

void nx_set_scale(int n);              /* nxrender.c */
int nx_current_scale(void);            /* nxrender.c */

#define ROWS 3
enum { ROW_WINDOW, ROW_NATIVE, ROW_FILTER };

static const char *k_filters[] = { "sharp", "smooth", "crt", "nearest", "integer" };
static const char *k_filter_name[] = { "sharp", "smooth", "CRT", "nearest", "integer" };
static const int k_native_n[] = { 0, 2, 3, 4 };
static const char *k_native_name[] = { "off", "2x", "3x", "4x" };
#define WINDOW_FULLSCREEN 4      /* the window values: 0..3 are 1x..4x, this is Fullscreen */
static const char *k_window_name[] = { "1x", "2x", "3x", "4x", "fullscreen" };

static int g_open;
static int g_row;
static int g_window = 1;         /* 2x, as pcrecomp opens the window */
static int g_native;             /* index into k_native_n */
static int g_filter;             /* index into k_filters */
static int g_ready;

/* The largest whole multiple of 640x480 (up to 4x) that fits the display's usable area, with room for
 * the title bar. A larger window is not clamped by SDL and breaks pcrecomp's pointer confinement. */
static int fit_multiple(void) {
    SDL_Window *win = hle_screen_sdl_window();
    SDL_Rect area = { 0, 0, 1920, 1080 };
    if (win) SDL_GetDisplayUsableBounds(SDL_GetWindowDisplayIndex(win), &area);
    int k = 1;
    while (k < 4 && 640 * (k + 1) <= area.w && 480 * (k + 1) <= area.h - 60) k++;
    return k;
}

static void apply_window(void) {
    SDL_Window *win = hle_screen_sdl_window();
    if (g_window == WINDOW_FULLSCREEN) { hle_screen_fullscreen(1); return; }
    hle_screen_fullscreen(0);
    if (!win) return;
    int k = g_window + 1, fit = fit_multiple();
    if (k > fit) k = fit;
    SDL_SetWindowSize(win, 640 * k, 480 * k);
    SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
}

static void apply_native(void) {
    int n = k_native_n[g_native];
    nx_set_scale(n);
    if (n >= 2) {
        hle_screen_scale("nearest");     /* covered by the native picture: the cheapest scaling */
        hle_screen_bars(0);
    } else {
        hle_screen_scale(k_filters[g_filter]);
        hle_screen_bars(1);
    }
}

static void apply_filter(void) {
    if (k_native_n[g_native] < 2) hle_screen_scale(k_filters[g_filter]);
}

/* At first use: the current state of the window, the native picture and the filter. */
static void sync_from_host(void) {
    if (g_ready) return;
    g_ready = 1;
    int bars = 0, fs = 0;
    const char *name = hle_screen_settings(&bars, &fs);
    for (int i = 0; i < 5; i++) if (name && !strcmp(name, k_filters[i])) g_filter = i;
    if (fs) g_window = WINDOW_FULLSCREEN;
    int n = nx_current_scale();
    for (int i = 0; i < 4; i++) if (k_native_n[i] == n) g_native = i;
}

void hm_toggle(void) {
    sync_from_host();
    g_open = !g_open;
    fprintf(stderr, "[menu] host menu %s (F9)\n", g_open ? "open" : "closed");
}

int hm_is_open(void) { return g_open; }

/* A key while the panel is open (or F9, which opens it). Returns 1 when the panel took the key. */
int hm_key(int sc, int down) {
    if (sc == SDL_SCANCODE_F9) {
        if (down) hm_toggle();
        return 1;
    }
    if (!g_open) return 0;
    if (!down) return 1;                          /* release: the panel's too, so the game sees nothing */
    switch (sc) {
    case SDL_SCANCODE_ESCAPE:
        hm_toggle();
        break;
    case SDL_SCANCODE_UP:
        g_row = (g_row + ROWS - 1) % ROWS;
        break;
    case SDL_SCANCODE_DOWN:
        g_row = (g_row + 1) % ROWS;
        break;
    case SDL_SCANCODE_LEFT:
    case SDL_SCANCODE_RIGHT: {
        int d = sc == SDL_SCANCODE_RIGHT ? 1 : -1;
        if (g_row == ROW_WINDOW) {
            g_window = (g_window + d + 5) % 5;
            apply_window();
        } else if (g_row == ROW_NATIVE) {
            g_native = (g_native + d + 4) % 4;
            apply_native();
        } else {
            g_filter = (g_filter + d + 5) % 5;
            apply_filter();
        }
        break;
    }
    default:
        break;
    }
    return 1;
}

/* The panel's lines: a title, the three rows (the selected one marked), and a hint. */
int hm_lines(char lines[][40], int max) {
    int n = 0;
    if (max < 5) return 0;
    snprintf(lines[n++], 40, "HOST SETTINGS");
    int fit = fit_multiple();
    if (g_window < WINDOW_FULLSCREEN && g_window + 1 > fit)     /* asked for more than the display holds */
        snprintf(lines[n++], 40, "%cWindow   %s (fits %dx)", g_row == ROW_WINDOW ? '>' : ' ', k_window_name[g_window], fit);
    else
        snprintf(lines[n++], 40, "%cWindow   %s", g_row == ROW_WINDOW ? '>' : ' ', k_window_name[g_window]);
    snprintf(lines[n++], 40, "%cNative   %s", g_row == ROW_NATIVE ? '>' : ' ', k_native_name[g_native]);
    snprintf(lines[n++], 40, "%cFilter   %s", g_row == ROW_FILTER ? '>' : ' ', k_filter_name[g_filter]);
    snprintf(lines[n++], 40, "Up/Down  Left/Right  Esc");
    return n;
}
