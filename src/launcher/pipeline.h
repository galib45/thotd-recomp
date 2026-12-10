/*
 * pipeline.h - the launcher's work: the recompile steps and the game launch.
 *
 * One job runs at a time, on a worker thread, so the window keeps drawing.
 * A job writes to a log (every line it prints, in order) and to a status line
 * the status bar shows. The GUI reads both; the worker writes both.
 */
#ifndef THOTD_PIPELINE_H
#define THOTD_PIPELINE_H

#include <stddef.h>

/* The build folder (one for the launcher and the recompiler, see CMakeLists.txt) and
 * where the recompiler lands in it: Ninja puts it straight in the folder on both systems. */
#define THOTD_BUILD_DIR "build"
#if defined(_WIN32)
#define THOTD_RECOMP_REL "build/thotd_recomp.exe"
#else
#define THOTD_RECOMP_REL "build/thotd_recomp"
#endif

void pipeline_init(void);

/* The log. Hold log_lock() while reading: the worker appends and may reallocate. */
void log_lock(void);
void log_unlock(void);
int log_count(void);          /* under the lock */
const char *log_line(int i);  /* under the lock; valid until the lock is released */

/* The status bar's text, and whether the last job failed and whether one runs. */
void pipe_status(char *out, size_t n, int *failed, int *busy);
int pipe_busy(void);

/* The recompiler's path for a project root (for the launch button's enable state). */
void pipe_recomp_path(const char *root, char *out, size_t n);

/* Start a job. Each returns 0 when started, 1 when another job is running. */
int pipe_recompile(const char *root, const char *cue, const char *game);
int pipe_launch(const char *root, const char *game);

#endif
