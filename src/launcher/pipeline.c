/*
 * pipeline.c - the launcher's work, one job at a time on a worker thread.
 *
 * The recompile job runs the steps in the README's order: extract the game
 * files from the disc image (in-process, disc.c), patch the exe, find the code
 * addresses, lift, configure and build. Each Python or CMake step runs as a
 * shell command with its output piped back into the log. The launch job runs the
 * built recompiler on the game folder's exe and logs what it prints.
 *
 * Commands start with "cd" so the same string works in cmd.exe (Windows) and
 * sh (Linux). Every path is quoted.
 */
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "pipeline.h"
#include "disc.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <process.h>
#define POPEN _popen
#define PCLOSE _pclose
#define CD_FMT "cd /d \"%s\" && "
#else
#include <pthread.h>
#include <sys/wait.h>
#define POPEN popen
#define PCLOSE pclose
#define CD_FMT "cd \"%s\" && "
#endif

/* ---------------------------------------------------------------------------
 * Shared state: the log, the status and the busy flag. Guarded by g_mu.
 * ------------------------------------------------------------------------- */
#if defined(_WIN32)
static CRITICAL_SECTION g_mu;
void pipeline_init(void) { InitializeCriticalSection(&g_mu); }
static void mu_lock(void) { EnterCriticalSection(&g_mu); }
static void mu_unlock(void) { LeaveCriticalSection(&g_mu); }
#else
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
void pipeline_init(void) {}
static void mu_lock(void) { pthread_mutex_lock(&g_mu); }
static void mu_unlock(void) { pthread_mutex_unlock(&g_mu); }
#endif

static char **g_lines;
static int g_nlines, g_cap;
static char g_status[512] = "Ready. Choose the .cue file and the game folder, then press Recompile.";
static int g_failed, g_busy;

/* Caller holds the lock. */
static void log_add_locked(const char *s) {
    if (g_nlines == g_cap) {
        int cap = g_cap ? g_cap * 2 : 256;
        char **p = realloc(g_lines, (size_t)cap * sizeof *p);
        if (!p) return;
        g_lines = p;
        g_cap = cap;
    }
    size_t n = strlen(s);
    char *copy = malloc(n + 1);
    if (!copy) return;
    memcpy(copy, s, n + 1);
    g_lines[g_nlines++] = copy;
}

static void log_add(const char *s) {
    mu_lock();
    log_add_locked(s);
    mu_unlock();
}

static void logf_(const char *fmt, ...) {
    char buf[4200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    log_add(buf);
}

static void set_status(const char *s) {
    mu_lock();
    snprintf(g_status, sizeof g_status, "%s", s);
    mu_unlock();
}

static void set_failed(const char *what) {
    char msg[512];
    snprintf(msg, sizeof msg, "Failed: %s. See the log for details.", what);
    mu_lock();
    snprintf(g_status, sizeof g_status, "%s", msg);
    g_failed = 1;
    mu_unlock();
}

void log_lock(void) { mu_lock(); }
void log_unlock(void) { mu_unlock(); }
int log_count(void) { return g_nlines; }
const char *log_line(int i) { return g_lines[i]; }

void pipe_status(char *out, size_t n, int *failed, int *busy) {
    mu_lock();
    snprintf(out, n, "%s", g_status);
    if (failed) *failed = g_failed;
    if (busy) *busy = g_busy;
    mu_unlock();
}

int pipe_busy(void) {
    int b;
    mu_lock();
    b = g_busy;
    mu_unlock();
    return b;
}

void pipe_recomp_path(const char *root, char *out, size_t n) {
    snprintf(out, n, "%s/%s", root, THOTD_RECOMP_REL);
}

/* ---------------------------------------------------------------------------
 * Running a step: its command's output goes to the log line by line.
 * ------------------------------------------------------------------------- */
static void strip_eol(char *s) {
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r')) s[--n] = 0;
}

/* Runs `cmd`, logging its output. Returns the command's exit code (0 is success), or -1 if it did not start. */
static int run_step(const char *title, const char *cmd) {
    char buf[4200];
    set_status(title);
    logf_("== %s", title);
    logf_("$ %s", cmd);

    FILE *p = POPEN(cmd, "r");
    if (!p) {
        log_add("could not start the command");
        return -1;
    }
    while (fgets(buf, sizeof buf, p)) {
        strip_eol(buf);
        log_add(buf);
    }
#if defined(_WIN32)
    int code = PCLOSE(p);
#else
    int rc = PCLOSE(p);
    int code = WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
#endif
    if (code != 0) logf_("exit code %d", code);
    return code;
}

static int file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static void on_disc_line(void *ctx, const char *line) {
    (void)ctx;
    log_add(line);
}

/* ---------------------------------------------------------------------------
 * The jobs.
 * ------------------------------------------------------------------------- */
typedef enum { JOB_RECOMPILE, JOB_LAUNCH } job_kind;

typedef struct {
    job_kind kind;
    char root[1024], cue[1024], game[1024];
} job_t;

/* Step 1: the game files from the disc image, into the game folder. */
static int step_extract(const job_t *j) {
    char exe[1100], game_slash[1100], music_slash[1100];
    snprintf(exe, sizeof exe, "%s/thotd.exe", j->game);
    snprintf(game_slash, sizeof game_slash, "%s/", j->game);
    snprintf(music_slash, sizeof music_slash, "%s/Music/", j->game);

    set_status("Step 1/6: extracting the game files from the disc image");
    logf_("== Step 1/6: extracting the game files");
    if (!j->cue[0]) {
        if (file_exists(exe)) {
            log_add("no .cue given: using the files already in the game folder");
            return 0;
        }
        log_add("no .cue given, and the game folder has no thotd.exe: choose the .cue file");
        return 1;
    }

    disc_t d;
    char err[512] = "";
    if (disc_open(j->cue, &d, err, sizeof err)) {
        logf_("error: %s", err);
        return 1;
    }
    logf_("disc: %s (%u frames, %d tracks)", d.bin, d.frames, d.ntracks);
    logf_("game folder: %s", j->game);
    if (disc_mkdirs(game_slash) || disc_extract_data(&d, j->game, 0, on_disc_line, NULL, err, sizeof err) < 0) {
        logf_("error: %s", err[0] ? err : "cannot make the game folder");
        return 1;
    }
    if (disc_mkdirs(music_slash) || disc_extract_audio(&d, music_slash, 0, on_disc_line, NULL, err, sizeof err) < 0) {
        logf_("error: %s", err);
        return 1;
    }
    return 0;
}

static int recompile_steps(const job_t *j) {
    char cmd[4400], work_slash[1100], exe[1100];
    snprintf(exe, sizeof exe, "%s/thotd.exe", j->game);

    logf_("== Recompile: project %s", j->root);

    if (step_extract(j)) { set_failed("extracting the game files"); return 1; }

    if (!file_exists(exe)) {
        logf_("missing %s", exe);
        set_failed("the game folder has no thotd.exe");
        return 1;
    }
    snprintf(work_slash, sizeof work_slash, "%s/work/", j->root);
    if (disc_mkdirs(work_slash)) {
        set_failed("creating the work folder");
        return 1;
    }

    snprintf(cmd, sizeof cmd, CD_FMT "uv run python -u tools/patch_nocd.py \"%s\" \"%s/work/thotd_nocd.exe\" 2>&1",
             j->root, exe, j->root);
    if (run_step("Step 2/6: patching the exe (no CD check)", cmd) != 0) { set_failed("patching the exe"); return 1; }

    snprintf(cmd, sizeof cmd, CD_FMT "uv run python -u scan_missing.py 2>&1", j->root);
    if (run_step("Step 3/6: finding the code addresses", cmd) != 0) { set_failed("finding the code addresses"); return 1; }

    snprintf(cmd, sizeof cmd, CD_FMT "uv run python -u run_lift.py 2>&1", j->root);
    if (run_step("Step 4/6: lifting the exe to C (this takes minutes)", cmd) != 0) { set_failed("lifting"); return 1; }

    /* The same build folder and generator on both systems (see CMakeLists.txt). */
    snprintf(cmd, sizeof cmd, CD_FMT "cmake -S . -B %s -G Ninja -DCMAKE_BUILD_TYPE=Release 2>&1", j->root, THOTD_BUILD_DIR);
    if (run_step("Step 5/6: configuring the build", cmd) != 0) { set_failed("configuring the build"); return 1; }

    snprintf(cmd, sizeof cmd, CD_FMT "cmake --build %s --target thotd_recomp 2>&1", j->root, THOTD_BUILD_DIR);
    if (run_step("Step 6/6: building the recompiler", cmd) != 0) { set_failed("building the recompiler"); return 1; }

    set_status("Done. Press Launch game to play.");
    log_add("== Recompile finished");
    return 0;
}

static int launch_steps(const job_t *j) {
    char recomp[1100], exe[1100], cmd[4400];
    pipe_recomp_path(j->root, recomp, sizeof recomp);
    snprintf(exe, sizeof exe, "%s/thotd.exe", j->game);

    if (!file_exists(recomp)) {
        set_failed("the recompiler is not built: press Recompile first");
        return 1;
    }
    if (!file_exists(exe)) {
        logf_("missing %s", exe);
        set_failed("the game folder has no thotd.exe");
        return 1;
    }
    snprintf(cmd, sizeof cmd, CD_FMT "\"%s\" \"%s\" 2>&1", j->root, recomp, exe);
    run_step("Running the game", cmd);
    set_status("The game has closed.");
    return 0;
}

#if defined(_WIN32)
static unsigned __stdcall worker_main(void *arg) {
    job_t *j = arg;
    if (j->kind == JOB_RECOMPILE) recompile_steps(j);
    else launch_steps(j);
    mu_lock();
    g_busy = 0;
    mu_unlock();
    free(j);
    return 0;
}
#else
static void *worker_main(void *arg) {
    job_t *j = arg;
    if (j->kind == JOB_RECOMPILE) recompile_steps(j);
    else launch_steps(j);
    mu_lock();
    g_busy = 0;
    mu_unlock();
    free(j);
    return NULL;
}
#endif

/* Starts a job on a worker thread. Returns 0 when started, 1 if busy or not started. */
static int start_job(job_kind kind, const char *root, const char *cue, const char *game) {
    mu_lock();
    if (g_busy) {
        mu_unlock();
        return 1;
    }
    g_busy = 1;
    g_failed = 0;
    mu_unlock();

    job_t *j = calloc(1, sizeof *j);
    if (!j) goto no;
    j->kind = kind;
    snprintf(j->root, sizeof j->root, "%s", root);
    snprintf(j->cue, sizeof j->cue, "%s", cue ? cue : "");
    snprintf(j->game, sizeof j->game, "%s", game);

#if defined(_WIN32)
    uintptr_t t = _beginthreadex(NULL, 0, worker_main, j, 0, NULL);
    if (!t) { free(j); goto no; }
    CloseHandle((HANDLE)t);
#else
    pthread_t t;
    if (pthread_create(&t, NULL, worker_main, j) != 0) { free(j); goto no; }
    pthread_detach(t);
#endif
    return 0;
no:
    mu_lock();
    g_busy = 0;
    mu_unlock();
    return 1;
}

int pipe_recompile(const char *root, const char *cue, const char *game) {
    return start_job(JOB_RECOMPILE, root, cue, game);
}

int pipe_launch(const char *root, const char *game) {
    return start_job(JOB_LAUNCH, root, NULL, game);
}
