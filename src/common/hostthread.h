/*
 * hostthread.h - the few thread primitives the shared host code needs (nxcore.c, the panel), on
 * Win32 (SRW locks, condition variables, CreateThread) and POSIX (pthreads).
 *
 * Header only: every function is static inline, so each file that includes it gets its own copy
 * and nothing has to be linked.
 */
#ifndef THOTD_HOSTTHREAD_H
#define THOTD_HOSTTHREAD_H

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

typedef SRWLOCK ht_mutex;
typedef CONDITION_VARIABLE ht_cond;
typedef HANDLE ht_thread;
#define HT_MUTEX_INIT SRWLOCK_INIT
#define HT_COND_INIT CONDITION_VARIABLE_INIT

static inline void ht_lock(ht_mutex *m) { AcquireSRWLockExclusive(m); }
static inline void ht_unlock(ht_mutex *m) { ReleaseSRWLockExclusive(m); }
static inline void ht_wait(ht_cond *c, ht_mutex *m) { SleepConditionVariableSRW(c, m, INFINITE, 0); }
static inline void ht_signal(ht_cond *c) { WakeConditionVariable(c); }

typedef struct { void *(*fn)(void *); void *arg; } ht__start_t;
static DWORD WINAPI ht__entry(LPVOID p) {
    ht__start_t s = *(ht__start_t *)p;
    HeapFree(GetProcessHeap(), 0, p);
    s.fn(s.arg);
    return 0;
}
/* Starts fn(arg) on a new thread. Returns 0 on success. */
static inline int ht_start(ht_thread *t, void *(*fn)(void *), void *arg) {
    ht__start_t *s = (ht__start_t *)HeapAlloc(GetProcessHeap(), 0, sizeof *s);
    if (!s) return -1;
    s->fn = fn, s->arg = arg;
    *t = CreateThread(NULL, 0, ht__entry, s, 0, NULL);
    if (!*t) { HeapFree(GetProcessHeap(), 0, s); return -1; }
    return 0;
}
static inline void ht_join(ht_thread t) { WaitForSingleObject(t, INFINITE); CloseHandle(t); }
static inline void ht_detach(ht_thread t) { CloseHandle(t); }

#else
#include <pthread.h>

typedef pthread_mutex_t ht_mutex;
typedef pthread_cond_t ht_cond;
typedef pthread_t ht_thread;
#define HT_MUTEX_INIT PTHREAD_MUTEX_INITIALIZER
#define HT_COND_INIT PTHREAD_COND_INITIALIZER

static inline void ht_lock(ht_mutex *m) { pthread_mutex_lock(m); }
static inline void ht_unlock(ht_mutex *m) { pthread_mutex_unlock(m); }
static inline void ht_wait(ht_cond *c, ht_mutex *m) { pthread_cond_wait(c, m); }
static inline void ht_signal(ht_cond *c) { pthread_cond_signal(c); }
static inline int ht_start(ht_thread *t, void *(*fn)(void *), void *arg) { return pthread_create(t, NULL, fn, arg); }
static inline void ht_join(ht_thread t) { pthread_join(t, NULL); }
static inline void ht_detach(ht_thread t) { pthread_detach(t); }
#endif

#endif
