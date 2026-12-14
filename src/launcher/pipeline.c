/*
 * pipeline.c - the launcher's work, one job at a time on a worker thread.
 *
 * The recompile job runs the steps in the README's order: extract the game files from the disc
 * image (in-process, disc.c), patch the exe, find the code addresses, lift it to C (Python, run
 * with uv), then build for the target: CMake and Ninja (Linux, Windows with MSVC, or WSL), or the
 * Android APK (scripts/build_android.py). The launch job runs the built recompiler on the game
 * folder's thotd.exe. The game's process can be stopped while it runs.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "disc.h"
#include "pipeline.h"
#include "tools.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <process.h>
#define POPEN _popen
#define PCLOSE _pclose
#define CD_FMT "cd /d \"%s\" && "
#else
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#define POPEN popen
#define PCLOSE pclose
#define CD_FMT "cd \"%s\" && "
#endif

/* The build folder is the one this launcher runs from (build/linux, build/wsl, build/windows,
 * ...): the recompiler is configured and built there, and lands beside the launcher. */
static void launcher_folder(char *out, size_t n) {
#if defined(_WIN32)
    char exe[MAX_PATH];
    DWORD k = GetModuleFileNameA(NULL, exe, sizeof exe);
    if (k == 0 || k >= sizeof exe) exe[0] = '\0';
#else
    char exe[PATH_MAX];
    ssize_t k = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (k < 0) k = 0;
    exe[k] = '\0';
#endif
    snprintf(out, n, "%s", exe);
    for (char *p = out + strlen(out); p > out; p--)
        if (*p == '/' || *p == '\\') { *p = '\0'; break; }
}

const char *target_name(target_t t) {
    switch (t) {
    case TGT_WINDOWS: return "windows";
    case TGT_WSL: return "wsl";
    case TGT_ANDROID: return "android";
    default: return "linux";
    }
}

const char *target_label(target_t t) {
    switch (t) {
    case TGT_WINDOWS: return "Windows";
    case TGT_WSL: return "Linux (WSL)";
    case TGT_ANDROID: return "Android";
    default: return "Linux";
    }
}

target_t target_from_name(const char *name, target_t fallback) {
    if (!name) return fallback;
    if (!strcmp(name, "windows")) return TGT_WINDOWS;
    if (!strcmp(name, "wsl")) return TGT_WSL;
    if (!strcmp(name, "android")) return TGT_ANDROID;
    if (!strcmp(name, "linux")) return TGT_LINUX;
    return fallback;
}

/* A Windows drive path as WSL sees it: D:\a\b -> /mnt/d/a/b. Other paths are returned as they are. */
static void wsl_path(const char *win, char *out, size_t n) {
    if (win[0] && win[1] == ':') {
        char drive = (char)(win[0] >= 'A' && win[0] <= 'Z' ? win[0] - 'A' + 'a' : win[0]);
        size_t k = (size_t)snprintf(out, n, "/mnt/%c", drive);
        for (const char *p = win + 2; *p && k + 1 < n; p++) out[k++] = *p == '\\' ? '/' : *p;
        out[k] = '\0';
    } else {
        snprintf(out, n, "%s", win);
    }
}

void pipe_recomp_path(const char *root, target_t target, char *out, size_t n) {
#if defined(_WIN32)
    const char *exe_suffix = ".exe";
#else
    const char *exe_suffix = "";
#endif
    if (target == TGT_WSL) {
        snprintf(out, n, "%s/build/wsl/thotd_recomp", root);
        return;
    }
    char dir[1024];
    launcher_folder(dir, sizeof dir);
    snprintf(out, n, "%s/thotd_recomp%s", dir, exe_suffix);
}

/* ---------------------------------------------------------------------------
 * Shared state: the log, the status, the busy flag and the running game. Guarded by g_mu.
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
static int g_game_running;      /* a game is running (any target) */
static int g_game_wsl;          /* ... under WSL: stopped with pkill inside WSL */
#if defined(_WIN32)
static HANDLE g_game_proc;      /* the game's process (Windows) */
#else
static pid_t g_game_pid;        /* the game's process group (Linux) */
static long g_stop_ms;          /* when the stop was asked (Linux): SIGKILL after 3 s */
#endif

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

int pipe_game_running(void) {
    int r;
    mu_lock();
    r = g_game_running;
    mu_unlock();
    return r;
}

/* ---------------------------------------------------------------------------
 * Running a step: its command's output goes to the log line by line.
 * ------------------------------------------------------------------------- */
static void strip_eol(char *s) {
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r')) s[--n] = 0;
}

static void feed_output(char *acc, size_t cap, size_t *used, const char *data, size_t n);

/* Runs `cmd`, logging its output. Returns the command's exit code (0 is success), or -1 if it did not start. */
#if defined(_WIN32)
/* Windows: the command runs in a hidden cmd.exe (CREATE_NO_WINDOW), so no console window appears
 * for each step. A plain _popen would open one. */
static int run_step(const char *title, const char *cmd) {
    set_status(title);
    logf_("== %s", title);
    logf_("$ %s", cmd);

    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE rd = NULL, wr = NULL;
    if (!CreatePipe(&rd, &wr, &sa, 0)) {
        log_add("could not make a pipe for the command");
        return -1;
    }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    char line[4400];
    snprintf(line, sizeof line, "cmd.exe /d /s /c \"%s\"", cmd);
    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi;
    BOOL ok = CreateProcessA(NULL, line, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(wr);
    if (!ok) {
        CloseHandle(rd);
        log_add("could not start the command");
        return -1;
    }

    char acc[4200], chunk[1024];
    size_t used = 0;
    DWORD got = 0;
    while (ReadFile(rd, chunk, sizeof chunk, &got, NULL) && got)
        feed_output(acc, sizeof acc, &used, chunk, got);
    if (used) {
        acc[used] = '\0';
        log_add(acc);
    }
    CloseHandle(rd);

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (code != 0) logf_("exit code %lu", (unsigned long)code);
    return (int)code;
}
#else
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
    int rc = PCLOSE(p);
    int code = WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
    if (code != 0) logf_("exit code %d", code);
    return code;
}
#endif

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

/* Appends `n` bytes of a child's output to acc (capacity cap, `used` bytes in it), logging every
 * complete line. A line longer than the buffer is logged in pieces. */
static void feed_output(char *acc, size_t cap, size_t *used, const char *data, size_t n) {
    for (size_t i = 0; i < n; i++) {
        char c = data[i];
        if (c == '\r') continue;
        if (c == '\n') {
            acc[*used] = '\0';
            log_add(acc);
            *used = 0;
            continue;
        }
        if (*used == cap - 1) {          /* a line longer than the buffer: logged in pieces */
            acc[*used] = '\0';
            log_add(acc);
            *used = 0;
        }
        acc[(*used)++] = c;
    }
}

/* A clock that only moves forward, for measuring how long a step has run. MSVC has no
 * CLOCK_MONOTONIC, so Windows uses GetTickCount64 (milliseconds since start-up). */
static long now_ms(void) {
#if defined(_WIN32)
    return (long)GetTickCount64();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
#endif
}

/* ---------------------------------------------------------------------------
 * The game: started with its output going to the log, and stopped by pipe_stop_game.
 * Linux: the game gets its own process group, so the stop reaches all of it.
 * Windows: the game's process handle; the stop ends it.
 * ------------------------------------------------------------------------- */
#if defined(_WIN32)
static int run_game(const char *root, const char *recomp, const char *exe) {
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE rd = NULL, wr = NULL;
    if (!CreatePipe(&rd, &wr, &sa, 0)) {
        log_add("could not make a pipe for the game's output");
        return -1;
    }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof pi);
    char cmdline[2200];
    snprintf(cmdline, sizeof cmdline, "\"%s\" \"%s\"", recomp, exe);
    BOOL ok = CreateProcessA(NULL, cmdline, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP,
                             NULL, root, &si, &pi);
    CloseHandle(wr);
    if (!ok) {
        logf_("could not start %s (error %lu)", recomp, (unsigned long)GetLastError());
        CloseHandle(rd);
        return -1;
    }
    mu_lock();
    g_game_proc = pi.hProcess;
    g_game_running = 1;
    g_game_wsl = 0;
    mu_unlock();

    char acc[4096], buf[4096];
    size_t used = 0;
    DWORD got = 0;
    while (ReadFile(rd, buf, sizeof buf, &got, NULL) && got) feed_output(acc, sizeof acc, &used, buf, got);
    if (used) { acc[used] = '\0'; log_add(acc); }

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(rd);
    mu_lock();
    g_game_proc = NULL;
    g_game_running = 0;
    mu_unlock();
    return (int)code;
}
#else
static int run_game(const char *root, const char *recomp, const char *exe) {
    int fds[2];
    if (pipe(fds) != 0) {
        log_add("could not make a pipe for the game's output");
        return -1;
    }
    pid_t pid = fork();
    if (pid < 0) {
        log_add("could not start the game");
        close(fds[0]);
        close(fds[1]);
        return -1;
    }
    if (pid == 0) {
        setpgid(0, 0);
        dup2(fds[1], 1);
        dup2(fds[1], 2);
        close(fds[0]);
        close(fds[1]);
        if (chdir(root) != 0) _exit(126);
        execl(recomp, recomp, exe, (char *)NULL);
        _exit(127);
    }
    setpgid(pid, pid);                 /* the parent's copy too: the stop may come before the child runs */
    close(fds[1]);
    mu_lock();
    g_game_pid = pid;
    g_stop_ms = 0;
    g_game_running = 1;
    g_game_wsl = 0;
    mu_unlock();

    char acc[4096];
    size_t used = 0;
    for (;;) {
        struct pollfd pf = { fds[0], POLLIN, 0 };
        int r = poll(&pf, 1, 200);
        mu_lock();
        long stop = g_stop_ms;
        mu_unlock();
        if (stop && now_ms() - stop > 3000) kill(-pid, SIGKILL);   /* it ignored the SIGTERM */
        if (r < 0) break;
        if (r == 0) continue;
        char buf[4096];
        ssize_t k = read(fds[0], buf, sizeof buf);
        if (k <= 0) break;
        feed_output(acc, sizeof acc, &used, buf, (size_t)k);
    }
    if (used) { acc[used] = '\0'; log_add(acc); }
    close(fds[0]);

    int st = 0;
    waitpid(pid, &st, 0);
    mu_lock();
    g_game_pid = 0;
    g_game_running = 0;
    g_stop_ms = 0;
    mu_unlock();
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);
    return -1;
}
#endif

/* Stops the running game. Linux: SIGTERM to its process group, SIGKILL three seconds later if it is
 * still there. Windows: TerminateProcess. WSL: pkill inside the distribution. */
int pipe_stop_game(void) {
    int was_wsl = 0, stopped = 0;
    mu_lock();
    if (g_game_running) {
        stopped = 1;
        was_wsl = g_game_wsl;
#if defined(_WIN32)
        if (g_game_proc) TerminateProcess(g_game_proc, 1);
#else
        if (g_game_pid > 0) {
            kill(-g_game_pid, SIGTERM);
            g_stop_ms = now_ms();
        }
#endif
    }
    mu_unlock();
    if (stopped) log_add("== stopping the game");
    if (stopped && was_wsl) {
        /* the game runs inside WSL: end it there (its wsl.exe process then ends too) */
        char cmd[256];
        snprintf(cmd, sizeof cmd, "wsl -e pkill -f build/wsl/thotd_recomp 2>&1");
        run_step("Stopping the game in WSL", cmd);
    }
    return stopped;
}

/* ---------------------------------------------------------------------------
 * The jobs.
 * ------------------------------------------------------------------------- */
typedef enum { JOB_RECOMPILE, JOB_LAUNCH } job_kind;

typedef struct {
    job_kind kind;
    target_t target;
    char root[1024], cue[1024], game[1024];
    char android_sdk[1024], java[1024];
    int gen_opt;          /* PCRECOMP_GEN_OPT: the generated code optimised (slow to build, fast to run) */
} job_t;

/* The CMake switch for the job's choice. It is passed on every configure, so a change takes effect:
 * CMake then rebuilds all of the generated code. */
static const char *gen_opt_arg(const job_t *j) { return j->gen_opt ? "-DPCRECOMP_GEN_OPT=ON" : "-DPCRECOMP_GEN_OPT=OFF"; }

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

/* Writes one shell script for WSL: the steps run inside the distribution, in the project folder.
 * Returns the script's WSL path, or NULL. */
static int wsl_script(const job_t *j, const char *body, char *out, size_t n) {
    char dir[1100], file[1200], wroot[1100], wfile[1300];
    snprintf(dir, sizeof dir, "%s/build/wsl/", j->root);
    if (disc_mkdirs(dir)) return 0;
    snprintf(file, sizeof file, "%s" "step.sh", dir);
    FILE *f = fopen(file, "wb");
    if (!f) return 0;
    wsl_path(j->root, wroot, sizeof wroot);
    fprintf(f, "#!/bin/sh\ncd '%s' && %s\n", wroot, body);
    fclose(f);
    snprintf(wfile, sizeof wfile, "%s/build/wsl/step.sh", wroot);
    snprintf(out, n, "%s", wfile);
    return 1;
}

/* The build (steps 5 and 6) for the target, after the lift. */
static int build_steps(const job_t *j, const char *dir) {
    char cmd[4400];
    switch (j->target) {
    case TGT_WINDOWS: {
        char vcvars[600];
        if (!tools_msvc_vcvars(vcvars, sizeof vcvars)) {
            log_add("MSVC (Visual Studio's C++ tools) was not found; the Windows build needs it");
            set_failed("MSVC is not installed");
            return 1;
        }
        /* the game is 32-bit: the x86 developer environment */
        snprintf(cmd, sizeof cmd,
                 CD_FMT "call \"%s\" x86 >nul && cmake -S . -B \"%s\" -G Ninja -DCMAKE_BUILD_TYPE=Release %s 2>&1",
                 j->root, vcvars, dir, gen_opt_arg(j));
        if (run_step("Step 5/6: configuring the build (MSVC)", cmd) != 0) { set_failed("configuring the build"); return 1; }
        snprintf(cmd, sizeof cmd, CD_FMT "call \"%s\" x86 >nul && cmake --build \"%s\" --target thotd_recomp 2>&1",
                 j->root, vcvars, dir);
        if (run_step("Step 6/6: building the recompiler (MSVC)", cmd) != 0) { set_failed("building the recompiler"); return 1; }
        return 0;
    }
    case TGT_WSL: {
        char script[1400], body[1200];
        snprintf(body, sizeof body,
                 "cmake -S . -B build/wsl -G Ninja -DCMAKE_BUILD_TYPE=Release %s && "
                 "cmake --build build/wsl --target thotd_recomp", gen_opt_arg(j));
        if (!wsl_script(j, body, script, sizeof script)) { set_failed("writing the WSL build script"); return 1; }
        snprintf(cmd, sizeof cmd, "wsl -e bash -l \"%s\" 2>&1", script);
        if (run_step("Steps 5-6/6: configuring and building in WSL", cmd) != 0) { set_failed("building in WSL"); return 1; }
        return 0;
    }
    default: {   /* Linux, on a Linux host */
        snprintf(cmd, sizeof cmd, CD_FMT "cmake -S . -B \"%s\" -G Ninja -DCMAKE_BUILD_TYPE=Release %s 2>&1",
                 j->root, dir, gen_opt_arg(j));
        if (run_step("Step 5/6: configuring the build", cmd) != 0) { set_failed("configuring the build"); return 1; }
        snprintf(cmd, sizeof cmd, CD_FMT "cmake --build \"%s\" --target thotd_recomp 2>&1", j->root, dir);
        if (run_step("Step 6/6: building the recompiler", cmd) != 0) { set_failed("building the recompiler"); return 1; }
        return 0;
    }
    }
}

/* The Android APK: scripts/build_android.py packs the game folder into the APK. */
static int android_build(const job_t *j) {
    char cmd[4400], sdk[1200] = "", java[1200] = "";
    if (j->android_sdk[0]) snprintf(sdk, sizeof sdk, " --sdk \"%s\"", j->android_sdk);
    if (j->java[0]) snprintf(java, sizeof java, " --java \"%s\"", j->java);
    snprintf(cmd, sizeof cmd, CD_FMT "uv run python -u scripts/build_android.py --game \"%s\"%s%s%s 2>&1",
             j->root, j->game, sdk, java, j->gen_opt ? "" : " --no-gen-opt");
    if (run_step("Step 5/5: building the Android APK (the game data is packed in)", cmd) != 0) {
        set_failed("building the Android APK");
        return 1;
    }
    set_status("Done. The APK is in build/android. Install it on the phone with adb.");
    log_add("== Recompile finished");
    return 0;
}

static int recompile_steps(const job_t *j) {
    char cmd[4400], work_slash[1100], exe[1100];
    snprintf(exe, sizeof exe, "%s/thotd.exe", j->game);

    logf_("== Recompile: project %s, target %s", j->root, target_label(j->target));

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

    snprintf(cmd, sizeof cmd, CD_FMT "uv run python -u scripts/lifter/patch_nocd.py \"%s\" \"%s/work/thotd_nocd.exe\" 2>&1",
             j->root, exe, j->root);
    if (run_step("Step 2/6: patching the exe (no CD check)", cmd) != 0) { set_failed("patching the exe"); return 1; }

    snprintf(cmd, sizeof cmd, CD_FMT "uv run python -u scripts/lifter/scan_missing.py 2>&1", j->root);
    if (run_step("Step 3/6: finding the code addresses", cmd) != 0) { set_failed("finding the code addresses"); return 1; }

    snprintf(cmd, sizeof cmd, CD_FMT "uv run python -u scripts/lifter/run_lift.py 2>&1", j->root);
    if (run_step("Step 4/6: lifting the exe to C (this takes minutes)", cmd) != 0) { set_failed("lifting"); return 1; }

    if (j->target == TGT_ANDROID) return android_build(j);

    char dir[1024];
    launcher_folder(dir, sizeof dir);
    if (build_steps(j, dir)) return 1;

    set_status("Done. Press Launch game to play.");
    log_add("== Recompile finished");
    return 0;
}

static int launch_steps(const job_t *j) {
    char recomp[1100], exe[1100], cmd[4400];
    if (j->target == TGT_ANDROID) {
        set_failed("the Android build is an APK: install build/android/thotd.apk with adb");
        return 1;
    }
    pipe_recomp_path(j->root, j->target, recomp, sizeof recomp);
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
    if (j->target == TGT_WSL) {
        char script[1400], body[1400], wexe[1200];
        wsl_path(j->game, wexe, sizeof wexe);
        snprintf(body, sizeof body, "./build/wsl/thotd_recomp '%s/thotd.exe'", wexe);
        if (!wsl_script(j, body, script, sizeof script)) { set_failed("writing the WSL launch script"); return 1; }
        mu_lock();
        g_game_running = 1;
        g_game_wsl = 1;
        mu_unlock();
        snprintf(cmd, sizeof cmd, "wsl -e bash -l \"%s\" 2>&1", script);
        run_step("Running the game (WSL)", cmd);
        mu_lock();
        g_game_running = 0;
        g_game_wsl = 0;
        mu_unlock();
        set_status("The game has closed.");
        return 0;
    }
    set_status("Running the game");
    logf_("== Running the game: %s %s", recomp, exe);
    int code = run_game(j->root, recomp, exe);
    if (code < 0) set_failed("the game did not start");
    else logf_("== the game ended (exit code %d)", code);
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
static int start_job(job_kind kind, target_t target, const char *root, const char *cue, const char *game,
                     const char *android_sdk, const char *java, int gen_opt) {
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
    j->target = target;
    snprintf(j->root, sizeof j->root, "%s", root);
    snprintf(j->cue, sizeof j->cue, "%s", cue ? cue : "");
    snprintf(j->game, sizeof j->game, "%s", game);
    snprintf(j->android_sdk, sizeof j->android_sdk, "%s", android_sdk ? android_sdk : "");
    snprintf(j->java, sizeof j->java, "%s", java ? java : "");
    j->gen_opt = gen_opt;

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

int pipe_recompile(const char *root, const char *cue, const char *game, target_t target,
                   const char *android_sdk, const char *java, int gen_opt) {
    return start_job(JOB_RECOMPILE, target, root, cue, game, android_sdk, java, gen_opt);
}

int pipe_launch(const char *root, const char *game, target_t target) {
    return start_job(JOB_LAUNCH, target, root, NULL, game, NULL, NULL, 1);
}
