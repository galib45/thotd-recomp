#ifndef THOTD_ANDROID_IMPORT_H
#define THOTD_ANDROID_IMPORT_H

#include <stddef.h>

/* The game from the player's own disc image (import.c), as the desktop launcher does it: the data
 * track's files and the CD audio tracks to <internal>/game (and its Music/). The cue sheet is the
 * app's copy, written by ThotdActivity.kt. Progress goes to the launcher (bridge_progress).
 * 0, or -1 with err set. */
int import_disc(const char *internal, const char *cue, char *err, size_t errn);

/* 1 when a finished import is in <internal>/game. */
int import_done(const char *internal);

#endif
