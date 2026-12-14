/*
 * bridge.c - the Compose screens and the native side (bridge.h).
 *
 * Kotlin calls the Java_org_thotdrecomp_Native_* functions below from the UI thread: the launcher's
 * requests are queued for SDL_main (bridge_wait_request), the controls for the game's thread
 * (controls.c), and a settings change too. Reads (the mode, the FPS, a setting's text) are plain
 * reads of values the game's thread writes.
 *
 * The native side calls org.thotdrecomp.Host's @JvmStatic functions from SDL_main's thread, a Java
 * thread SDL made, so FindClass sees the app's classes.
 */
#include "bridge.h"
#include "controls.h"

#include <SDL2/SDL.h>
#include <jni.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "hostmenu.h"
#include "hotkeys.h"
#include "win32hle.h"

/* ---- to Host ------------------------------------------------------------------------- */

static jclass g_host;

static JNIEnv *env_host(void) {
    JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
    if (env && !g_host) {
        jclass c = (*env)->FindClass(env, "org/thotdrecomp/Host");
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
        if (c) g_host = (jclass)(*env)->NewGlobalRef(env, c), (*env)->DeleteLocalRef(env, c);
    }
    return g_host ? env : NULL;
}

static void call_zs(const char *name, int z, const char *s) {
    JNIEnv *env = env_host();
    if (!env) return;
    jmethodID m = (*env)->GetStaticMethodID(env, g_host, name, "(ZLjava/lang/String;)V");
    jstring js = (*env)->NewStringUTF(env, s ? s : "");
    if (m) (*env)->CallStaticVoidMethod(env, g_host, m, (jboolean)(z != 0), js);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    (*env)->DeleteLocalRef(env, js);
}

void bridge_launcher(int ready, const char *note) { call_zs("onLauncher", ready, note); }
void bridge_import_done(int ok, const char *error) { call_zs("onImportDone", ok, error); }

void bridge_progress(double fraction, const char *line) {
    static Uint32 last;
    Uint32 now = SDL_GetTicks();
    if (fraction < 1.0 && now - last < 50) return;
    last = now;
    JNIEnv *env = env_host();
    if (!env) return;
    jmethodID m = (*env)->GetStaticMethodID(env, g_host, "onProgress", "(FLjava/lang/String;)V");
    jstring js = (*env)->NewStringUTF(env, line ? line : "");
    if (m) (*env)->CallStaticVoidMethod(env, g_host, m, (jfloat)fraction, js);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    (*env)->DeleteLocalRef(env, js);
}

void bridge_game_started(void) {
    JNIEnv *env = env_host();
    if (!env) return;
    jmethodID m = (*env)->GetStaticMethodID(env, g_host, "onGameStarted", "()V");
    if (m) (*env)->CallStaticVoidMethod(env, g_host, m);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
}

/* ---- the launcher's requests ----------------------------------------------------------- */

static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
static int g_req;
static char g_req_arg[1100];

int bridge_wait_request(char *arg, size_t n) {
    pthread_mutex_lock(&g_mx);
    while (!g_req) {
        pthread_mutex_unlock(&g_mx);
        SDL_PumpEvents();                       /* SDL's Android events (pause, resume) keep moving */
        pthread_mutex_lock(&g_mx);
        if (g_req) break;
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += 50 * 1000000L;
        if (ts.tv_nsec >= 1000000000L) ts.tv_sec++, ts.tv_nsec -= 1000000000L;
        pthread_cond_timedwait(&g_cv, &g_mx, &ts);
    }
    int r = g_req;
    if (arg && n) snprintf(arg, n, "%s", g_req_arg);
    g_req = REQ_NONE;
    pthread_mutex_unlock(&g_mx);
    return r;
}

JNIEXPORT void JNICALL Java_org_thotdrecomp_Native_request(JNIEnv *env, jclass cls, jint what, jstring arg) {
    (void)cls;
    const char *s = arg ? (*env)->GetStringUTFChars(env, arg, NULL) : NULL;
    pthread_mutex_lock(&g_mx);
    g_req = what;
    snprintf(g_req_arg, sizeof g_req_arg, "%s", s ? s : "");
    pthread_cond_signal(&g_cv);
    pthread_mutex_unlock(&g_mx);
    if (s) (*env)->ReleaseStringUTFChars(env, arg, s);
}

/* ---- the controls and the game's state ------------------------------------------------- */

JNIEXPORT void JNICALL Java_org_thotdrecomp_Native_aim(JNIEnv *env, jclass cls, jint phase, jfloat x, jfloat y) {
    (void)env, (void)cls;
    controls_aim(phase, x, y);
}

JNIEXPORT void JNICALL Java_org_thotdrecomp_Native_setAimDrag(JNIEnv *env, jclass cls, jboolean on) {
    (void)env, (void)cls;
    controls_set_aim_relative(on);
}

JNIEXPORT void JNICALL Java_org_thotdrecomp_Native_button(JNIEnv *env, jclass cls, jint id, jboolean down) {
    (void)env, (void)cls;
    controls_button(id, down);
}

JNIEXPORT jint JNICALL Java_org_thotdrecomp_Native_mode(JNIEnv *env, jclass cls) {
    (void)env, (void)cls;
    return controls_mode();
}

JNIEXPORT jstring JNICALL Java_org_thotdrecomp_Native_fps(JNIEnv *env, jclass cls) {
    (void)cls;
    char l[HK_OVERLAY_LINES][24];
    hk_overlay_lines(l, 1);
    return (*env)->NewStringUTF(env, l[0]);    /* "FPS 59.9" */
}

/* ---- the settings (hostmenu.c's rows) ---------------------------------------------------- */

JNIEXPORT jint JNICALL Java_org_thotdrecomp_Native_settingCount(JNIEnv *env, jclass cls) {
    (void)env, (void)cls;
    return hm_row_count();
}

JNIEXPORT jstring JNICALL Java_org_thotdrecomp_Native_settingTitle(JNIEnv *env, jclass cls, jint row) {
    (void)cls;
    return (*env)->NewStringUTF(env, hm_row_title(row));
}

JNIEXPORT jstring JNICALL Java_org_thotdrecomp_Native_settingValue(JNIEnv *env, jclass cls, jint row) {
    (void)cls;
    char v[64];
    hm_row_value(row, v, sizeof v);
    return (*env)->NewStringUTF(env, v);
}

JNIEXPORT jstring JNICALL Java_org_thotdrecomp_Native_settingHelp(JNIEnv *env, jclass cls, jint row) {
    (void)cls;
    char v[200];
    hm_row_help(row, v, sizeof v);
    return (*env)->NewStringUTF(env, v);
}

JNIEXPORT void JNICALL Java_org_thotdrecomp_Native_settingStep(JNIEnv *env, jclass cls, jint row, jint dir) {
    (void)env, (void)cls;
    controls_setting_step(row, dir);     /* done on the game's thread, where the renderer lives */
}
