/*
 * The desktop's display modes, put back after the game.
 *
 * Full screen, the game takes DirectDraw's exclusive mode and sets
 * 640x480x8. DirectDraw restores the desktop when the game releases it or
 * exits cleanly, but not on every path a host can end by (a crash in the
 * lifted code, a kill), and Windows' 8/16-bit colour mitigation changes the
 * mode itself. So the host reads every attached monitor's mode before the
 * game runs and, on the way out, sets back any that differ.
 *
 * Which process reads it matters. The outer one waits for the colour
 * relaunch, that one for native32_hold_image's, and the last runs the game.
 * The relaunched ones run under __COMPAT_LAYER=16BITCOLOR, and there Windows
 * answers EnumDisplaySettings with a 16-bit desktop whatever the real one is:
 * a mode read there, put back, turned a 32-bit desktop into a 16-bit one. So
 * only the first process reads the modes, and hands them down in
 * THOTD_DESKTOP_MODES (the environment the children inherit). A child puts
 * back the size and refresh rate only, never the depth it cannot see; the
 * first process, which sees it, puts back all of it when the chain has ended,
 * also after a child that crashed or was killed.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "display.h"

#define MAX_MON 16
#define ENV "THOTD_DESKTOP_MODES"
static struct { char dev[32]; DWORD w, h, bpp, hz; } g_saved[MAX_MON];
static int g_nsaved, g_inherited;

/* The other programs' windows. A 640x480 desktop has no room for them:
 * Windows shrinks, moves or minimises them to fit, and a mode set back does
 * not put them back. So their places are read with the modes and restored
 * after them, by the first process (the one that reads the real modes). */
#define MAX_WIN 256
static struct { HWND w; WINDOWPLACEMENT p; RECT r; } g_win[MAX_WIN];
static int g_nwin;

static BOOL CALLBACK save_window(HWND w, LPARAM unused) {
    (void)unused;
    char cls[64] = "";
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (g_nwin == MAX_WIN || pid == GetCurrentProcessId() || !IsWindowVisible(w) || GetWindow(w, GW_OWNER))
        return TRUE;
    GetClassNameA(w, cls, sizeof cls);
    if (!strcmp(cls, "Progman") || !strcmp(cls, "WorkerW") || !strncmp(cls, "Shell_", 6))
        return TRUE;                                     /* the desktop and the taskbars */
    g_win[g_nwin].w = w;
    g_win[g_nwin].p.length = sizeof g_win[g_nwin].p;
    if (GetWindowPlacement(w, &g_win[g_nwin].p) && GetWindowRect(w, &g_win[g_nwin].r)) g_nwin++;
    return TRUE;
}

/* One pass: each window whose state or rectangle is not what it was. Its
 * placement first (minimised, maximised or normal, and the normal rectangle),
 * without taking the focus; then, if it is still not where it was, its
 * rectangle: a maximised window that the small desktop shrank stays
 * "maximised", so a placement that says maximised changes nothing. Returns
 * how many it moved. */
static int restore_windows_pass(int *missed) {
    int moved = 0;
    *missed = 0;
    for (int i = 0; i < g_nwin; i++) {
        HWND w = g_win[i].w;
        WINDOWPLACEMENT now = { sizeof now }, want = g_win[i].p;
        RECT r;
        if (!IsWindow(w) || !GetWindowPlacement(w, &now) || !GetWindowRect(w, &r)) continue;
        if (now.showCmd == want.showCmd && !memcmp(&r, &g_win[i].r, sizeof r)) continue;
        want.showCmd = want.showCmd == SW_SHOWMAXIMIZED ? SW_SHOWMAXIMIZED
                     : want.showCmd == SW_SHOWMINIMIZED ? SW_SHOWMINNOACTIVE : SW_SHOWNOACTIVATE;
        SetWindowPlacement(w, &want);
        if (g_win[i].p.showCmd != SW_SHOWMINIMIZED && GetWindowRect(w, &r) && memcmp(&r, &g_win[i].r, sizeof r)) {
            const RECT *t = &g_win[i].r;
            SetWindowPos(w, NULL, t->left, t->top, t->right - t->left, t->bottom - t->top,
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
        moved++;
        if (GetWindowRect(w, &r) && memcmp(&r, &g_win[i].r, sizeof r)) ++*missed;
    }
    return moved;
}

/* Twice: a program that lays itself out again when the display changes
 * (WM_DISPLAYCHANGE) can undo the first pass a moment later. */
static void restore_windows(void) {
    int missed = 0, moved = restore_windows_pass(&missed);
    Sleep(700);
    moved += restore_windows_pass(&missed);
    if (moved) fprintf(stderr, "[display] other windows put back where they were (%d moves, %d not movable)\n",
                       moved, missed);
}

static int current_mode(const char *dev, DEVMODEA *m) {
    memset(m, 0, sizeof *m);
    m->dmSize = sizeof *m;
    return EnumDisplaySettingsA(dev, ENUM_CURRENT_SETTINGS, m) != 0;
}

/* "\\.\DISPLAY1=1920,1080,32,60;..." */
static void inherit(const char *s) {
    char buf[1024];
    strncpy(buf, s, sizeof buf - 1);
    buf[sizeof buf - 1] = 0;
    for (char *tok = strtok(buf, ";"); tok && g_nsaved < MAX_MON; tok = strtok(NULL, ";")) {
        char *eq = strchr(tok, '=');
        if (!eq) continue;
        *eq = 0;
        unsigned long w, h, bpp, hz;
        if (sscanf(eq + 1, "%lu,%lu,%lu,%lu", &w, &h, &bpp, &hz) != 4) continue;
        strncpy(g_saved[g_nsaved].dev, tok, sizeof g_saved[g_nsaved].dev - 1);
        g_saved[g_nsaved].w = w, g_saved[g_nsaved].h = h, g_saved[g_nsaved].bpp = bpp, g_saved[g_nsaved].hz = hz;
        g_nsaved++;
    }
    g_inherited = 1;
}

void display_save(void) {
    char have[1024];
    if (GetEnvironmentVariableA(ENV, have, sizeof have)) { inherit(have); return; }
    char out[1024] = "";
    DISPLAY_DEVICEA dd = { sizeof dd };
    for (DWORD i = 0; EnumDisplayDevicesA(NULL, i, &dd, 0) && g_nsaved < MAX_MON; i++, dd.cb = sizeof dd) {
        if (!(dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)) continue;
        DEVMODEA m;
        if (!current_mode(dd.DeviceName, &m)) continue;
        strncpy(g_saved[g_nsaved].dev, dd.DeviceName, sizeof g_saved[g_nsaved].dev - 1);
        g_saved[g_nsaved].w = m.dmPelsWidth, g_saved[g_nsaved].h = m.dmPelsHeight;
        g_saved[g_nsaved].bpp = m.dmBitsPerPel, g_saved[g_nsaved].hz = m.dmDisplayFrequency;
        fprintf(stderr, "[display] %s: %lux%lu %lu bpp %lu Hz (put back on exit)\n", dd.DeviceName,
                m.dmPelsWidth, m.dmPelsHeight, m.dmBitsPerPel, m.dmDisplayFrequency);
        size_t n = strlen(out);
        _snprintf(out + n, sizeof out - n - 1, "%s%s=%lu,%lu,%lu,%lu", n ? ";" : "", dd.DeviceName,
                  m.dmPelsWidth, m.dmPelsHeight, m.dmBitsPerPel, m.dmDisplayFrequency);
        g_nsaved++;
    }
    SetEnvironmentVariableA(ENV, out);
    EnumWindows(save_window, 0);
}

void display_restore(const char *why) {
    int changed = 0;
    for (int i = 0; i < g_nsaved; i++) {
        DEVMODEA now;
        if (!current_mode(g_saved[i].dev, &now)) continue;
        int depth = !g_inherited;        /* a relaunched process cannot see the real depth */
        if (now.dmPelsWidth == g_saved[i].w && now.dmPelsHeight == g_saved[i].h &&
            now.dmDisplayFrequency == g_saved[i].hz && (!depth || now.dmBitsPerPel == g_saved[i].bpp))
            continue;
        DEVMODEA want;
        memset(&want, 0, sizeof want);
        want.dmSize = sizeof want;
        want.dmPelsWidth = g_saved[i].w, want.dmPelsHeight = g_saved[i].h;
        want.dmDisplayFrequency = g_saved[i].hz, want.dmBitsPerPel = g_saved[i].bpp;
        want.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY | (depth ? DM_BITSPERPEL : 0);
        LONG r = ChangeDisplaySettingsExA(g_saved[i].dev, &want, NULL, 0, NULL);
        if (r != DISP_CHANGE_SUCCESSFUL && depth)   /* the mode the user saved for the desktop */
            r = ChangeDisplaySettingsExA(g_saved[i].dev, NULL, NULL, 0, NULL);
        fprintf(stderr, "[display] %s (%s): was %lux%lu %lu bpp, put back %lux%lu%s: %s\n",
                g_saved[i].dev, why, now.dmPelsWidth, now.dmPelsHeight, now.dmBitsPerPel,
                g_saved[i].w, g_saved[i].h, depth ? " and its depth" : "",
                r == DISP_CHANGE_SUCCESSFUL ? "ok" : "failed");
        changed = 1;
    }
    /* The other windows, once the desktop is its size again (the first process
     * only: it alone saw them). A moment for the shell to lay the desktop out
     * first, if the mode was only now put back. */
    if (!g_inherited && g_nwin) {
        Sleep(changed ? 800 : 400);
        restore_windows();
    }
    fflush(stderr);
}
