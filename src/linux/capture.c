/*
 * capture.c (linux) - the Linux and Android glue of the writers' interception (src/common/capcore.c).
 *
 * The five writers are wrapped at link time (CMakeLists.txt, -Wl,--wrap=sub_...). Every call to
 * them comes from another translation unit (recomp_0024.c, the dispatch tables), so every call
 * reaches the wrapper. A capture is armed by SIGUSR1 and finished at the next shown frame.
 */
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "capcore.h"
#include "win32hle.h"

static void on_usr1(int sig) { (void)sig; cap_arm(); }

static void (*g_prev_frame_hook)(const uint8_t *px, int w, int h, int pitch, int bpp);

static void frame_hook(const uint8_t *px, int w, int h, int pitch, int bpp) {
    if (g_prev_frame_hook) g_prev_frame_hook(px, w, h, pitch, bpp);
    const uint8_t *fpx; int fw, fh, fpitch, fbpp; const uint32_t *pal = NULL;
    if (!hle_dd_frame(&fpx, &fw, &fh, &fpitch, &fbpp, &pal, NULL)) pal = NULL;
    cap_frame(px, w, h, pitch, bpp, pal);
}

void capture_install(void) {
    if (!cap_enabled()) return;
    signal(SIGUSR1, on_usr1);
    g_prev_frame_hook = hle_screen_frame_hook;
    hle_screen_frame_hook = frame_hook;
    fprintf(stderr, "[capture] armed by SIGUSR1; output in %s\n", getenv("THOTD_CAPDIR"));
}

#define WRAP(i, name)             \
    void __real_##name(void);     \
    void __wrap_##name(void) { cap_writer(i, __real_##name); }
WRAP(0, sub_0058830D)
WRAP(1, sub_005894EC)
WRAP(2, sub_00589E40)
WRAP(3, sub_0058AB88)
WRAP(4, sub_0058B5AC)
