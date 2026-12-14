/*
 * config.h - the launcher's remembered settings: the .cue file, the game folder, the target
 * platform, the Android SDK and JDK paths, and whether the generated code is optimised. Kept in a
 * small key=value file:
 *   Linux    $XDG_CONFIG_HOME/thotd-recomp/launcher.conf (or ~/.config/...)
 *   Windows  %APPDATA%\thotd-recomp\launcher.conf
 */
#ifndef THOTD_LAUNCHER_CONFIG_H
#define THOTD_LAUNCHER_CONFIG_H

#include <stddef.h>

typedef struct {
    char cue[1024];            /* the disc image's .cue file, as last chosen */
    char game[1024];           /* the game folder (holds thotd.exe once extracted) */
    char target[32];           /* "linux", "windows", "wsl" or "android" */
    char android_sdk[1024];    /* the Android SDK folder (empty: ANDROID_HOME) */
    char java[1024];           /* a JDK 17+ folder (empty: JAVA_HOME, or the PATH's java) */
    int gen_opt;               /* 1: the generated code is optimised (PCRECOMP_GEN_OPT; the default) */
} launcher_cfg_t;

/* Fills c with the defaults, then with what the file says. A missing file keeps the defaults. */
void cfg_load(launcher_cfg_t *c, const char *default_game);

/* Writes the file (creating its folder). Returns 0 on success. */
int cfg_save(const launcher_cfg_t *c);

#endif
