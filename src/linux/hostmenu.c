/*
 * hostmenu.c (linux) - the host's settings, shown and changed by the F9 panel (hostpanel.c).
 *
 * Window    Windowed or Fullscreen (F11 does the same). Windowed opens at the largest whole multiple
 *           of 640x480 (up to 4x) that fits the display's usable area. A larger window is not clamped by
 *           SDL and breaks pcrecomp's pointer confinement, so the size is always clamped.
 * Native    Off, or 2x, 3x, 4x: the game's polygons redrawn at that size (nxrender.c, Linux only).
 * Filter    How the game's own picture is scaled. It has no effect while Native is on.
 *
 * Android (src/android): there is no Window row (the game always fills the screen; full screen is
 * applied at the first present, which also hides the status bar), and Native starts at 2x when nothing
 * is saved: the native path skips the game's own rasterizer, so it is also the cheaper one.
 *
 * Saving. Every change is written to $XDG_CONFIG_HOME/thotd-recomp/settings.conf (or
 * ~/.config/thotd-recomp/settings.conf). The file is read at start-up, and its settings are applied at
 * the first present, when the window exists. THOTD_NATIVE, when set, still wins over the saved Native value.
 */
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "hostmenu.h"
#include "win32hle.h"

void nx_set_scale(int n);              /* nxrender.c */
int nx_current_scale(void);            /* nxrender.c */

enum { ROW_WINDOW, ROW_NATIVE, ROW_FILTER, ROWS };

static const char *k_row_title[] = { "Window", "Native", "Filter" };
#ifdef __ANDROID__
#define FIRST_ROW ROW_NATIVE            /* a phone: always full screen, no Window row */
#else
#define FIRST_ROW ROW_WINDOW
#endif
/* The panel's row index to a setting. */
static int setting_of(int row) { return row + FIRST_ROW; }
static const char *k_filters[] = { "sharp", "smooth", "crt", "nearest", "integer" };
static const char *k_filter_help[] = {
    "sharp: crisp scaling of the game's picture, the default.",
    "smooth: blurred, with softer edges.",
    "CRT: scanlines over the picture.",
    "nearest: plain pixel blocks, the cheapest to draw.",
    "integer: whole multiples only.",
};
static const int k_native_n[] = { 0, 2, 3, 4 };
static const char *k_native_name[] = { "off", "2x", "3x", "4x" };

static int g_filter;                   /* index into k_filters; read from the host on first use */
static int g_ready;

/* Saved settings, read at start-up and applied once the window exists. */
static int g_have_saved, g_applied;
static int g_saved_fs;                 /* 1 if the file says fullscreen */
static int g_saved_native = -1;        /* the Native value (0, 2, 3 or 4), or -1 if the file has none */
static int g_saved_filter = -1;        /* index into k_filters, or -1 */

/* The largest whole multiple of 640x480 (up to 4x) that fits the display's usable area, with room for
 * the title bar. */
static int fit_multiple(void) {
    SDL_Window *win = hle_screen_sdl_window();
    SDL_Rect area = { 0, 0, 1920, 1080 };
    if (win) SDL_GetDisplayUsableBounds(SDL_GetWindowDisplayIndex(win), &area);
    int k = 1;
    while (k < 4 && 640 * (k + 1) <= area.w && 480 * (k + 1) <= area.h - 60) k++;
    return k;
}

static int is_fullscreen(void) {
    int bars = 0, fs = 0;
    hle_screen_settings(&bars, &fs);
    return fs != 0;
}

static int native_idx(void) {
    int n = nx_current_scale();
    for (int i = 0; i < 4; i++) if (k_native_n[i] == n) return i;
    return 0;
}

static void sync_filter(void) {
    if (g_ready) return;
    g_ready = 1;
    int bars = 0, fs = 0;
    const char *name = hle_screen_settings(&bars, &fs);
    for (int i = 0; i < 5; i++) if (name && !strcmp(name, k_filters[i])) g_filter = i;
}

static void set_fullscreen(int on) {
    if (on) { hle_screen_fullscreen(1); return; }
    hle_screen_fullscreen(0);
    SDL_Window *win = hle_screen_sdl_window();
    if (!win) return;
    int k = fit_multiple();
    SDL_SetWindowSize(win, 640 * k, 480 * k);
    SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
}

/* Native on: the native picture covers the game's own, so the filter is not used (it is kept). */
static void apply_native(int n) {
    nx_set_scale(n);
    if (n >= 2) {
        hle_screen_scale("nearest");     /* covered by the native picture: the cheapest scaling */
        hle_screen_bars(0);
    } else {
        hle_screen_scale(k_filters[g_filter]);
        hle_screen_bars(1);
    }
}

/* ---- saving ---- */

static int config_path(char *out, size_t n) {
    const char *x = getenv("XDG_CONFIG_HOME");
    const char *h = getenv("HOME");
    if (x && *x) snprintf(out, n, "%s/thotd-recomp/settings.conf", x);
    else if (h && *h) snprintf(out, n, "%s/.config/thotd-recomp/settings.conf", h);
    else return 0;
    return 1;
}

/* Reads the file, if there is one. Only remembers the values; hm_apply_saved applies them. */
void hm_load(void) {
    char path[1024];
    if (!config_path(path, sizeof path)) return;
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *val = eq + 1;
        val[strcspn(val, "\r\n")] = 0;
        if (!strcmp(line, "window")) {
            g_saved_fs = !strcmp(val, "fullscreen");
        } else if (!strcmp(line, "native")) {
            int n = atoi(val);
            if (n == 0 || n == 2 || n == 3 || n == 4) g_saved_native = n;
        } else if (!strcmp(line, "filter")) {
            for (int i = 0; i < 5; i++) if (!strcmp(val, k_filters[i])) g_saved_filter = i;
        }
    }
    fclose(f);
    g_have_saved = 1;
    fprintf(stderr, "[settings] read %s\n", path);
}

/* Writes the current settings. Called after every change, and after F11. */
void hm_save(void) {
    char path[1024], dir[1024];
    if (!config_path(path, sizeof path)) return;
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) {
        *slash = 0;
        char *parent = strrchr(dir, '/');
        if (parent) { *parent = 0; mkdir(dir, 0755); *parent = '/'; }
        mkdir(dir, 0755);                /* the directory may exist already: not an error */
        *slash = '/';
    }
    FILE *f = fopen(path, "w");
    if (!f) { fprintf(stderr, "[settings] cannot write %s\n", path); return; }
    sync_filter();
    fprintf(f, "window=%s\nnative=%d\nfilter=%s\n",
            is_fullscreen() ? "fullscreen" : "windowed", k_native_n[native_idx()], k_filters[g_filter]);
    fclose(f);
}

/* Applies the settings read by hm_load. Called once, on the video thread, at the first present. */
void hm_apply_saved(void) {
    if (g_applied) return;
    g_applied = 1;
#ifdef __ANDROID__
    set_fullscreen(1);
    if (!g_have_saved) {
        if (!getenv("THOTD_NATIVE")) apply_native(2);
        fprintf(stderr, "[settings] first start: native %d\n", k_native_n[native_idx()]);
        return;
    }
#endif
    if (!g_have_saved) return;
    sync_filter();
    if (g_saved_filter >= 0) g_filter = g_saved_filter;
    if (g_saved_native >= 0 && !getenv("THOTD_NATIVE")) apply_native(g_saved_native);
    else if (native_idx() == 0) hle_screen_scale(k_filters[g_filter]);
    if (g_saved_fs) set_fullscreen(1);
    fprintf(stderr, "[settings] applied: window %s, native %d, filter %s\n",
            g_saved_fs ? "fullscreen" : "windowed", k_native_n[native_idx()], k_filters[g_filter]);
}

/* ---- the rows the panel shows ---- */

int hm_row_count(void) { return ROWS - FIRST_ROW; }

const char *hm_row_title(int row) {
    row = setting_of(row);
    return row >= FIRST_ROW && row < ROWS ? k_row_title[row] : "";
}

/* The current value of a row, as the panel shows it. */
void hm_row_value(int row, char *out, size_t n) {
    row = setting_of(row);
    sync_filter();
    if (row == ROW_WINDOW) {
        snprintf(out, n, "%s", is_fullscreen() ? "fullscreen" : "windowed");
    } else if (row == ROW_NATIVE) {
        snprintf(out, n, "%s", k_native_name[native_idx()]);
    } else {
        snprintf(out, n, "%s", native_idx() != 0 ? "n/a" : k_filters[g_filter]);
    }
}

/* One short line: what the row's current option does. */
void hm_row_help(int row, char *out, size_t n) {
    row = setting_of(row);
    sync_filter();
    if (row == ROW_WINDOW) {
        snprintf(out, n, "%s", is_fullscreen()
                 ? "The picture fills the screen. F11 switches back."
                 : "Runs in a window, at the largest size that fits. F11 switches.");
    } else if (row == ROW_NATIVE) {
        if (native_idx() == 0)
            snprintf(out, n, "Off: the game draws its own picture. 2x to 4x redraws it sharper.");
        else
            snprintf(out, n, "Redraws the 3D polygons at %s. The Filter row has no effect now.",
                     k_native_name[native_idx()]);
    } else {
        if (native_idx() != 0) snprintf(out, n, "No effect while Native is on. Set Native to off to use it.");
        else snprintf(out, n, "%s", k_filter_help[g_filter]);
    }
}

/* One step in a row: dir is -1 (left, previous) or +1 (right, next). Window toggles either way. */
void hm_step(int row, int dir) {
    row = setting_of(row);
    sync_filter();
    if (row == ROW_WINDOW) {
        set_fullscreen(!is_fullscreen());
    } else if (row == ROW_NATIVE) {
        int i = (native_idx() + dir + 4) % 4;
        apply_native(k_native_n[i]);
    } else if (row == ROW_FILTER) {
        if (native_idx() != 0) return;   /* no effect while native is on: nothing to change */
        g_filter = (g_filter + dir + 5) % 5;
        hle_screen_scale(k_filters[g_filter]);
    } else {
        return;
    }
    hm_save();
}
