/*
 * portal.h - the desktop's file and folder chooser, through xdg-desktop-portal.
 *
 * Linux only (portal.c). The portal picks the desktop's own dialog (GTK, GNOME,
 * KDE, ...) and returns the chosen path to us over D-Bus.
 */
#ifndef THOTD_PORTAL_H
#define THOTD_PORTAL_H

#include <stddef.h>

typedef enum { PORTAL_OPEN_FILE, PORTAL_OPEN_FOLDER } portal_kind;

/* The desktop's light/dark setting: 1 dark, 0 light, -1 no preference or the portal is not
 * reachable. Asks the portal's Settings interface, so it works on any desktop that has one. */
int portal_color_scheme(void);

/* Opens the chooser and waits for the answer. Returns:
 *    1  a path was chosen (local path, in out)
 *    0  the user cancelled
 *   -1  the portal could not be used; err says why (the caller falls back)
 * filter_name and filter_ext (e.g. "CD image (.cue)", "cue") limit a file chooser to
 * one extension; both NULL means any file. Folders ignore the filter. */
int portal_choose(portal_kind kind, const char *title, const char *filter_name, const char *filter_ext,
                  char *out, size_t cap, char *err, size_t errn);

#endif
