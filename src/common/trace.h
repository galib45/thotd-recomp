/*
 * trace.h - host-side setjmp/longjmp trace (T1). See trace.c.
 */
#ifndef THOTD_TRACE_H
#define THOTD_TRACE_H
#include <stdint.h>

int  thotd_trace_sj_on(void);
void thotd_trace_setjmp(uint32_t buf);
void thotd_trace_longjmp(uint32_t buf, uint32_t val);
void thotd_trace_resume(uint32_t resume, uint32_t func);

/* Installed by main() before guest entry: replaces the dispatch entries for
 * the Watcom __setjmp/__longjmp stubs with tracing wrappers, and (once the
 * longjmp host shim exists) makes the wrapper the real host longjmp. */
void thotd_trace_install(void);

/* The host longjmp for the Watcom runtime (T4, watcom_setjmp.c). Reached as
 * a plain C call from the lifted longjmp's replaced body (scripts/lifter/run_lift.py). */
void thotd_watcom_longjmp(void);

#endif
