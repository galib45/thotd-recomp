/*
 * trace.c - host-side setjmp/longjmp trace for the Watcom runtime pair
 * (IMPLEMENTATION_PLAN.md T1). Gated by THOTD_TRACE_SJ; zero cost when unset.
 *
 * The two stubs are found by scripts/lifter/run_lift.py from the image (exe_tools
 * find_watcom_setjmp; disc build: setjmp 0x005796F4, longjmp 0x00579733).
 * The longjmp's body is replaced by thotd_watcom_longjmp, which calls the
 * trace hooks below. Guest memory is read with MEM32, never written.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "recomp_types.h"
#include "recomp_funcs.h"
#include "trace.h"

int thotd_trace_sj_on(void) {
    static int on = -1;
    if (on < 0) on = getenv("THOTD_TRACE_SJ") ? 1 : 0;
    return on;
}

void thotd_trace_setjmp(uint32_t buf) {
    if (!thotd_trace_sj_on()) return;
    fprintf(stderr, "[sj] setjmp buf=0x%08X esp=0x%08X ret=0x%08X from sub_%08X\n",
            buf, g_esp, MEM32(g_esp), g_cur_func);
}

void thotd_trace_longjmp(uint32_t buf, uint32_t val) {
    if (!thotd_trace_sj_on()) return;
    fprintf(stderr, "[sj] longjmp buf=0x%08X val=%u esp=0x%08X ret=0x%08X from sub_%08X\n",
            buf, val, MEM32(buf + 0x1C), MEM32(buf + 0x18), g_cur_func);
}

void thotd_trace_resume(uint32_t resume, uint32_t func) {
    if (!thotd_trace_sj_on()) return;
    fprintf(stderr, "[sj] resume at 0x%08X in sub_%08X\n", resume, func);
}

/* The setjmp half needs no install hook. The setjmp is reached only by a
 * direct `call`, which the lifter emits as RECOMP_CALL - a plain C
 * call that never consults the dispatch table - so wrapping its dispatch entry
 * could not intercept it. (An earlier version wrote a wrapper over that entry
 * here; recomp_dispatch_table is `const` and lives in .rodata, so the write
 * faulted at startup - SIGSEGV in thotd_trace_install, before any guest code
 * ran and before the [pe] banner.) The observable half is the throw: the
 * longjmp logs through thotd_watcom_longjmp and the resume through
 * thotd_trace_resume, both of which fire on every guest longjmp. */
void thotd_trace_install(void) {
    /* nothing to install - see above. Kept so main() keeps a stable call. */
}
