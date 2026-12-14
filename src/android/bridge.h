#ifndef THOTD_ANDROID_BRIDGE_H
#define THOTD_ANDROID_BRIDGE_H


/* The link between the Compose screens (android/.../Native.kt, Host.kt) and the native side
 * (bridge.c). */

/* To the screens (org.thotdrecomp.Host), from SDL_main's thread. */
void bridge_progress(double fraction, const char *line);   /* at most every 50 ms, and at 1.0 */
void bridge_failed(const char *message);                   /* the loading screen shows it */
void bridge_game_started(void);

#endif
