/*
 * ovtext.c (windows) - the overlay's and the panel's text through GDI (src/common/ovdraw.h's ovt_*).
 *
 * The font is the system's message font (Segoe UI on current Windows), read from the desktop's
 * settings, so nothing is bundled and no file name is written in the code. Each face's size is
 * measured: the size whose capital H has the cap height the layout assumes. Text is drawn white on
 * black, grey-scale antialiased (no ClearType: its colour fringes would show on the translucent
 * box), into a scratch bitmap whose brightness is the coverage, then blended into the overlay's buffer.
 *   THOTD_OVERLAY_FONT=<face name>  use this installed font instead (for example "Arial").
 *   THOTD_OVERLAY_FONT=bitmap       use the built-in 5x7 font.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ovdraw.h"

static HDC g_dc;                          /* measures and draws: the scratch bitmap is selected in it */
static HFONT g_font[OV_F_COUNT];
static int g_ascent[OV_F_COUNT];
static int g_tried[OV_F_COUNT];
static HBITMAP g_bmp;
static uint32_t *g_bits;
static int g_bw, g_bh;

static int face_name(char *out, size_t n) {
    const char *env = getenv("THOTD_OVERLAY_FONT");
    if (env && !strcmp(env, "bitmap")) return 0;
    if (env && *env) { snprintf(out, n, "%s", env); return 1; }
    NONCLIENTMETRICSA m;
    memset(&m, 0, sizeof m);
    m.cbSize = sizeof m;
    if (!SystemParametersInfoA(SPI_GETNONCLIENTMETRICS, sizeof m, &m, 0) || !m.lfMessageFont.lfFaceName[0]) return 0;
    snprintf(out, n, "%s", m.lfMessageFont.lfFaceName);
    return 1;
}

static HFONT make_font(const char *name, int px) {
    return CreateFontA(-px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                       CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, name);
}

/* The font of one face, or NULL for the bitmap font. Loaded on first use. */
static HFONT face_font(int face) {
    if (g_tried[face]) return g_font[face];
    g_tried[face] = 1;
    char name[LF_FACESIZE];
    if (!face_name(name, sizeof name)) return NULL;
    if (!g_dc) g_dc = CreateCompatibleDC(NULL);
    if (!g_dc) return NULL;
    static const MAT2 ident = { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } };
    int best = 0, best_err = 1 << 30;
    for (int px = 8; px <= 48; px++) {          /* the em size whose H is the cap height */
        HFONT f = make_font(name, px);
        if (!f) continue;
        HGDIOBJ old = SelectObject(g_dc, f);
        GLYPHMETRICS gm;
        if (GetGlyphOutlineA(g_dc, 'H', GGO_METRICS, &gm, 0, NULL, &ident) != GDI_ERROR) {
            int err = abs((int)gm.gmBlackBoxY - ov_cap[face]);
            if (err < best_err) best_err = err, best = px;
        }
        SelectObject(g_dc, old);
        DeleteObject(f);
    }
    if (!best) { fprintf(stderr, "[overlay] cannot measure the font \"%s\": the bitmap font\n", name); return NULL; }
    g_font[face] = make_font(name, best);
    TEXTMETRICA tm;
    HGDIOBJ old = SelectObject(g_dc, g_font[face]);
    GetTextMetricsA(g_dc, &tm);
    SelectObject(g_dc, old);
    g_ascent[face] = tm.tmAscent;
    fprintf(stderr, "[overlay] font \"%s\", cap %d (%d px)\n", name, ov_cap[face], best);
    return g_font[face];
}

/* The scratch bitmap, at least w x h. */
static int scratch(int w, int h) {
    if (g_bmp && w <= g_bw && h <= g_bh) return 1;
    if (g_bmp) DeleteObject(g_bmp), g_bmp = NULL;
    if (w < 512) w = 512;
    if (h < 64) h = 64;
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w, bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1, bi.bmiHeader.biBitCount = 32, bi.bmiHeader.biCompression = BI_RGB;
    g_bmp = CreateDIBSection(g_dc, &bi, DIB_RGB_COLORS, (void **)&g_bits, NULL, 0);
    if (!g_bmp) return 0;
    g_bw = w, g_bh = h;
    return 1;
}

int ovt_width(int face, const char *s) {
    HFONT f = face_font(face);
    if (!f) return -1;
    HGDIOBJ old = SelectObject(g_dc, f);
    SIZE sz = { 0, 0 };
    GetTextExtentPoint32A(g_dc, s, (int)strlen(s), &sz);
    SelectObject(g_dc, old);
    return sz.cx;
}

int ovt_draw(int face, const char *s, int x, int cap_top) {
    HFONT f = face_font(face);
    if (!f) return 0;
    int len = (int)strlen(s);
    HGDIOBJ oldf = SelectObject(g_dc, f);
    SIZE sz = { 0, 0 };
    GetTextExtentPoint32A(g_dc, s, len, &sz);
    int w = sz.cx + 4, h = sz.cy + 2;               /* a little room for overhangs */
    if (w > 4 && scratch(w, h)) {
        HGDIOBJ oldb = SelectObject(g_dc, g_bmp);
        RECT r = { 0, 0, w, h };
        FillRect(g_dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
        SetBkMode(g_dc, TRANSPARENT);
        SetTextColor(g_dc, RGB(255, 255, 255));
        SetTextAlign(g_dc, TA_TOP | TA_LEFT);
        TextOutA(g_dc, 0, 0, s, len);
        GdiFlush();
        int y0 = cap_top + ov_cap[face] - g_ascent[face];   /* the baseline is the cap height below the cap top */
        for (int yy = 0; yy < h; yy++) {
            const uint32_t *row = g_bits + (size_t)yy * g_bw;
            for (int xx = 0; xx < w; xx++) {
                uint32_t c = row[xx] >> 8 & 0xFF;          /* grey: any channel is the coverage */
                if (c) ov_blend(x + xx, y0 + yy, c << 24 | 0xFFFFFFu);
            }
        }
        SelectObject(g_dc, oldb);
    }
    SelectObject(g_dc, oldf);
    return 1;
}
