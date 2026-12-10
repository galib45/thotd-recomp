/*
 * hotkeys.c (linux) - the host keys on the Linux host (src/common/hotkeys.h).
 *
 * The keys come through pcrecomp's hle_screen_key_hook, before the screen layer
 * sees them, so F11 here is the host's, not the screen layer's. The overlay is drawn
 * in the frame hook: pcrecomp presents the game's 8-bit primary surface, and the hook
 * runs on each presented frame before the picture is scaled. The overlay's pixels
 * are written into that surface, so the frame hook keeps what was under them:
 * before the next frame's overlay it puts back the pixels it covered, unless the game
 * has drawn over them since (the pixels then no longer match what the overlay wrote).
 */
#include "hotkeys.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <string.h>

#include "win32hle.h"

#define BOX_X HK_BOX_X
#define BOX_Y HK_BOX_Y
#define BOX_W HK_BOX_W
#define BOX_H HK_BOX_H
#define OV_SCALE HK_OVERLAY_SCALE

static uint8_t g_under[BOX_W * BOX_H], g_drawn[BOX_W * BOX_H];
static int g_saved;
static uint8_t g_black, g_white;
static int g_grab_key_down;    /* the G of a Ctrl+G is down: its release is ours too */

/* ---- keys -------------------------------------------------------------------- */

static void apply_grab(void) {
    hle_screen_confine(hk_grab_on() ? 1 : 0);
    fprintf(stderr, "[keys] mouse grab %s (Ctrl+G)\n", hk_grab_on() ? "on" : "off");
}

static int key_hook(int sc, int down) {
    int ctrl = (SDL_GetModState() & KMOD_CTRL) != 0;
    if (sc == SDL_SCANCODE_F11) {
        if (down) {
            int bars = 0, fs = 0;
            hle_screen_settings(&bars, &fs);
            hle_screen_fullscreen(!fs);
        }
        return 1;
    }
    if (sc == SDL_SCANCODE_F10) {
        if (down) {
            hk_toggle_overlay();
            fprintf(stderr, "[keys] overlay %s (F10)\n", hk_overlay_on() ? "on" : "off");
        }
        return 1;
    }
    if (sc == SDL_SCANCODE_G) {
        if (down && ctrl) {
            g_grab_key_down = 1;
            hk_toggle_grab();
            apply_grab();
            return 1;
        }
        if (!down && g_grab_key_down) {
            g_grab_key_down = 0;
            return 1;
        }
    }
    return 0;
}

/* ---- the overlay ---------------------------------------------------------------- */

typedef struct {
    uint8_t *p;
    int pitch, w, h;
    uint8_t colour;
} draw_t;

static int in_box(int x, int y) {
    return x >= BOX_X && x < BOX_X + BOX_W && y >= BOX_Y && y < BOX_Y + BOX_H;
}

static void plot_text(void *c, int x, int y) {
    draw_t *d = c;
    if (x >= 0 && y >= 0 && x < d->w && y < d->h && in_box(x, y)) d->p[(size_t)y * d->pitch + x] = d->colour;
}

/* The palette's brightest and darkest entries, for the text and the box. */
static void pick_colours(const uint32_t *pal) {
    if (!pal) return;
    int bright = -1, dark = 1 << 30;
    for (int i = 0; i < 256; i++) {
        uint32_t e = pal[i];
        int v = (e & 0xFF) + ((e >> 8) & 0xFF) + ((e >> 16) & 0xFF);
        if (v > bright) bright = v, g_white = (uint8_t)i;
        if (v < dark) dark = v, g_black = (uint8_t)i;
    }
}

static void restore_under(uint8_t *p, int pitch, int w, int h) {
    if (!g_saved) return;
    for (int y = BOX_Y; y < BOX_Y + BOX_H && y < h; y++)
        for (int x = BOX_X; x < BOX_X + BOX_W && x < w; x++) {
            uint8_t *c = &p[(size_t)y * pitch + x];
            int i = (y - BOX_Y) * BOX_W + (x - BOX_X);
            if (*c == g_drawn[i]) *c = g_under[i];   /* still ours: the game did not draw here */
        }
    g_saved = 0;
}

static void frame_hook(const uint8_t *px, int w, int h, int pitch, int bpp) {
    hk_fps_frame(SDL_GetTicks());
    if (bpp != 8) return;                            /* the game's mode: 8 bits; others are not drawn on */
    uint8_t *p = (uint8_t *)px;
    restore_under(p, pitch, w, h);
    if (!hk_overlay_on()) return;

    const uint32_t *pal = NULL;
    const uint8_t *shown = NULL;
    int fw, fh, fp, fb;
    unsigned seq = 0;
    if (hle_dd_frame(&shown, &fw, &fh, &fp, &fb, &pal, &seq)) pick_colours(pal);

    for (int y = BOX_Y; y < BOX_Y + BOX_H && y < h; y++)
        for (int x = BOX_X; x < BOX_X + BOX_W && x < w; x++) {
            uint8_t *c = &p[(size_t)y * pitch + x];
            g_under[(y - BOX_Y) * BOX_W + (x - BOX_X)] = *c;
            *c = g_black;
        }

    char lines[HK_OVERLAY_LINES][24];
    int fs = 0, bars = 0;
    hle_screen_settings(&bars, &fs);
    int n = hk_overlay_lines(lines, fs);
    for (int i = 0; i < n; i++) {
        draw_t d = { p, pitch, w, h, g_white };
        hk_text(lines[i], BOX_X + 4, BOX_Y + 4 + i * HK_LINE_H(OV_SCALE), OV_SCALE, plot_text, &d);
    }

    for (int y = BOX_Y; y < BOX_Y + BOX_H && y < h; y++)
        for (int x = BOX_X; x < BOX_X + BOX_W && x < w; x++)
            g_drawn[(y - BOX_Y) * BOX_W + (x - BOX_X)] = p[(size_t)y * pitch + x];
    g_saved = 1;
}

/* Called once, before the window opens. */
void hk_linux_install(void) {
    hle_screen_key_hook = key_hook;
    hle_screen_frame_hook = frame_hook;
    fprintf(stderr, "[keys] F11 fullscreen, F10 overlay (FPS), Ctrl+G mouse grab\n");
}
