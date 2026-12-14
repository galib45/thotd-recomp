/*
 * hostmenu.c (windows) - the host's settings, shown and changed by the F9 panel (src/common/hostmenu.h).
 *
 * Window    Windowed or Fullscreen: F11's borderless full screen over the window's monitor (the
 *           display mode is not changed). Windowed is the largest whole multiple of 640x480 that fits.
 * Native    Off, or 2x, 3x, 4x: the game's polygons redrawn at that size (src/common/nxcore.c).
 * Filter    How the game's own picture is scaled to the window: nearest (sharp pixel blocks, the
 *           cheapest) or smooth (GDI's halftone scaling). It has no effect while Native is on.
 *
 * Only the windowed presenter (the default) has these: under --fullscreen the game owns the display
 * through DirectDraw's exclusive mode, and there is no panel.
 *
 * Saving. Every change is written to %APPDATA%\thotd-recomp\settings.conf (the same keys as Linux's
 * settings.conf). The file is read at start-up, and its settings are applied at the first present,
 * when the window exists. THOTD_NATIVE, when set, still wins over the saved Native value.
 */
#include "winhost.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hostmenu.h"
#include "nxcore.h"

enum { ROW_WINDOW, ROW_NATIVE, ROW_FILTER, ROWS };

static const char *k_row_title[] = { "Window", "Native", "Filter" };
static const char *k_filters[] = { "nearest", "smooth" };
static const char *k_filter_help[] = {
    "nearest: sharp pixel blocks, the cheapest to draw.",
    "smooth: softer edges, scaled with GDI's halftone.",
};
#define FILTERS 2
static const int k_native_n[] = { 0, 2, 3, 4 };
static const char *k_native_name[] = { "off", "2x", "3x", "4x" };

static int g_have_saved, g_applied;
static int g_saved_fs;                 /* 1 if the file says fullscreen */
static int g_saved_native = -1;        /* 0, 2, 3 or 4, or -1 if the file has none */
static int g_saved_filter = -1;        /* index into k_filters, or -1 */

static int native_idx(void) {
    int n = nx_current_scale();
    for (int i = 0; i < 4; i++) if (k_native_n[i] == n) return i;
    return 0;
}

/* ---- saving ---- */

static int config_dir(char *out, size_t n) {
    const char *a = getenv("APPDATA");
    if (!a || !*a) return 0;
    snprintf(out, n, "%s\\thotd-recomp", a);
    return 1;
}

static int config_path(char *out, size_t n) {
    char dir[MAX_PATH];
    if (!config_dir(dir, sizeof dir)) return 0;
    snprintf(out, n, "%s\\settings.conf", dir);
    return 1;
}

void hm_load(void) {
    char path[MAX_PATH + 32];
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
            for (int i = 0; i < FILTERS; i++) if (!strcmp(val, k_filters[i])) g_saved_filter = i;
        }
    }
    fclose(f);
    g_have_saved = 1;
    fprintf(stderr, "[settings] read %s\n", path);
}

void hm_save(void) {
    char dir[MAX_PATH], path[MAX_PATH + 32];
    if (!config_dir(dir, sizeof dir) || !config_path(path, sizeof path)) return;
    CreateDirectoryA(dir, NULL);         /* it may exist already: not an error */
    FILE *f = fopen(path, "w");
    if (!f) { fprintf(stderr, "[settings] cannot write %s\n", path); return; }
    fprintf(f, "window=%s\nnative=%d\nfilter=%s\n", ddw_is_fullscreen() ? "fullscreen" : "windowed",
            k_native_n[native_idx()], k_filters[ddw_filter()]);
    fclose(f);
}

void hm_apply_saved(void) {
    if (g_applied) return;
    g_applied = 1;
    if (!g_have_saved) return;
    if (g_saved_filter >= 0) ddw_set_filter(g_saved_filter);
    if (g_saved_native >= 0 && !getenv("THOTD_NATIVE")) nx_set_scale(g_saved_native);
    if (g_saved_fs) ddw_set_fullscreen(1);
    fprintf(stderr, "[settings] applied: window %s, native %d, filter %s\n", g_saved_fs ? "fullscreen" : "windowed",
            k_native_n[native_idx()], k_filters[ddw_filter()]);
}

/* ---- the rows the panel shows ---- */

int hm_row_count(void) { return ROWS; }

const char *hm_row_title(int row) { return row >= 0 && row < ROWS ? k_row_title[row] : ""; }

void hm_row_value(int row, char *out, size_t n) {
    if (row == ROW_WINDOW) snprintf(out, n, "%s", ddw_is_fullscreen() ? "fullscreen" : "windowed");
    else if (row == ROW_NATIVE) snprintf(out, n, "%s", k_native_name[native_idx()]);
    else snprintf(out, n, "%s", native_idx() != 0 ? "n/a" : k_filters[ddw_filter()]);
}

void hm_row_help(int row, char *out, size_t n) {
    if (row == ROW_WINDOW) {
        snprintf(out, n, "%s", ddw_is_fullscreen() ? "The picture fills the screen. F11 switches back."
                                                   : "Runs in a window, at the largest size that fits. F11 switches.");
    } else if (row == ROW_NATIVE) {
        if (native_idx() == 0)
            snprintf(out, n, "Off: the game draws its own picture. 2x to 4x redraws it sharper.");
        else
            snprintf(out, n, "Redraws the 3D polygons at %s. The Filter row has no effect now.", k_native_name[native_idx()]);
    } else {
        if (native_idx() != 0) snprintf(out, n, "No effect while Native is on. Set Native to off to use it.");
        else snprintf(out, n, "%s", k_filter_help[ddw_filter()]);
    }
}

void hm_step(int row, int dir) {
    if (row == ROW_WINDOW) {
        ddw_set_fullscreen(!ddw_is_fullscreen());
    } else if (row == ROW_NATIVE) {
        nx_set_scale(k_native_n[(native_idx() + dir + 4) % 4]);
    } else if (row == ROW_FILTER) {
        if (native_idx() != 0) return;   /* no effect while native is on: nothing to change */
        ddw_set_filter((ddw_filter() + dir + FILTERS) % FILTERS);
    } else {
        return;
    }
    hm_save();
}
