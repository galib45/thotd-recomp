/*
 * watcom_setjmp.c - the host half of the Watcom C runtime's setjmp/longjmp
 * pair (IMPLEMENTATION_PLAN.md T4), for The House of the Dead's task
 * scheduler (sub_0043E354) and its throw sites.
 *
 * The guest's Watcom runtime statically links its own __setjmp
 * (sub_00579744) and __longjmp (sub_00579783); pcrecomp's lifter only
 * recognises setjmp reached through the IAT (drive32.py:136), so neither got
 * a landing pad and the longjmp lifted as a plain C `ret` - it could not
 * resume mid-function, and the scheduler's list walk ran past its end
 * (the segfault at recomp_0017.c:2466).
 *
 * The fix, all outside pcrecomp/:
 *   - run_lift.py wraps drive32.lift_function_linear so the two functions
 *     that `call` sub_00579744 (sub_0043E354 and sub_00563490) get a
 *     RECOMP_EH_FRAME landing pad at the instruction after the call
 *     (eh_resume), and sub_00579783's body is replaced by a call into
 *     thotd_watcom_longjmp below.
 *   - src/eh_host.c provides the frame list (recomp_eh_push/pop/owner/
 *     resume) the pads need.
 *
 * sub_00579744 (setjmp) stays lifted as generated; it works. It stores to
 * buf: ebx, ecx, edx, esi, edi, ebp at +0,+4,+8,+0xC,+0x10,+0x14; the return
 * address at +0x18; the esp it returns with at +0x1C; segment registers at
 * +0x20..+0x2A; fs:[0] at +0x2C. Returns eax = 0.
 *
 * sub_00579783 (longjmp, reached by `jmp` with eax = buf, edx = value, so it
 * must not assume a return address on the guest stack) does, on the real CPU:
 *   - if fs:[0] changed since the setjmp (buf+0x2C), call RtlUnwind
 *     (sub_00596EAA) - the guest's own SEH unwind;
 *   - restore the segment registers from the buffer;
 *   - esp = buf[0x1C]; push buf[0x18]; then `ret` pops it, so control returns
 *     to the setjmp's caller with esp = buf[0x1C] and eax = value (1 if 0).
 *
 * Here the `ret` becomes recomp_eh_resume: the newest landing pad entered
 * above buf[0x1C] is the body that called setjmp, and the pad resumes at the
 * post-call address with the registers already restored. The win32hle host
 * implements RtlUnwind as a no-op (kernel32_crt.c:481), and the unwind hook
 * at [0xC685C0] is a bare `ret` (verified by disassembly: 0x586AFA = C3),
 * so both are skipped; a comment in thotd_watcom_longjmp notes where they
 * would go if they ever mattered.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "recomp_types.h"
#include "trace.h"

/* Entered as a plain C call from the dispatch override of sub_00579783
 * (run_lift.py emits `void sub_00579783(void) { thotd_watcom_longjmp(); }`),
 * with the guest registers in the globals (no RECOMP_LOCAL_REGS in this
 * build) and eax = buf, edx = value. Never returns. */
void thotd_watcom_longjmp(void) {
    uint32_t buf = g_eax, val = g_edx;
    uint32_t esp = MEM32(buf + 0x1C);
    uint32_t retaddr = MEM32(buf + 0x18);

    thotd_trace_longjmp(buf, val);

    /* The SEH chain changed since the setjmp: the guest calls RtlUnwind
     * (sub_00596EAA -> IAT 0x1390640). The win32hle RtlUnwind is a no-op
     * (kernel32_crt.c), so skipping the call changes nothing today; if a real
     * unwinding is ever needed this is where it goes. */

    recomp_ehframe_t *f = recomp_eh_owner(esp);
    if (!f) {
        /* Never guess a frame (R4): a throw from a stack the setjmp did not
         * save cannot be resumed. */
        fprintf(stderr, "[watcom-sj] FATAL: no setjmp frame for buf 0x%08X esp 0x%08X "
                        "(retaddr 0x%08X) from sub_%08X\n", buf, esp, retaddr, g_cur_func);
        abort();
    }

    /* Restore what setjmp saved, as the stub does (its `ret` returns with
     * esp = buf[0x1C], so the pushed return address is not part of it). */
    g_ebx = MEM32(buf);
    g_ecx = MEM32(buf + 4);
    g_esi = MEM32(buf + 0xC);
    g_edi = MEM32(buf + 0x10);
    g_ebp = MEM32(buf + 0x14);
    g_edx = MEM32(buf + 8);          /* the stub restores edx from buf+8 last */
    g_eax = val ? val : 1;           /* longjmp: 0 means 1 */
    g_esp = esp;
    /* Segment registers: the stub reloads them from buf+0x20..0x2A. The lift
     * models them as flat globals (recomp_types.h), and the setjmp saved the
     * same values it would restore, so reloading is a no-op; fs:[0] is not
     * restored by the stub either (it only compares it for RtlUnwind). */

    /* buf+0x18 is NOT the guest return address. RECOMP_CALL pushes the dummy
     * RECOMP_RETADDR (0xDEAD0000, recomp_types.h) instead of a real return
     * address, so the setjmp's `pop [eax+0x18]` saved that dummy - the post-
     * mortem core confirms buf+0x18 = 0xDEAD0000. Resuming there would hit the
     * landing pad's `default:` RECOMP_ITAIL(RECOMP_RETADDR), which is a no-op,
     * and the body would simply return instead of continuing. The real
     * continuation is the instruction after the `call 0x579744`, which
     * run_lift.py recorded in the owner frame's resume_at list - the same
     * source native32/eh32.c's longjmp shim reads. Each of the two setjmp
     * functions here has exactly one site (0x43E3B2, 0x563616), so the first
     * entry is unambiguous. */
    uint32_t resume = 0;
    for (const uint32_t *r = f->resume_at; r && *r && !resume; r++) resume = *r;
    if (!resume) {
        fprintf(stderr, "[watcom-sj] FATAL: owner frame sub_%08X has no resume address\n",
                f->func);
        abort();
    }

    thotd_trace_resume(resume, f->func);
    recomp_eh_resume(f, resume);
    /* not reached */
}
