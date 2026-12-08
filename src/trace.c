/*
 * trace.c - host-side setjmp/longjmp trace for the Watcom runtime pair
 * (IMPLEMENTATION_PLAN.md T1). Gated by THOTD_TRACE_SJ; zero cost when unset.
 *
 * The two stubs are ordinary lifted C functions (sub_00579744 = __setjmp,
 * sub_00579783 = __longjmp), so the trace hooks are installed at dispatch
 * time by wrapping those two symbols (see thotd_trace_install below and the
 * override in run_lift.py). Guest memory is read with MEM32, never written.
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

/* The setjmp half needs no install hook. sub_00579744 is reached only by a
 * direct `call 0x579744`, which the lifter emits as RECOMP_CALL - a plain C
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
