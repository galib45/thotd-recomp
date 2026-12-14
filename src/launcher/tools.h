/*
 * tools.h - the build tools the launcher needs on this machine, and whether each is found.
 *
 * Linux host:   uv, cmake, ninja, a C compiler (clang or gcc), the Android SDK, a JDK 17+.
 * Windows host: uv, cmake, ninja, MSVC (Visual Studio's C++ tools), WSL and its tools,
 *               the Android SDK, a JDK 17+.
 * Each entry has the version the tool reports, or the instructions to install it.
 */
#ifndef THOTD_LAUNCHER_TOOLS_H
#define THOTD_LAUNCHER_TOOLS_H

#include <stddef.h>

#define TOOL_NAME_MAX 40
#define TOOL_VERSION_MAX 200
#define TOOL_HINT_MAX 480
#define TOOLS_MAX 12

typedef struct {
    char name[TOOL_NAME_MAX];
    int found;                          /* 1 found, 0 not found */
    char version[TOOL_VERSION_MAX];     /* what the tool reports when found (its first line) */
    char hint[TOOL_HINT_MAX];           /* how to install it, when not found */
} tool_info;

/* Looks for every tool on this host. android_sdk and java are the folders the settings name (may
 * be empty). Returns how many entries were written to out (at most max). */
int tools_check(tool_info *out, int max, const char *android_sdk, const char *java);

/* Runs tools_check on a thread, so the window can open first. Call once, before tools_poll. */
void tools_start_check(const char *android_sdk, const char *java);

/* 1 once the check has finished: copies its entries to out and sets *n. 0 until then. */
int tools_poll(tool_info *out, int max, int *n);

/* 1 when the named entry was found (names as tools_check writes them). */
int tools_has(const tool_info *t, int n, const char *name);

/* Windows: the vcvarsall.bat of the newest Visual Studio with the C++ x86 and x64 tools, or 0.
 * Linux: always 0. */
int tools_msvc_vcvars(char *out, size_t n);

#endif
