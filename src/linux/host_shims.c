/*
 * host_shims.c - win32hle imports that pcrecomp's own modules do not implement,
 * and the one place they are registered.
 *
 * ORDER RULE (the only place it is written down): win32hle resolves an import name
 * to the FIRST shim registered under it. recomp_host_init() registers pcrecomp's
 * WINMM, USER32, etc. stubs, so every shim here must be registered before it.
 * Call linux_register_shims() before recomp_host_init(). pcrecomp itself is never
 * changed; these entries shadow its stubs instead.
 */
#include <stdint.h>

#include "win32hle.h"

extern const win32hle_shim music_shims[];   /* music.c: aux devices, mciSendStringA (CD audio) */

/* BOOL GetClipCursor(LPRECT): the cursor is never clipped on Linux (SDL holds the
 * mouse in the picture instead, see hle_screen_confine), so the clip rectangle is
 * the whole guest screen: the mode the game set with SetDisplayMode (hle_dd_mode),
 * in the same coordinates GetCursorPos uses. ClipCursor stays pcrecomp's no-op. */
static void h_GetClipCursor(void) {
    if (A32(0)) {
        int w, h, bpp;
        hle_dd_mode(&w, &h, &bpp);
        MEM32(A32(0))      = 0;
        MEM32(A32(0) + 4)  = 0;
        MEM32(A32(0) + 8)  = (uint32_t)w;
        MEM32(A32(0) + 12) = (uint32_t)h;
    }
    RET(1, 1);
}

static const win32hle_shim host_shims[] = {
    { "GetClipCursor", h_GetClipCursor },
    { NULL, NULL }
};

void linux_register_shims(void) {
    win32hle_register(music_shims);   /* mciSendStringA etc. must shadow WINMM's stubs */
    win32hle_register(host_shims);
}
