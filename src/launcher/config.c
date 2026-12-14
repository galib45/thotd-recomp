/*
 * config.c - the launcher's remembered settings (config.h).
 */
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#define SEP "\\"
#else
#include <unistd.h>
#define MKDIR(p) mkdir((p), 0755)
#define SEP "/"
#endif

/* The folder and file. Returns 0 when the location cannot be found (no APPDATA, no HOME). */
static int cfg_file(char *out, size_t n) {
#if defined(_WIN32)
    const char *base = getenv("APPDATA");
    if (!base || !*base) return 0;
    snprintf(out, n, "%s" SEP "thotd-recomp" SEP "launcher.conf", base);
#else
    const char *xdg = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    char base[900];
    if (xdg && *xdg) snprintf(base, sizeof base, "%s", xdg);
    else if (home && *home) snprintf(base, sizeof base, "%s/.config", home);
    else return 0;
    snprintf(out, n, "%s/thotd-recomp/launcher.conf", base);
#endif
    return 1;
}

/* Makes the parent folders of `file`, outermost first (mkdir -p; existing folders are fine). */
static void make_parents(const char *file) {
    char dir[1100];
    snprintf(dir, sizeof dir, "%s", file);
    for (char *p = dir + 1; *p; p++) {
        if (*p != '/' && *p != '\\') continue;
        char keep = *p;
        *p = '\0';
        MKDIR(dir);
        *p = keep;
    }
}

static void set(char *dst, size_t n, const char *v) {
    snprintf(dst, n, "%s", v);
}

void cfg_load(launcher_cfg_t *c, const char *default_game) {
    memset(c, 0, sizeof *c);
    set(c->target, sizeof c->target, "linux");
    set(c->game, sizeof c->game, default_game);
    c->gen_opt = 1;

    char path[1100];
    if (!cfg_file(path, sizeof path)) return;
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[2200];
    while (fgets(line, sizeof line, f)) {
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *key = line, *val = eq + 1;
        if (!strcmp(key, "cue")) set(c->cue, sizeof c->cue, val);
        else if (!strcmp(key, "game") && *val) set(c->game, sizeof c->game, val);
        else if (!strcmp(key, "target")) set(c->target, sizeof c->target, val);
        else if (!strcmp(key, "android_sdk")) set(c->android_sdk, sizeof c->android_sdk, val);
        else if (!strcmp(key, "java")) set(c->java, sizeof c->java, val);
        else if (!strcmp(key, "gen_opt")) c->gen_opt = strcmp(val, "0") != 0;
    }
    fclose(f);
}

int cfg_save(const launcher_cfg_t *c) {
    char path[1100];
    if (!cfg_file(path, sizeof path)) return 1;
    make_parents(path);
    FILE *f = fopen(path, "w");
    if (!f) return 1;
    fprintf(f, "cue=%s\n", c->cue);
    fprintf(f, "game=%s\n", c->game);
    fprintf(f, "target=%s\n", c->target);
    fprintf(f, "android_sdk=%s\n", c->android_sdk);
    fprintf(f, "java=%s\n", c->java);
    fprintf(f, "gen_opt=%d\n", c->gen_opt ? 1 : 0);
    return fclose(f) == 0 ? 0 : 1;
}
