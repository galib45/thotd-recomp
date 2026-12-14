/*
 * watcom_setjmp.c - the host half of the Watcom C runtime's setjmp/longjmp
 * pair (IMPLEMENTATION_PLAN.md T4), for The House of the Dead's task
 * scheduler (sub_0043E304 in the disc build) and its throw sites.
 *
 * The guest's Watcom runtime statically links its own __setjmp and
 * __longjmp (disc build 0x005796F4 / 0x00579733; 1998 retail build
 * 0x00579744 / 0x00579783). pcrecomp's lifter only recognises setjmp reached
 * through the IAT (drive32.py:136), so neither got a landing pad and the
 * longjmp lifted as a plain C `ret` - it returned through the host's call
 * chain instead of resuming after the setjmp, and the scheduler's handler
 * walk dereferenced a null list (AV at guest 0x43E37D).
 *
 * The fix, all outside third_party/pcrecomp/:
 *   - scripts/lifter/run_lift.py finds both routines from the image's code
 *     (scripts/lifter/exe_tools.py find_watcom_setjmp), gives every function that
 *     `call`s the setjmp a RECOMP_EH_FRAME landing pad at the instruction
 *     after the call (eh_resume), and replaces the longjmp's body with a call
 *     into thotd_watcom_longjmp below. The lift fails if either is missing.
 *   - the host provides the frame list (recomp_eh_push/pop/owner/resume):
 *     native32/eh32.c on Windows, src/linux/eh_host.c on Linux.
 *
 * The setjmp stays lifted as generated; it works. It stores to buf: ebx, ecx,
 * edx, esi, edi, ebp at +0,+4,+8,+0xC,+0x10,+0x14; the return address at
 * +0x18; the esp it returns with at +0x1C; segment registers at +0x20..+0x2A;
 * fs:[0] at +0x2C. Returns eax = 0.
 *
 * The longjmp (reached by `jmp` with eax = buf, edx = value, so it must not
 * assume a return address on the guest stack) does, on the real CPU:
 *   - if fs:[0] changed since the setjmp (buf+0x2C), RtlUnwind to that frame
 *     - the guest's own SEH unwind, which leaves fs:[0] = buf+0x2C;
 *   - restore the segment registers from the buffer;
 *   - esp = buf[0x1C]; push buf[0x18]; then `ret` pops it, so control returns
 *     to the setjmp's caller with esp = buf[0x1C] and eax = value (1 if 0).
 *
 * Here the `ret` becomes recomp_eh_resume: the newest landing pad entered
 * above buf[0x1C] is the body that called setjmp, and the pad resumes at the
 * post-call address with the registers already restored.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "recomp_types.h"
#include "trace.h"

/* Entered as a plain C call from the lifted longjmp's replaced body
 * (scripts/lifter/run_lift.py emits `void sub_XXXXXXXX(void) { thotd_watcom_longjmp(); }`),
 * with the guest registers in the globals (no RECOMP_LOCAL_REGS in this
 * build) and eax = buf, edx = value. Never returns. */
void thotd_watcom_longjmp(void) {
    uint32_t buf = g_eax, val = g_edx;
    uint32_t esp = MEM32(buf + 0x1C);
    uint32_t retaddr = MEM32(buf + 0x18);

    thotd_trace_longjmp(buf, val);

    /* The SEH chain changed since the setjmp: the guest unwinds to the frame
     * it saved (RtlUnwind), after which fs:[0] is that frame. The handlers of
     * the frames in between are not run (the Watcom code here installs none
     * that matter: win32hle's RtlUnwind is a no-op too), but the chain head is
     * put back, so no dead guest frame stays on it. */
    if (FS_BASE && MEM32(FS_BASE) != MEM32(buf + 0x2C))
        MEM32(FS_BASE) = MEM32(buf + 0x2C);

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
     * same values it would restore, so reloading is a no-op. */

    /* buf+0x18 is NOT the guest return address. RECOMP_CALL pushes the dummy
     * RECOMP_RETADDR (0xDEAD0000, recomp_types.h) instead of a real return
     * address, so the setjmp's `pop [eax+0x18]` saved that dummy. The real
     * continuation is the instruction after the setjmp call, which scripts/lifter/run_lift.py
     * recorded in the owner frame's resume_at list - the same source
     * native32/eh32.c's longjmp shim reads. Each setjmp caller here has
     * exactly one site, so the first entry is unambiguous. */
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
