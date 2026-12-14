#ifndef THOTD_ANDROID_BUNDLE_H
#define THOTD_ANDROID_BUNDLE_H

#include <stddef.h>

/* The game data packed in the APK (bundle.c): unpacked into <internal>/game on the first start
 * and after an update that changes it; its progress goes to the launcher (bridge_progress).
 * Returns 1 with game_dir set when the data is ready there, 0 when the APK carries no data,
 * -1 with err set when the unpack failed. */
int bundle_prepare(const char *internal, char *game_dir, size_t n,
                   char *err, size_t errn);

#endif
