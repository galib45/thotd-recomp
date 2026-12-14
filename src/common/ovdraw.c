/*
 * ovdraw.c - the F10 overlay box and the F9 settings panel, drawn into an ARGB buffer (ovdraw.h).
 *
 * The F10 box: its lines (FPS, score, grab, window mode) in a translucent black box with rounded
 * corners, as wide as its widest line. The panel takes the box's place while it is open: a title, a
 * row for each setting (its item, "<" and ">" buttons, and a one-line description under it in a
 * smaller face), a Close button, and a line of keys. The selected row is highlighted.
 */
#include "ovdraw.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "hostmenu.h"
#include "hostpanel.h"
#include "hotkeys.h"

#define OV_PAD 16                /* margin inside the box, in pixels */
#define LINE 28                  /* the F10 box's line step, in pixels */
#define CORNER 6                 /* corner radius, in pixels */
#define BOX_ALPHA 0xC0           /* the box's opacity */

const int ov_cap[OV_F_COUNT] = { 14, 18, 11 };          /* the cap height of each face, in pixels */
static const int k_bmp[OV_F_COUNT] = { 2, 2, 1 };       /* the built-in 5x7 font's scale: its cap is 7 * scale */

/* The settings panel. Items are P_LINE tall; the description under each is P_SUB tall. Columns are
 * pixels from the box's left edge. */
#define P_LINE 36
#define P_SUB 22
#define P_GAP 10
#define P_ARROW_W 26
#define P_COL_LEFT 236           /* the "<" button */
#define P_COL_VALUE 288          /* the row's value */
#define P_COL_RIGHT 456          /* the ">" button */
#define P_CLOSE_W 120
#define P_CLOSE_H 40
#define P_HINT_H 22
#define P_ROW_TOP(i) (OV_PAD + P_LINE + (i) * (P_LINE + P_SUB + P_GAP))   /* row i's item line */
#define P_CLOSE_TOP(n) P_ROW_TOP(n)                    /* after n rows */
#define P_HINT_TOP(n) (P_CLOSE_TOP(n) + P_CLOSE_H + 12)
#define PANEL_W (2 * OV_PAD + 480)
#define PANEL_H_N(n) (P_HINT_TOP(n) + P_HINT_H + OV_PAD)
#define PANEL_H PANEL_H_N(3)                           /* the most rows (the desktop's three) */

typedef char ov_check_height[(PANEL_H == OV_TEX_H && PANEL_W <= OV_TEX_W) ? 1 : -1];

static uint32_t g_px[OV_TEX_W * OV_TEX_H];

uint32_t *ov_pixels(void) { return g_px; }

void ov_blend(int x, int y, uint32_t src) {
    if (x < 0 || y < 0 || x >= OV_TEX_W || y >= OV_TEX_H) return;
    uint32_t a = src >> 24;
    if (!a) return;
    uint32_t *dst = &g_px[(size_t)y * OV_TEX_W + x];
    uint32_t d = *dst;
    uint32_t da = d >> 24;
    uint32_t r = ((src >> 16 & 0xFF) * a + (d >> 16 & 0xFF) * (255 - a)) / 255;
    uint32_t g = ((src >> 8 & 0xFF) * a + (d >> 8 & 0xFF) * (255 - a)) / 255;
    uint32_t b = ((src & 0xFF) * a + (d & 0xFF) * (255 - a)) / 255;
    uint32_t na = a + da * (255 - a) / 255;
    *dst = na << 24 | r << 16 | g << 8 | b;
}

static void bitmap_plot(void *c, int x, int y) {
    (void)c;
    if (x >= 0 && y >= 0 && x < OV_TEX_W && y < OV_TEX_H) g_px[(size_t)y * OV_TEX_W + x] = 0xFFFFFFFFu;
}

/* Width in pixels of one line, in a face. */
static int text_width(int face, const char *s) {
    int w = ovt_width(face, s);
    if (w >= 0) return w;
    return (int)strlen(s) * 6 * k_bmp[face] - k_bmp[face];   /* the bitmap's last gap is not ink */
}

/* One line of text in a face, in a line box of line_h pixels whose top is line_top: the cap top sits
 * (line_h - cap) / 2 below line_top. */
static void text_at(int face, const char *s, int x, int line_top, int line_h) {
    if (ovt_draw(face, s, x, line_top + (line_h - ov_cap[face]) / 2)) return;
    int bcap = 7 * k_bmp[face];
    hk_text(s, x, line_top + (line_h - bcap) / 2, k_bmp[face], bitmap_plot, NULL);
}

/* The text centred in a button of width w. */
static void text_centred(int face, const char *s, int x, int w, int line_top, int line_h) {
    text_at(face, s, x + (w - text_width(face, s)) / 2, line_top, line_h);
}

/* The translucent black box with rounded corners, antialiased over one pixel at the edge. Pixels
 * outside the box are clear. Written before the text, which is drawn over it. */
static void fill_box(int w, int h) {
    for (int y = 0; y < OV_TEX_H; y++)
        for (int x = 0; x < OV_TEX_W; x++) {
            uint32_t a = 0;
            if (x < w && y < h) {
                double cx = x < CORNER ? CORNER : x >= w - CORNER ? w - CORNER : x + 0.5;
                double cy = y < CORNER ? CORNER : y >= h - CORNER ? h - CORNER : y + 0.5;
                double d = sqrt((x + 0.5 - cx) * (x + 0.5 - cx) + (y + 0.5 - cy) * (y + 0.5 - cy));
                double cover = CORNER + 0.5 - d;             /* inside the circle: 1; a pixel-wide edge */
                if (cover < 0) cover = 0;
                if (cover > 1) cover = 1;
                a = (uint32_t)(BOX_ALPHA * cover + 0.5);
            }
            g_px[(size_t)y * OV_TEX_W + x] = a << 24;       /* black, with the box's alpha */
        }
}

/* A translucent white rectangle over the box (a button's or a row's highlight). */
static void tint_rect(int x, int y, int w, int h, uint32_t argb) {
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++) ov_blend(xx, yy, argb);
}

void ov_build_overlay(int fullscreen, int *w, int *h) {
    char l[HK_OVERLAY_LINES][24];
    int n = hk_overlay_lines(l, fullscreen);
    int text_w = 0;
    for (int i = 0; i < n; i++) {
        int tw = text_width(OV_F_OVERLAY, l[i]);
        if (tw > text_w) text_w = tw;
    }
    int box_w = 2 * OV_PAD + text_w, box_h = 2 * OV_PAD + n * LINE;   /* each line has (LINE-CAP)/2 above and below */
    if (box_w > OV_TEX_W) box_w = OV_TEX_W;
    if (box_h > OV_TEX_H) box_h = OV_TEX_H;
    fill_box(box_w, box_h);
    for (int i = 0; i < n; i++) text_at(OV_F_OVERLAY, l[i], OV_PAD, OV_PAD + i * LINE, LINE);
    *w = box_w, *h = box_h;
}

void ov_build_panel(int *w, int *h) {
    int rows = hm_row_count();
    fill_box(PANEL_W, PANEL_H_N(rows));
    text_at(OV_F_ITEM, "Host settings", OV_PAD, OV_PAD, P_LINE);
    int sel = hp_selected();
    for (int i = 0; i < rows && i < 3; i++) {
        int top = P_ROW_TOP(i);
        char value[64], help[160];
        hm_row_value(i, value, sizeof value);
        hm_row_help(i, help, sizeof help);
        if (i == sel) tint_rect(OV_PAD - 6, top, PANEL_W - 2 * (OV_PAD - 6), P_LINE + P_SUB, 0x26FFFFFFu);
        tint_rect(P_COL_LEFT, top + 5, P_ARROW_W, P_LINE - 10, 0x40FFFFFFu);
        tint_rect(P_COL_RIGHT, top + 5, P_ARROW_W, P_LINE - 10, 0x40FFFFFFu);
        text_at(OV_F_ITEM, hm_row_title(i), OV_PAD, top, P_LINE);
        text_centred(OV_F_ITEM, "<", P_COL_LEFT, P_ARROW_W, top, P_LINE);
        text_centred(OV_F_ITEM, ">", P_COL_RIGHT, P_ARROW_W, top, P_LINE);
        text_at(OV_F_ITEM, value, P_COL_VALUE, top, P_LINE);
        text_at(OV_F_SMALL, help, OV_PAD, top + P_LINE, P_SUB);
    }
    tint_rect(OV_PAD, P_CLOSE_TOP(rows), P_CLOSE_W, P_CLOSE_H, sel == rows ? 0x66FFFFFFu : 0x40FFFFFFu);
    text_centred(OV_F_ITEM, "Close", OV_PAD, P_CLOSE_W, P_CLOSE_TOP(rows), P_CLOSE_H);
    text_at(OV_F_SMALL, "Escape or F9 closes   Up/Down choose   Left/Right change", OV_PAD, P_HINT_TOP(rows), P_HINT_H);
    *w = PANEL_W, *h = PANEL_H_N(rows);
}

/* What a window pixel is over in the panel: a row (and its part), or the Close button (row == the
 * number of rows). Returns 0 outside the panel and its controls. */
int hp_hit(int x, int y, int *row, int *part) {
    int bx = x - OV_X, by = y - OV_Y;
    int rows = hm_row_count();
    if (bx < 0 || by < 0 || bx >= PANEL_W || by >= PANEL_H_N(rows)) return 0;
    if (bx >= OV_PAD && bx < OV_PAD + P_CLOSE_W && by >= P_CLOSE_TOP(rows) && by < P_CLOSE_TOP(rows) + P_CLOSE_H) {
        *row = rows;
        *part = HP_HIT_LABEL;
        return 1;
    }
    for (int i = 0; i < rows && i < 3; i++) {
        int top = P_ROW_TOP(i);
        if (by < top || by >= top + P_LINE + P_SUB) continue;
        *row = i;
        *part = HP_HIT_LABEL;
        if (by < top + P_LINE) {                  /* the item line: its arrows */
            if (bx >= P_COL_LEFT && bx < P_COL_LEFT + P_ARROW_W) *part = HP_HIT_LEFT;
            else if (bx >= P_COL_RIGHT && bx < P_COL_RIGHT + P_ARROW_W) *part = HP_HIT_RIGHT;
        }
        return 1;
    }
    return 0;
}
