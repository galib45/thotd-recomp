/*
 * tools.c - detects the build tools (tools.h). Each check runs the tool and reads its first line
 * of output; a tool that does not start or exits with an error is not found.
 *
 * The checks start WSL, vswhere and the other tools, which takes seconds, so tools_start_check runs
 * them on a thread and the window opens meanwhile. The commands run without a console window (on
 * Windows a plain _popen would flash one for each command).
 */
#include "tools.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <windows.h>
#include <process.h>
#else
#include <pthread.h>
#include <sys/wait.h>
#endif

#define ANDROID_NDK "27.2.12479018"
#define ANDROID_CMAKE "3.22.1"
#define ANDROID_PLATFORM "android-35"

/* Runs `cmd` through the shell, with its stderr joined to its stdout. Copies at most n-1 bytes of
 * the output into out (the rest is read and dropped). Returns the exit code, or -1 when the
 * command could not be started. */
#if defined(_WIN32)
static int run_capture(const char *cmd, char *out, size_t n) {
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE rd = NULL, wr = NULL;
    out[0] = '\0';
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    char line[1200];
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
        return -1;
    }

    size_t used = 0;
    char chunk[512];
    DWORD got = 0;
    while (ReadFile(rd, chunk, sizeof chunk, &got, NULL) && got) {
        for (DWORD i = 0; i < got && used < n - 1; i++) out[used++] = chunk[i];
    }
    out[used] = '\0';
    CloseHandle(rd);

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}
#else
static int run_capture(const char *cmd, char *out, size_t n) {
    out[0] = '\0';
    FILE *p = popen(cmd, "r");
    if (!p) return -1;
    size_t used = 0;
    int c;
    while ((c = fgetc(p)) != EOF) {
        if (used < n - 1) out[used++] = (char)c;
    }
    out[used] = '\0';
    int rc = pclose(p);
    return WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
}
#endif

/* Runs `cmd` and copies its first non-empty line to out. Returns 1 when the command ran and
 * exited with 0 and printed something. */
static int first_line(const char *cmd, char *out, size_t n) {
    char all[4096];
    out[0] = '\0';
    int rc = run_capture(cmd, all, sizeof all);
    char *p = all;
    while (*p && !out[0]) {
        char *nl = p + strcspn(p, "\r\n");
        size_t len = (size_t)(nl - p);
        while (len && p[len - 1] == ' ') len--;
        if (len) {
            size_t k = len < n - 1 ? len : n - 1;
            memcpy(out, p, k);
            out[k] = '\0';
        }
        p = *nl ? nl + 1 : nl;
    }
    return rc == 0 && out[0];
}

static int file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static void add(tool_info *t, int *n, int max, const char *name, int found, const char *version, const char *hint) {
    if (*n >= max) return;
    tool_info *e = &t[(*n)++];
    snprintf(e->name, sizeof e->name, "%s", name);
    e->found = found;
    snprintf(e->version, sizeof e->version, "%s", found && version ? version : "");
    snprintf(e->hint, sizeof e->hint, "%s", found ? "" : (hint ? hint : ""));
}

/* One tool by its command: `cmd --version`. */
static void add_cmd(tool_info *t, int *n, int max, const char *name, const char *exe, const char *hint) {
    char cmd[512], ver[TOOL_VERSION_MAX];
    snprintf(cmd, sizeof cmd, "\"%s\" --version 2>&1", exe);
    int ok = first_line(cmd, ver, sizeof ver);
    add(t, n, max, name, ok, ver, hint);
}

#if defined(_WIN32)
static int msvc_find(char *path, size_t pn, char *version, size_t vn) {
    const char *pf = getenv("ProgramFiles(x86)");
    if (!pf || !*pf) return 0;
    char vswhere[600], cmd[900], inst[600];
    snprintf(vswhere, sizeof vswhere, "%s\\Microsoft Visual Studio\\Installer\\vswhere.exe", pf);
    if (!file_exists(vswhere)) return 0;
    snprintf(cmd, sizeof cmd,
             "\"%s\" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 "
             "-property installationPath 2>nul",
             vswhere);
    if (!first_line(cmd, inst, sizeof inst)) return 0;
    snprintf(path, pn, "%s\\VC\\Auxiliary\\Build\\vcvarsall.bat", inst);
    if (!file_exists(path)) return 0;
    snprintf(cmd, sizeof cmd,
             "\"%s\" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 "
             "-property displayName 2>nul",
             vswhere);
    char name[300];
    if (first_line(cmd, name, sizeof name)) snprintf(version, vn, "%s", name);
    else snprintf(version, vn, "Visual Studio C++ tools");
    return 1;
}

/* WSL: a distribution is installed (wsl answers with its kernel version), and which of the build
 * tools are inside it. */
static int wsl_kernel(char *out, size_t n) {
    return first_line("wsl -e uname -r 2>nul", out, n);
}
#endif

static int is_dir(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && (st.st_mode & S_IFMT) == S_IFDIR;
}

/* The SDK has the NDK, the CMake and the platform the build needs. */
static int sdk_ok(const char *sdk) {
    char p[1400];
    if (!sdk || !*sdk) return 0;
    snprintf(p, sizeof p, "%s/ndk/%s", sdk, ANDROID_NDK);
    if (!is_dir(p)) return 0;
    snprintf(p, sizeof p, "%s/cmake/%s", sdk, ANDROID_CMAKE);
    if (!is_dir(p)) return 0;
    snprintf(p, sizeof p, "%s/platforms/%s/android.jar", sdk, ANDROID_PLATFORM);
    return file_exists(p);
}

static int jdk_major(const char *java_line) {
    /* "openjdk version \"23\" ..." or "java version \"17.0.2\"" */
    const char *q = strchr(java_line, '"');
    if (!q) return 0;
    return atoi(q + 1);
}

int tools_check(tool_info *t, int max, const char *android_sdk, const char *java) {
    int n = 0;

    add_cmd(t, &n, max, "uv", "uv",
            "Linux: curl -LsSf https://astral.sh/uv/install.sh | sh\n"
            "Windows: winget install --id=astral-sh.uv -e");
    add_cmd(t, &n, max, "cmake", "cmake",
            "Linux: sudo apt install cmake (3.20 or newer)\n"
            "Windows: winget install --id=Kitware.CMake -e");
    add_cmd(t, &n, max, "ninja", "ninja",
            "Linux: sudo apt install ninja-build\n"
            "Windows: winget install --id=Ninja-build.Ninja -e");

#if defined(_WIN32)
    char vcvars[600], msvc_ver[300];
    int msvc = msvc_find(vcvars, sizeof vcvars, msvc_ver, sizeof msvc_ver);
    add(t, &n, max, "MSVC", msvc, msvc_ver,
        "Install Visual Studio 2022 (or the Build Tools) with the 'Desktop development with C++' workload,\n"
        "including the x86 and x64 C++ tools: https://visualstudio.microsoft.com/downloads/");

    char wsl[TOOL_VERSION_MAX];
    int has_wsl = wsl_kernel(wsl, sizeof wsl);
    char wsl_text[TOOL_VERSION_MAX];
    snprintf(wsl_text, sizeof wsl_text, "kernel %s", wsl);
    add(t, &n, max, "WSL", has_wsl, wsl_text,
        "In an administrator PowerShell: wsl --install (then restart, and create the Ubuntu user).");
    if (has_wsl) {
        /* prints the names of the missing tools (nothing when all are there) */
        char ver[TOOL_VERSION_MAX], missing[TOOL_VERSION_MAX] = "";
        int any_missing = first_line(
            "wsl -e sh -c \"for t in uv cmake ninja clang; do command -v $t >/dev/null 2>&1 || printf '%s ' $t; done\" 2>nul",
            missing, sizeof missing);
        if (!any_missing) snprintf(ver, sizeof ver, "uv, cmake, ninja, clang");
        else snprintf(ver, sizeof ver, "missing inside WSL: %s", missing);
        add(t, &n, max, "WSL build tools", !any_missing, ver,
            "Inside WSL (Ubuntu): sudo apt install clang cmake ninja-build, then install uv as on Linux.");
    }
#else
    char cc[TOOL_VERSION_MAX];
    if (!first_line("clang --version 2>&1", cc, sizeof cc) && !first_line("gcc --version 2>&1", cc, sizeof cc))
        cc[0] = '\0';
    add(t, &n, max, "C compiler", cc[0] != '\0', cc, "sudo apt install clang   (or gcc)");
#endif

    /* Android: the SDK's NDK, CMake and platform, and a JDK 17+ for Gradle. */
    char sdk_text[TOOL_VERSION_MAX];
    const char *sdk = android_sdk && *android_sdk ? android_sdk : getenv("ANDROID_HOME");
    if (!sdk || !*sdk) sdk = getenv("ANDROID_SDK_ROOT");
    int sdk_found = sdk_ok(sdk);
    snprintf(sdk_text, sizeof sdk_text, "%s (NDK %s, CMake %s, platform 35)", sdk ? sdk : "", ANDROID_NDK, ANDROID_CMAKE);
    add(t, &n, max, "Android SDK", sdk_found, sdk_text,
        "Install Android Studio, or its command-line tools. Then, in the SDK folder:\n"
        "sdkmanager \"ndk;27.2.12479018\" \"cmake;3.22.1\" \"platforms;android-35\" \"build-tools;35.0.0\"\n"
        "and set the SDK folder in the launcher.");

    char jcmd[700], jline[TOOL_VERSION_MAX];
    if (java && *java) snprintf(jcmd, sizeof jcmd, "\"%s\\bin\\java\" -version 2>&1", java);
    else snprintf(jcmd, sizeof jcmd, "java -version 2>&1");
    int jdk_ok = first_line(jcmd, jline, sizeof jline) && jdk_major(jline) >= 17;
    add(t, &n, max, "JDK 17+", jdk_ok, jline,
        "Linux: sudo apt install openjdk-17-jdk\n"
        "Windows: winget install --id=Microsoft.OpenJDK.17 -e");

    return n;
}

int tools_has(const tool_info *t, int n, const char *name) {
    for (int i = 0; i < n; i++)
        if (!strcmp(t[i].name, name)) return t[i].found;
    return 0;
}

int tools_msvc_vcvars(char *out, size_t n) {
#if defined(_WIN32)
    char version[300];
    if (msvc_find(out, n, version, sizeof version)) return 1;
#endif
    (void)out;
    (void)n;
    return 0;
}

/* ---------------------------------------------------------------------------
 * The check on its own thread. The result is copied out under a lock.
 * ------------------------------------------------------------------------- */
#if defined(_WIN32)
typedef CRITICAL_SECTION mu_t;
static void mu_init(mu_t *m) { InitializeCriticalSection(m); }
static void mu_lock(mu_t *m) { EnterCriticalSection(m); }
static void mu_unlock(mu_t *m) { LeaveCriticalSection(m); }
#else
typedef pthread_mutex_t mu_t;
static void mu_init(mu_t *m) { pthread_mutex_init(m, NULL); }
static void mu_lock(mu_t *m) { pthread_mutex_lock(m); }
static void mu_unlock(mu_t *m) { pthread_mutex_unlock(m); }
#endif

static mu_t async_mu;
static tool_info async_tools[TOOLS_MAX];
static int async_n = -1;           /* -1 until the check has finished */
static char async_sdk[1100], async_java[1100];

static void check_once(void) {
    tool_info local[TOOLS_MAX];
    int n = tools_check(local, TOOLS_MAX, async_sdk, async_java);
    mu_lock(&async_mu);
    memcpy(async_tools, local, sizeof(tool_info) * (size_t)n);
    async_n = n;
    mu_unlock(&async_mu);
}

#if defined(_WIN32)
static unsigned __stdcall check_main(void *arg) {
    (void)arg;
    check_once();
    return 0;
}
#else
static void *check_main(void *arg) {
    (void)arg;
    check_once();
    return NULL;
}
#endif

void tools_start_check(const char *android_sdk, const char *java) {
    mu_init(&async_mu);
    snprintf(async_sdk, sizeof async_sdk, "%s", android_sdk ? android_sdk : "");
    snprintf(async_java, sizeof async_java, "%s", java ? java : "");
#if defined(_WIN32)
    uintptr_t t = _beginthreadex(NULL, 0, check_main, NULL, 0, NULL);
    if (t) CloseHandle((HANDLE)t);
    else check_once();   /* no thread: check now, on this thread */
#else
    pthread_t t;
    if (pthread_create(&t, NULL, check_main, NULL) == 0) pthread_detach(t);
    else check_once();
#endif
}

int tools_poll(tool_info *out, int max, int *n) {
    int ready = 0;
    mu_lock(&async_mu);
    if (async_n >= 0) {
        int k = async_n < max ? async_n : max;
        memcpy(out, async_tools, sizeof(tool_info) * (size_t)k);
        *n = k;
        ready = 1;
    }
    mu_unlock(&async_mu);
    return ready;
}
