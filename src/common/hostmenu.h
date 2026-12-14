/*
 * hostmenu.h - the host's settings (window mode, native scale, filter), shown and changed by the F9
 * panel (hostpanel.h, drawn by src/common/ovdraw.c) and saved to settings.conf in the user's config
 * folder. Each host implements them with its own window and scaling:
 *   Linux, Android  src/linux/hostmenu.c ($XDG_CONFIG_HOME/thotd-recomp/settings.conf)
 *   Windows         src/windows/hostmenu.c (%APPDATA%\thotd-recomp\settings.conf)
 */
#ifndef THOTD_HOSTMENU_H
#define THOTD_HOSTMENU_H

#include <stddef.h>

int hm_row_count(void);
const char *hm_row_title(int row);
void hm_row_value(int row, char *out, size_t n);
void hm_row_help(int row, char *out, size_t n);          /* one line: what the current option does */
void hm_step(int row, int dir);                          /* dir -1 or +1; saves the settings */
void hm_load(void);                                      /* start-up: read the saved settings */
void hm_apply_saved(void);                               /* once, at the first present: apply them */
void hm_save(void);                                      /* after a change made outside the panel (F11) */

#endif
