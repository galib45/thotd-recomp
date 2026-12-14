/*
 * hotkeys.c - the host keys' state, the FPS count and the overlay's font (hotkeys.h).
 */
#include "hotkeys.h"

#include <stdio.h>
#include <string.h>

#include "recomp_types.h"           /* MEM32: the game's memory, on either runtime */

/* The players' scores: the per-player records at 0xD9F058 + p * 0xCC hold the score at +0xC. The
 * arcade ranking compares it (0x4B4C0C) and game over copies it into the high-score entries
 * (0x44D119: 0xD9F064 to 0xC72380, 0xD9F130 to 0xC7239C). This disc build's addresses. */
#define VA_SCORE_P1 0xD9F064u
#define VA_SCORE_STRIDE 0xCCu

int hk_score(int player) {
    int32_t s = (int32_t)MEM32(VA_SCORE_P1 + (uint32_t)player * VA_SCORE_STRIDE);
    return s < 0 ? 0 : s;
}

static int g_overlay_on, g_grab_on = 1;
static uint32_t g_window_start, g_window_frames;
static float g_fps;

int hk_overlay_on(void) { return g_overlay_on; }
int hk_toggle_overlay(void) { return g_overlay_on = !g_overlay_on; }
int hk_grab_on(void) { return g_grab_on; }
int hk_toggle_grab(void) { return g_grab_on = !g_grab_on; }

/* The FPS is the frames counted over the last full second, updated once a second. */
void hk_fps_frame(uint32_t now_ms) {
    if (!g_window_start) g_window_start = now_ms;
    g_window_frames++;
    if (now_ms - g_window_start >= 1000) {
        g_fps = (float)g_window_frames * 1000.0f / (float)(now_ms - g_window_start);
        g_window_start = now_ms;
        g_window_frames = 0;
    }
}

float hk_fps(void) { return g_fps; }

int hk_overlay_lines(char lines[HK_OVERLAY_LINES][24], int fullscreen) {
    int p2 = hk_score(1);
    snprintf(lines[0], 24, "FPS %.1f", g_fps);
    if (p2) snprintf(lines[1], 24, "SCORE %d  %d", hk_score(0), p2);
    else snprintf(lines[1], 24, "SCORE %d", hk_score(0));
    snprintf(lines[2], 24, g_grab_on ? "GRAB ON" : "GRAB OFF");
    snprintf(lines[3], 24, fullscreen ? "FULLSCREEN" : "WINDOWED");
    return HK_OVERLAY_LINES;
}

/* 5x7 glyphs: seven rows, the top row first, five bits each (bit 4 is the left column). */
static const uint8_t g_space[7] = { 0, 0, 0, 0, 0, 0, 0 };
static const uint8_t g_dot[7] = { 0, 0, 0, 0, 0, 0x0C, 0x0C };
static const uint8_t g_digits[10][7] = {
    { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E }, { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E },
    { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F }, { 0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E },
    { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 }, { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E },
    { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E }, { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 },
    { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E }, { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C },
};
/* letters in the order of g_letters */
static const char g_letters[] = "ABCDEFGILNOPRSUW";
static const uint8_t g_alpha[16][7] = {
    { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 },  /* A */
    { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E },  /* B */
    { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E },  /* C */
    { 0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C },  /* D */
    { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F },  /* E */
    { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 },  /* F */
    { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F },  /* G */
    { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E },  /* I */
    { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F },  /* L */
    { 0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11 },  /* N */
    { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E },  /* O */
    { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 },  /* P */
    { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 },  /* R */
    { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E },  /* S */
    { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E },  /* U */
    { 0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A },  /* W */
};

static const uint8_t *glyph(char c) {
    if (c >= '0' && c <= '9') return g_digits[c - '0'];
    if (c == '.') return g_dot;
    for (int i = 0; g_letters[i]; i++)
        if (g_letters[i] == c) return g_alpha[i];
    return g_space;
}

int hk_text(const char *s, int x, int y, int scale, void (*plot)(void *ctx, int x, int y), void *ctx) {
    int x0 = x;
    for (const char *p = s; *p; p++) {
        char c = *p >= 'a' && *p <= 'z' ? *p - 32 : *p;
        const uint8_t *g = glyph(c);
        for (int row = 0; row < 7; row++)
            for (int col = 0; col < 5; col++)
                if (g[row] >> (4 - col) & 1)
                    for (int dy = 0; dy < scale; dy++)
                        for (int dx = 0; dx < scale; dx++)
                            plot(ctx, x + col * scale + dx, y + row * scale + dy);
        x += 6 * scale;
    }
    return x - x0;
}
