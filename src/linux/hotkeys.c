/*
 * hotkeys.c (linux) - the host keys on the Linux host (src/common/hotkeys.h).
 *
 * The keys come through pcrecomp's hle_screen_key_hook, before the screen layer sees
 * them, so F11 here is the host's, not the screen layer's. The F10 overlay is drawn by
 * overlay.c, which wraps SDL_RenderPresent; this file only keeps the overlay's state,
 * counts the frames for the FPS, and answers the keys.
 */
#include "hotkeys.h"

#include <SDL2/SDL.h>
#include <stdio.h>

#include "win32hle.h"
#include "hostmenu.h"
#include "hostpanel.h"
#ifdef __ANDROID__
#include "controls.h"
#endif

static int g_grab_key_down;    /* the G of a Ctrl+G is down: its release is ours too */

static void apply_grab(void) {
    hle_screen_confine(hk_grab_on() ? 1 : 0);
    fprintf(stderr, "[keys] mouse grab %s (Ctrl+G)\n", hk_grab_on() ? "on" : "off");
}

static int key_hook(int sc, int down) {
    int ctrl = (SDL_GetModState() & KMOD_CTRL) != 0;
    if (sc == SDL_SCANCODE_F9) {                    /* F9: the settings panel */
        if (down) hp_toggle();
        return 1;
    }
    if (sc == SDL_SCANCODE_F11) {
        if (down) {
            int bars = 0, fs = 0;
            hle_screen_settings(&bars, &fs);
            hle_screen_fullscreen(!fs);
            hm_save();                      /* the saved window mode follows F11 */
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

/* Once per presented frame: the FPS count. */
static void frame_hook(const uint8_t *px, int w, int h, int pitch, int bpp) {
    (void)px, (void)w, (void)h, (void)pitch, (void)bpp;
    hk_fps_frame(SDL_GetTicks());
}

/* Called once, before the window opens. */
void hk_linux_install(void) {
    hle_screen_key_hook = key_hook;
    hle_screen_frame_hook = frame_hook;
    hm_load();                                     /* the saved settings, applied at the first present */
    hp_install();                                  /* the event filter: the F9 panel takes the game's input while open */
#ifdef __ANDROID__
    controls_install();                            /* after hp_install: its filter chains the panel's (src/android/controls.c) */
#endif
    fprintf(stderr, "[keys] F11 fullscreen, F10 overlay (FPS), F9 host settings panel, Ctrl+G mouse grab\n");
}
