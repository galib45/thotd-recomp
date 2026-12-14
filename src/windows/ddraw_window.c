/*
 * Windowed DirectDraw: the game's exclusive full-screen mode, in a window.
 *
 * The game is DirectDraw 1 (DirectDrawCreate): SetCooperativeLevel(0x53,
 * FULLSCREEN | EXCLUSIVE | ALLOWMODEX | ALLOWREBOOT), SetDisplayMode(640, 480,
 * 8), an 8-bit primary with a back buffer (caps 0xA18) and a palette, and a
 * Flip each frame. In a window none of that may reach the display, so,
 * after sp00nznet's hotd-recomp (src/runtime/ddraw_window.c, from Messiah's
 * and Twisted Metal's hosts):
 *
 *   SetCooperativeLevel   becomes DDSCL_NORMAL on the game's window.
 *   SetDisplayMode        is remembered, not done; GetDisplayMode answers it,
 *                         RestoreDisplayMode does nothing.
 *   EnumDisplayModes      lists the 8/16/32-bit modes of a 1990s card:
 *                         Windows lists no 8-bit modes and the game looks for
 *                         640x480x8 before it sets it.
 *   the primary chain     becomes two 8-bit system-memory offscreen surfaces
 *                         of the remembered mode: the front the game holds,
 *                         and the back buffer it renders into.
 *   Flip                  presents the back buffer: through the palette the
 *                         game set (read each frame, so its fades show) into
 *                         a 32-bit DIB, then the window's frame is composed
 *                         (below), then waits for the next 60 Hz tick as a
 *                         real flip waits for the vertical blank.
 *
 * The window's frame. Each present is composed in a bitmap the size of the
 * client area, then copied to the window in one BitBlt (nothing flickers):
 *   - the picture, 4:3, as large as the client area allows, black bars beside
 *     it: the game's own 640x480 frame (scaled nearest, or smooth: the F9
 *     panel's Filter), or with Native on the N x picture of the game's polygons
 *     (src/common/nxcore.c, made on a worker thread);
 *   - the F10 box or, while it is open, the F9 settings panel (laid out by
 *     src/common/ovdraw.c, its text in the system's font: ovtext.c), blended
 *     over the top-left corner.
 * The same present passes the game's frame on: to the N x renderer at each
 * Flip, and to the FPS count, THOTD_DUMP, THOTD_CAPDIR and THOTD_REPLAY.
 *
 * The hooks are in ddraw.dll's vtables, shared by every object of a class,
 * so they are placed once, before the game runs, on objects made here.
 * native32's own DirectDraw hooks (dd_fix, dd_prime) are placed later, when
 * the game calls DirectDrawCreate, and wrap these.
 *
 * The window. The game gives its window a caption and a sizing frame even
 * full screen, and pins it on WM_WINDOWPOSCHANGING so the client area is at
 * the screen's (0,0), the caption above the top edge (0x565F68:
 * AdjustWindowRect on the window's style and menu). So the host subclasses
 * the window, after the game's own subclass (0x567840, run once at start-up),
 * and that message goes to DefWindowProc instead. The host places the window
 * (an integer multiple of 640x480 that fits the work area, centred) and puts
 * it back where the player left it when a mode change moved it. The picture
 * keeps 4:3 in a window of any shape. The cursor is hidden over the picture
 * (as the game does) and kept in the window while it has the focus: the game
 * aims with DirectInput's relative mouse, and a pointer that left the window
 * would click outside it. While the F9 panel is open the pointer is shown and
 * free, and the window's keys and clicks are the panel's.
 *
 * Host keys: F11 borderless full screen, F10 the overlay, F9 the settings
 * panel, Ctrl+G the mouse grab, and F8 a one-frame capture (only with
 * THOTD_CAPDIR set: Windows has no SIGUSR1).
 */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <mmsystem.h>
#include <ddraw.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ddraw_window.h"
#include "capcore.h"
#include "framedump.h"
#include "hostmenu.h"
#include "hostpanel.h"
#include "hotkeys.h"   /* F11 fullscreen, F10 overlay (FPS), Ctrl+G mouse grab (src/common/hotkeys.c) */
#include "nxcore.h"
#include "ovdraw.h"
#include "winhost.h"

#define GAME_W 640
#define GAME_H 480

static HWND g_hwnd;
static DWORD g_mode_w = GAME_W, g_mode_h = GAME_H, g_mode_bpp = 8;
static volatile LONG g_frames;
static int g_filter;                 /* 0 nearest, 1 smooth (the F9 panel's Filter) */

/* ---- the game's frame: 8-bit surface -> palette -> DIB ------------------------ */
static HDC g_dib_dc;
static HBITMAP g_dib;
static uint8_t *g_dib_bits;
static DWORD g_dib_w, g_dib_h;

static int dib_ensure(DWORD w, DWORD h) {
    if (g_dib && g_dib_w == w && g_dib_h == h) return 1;
    if (g_dib) DeleteObject(g_dib);
    if (!g_dib_dc) g_dib_dc = CreateCompatibleDC(NULL);
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), (LONG)w, -(LONG)h, 1, 32, BI_RGB } };
    g_dib = CreateDIBSection(g_dib_dc, &bi, DIB_RGB_COLORS, (void **)&g_dib_bits, NULL, 0);
    if (!g_dib) return 0;
    SelectObject(g_dib_dc, g_dib);
    g_dib_w = w, g_dib_h = h;
    return 1;
}

/* ---- the window's frame: composed off screen, then copied in one go ---------- */
static HDC g_win_dc;
static HBITMAP g_win_bmp;
static uint32_t *g_win_bits;
static int g_win_w, g_win_h;

static int win_ensure(int w, int h) {
    if (g_win_bmp && g_win_w == w && g_win_h == h) return 1;
    if (g_win_bmp) DeleteObject(g_win_bmp), g_win_bmp = NULL;
    if (!g_win_dc) g_win_dc = CreateCompatibleDC(NULL);
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), (LONG)w, -(LONG)h, 1, 32, BI_RGB } };
    g_win_bmp = CreateDIBSection(g_win_dc, &bi, DIB_RGB_COLORS, (void **)&g_win_bits, NULL, 0);
    if (!g_win_bmp) return 0;
    SelectObject(g_win_dc, g_win_bmp);
    g_win_w = w, g_win_h = h;
    return 1;
}

/* The picture's rectangle in a client area: 4:3, as large as it allows, centred. */
static void fit_43(int cw, int ch, RECT *r) {
    int w = cw, h = (int)((long long)cw * GAME_H / GAME_W);
    if (h > ch) h = ch, w = (int)((long long)ch * GAME_W / GAME_H);
    r->left = (cw - w) / 2, r->top = (ch - h) / 2;
    r->right = r->left + w, r->bottom = r->top + h;
}

int ddw_picture_rect(RECT *r) {
    if (!g_hwnd) return 0;
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) return 0;
    fit_43(rc.right, rc.bottom, r);
    return 1;
}

/* The F10 box or the F9 panel, blended over the frame's top-left corner. */
static void draw_box(int cw, int ch, int fullscreen) {
    int w = 0, h = 0;
    if (hp_is_open()) ov_build_panel(&w, &h);
    else if (hk_overlay_on()) ov_build_overlay(fullscreen, &w, &h);
    else return;
    const uint32_t *src = ov_pixels();
    for (int y = 0; y < h && OV_Y + y < ch; y++) {
        const uint32_t *s = src + (size_t)y * OV_TEX_W;
        uint32_t *d = g_win_bits + (size_t)(OV_Y + y) * g_win_w + OV_X;
        for (int x = 0; x < w && OV_X + x < cw; x++) {
            uint32_t a = s[x] >> 24;
            if (!a) continue;
            uint32_t p = d[x];
            uint32_t r = ((s[x] >> 16 & 0xFF) * a + (p >> 16 & 0xFF) * (255 - a)) / 255;
            uint32_t g = ((s[x] >> 8 & 0xFF) * a + (p >> 8 & 0xFF) * (255 - a)) / 255;
            uint32_t b = ((s[x] & 0xFF) * a + (p & 0xFF) * (255 - a)) / 255;
            d[x] = r << 16 | g << 8 | b;
        }
    }
}

static int g_borderless;             /* F11: the window fills its monitor with no frame */

/* Composes the window's frame and copies it to the window. Also the WM_PAINT answer: the last
 * frame again, after a resize or when uncovered. */
static void show_frame(void) {
    if (!g_hwnd || IsIconic(g_hwnd)) return;
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    int cw = rc.right, ch = rc.bottom;
    if (cw <= 0 || ch <= 0 || !win_ensure(cw, ch)) return;
    RECT pr;
    fit_43(cw, ch, &pr);
    int x = pr.left, y = pr.top, w = pr.right - pr.left, h = pr.bottom - pr.top;
    if (x > 0) PatBlt(g_win_dc, 0, 0, x, ch, BLACKNESS), PatBlt(g_win_dc, x + w, 0, cw - x - w, ch, BLACKNESS);
    if (y > 0) PatBlt(g_win_dc, 0, 0, cw, y, BLACKNESS), PatBlt(g_win_dc, 0, y + h, cw, ch - y - h, BLACKNESS);

    int drawn = 0;
    if (nx_current_scale() >= 2) {           /* Native: the newest N x picture, held under its lock */
        double t0 = nx_host_ms();
        nx_pic p;
        nx_pic_lock(&p);
        if (p.have && p.n >= 2) {
            BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), NX_GW * p.n, -(NX_GH * p.n), 1, 32, BI_RGB } };
            SetStretchBltMode(g_win_dc, COLORONCOLOR);
            StretchDIBits(g_win_dc, x, y, w, h, 0, 0, NX_GW * p.n, NX_GH * p.n, p.px, &bi, DIB_RGB_COLORS, SRCCOPY);
            drawn = 1;
        }
        nx_pic_unlock(drawn);
        if (drawn) nx_note_draw(nx_host_ms() - t0);
    }
    if (!drawn && g_dib) {
        if (g_filter == 1) {
            SetStretchBltMode(g_win_dc, HALFTONE);
            SetBrushOrgEx(g_win_dc, 0, 0, NULL);
        } else {
            SetStretchBltMode(g_win_dc, COLORONCOLOR);
        }
        StretchBlt(g_win_dc, x, y, w, h, g_dib_dc, 0, 0, g_dib_w, g_dib_h, SRCCOPY);
    } else if (!drawn) {
        PatBlt(g_win_dc, x, y, w, h, BLACKNESS);
    }
    GdiFlush();
    draw_box(cw, ch, g_borderless);

    HDC wdc = GetDC(g_hwnd);
    BitBlt(wdc, 0, 0, cw, ch, g_win_dc, 0, 0, SRCCOPY);
    ReleaseDC(g_hwnd, wdc);
}

/* ---- the window ------------------------------------------------------------ */
static WNDPROC g_game_proc;          /* the game's procedure, which ours passes on to */
static int g_subclassed, g_placed, g_replace, g_placing, g_clipped;
static RECT g_place;                 /* where the player has the window */

/* F11: the window fills its monitor with no frame (and back). The picture scales to
 * the client area, so it fills the monitor too, with its 4:3 bars. Its size and place
 * are kept for the way back. */
static void borderless_place(void) {
    MONITORINFO mi = { sizeof mi };
    GetMonitorInfoA(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    DWORD style = (DWORD)GetWindowLongA(g_hwnd, GWL_STYLE);
    SetWindowLongA(g_hwnd, GWL_STYLE, (LONG)((style & ~(WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX))
                                             | WS_POPUP));
    SetWindowPos(g_hwnd, HWND_NOTOPMOST, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                 mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
}

static void toggle_fullscreen(void) {
    if (!g_hwnd) return;
    if (!g_borderless) {
        GetWindowRect(g_hwnd, &g_place);
        borderless_place();
        g_borderless = 1;
    } else {
        DWORD style = (DWORD)GetWindowLongA(g_hwnd, GWL_STYLE);
        SetWindowLongA(g_hwnd, GWL_STYLE, (LONG)((style & ~WS_POPUP) | WS_OVERLAPPEDWINDOW));
        SetWindowPos(g_hwnd, HWND_NOTOPMOST, g_place.left, g_place.top, g_place.right - g_place.left,
                     g_place.bottom - g_place.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        g_borderless = 0;
    }
    fprintf(stderr, "[keys] fullscreen %s\n", g_borderless ? "on" : "off");
    show_frame();
}

HWND ddw_window(void) { return g_hwnd; }
int ddw_is_fullscreen(void) { return g_borderless; }
void ddw_set_fullscreen(int on) { if ((on != 0) != (g_borderless != 0)) toggle_fullscreen(); }
int ddw_filter(void) { return g_filter; }
void ddw_set_filter(int smooth) { g_filter = smooth ? 1 : 0; show_frame(); }

/* The panel opened or closed: the pointer is shown and free while it is open, and the game's grab
 * comes back after. */
void ddw_panel_changed(int open) {
    if (open && g_clipped) ClipCursor(NULL), g_clipped = 0;
    if (g_hwnd) {
        POINT p;                     /* the pointer's shape now, not at its next move */
        if (GetCursorPos(&p) && WindowFromPoint(p) == g_hwnd) SetCursor(open ? LoadCursorA(NULL, IDC_ARROW) : NULL);
    }
    show_frame();
}

static int is_mouse_input(UINT m) {
    return m == WM_LBUTTONDOWN || m == WM_LBUTTONUP || m == WM_LBUTTONDBLCLK || m == WM_RBUTTONDOWN ||
           m == WM_RBUTTONUP || m == WM_RBUTTONDBLCLK || m == WM_MBUTTONDOWN || m == WM_MBUTTONUP ||
           m == WM_MOUSEWHEEL;
}

static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_KEYDOWN: case WM_SYSKEYDOWN: {   /* the host's keys; a repeat (bit 30) does nothing */
        int repeat = (lp >> 30) & 1;
        if (wp == VK_F9) {
            if (!repeat) hp_toggle();
            return 0;
        }
        if (hp_is_open()) { if (!repeat || wp == VK_UP || wp == VK_DOWN) hp_key((int)wp, 1); return 0; }
        if (repeat) break;
        if (wp == VK_F11) { toggle_fullscreen(); hm_save(); return 0; }
        if (wp == VK_F10) {
            hk_toggle_overlay();
            fprintf(stderr, "[keys] overlay %s (F10)\n", hk_overlay_on() ? "on" : "off");
            show_frame();
            return 0;
        }
        if (wp == VK_F8 && cap_enabled()) {
            cap_arm();
            fprintf(stderr, "[keys] capture armed (F8)\n");
            return 0;
        }
        if (wp == 'G' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            hk_toggle_grab();
            if (!hk_grab_on() && g_clipped) ClipCursor(NULL), g_clipped = 0;
            fprintf(stderr, "[keys] mouse grab %s (Ctrl+G)\n", hk_grab_on() ? "on" : "off");
            return 0;
        }
        break;
    }
    case WM_KEYUP: case WM_SYSKEYUP:
        if (wp == VK_F9) return 0;
        if (hp_is_open()) { hp_key((int)wp, 0); return 0; }
        break;
    case WM_CHAR: case WM_SYSCHAR:
        if (hp_is_open()) return 0;
        break;
    case WM_LBUTTONUP:               /* on release: a click on Close must not leave the button held for the gun */
        if (hp_is_open()) { hp_click((short)LOWORD(lp), (short)HIWORD(lp)); show_frame(); return 0; }
        break;
    case WM_WINDOWPOSCHANGING:       /* not the game's: it pins the client area to (0,0) */
        return DefWindowProcA(w, m, wp, lp);
    case WM_SETCURSOR:               /* the game hides it everywhere; the frame keeps its arrows */
        if (LOWORD(lp) != HTCLIENT) return DefWindowProcA(w, m, wp, lp);
        SetCursor(hp_is_open() ? LoadCursorA(NULL, IDC_ARROW) : NULL);
        return TRUE;
    case WM_PAINT: {                 /* the last frame again: after a resize, or uncovered */
        PAINTSTRUCT ps;
        BeginPaint(w, &ps);
        EndPaint(w, &ps);
        show_frame();
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_EXITSIZEMOVE:            /* the player moved or sized it: keep that */
        if (!IsIconic(w) && !IsZoomed(w) && !g_borderless) GetWindowRect(w, &g_place);
        break;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && g_clipped) ClipCursor(NULL), g_clipped = 0;
        break;
    }
    if (hp_is_open() && is_mouse_input(m)) return 0;   /* the panel's, not the game's */
    return CallWindowProcA(g_game_proc, w, m, wp, lp);
}

static void subclass(void) {
    if (g_subclassed || !g_hwnd) return;
    g_game_proc = (WNDPROC)GetWindowLongPtrA(g_hwnd, GWLP_WNDPROC);
    SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, (LONG_PTR)window_proc);
    g_subclassed = 1;
}

/* The first placement: the largest whole multiple of 640x480 that fits the
 * work area of the window's monitor (at least 1x), centred. */
static void first_place(void) {
    MONITORINFO mi = { sizeof mi };
    GetMonitorInfoA(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTOPRIMARY), &mi);
    RECT wa = mi.rcWork;
    DWORD style = (DWORD)GetWindowLongA(g_hwnd, GWL_STYLE), ex = (DWORD)GetWindowLongA(g_hwnd, GWL_EXSTYLE);
    BOOL menu = GetMenu(g_hwnd) != NULL;
    RECT r = { 0, 0, GAME_W, GAME_H };
    for (int k = 8; k >= 1; k--) {
        RECT t = { 0, 0, GAME_W * k, GAME_H * k };
        AdjustWindowRectEx(&t, style, menu, ex);
        if (k == 1 || (t.right - t.left <= wa.right - wa.left && t.bottom - t.top <= wa.bottom - wa.top)) {
            r = t;
            break;
        }
    }
    int w = r.right - r.left, h = r.bottom - r.top;
    g_place.left = wa.left + ((wa.right - wa.left) - w) / 2;
    g_place.top = wa.top + ((wa.bottom - wa.top) - h) / 2;
    if (g_place.top < wa.top) g_place.top = wa.top;
    g_place.right = g_place.left + w, g_place.bottom = g_place.top + h;
}

/* Each present: the window ours, where it belongs, the cursor kept in it. */
static void window_update(void) {
    if (!g_hwnd) return;
    subclass();
    if (g_placed && g_replace && g_borderless) {   /* a mode change moved it: full screen again */
        g_replace = 0;
        borderless_place();
    } else if (!g_placed || g_replace) {
        DWORD style = (DWORD)GetWindowLongA(g_hwnd, GWL_STYLE);
        if (!(style & WS_CAPTION))   /* a title to move it by, a frame to size it by */
            SetWindowLongA(g_hwnd, GWL_STYLE, (LONG)((style & ~WS_POPUP) | WS_OVERLAPPEDWINDOW));
        if (!g_placed) first_place();
        g_placing = 1;
        SetWindowPos(g_hwnd, HWND_NOTOPMOST, g_place.left, g_place.top, g_place.right - g_place.left,
                     g_place.bottom - g_place.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        g_placing = 0;
        if (!g_placed)
            fprintf(stderr, "[ddraw] window %ldx%ld at %ld,%ld\n", g_place.right - g_place.left,
                    g_place.bottom - g_place.top, g_place.left, g_place.top);
        g_placed = 1, g_replace = 0;
        /* The game's window shows our icon: the executable's resource 1 (assets/app.rc), not the
         * game's own. */
        HICON icon = LoadIconA(GetModuleHandleA(NULL), MAKEINTRESOURCEA(1));
        if (icon) {
            SendMessageA(g_hwnd, WM_SETICON, ICON_BIG, (LPARAM)icon);
            SendMessageA(g_hwnd, WM_SETICON, ICON_SMALL, (LPARAM)icon);
        }
        hm_apply_saved();            /* the saved settings, once the window exists and is placed */
    }
    if (hk_grab_on() && !hp_is_open() && GetForegroundWindow() == g_hwnd && !IsIconic(g_hwnd)) {
        RECT rc;
        GetClientRect(g_hwnd, &rc);
        MapWindowPoints(g_hwnd, NULL, (POINT *)&rc, 2);
        RECT now;
        if (!g_clipped || !GetClipCursor(&now) || memcmp(&now, &rc, sizeof rc)) ClipCursor(&rc), g_clipped = 1;
    } else if (g_clipped) {
        ClipCursor(NULL), g_clipped = 0;
    }
}

/* A real flip waits for the vertical blank, and the game is paced by it.
 * A frame waits for the next 60 Hz tick; a late one starts the count again
 * rather than rushing to catch up. */
static void vblank(void) {
    static LARGE_INTEGER f, next;
    LARGE_INTEGER now;
    if (!f.QuadPart) QueryPerformanceFrequency(&f), timeBeginPeriod(1);
    QueryPerformanceCounter(&now);
    LONGLONG tick = f.QuadPart / 60;
    if (next.QuadPart < now.QuadPart - tick) next.QuadPart = now.QuadPart;
    next.QuadPart += tick;
    for (;;) {
        QueryPerformanceCounter(&now);
        LONGLONG left = next.QuadPart - now.QuadPart;
        if (left <= 0) break;
        Sleep(left * 1000 / f.QuadPart > 1 ? 1 : 0);
    }
}

/* nxcore.h: the renderer's clock, the performance counter in milliseconds. */
double nx_host_ms(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER now;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart * 1000.0 / (double)f.QuadPart;
}

/* ---- IDirectDrawSurface (v1) ----------------------------------------------- */
static IDirectDrawSurfaceVtbl g_surf1;        /* the originals */
static IDirectDrawSurface *g_front1, *g_back1;
static IDirectDrawPalette *g_pal1;            /* what the game set on either */

/* One shown frame. flip: it came from the game's Flip (the N x renderer takes the frame there). */
static void present1(IDirectDrawSurface *src, int flip) {
    DDSURFACEDESC d = { sizeof d };
    if (FAILED(g_surf1.Lock(src, NULL, &d, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) return;
    if (!dib_ensure(d.dwWidth, d.dwHeight)) { g_surf1.Unlock(src, NULL); return; }
    if (d.ddpfPixelFormat.dwRGBBitCount == 8) {
        PALETTEENTRY pe[256];
        memset(pe, 0, sizeof pe);
        uint32_t lut[256];
        if (g_pal1) IDirectDrawPalette_GetEntries(g_pal1, 0, 0, 256, pe);
        for (int i = 0; i < 256; i++) lut[i] = (uint32_t)pe[i].peRed << 16 | (uint32_t)pe[i].peGreen << 8 | pe[i].peBlue;
        const uint8_t *px = (const uint8_t *)d.lpSurface;
        for (DWORD y = 0; y < d.dwHeight; y++) {
            const uint8_t *in = px + (size_t)y * d.lPitch;
            uint32_t *out = (uint32_t *)g_dib_bits + (size_t)y * g_dib_w;
            for (DWORD x = 0; x < d.dwWidth; x++) out[x] = lut[in[x]];
        }
        int w = (int)d.dwWidth, h = (int)d.dwHeight, pitch = (int)d.lPitch;
        if (flip) nx_flip(px, w, h, pitch, 8, (const uint32_t *)pe);
        framedump_frame(px, w, h, pitch, 8);
        cap_frame(px, w, h, pitch, 8, (const uint32_t *)pe);
        g_surf1.Unlock(src, NULL);
    } else {
        g_surf1.Unlock(src, NULL);
        if (flip) nx_flip(NULL, 0, 0, 0, 0, NULL);
        cap_frame(NULL, 0, 0, 0, 0, NULL);
        HDC sdc;
        if (SUCCEEDED(g_surf1.GetDC(src, &sdc))) {
            BitBlt(g_dib_dc, 0, 0, d.dwWidth, d.dwHeight, sdc, 0, 0, SRCCOPY);
            g_surf1.ReleaseDC(src, sdc);
        }
    }
    hk_fps_frame(GetTickCount());
    in_frame();                      /* THOTD_REPLAY: the clock, and this frame's events */
    LONG n = InterlockedIncrement(&g_frames);
    if (n == 1 || n % 3600 == 0) fprintf(stderr, "[ddraw] frame %ld presented in the window\n", n);
    window_update();
    show_frame();
}

static HRESULT STDMETHODCALLTYPE s1_Flip(IDirectDrawSurface *s, IDirectDrawSurface *to, DWORD flags) {
    if (s != g_front1) return g_surf1.Flip(s, to, flags);
    present1(g_back1 ? g_back1 : g_front1, 1);
    vblank();
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE s1_GetAttachedSurface(IDirectDrawSurface *s, DDSCAPS *caps,
                                                       IDirectDrawSurface **out) {
    if (s == g_front1 && g_back1 && (caps->dwCaps & (DDSCAPS_BACKBUFFER | DDSCAPS_FLIP))) {
        g_surf1.AddRef(g_back1);
        *out = g_back1;
        return DD_OK;
    }
    return g_surf1.GetAttachedSurface(s, caps, out);
}

/* Drawn straight onto the "primary" (no flip): each finished write is shown. */
static HRESULT STDMETHODCALLTYPE s1_Blt(IDirectDrawSurface *s, RECT *r, IDirectDrawSurface *src,
                                        RECT *sr, DWORD flags, DDBLTFX *fx) {
    HRESULT hr = g_surf1.Blt(s, r, src, sr, flags, fx);
    if (s == g_front1) present1(s, 0);
    return hr;
}

static HRESULT STDMETHODCALLTYPE s1_BltFast(IDirectDrawSurface *s, DWORD x, DWORD y,
                                            IDirectDrawSurface *src, RECT *sr, DWORD flags) {
    HRESULT hr = g_surf1.BltFast(s, x, y, src, sr, flags);
    if (s == g_front1) present1(s, 0);
    return hr;
}

static HRESULT STDMETHODCALLTYPE s1_Unlock(IDirectDrawSurface *s, void *p) {
    HRESULT hr = g_surf1.Unlock(s, p);
    if (s == g_front1) present1(s, 0);
    return hr;
}

static int ours1(IDirectDrawSurface *s) { return s && (s == g_front1 || s == g_back1); }

/* Kept by the host as well as passed on: the present reads it. */
static HRESULT STDMETHODCALLTYPE s1_SetPalette(IDirectDrawSurface *s, IDirectDrawPalette *pal) {
    if (!ours1(s)) return g_surf1.SetPalette(s, pal);
    if (pal) IDirectDrawPalette_AddRef(pal);
    if (g_pal1) IDirectDrawPalette_Release(g_pal1);
    g_pal1 = pal;
    g_surf1.SetPalette(s, pal);
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE s1_GetPalette(IDirectDrawSurface *s, IDirectDrawPalette **out) {
    if (!ours1(s) || !g_pal1) return g_surf1.GetPalette(s, out);
    IDirectDrawPalette_AddRef(g_pal1);
    *out = g_pal1;
    return DD_OK;
}

/* The game asks its primary what it is: it answers as one. */
static HRESULT STDMETHODCALLTYPE s1_GetCaps(IDirectDrawSurface *s, DDSCAPS *caps) {
    HRESULT hr = g_surf1.GetCaps(s, caps);
    if (SUCCEEDED(hr) && s == g_front1)
        caps->dwCaps = (caps->dwCaps & ~DDSCAPS_OFFSCREENPLAIN) | DDSCAPS_PRIMARYSURFACE | DDSCAPS_FRONTBUFFER |
                       (g_back1 ? DDSCAPS_FLIP | DDSCAPS_COMPLEX : 0);
    if (SUCCEEDED(hr) && s == g_back1)
        caps->dwCaps = (caps->dwCaps & ~DDSCAPS_OFFSCREENPLAIN) | DDSCAPS_BACKBUFFER | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    return hr;
}

static ULONG STDMETHODCALLTYPE s1_Release(IDirectDrawSurface *s) {
    IDirectDrawSurface *back = s == g_front1 ? g_back1 : NULL;
    ULONG n = g_surf1.Release(s);
    if (!n && s == g_front1) {
        g_front1 = g_back1 = NULL;
        if (back) g_surf1.Release(back);
    }
    return n;
}

/* The surface vtable, hooked on every primary the game makes: Windows'
 * colour-mitigation layer (apphelp) writes its own functions into
 * DirectDraw's vtables when objects are made, over hooks placed earlier.
 * Each hooked slot keeps, as its original, whatever was there when it was
 * not ours; the slots not hooked are taken as they are now. */
#define HOOK1(m, fn) do { if (vt->m != fn) g_surf1.m = vt->m; vt->m = fn; } while (0)
static void patch_surface1_vtbl(IDirectDrawSurface *s) {
    IDirectDrawSurfaceVtbl *vt = s->lpVtbl, keep = g_surf1;
    DWORD old;
    VirtualProtect(vt, sizeof *vt, PAGE_READWRITE, &old);
    g_surf1 = *vt;                   /* the slots not hooked, as they are now */
    g_surf1.Flip = keep.Flip, g_surf1.GetAttachedSurface = keep.GetAttachedSurface, g_surf1.Blt = keep.Blt;
    g_surf1.BltFast = keep.BltFast, g_surf1.Unlock = keep.Unlock, g_surf1.SetPalette = keep.SetPalette;
    g_surf1.GetPalette = keep.GetPalette, g_surf1.GetCaps = keep.GetCaps, g_surf1.Release = keep.Release;
    HOOK1(Flip, s1_Flip);
    HOOK1(GetAttachedSurface, s1_GetAttachedSurface);
    HOOK1(Blt, s1_Blt);
    HOOK1(BltFast, s1_BltFast);
    HOOK1(Unlock, s1_Unlock);
    HOOK1(SetPalette, s1_SetPalette);
    HOOK1(GetPalette, s1_GetPalette);
    HOOK1(GetCaps, s1_GetCaps);
    HOOK1(Release, s1_Release);
    VirtualProtect(vt, sizeof *vt, old, &old);
}

/* ---- IDirectDraw and IDirectDraw2 ---------------------------------------------
 * Each has its own vtable; the hooks go into both, the originals kept per
 * vtable. Slots from ddraw.h. */
enum { SLOT_CREATE_PALETTE = 5, SLOT_CREATE_SURFACE = 6, SLOT_ENUM_MODES = 8, SLOT_GET_MODE = 12,
       SLOT_RESTORE_MODE = 19, SLOT_COOP = 20, SLOT_SET_MODE = 21 };
#define VT(o) (*(void ***)(o))
typedef HRESULT (STDMETHODCALLTYPE *coop_t)(void *, HWND, DWORD);
typedef HRESULT (STDMETHODCALLTYPE *getmode_t)(void *, DDSURFACEDESC *);
typedef HRESULT (STDMETHODCALLTYPE *create_t)(void *, DDSURFACEDESC *, IDirectDrawSurface **, IUnknown *);
typedef HRESULT (STDMETHODCALLTYPE *palette_t)(void *, DWORD, PALETTEENTRY *, IDirectDrawPalette **, IUnknown *);
typedef HRESULT (STDMETHODCALLTYPE *qi_t)(void *, const GUID *, void **);
static struct { void **vt; qi_t qi; coop_t coop; getmode_t getmode; create_t create; palette_t palette; } g_orig[4];
static int g_norig;

static int orig_of(void *o) {
    for (int i = 0; i < g_norig; i++) if (g_orig[i].vt == VT(o)) return i;
    return -1;
}

static HRESULT STDMETHODCALLTYPE dd_SetCooperativeLevel(void *dd, HWND w, DWORD flags) {
    int i = orig_of(dd);
    if (w) g_hwnd = w;
    DWORD keep = flags & (DDSCL_FPUSETUP | DDSCL_FPUPRESERVE | DDSCL_MULTITHREADED);
    HRESULT hr = i < 0 ? DDERR_GENERIC : g_orig[i].coop(dd, w, DDSCL_NORMAL | keep);
    fprintf(stderr, "[ddraw] SetCooperativeLevel(%p, 0x%lX) -> normal (windowed): 0x%08lX\n",
            (void *)w, flags, (unsigned long)hr);
    g_replace = g_placed;            /* the game may move the window with it: put it back */
    return hr;
}

static void remember_mode(DWORD w, DWORD h, DWORD bpp) {
    fprintf(stderr, "[ddraw] SetDisplayMode(%lux%lux%lu): kept off the display (windowed)\n", w, h, bpp);
    g_mode_w = w, g_mode_h = h, g_mode_bpp = bpp;
    g_replace = g_placed;
}

static HRESULT STDMETHODCALLTYPE dd1_SetDisplayMode(void *dd, DWORD w, DWORD h, DWORD bpp) {
    (void)dd;
    remember_mode(w, h, bpp);
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd2_SetDisplayMode(void *dd, DWORD w, DWORD h, DWORD bpp, DWORD rate, DWORD flags) {
    (void)dd, (void)rate, (void)flags;
    remember_mode(w, h, bpp);
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_RestoreDisplayMode(void *dd) { (void)dd; return DD_OK; }

static void format_of(DDPIXELFORMAT *pf, DWORD bpp) {
    memset(pf, 0, sizeof *pf);
    pf->dwSize = sizeof *pf;
    pf->dwFlags = DDPF_RGB | (bpp == 8 ? DDPF_PALETTEINDEXED8 : 0);
    pf->dwRGBBitCount = bpp;
    if (bpp == 16) pf->dwRBitMask = 0xF800, pf->dwGBitMask = 0x07E0, pf->dwBBitMask = 0x001F;
    else if (bpp > 16) pf->dwRBitMask = 0xFF0000, pf->dwGBitMask = 0x00FF00, pf->dwBBitMask = 0x0000FF;
}

/* The modes a 1990s card offered. No mode is set on the display, so each is
 * honest: the game gets surfaces of that size and format. */
typedef HRESULT (WINAPI *enum_cb_t)(DDSURFACEDESC *, void *);
static HRESULT STDMETHODCALLTYPE dd_EnumDisplayModes(void *dd, DWORD flags, DDSURFACEDESC *want,
                                                     void *ctx, enum_cb_t cb) {
    static const WORD sizes[][2] = { { 320, 200 }, { 320, 240 }, { 512, 384 }, { 640, 400 },
                                     { 640, 480 }, { 800, 600 }, { 1024, 768 } };
    static const BYTE depths[] = { 8, 16, 32 };
    (void)dd, (void)flags;
    for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++)
        for (int k = 0; k < (int)sizeof depths; k++) {
            DDSURFACEDESC d = { sizeof d };
            d.dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_PITCH | DDSD_PIXELFORMAT | DDSD_REFRESHRATE;
            d.dwWidth = sizes[i][0], d.dwHeight = sizes[i][1];
            d.lPitch = (LONG)(d.dwWidth * depths[k] / 8);
            d.dwRefreshRate = 60;
            format_of(&d.ddpfPixelFormat, depths[k]);
            if (want && (((want->dwFlags & DDSD_WIDTH) && want->dwWidth != d.dwWidth) ||
                         ((want->dwFlags & DDSD_HEIGHT) && want->dwHeight != d.dwHeight) ||
                         ((want->dwFlags & DDSD_PIXELFORMAT) &&
                          want->ddpfPixelFormat.dwRGBBitCount != depths[k])))
                continue;
            if (cb(&d, ctx) == DDENUMRET_CANCEL) return DD_OK;
        }
    return DD_OK;
}

static HRESULT STDMETHODCALLTYPE dd_GetDisplayMode(void *dd, DDSURFACEDESC *d) {
    int i = orig_of(dd);
    HRESULT hr = i < 0 ? DDERR_GENERIC : g_orig[i].getmode(dd, d);
    if (SUCCEEDED(hr)) {
        d->dwWidth = g_mode_w, d->dwHeight = g_mode_h;
        d->lPitch = (LONG)(g_mode_w * (g_mode_bpp / 8));
        format_of(&d->ddpfPixelFormat, g_mode_bpp);
    }
    return hr;
}

/* An 8-bit palette for the primary: ALLOW256 and PRIMARYSURFACE are for an
 * exclusive mode; without one a palette that refuses them is made without. */
static HRESULT STDMETHODCALLTYPE dd_CreatePalette(void *dd, DWORD flags, PALETTEENTRY *pe,
                                                  IDirectDrawPalette **out, IUnknown *outer) {
    int i = orig_of(dd);
    if (i < 0) return DDERR_GENERIC;
    HRESULT hr = g_orig[i].palette(dd, flags, pe, out, outer);
    if (FAILED(hr)) hr = g_orig[i].palette(dd, flags & ~(DDPCAPS_ALLOW256 | DDPCAPS_PRIMARYSURFACE), pe, out, outer);
    return hr;
}

static HRESULT offscreen1(int i, void *dd, IDirectDrawSurface **out) {
    DDSURFACEDESC d = { sizeof d };
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.dwWidth = g_mode_w, d.dwHeight = g_mode_h;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    format_of(&d.ddpfPixelFormat, g_mode_bpp);
    return g_orig[i].create(dd, &d, out, NULL);
}

static HRESULT STDMETHODCALLTYPE dd_CreateSurface(void *dd, DDSURFACEDESC *d, IDirectDrawSurface **out,
                                                  IUnknown *outer) {
    int i = orig_of(dd);
    if (i < 0) return DDERR_GENERIC;
    if (!(d->ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE)) {
        /* No format given: the display's, which is the desktop's 32 bits, not
         * the game's 8. It gets the mode the game set, in system memory if the
         * card will not hold that format. */
        DDSURFACEDESC c = *d;
        if (!(c.dwFlags & DDSD_PIXELFORMAT)) {
            c.dwFlags |= DDSD_PIXELFORMAT;
            format_of(&c.ddpfPixelFormat, g_mode_bpp);
        }
        HRESULT hr = g_orig[i].create(dd, &c, out, outer);
        if (FAILED(hr) && !(c.ddsCaps.dwCaps & DDSCAPS_SYSTEMMEMORY)) {
            c.ddsCaps.dwCaps = (c.ddsCaps.dwCaps & ~DDSCAPS_VIDEOMEMORY) | DDSCAPS_SYSTEMMEMORY;
            hr = g_orig[i].create(dd, &c, out, outer);
        }
        if (FAILED(hr))
            fprintf(stderr, "[ddraw] surface %lux%lu caps 0x%lX: 0x%08lX\n", c.dwWidth, c.dwHeight,
                    d->ddsCaps.dwCaps, (unsigned long)hr);
        return hr;
    }
    DWORD backs = (d->dwFlags & DDSD_BACKBUFFERCOUNT) ? d->dwBackBufferCount : 0;
    HRESULT hr = offscreen1(i, dd, out);
    if (SUCCEEDED(hr)) patch_surface1_vtbl(*out);
    if (SUCCEEDED(hr) && backs) hr = offscreen1(i, dd, &g_back1);
    fprintf(stderr, "[ddraw] primary (caps 0x%lX, %lu back buffers) -> offscreen %lux%lu %lu bpp: 0x%08lX\n",
            d->ddsCaps.dwCaps, backs, g_mode_w, g_mode_h, g_mode_bpp, (unsigned long)hr);
    if (SUCCEEDED(hr)) g_front1 = *out;
    else if (*out) { IDirectDrawSurface_Release(*out); *out = NULL; }
    return hr;
}

static const GUID k_iid_dd1 = { 0x6c14db80, 0xa733, 0x11ce, { 0xa5, 0x21, 0x00, 0x20, 0xaf, 0x0b, 0xe5, 0x60 } };
static const GUID k_iid_dd2 = { 0xb3a6f3e0, 0x2b43, 0x11cf, { 0xa2, 0xde, 0x00, 0xaa, 0x00, 0xb9, 0x33, 0x56 } };
static void hook_dd_vtbl(void *obj, int v1);

/* A DirectDraw interface asked for: hooked as it is handed out (the layer
 * may have written its own functions into it on the way). */
static HRESULT STDMETHODCALLTYPE dd_QueryInterface(void *dd, const GUID *riid, void **out) {
    int i = orig_of(dd);
    HRESULT hr = i < 0 ? E_NOINTERFACE : g_orig[i].qi(dd, riid, out);
    if (SUCCEEDED(hr) && out && *out) {
        if (!memcmp(riid, &k_iid_dd1, sizeof *riid)) hook_dd_vtbl(*out, 1);
        else if (!memcmp(riid, &k_iid_dd2, sizeof *riid)) hook_dd_vtbl(*out, 0);
    }
    hook_dd_vtbl(dd, VT(dd) == g_orig[0].vt);
    return hr;
}

/* The hooks into an interface's vtable, placed again whenever this is called.
 * Windows' colour-mitigation layer (apphelp.dll, DWM8And16BitMitigation,
 * which Windows itself attaches to an exe that once asked for an 8- or
 * 16-bit mode) is DirectDrawCreate, and on each object it makes it writes
 * its own CreateSurface, GetDisplayMode, RestoreDisplayMode,
 * SetCooperativeLevel and SetDisplayMode into the shared vtable, over hooks
 * placed earlier: the game then went full screen. So every object the game
 * gets is hooked again here. A slot that is not ours is the new original
 * (the layer's function, which calls DirectDraw's own): never one of ours,
 * so the chain cannot loop. */
#define HOOK(slot, fn, field) do {                                \
        if (vt[slot] != (void *)(fn)) {                           \
            if (field) *(void **)(field) = vt[slot];              \
            vt[slot] = (void *)(fn);                              \
        }                                                         \
    } while (0)
static void hook_dd_vtbl(void *obj, int v1) {
    void **vt = VT(obj);
    int i = orig_of(obj);
    if (i < 0) {
        if (g_norig == 4) return;
        i = g_norig++;
        g_orig[i].vt = vt;
        fprintf(stderr, "[ddraw] windowed: DirectDraw%s vtable %p hooked\n", v1 ? "" : "2", (void *)vt);
    }
    DWORD old;
    VirtualProtect(vt, 32 * sizeof(void *), PAGE_READWRITE, &old);
    HOOK(0, dd_QueryInterface, &g_orig[i].qi);
    HOOK(SLOT_COOP, dd_SetCooperativeLevel, &g_orig[i].coop);
    HOOK(SLOT_SET_MODE, v1 ? (void *)dd1_SetDisplayMode : (void *)dd2_SetDisplayMode, NULL);
    HOOK(SLOT_RESTORE_MODE, dd_RestoreDisplayMode, NULL);
    HOOK(SLOT_GET_MODE, dd_GetDisplayMode, &g_orig[i].getmode);
    HOOK(SLOT_ENUM_MODES, dd_EnumDisplayModes, NULL);
    HOOK(SLOT_CREATE_SURFACE, dd_CreateSurface, &g_orig[i].create);
    HOOK(SLOT_CREATE_PALETTE, dd_CreatePalette, &g_orig[i].palette);
    VirtualProtect(vt, 32 * sizeof(void *), old, &old);
}

/* The game's DirectDraw object, as its DirectDrawCreate returns it. */
void ddw_hook_object(void *dd) { if (dd) hook_dd_vtbl(dd, 1); }

int ddw_install(void) {
    /* Through GetProcAddress, as native32 gets it for the game, so these are
     * the objects (and vtables) the game will have. */
    HMODULE dll = LoadLibraryA("ddraw.dll");
    typedef HRESULT (WINAPI *create_dd_t)(GUID *, IDirectDraw **, IUnknown *);
    create_dd_t create = dll ? (create_dd_t)GetProcAddress(dll, "DirectDrawCreate") : NULL;
    IDirectDraw *dd1 = NULL;
    if (!create || FAILED(create(NULL, &dd1, NULL))) {
        fprintf(stderr, "[ddraw] no DirectDraw to hook: full screen\n");
        return 0;
    }
    hook_dd_vtbl(dd1, 1);
    void *dd2 = NULL;
    if (SUCCEEDED(IDirectDraw_QueryInterface(dd1, &k_iid_dd2, &dd2))) IUnknown_Release((IUnknown *)dd2);
    IDirectDraw_Release(dd1);
    return g_norig >= 1;
}
