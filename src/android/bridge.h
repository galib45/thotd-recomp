#ifndef THOTD_ANDROID_BRIDGE_H
#define THOTD_ANDROID_BRIDGE_H

#include <stddef.h>

/* The link between the Compose screens (android/.../Native.kt, Host.kt) and the native side
 * (bridge.c). */

/* To the screens (org.thotdrecomp.Host), from SDL_main's thread. */
void bridge_launcher(int ready, const char *note);
void bridge_progress(double fraction, const char *line);   /* at most every 50 ms, and at 1.0 */
void bridge_import_done(int ok, const char *error);
void bridge_game_started(void);

/* The launcher's requests (Native.request): SDL_main waits for the next one. */
enum { REQ_NONE, REQ_IMPORT, REQ_PLAY, REQ_QUIT };
int bridge_wait_request(char *arg, size_t n);

#endif
