/*
 * pipeline.h - the launcher's work: the recompile steps, the game launch and its stop.
 *
 * One job runs at a time, on a worker thread, so the window keeps drawing.
 * A job writes to a log (every line it prints, in order) and to a status line
 * the status bar shows. The GUI reads both; the worker writes both.
 */
#ifndef THOTD_PIPELINE_H
#define THOTD_PIPELINE_H

#include <stddef.h>

/* The platform a build is for. The host is the system the launcher runs on: a Linux host builds
 * for Linux and Android; a Windows host for Windows, Android, and Linux under WSL. */
typedef enum { TGT_LINUX = 0, TGT_WINDOWS, TGT_WSL, TGT_ANDROID } target_t;

const char *target_name(target_t t);        /* "linux", "windows", "wsl", "android" */
const char *target_label(target_t t);       /* "Linux", "Windows", "Linux (WSL)", "Android" */
target_t target_from_name(const char *name, target_t fallback);

/* The recompiler's path for a target: the launcher's own build folder for Linux and Windows, the
 * WSL build folder under the project for WSL. */
void pipe_recomp_path(const char *root, target_t target, char *out, size_t n);

void pipeline_init(void);

/* The log. Hold log_lock() while reading: the worker appends and may reallocate. */
void log_lock(void);
void log_unlock(void);
int log_count(void);          /* under the lock */
const char *log_line(int i);  /* under the lock; valid until the lock is released */

/* The status bar's text, and whether the last job failed and whether one runs. */
void pipe_status(char *out, size_t n, int *failed, int *busy);
int pipe_busy(void);

/* Start a job. Each returns 0 when started, 1 when another job is running or it cannot start.
 * android_sdk and java may be empty (the environment's ANDROID_HOME and JAVA_HOME are then used).
 * gen_opt: 1 compiles the generated code optimised (PCRECOMP_GEN_OPT=ON): the game runs fast, the
 * build takes much longer; 0 compiles it unoptimised (quick to build, slow to play). */
int pipe_recompile(const char *root, const char *cue, const char *game, target_t target,
                   const char *android_sdk, const char *java, int gen_opt);
int pipe_launch(const char *root, const char *game, target_t target);

/* Stops the running game. Returns 1 when there was a game to stop. */
int pipe_stop_game(void);
int pipe_game_running(void);

#endif
