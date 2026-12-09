/*
 * eh_host.c - the landing-pad runtime for this host (IMPLEMENTATION_PLAN.md T2).
 *
 * pcrecomp's win32hle host does not include native32's eh32.c, so the
 * RECOMP_EH_FRAME landing pads the generated code may contain have no runtime
 * here. This file supplies the four functions recomp_types.h declares
 * (recomp_eh_push/pop/owner/resume), modelled on native32/ntposix.c:220-238
 * and native32/eh32.c:82-108 (read, not copied: no C++ EH dispatch, no MSVC
 * frame handlers, no import shims - only the guest setjmp/longjmp half that
 * The House of the Dead's Watcom runtime uses).
 *
 * The frame list is per thread: the game runs host threads (PipeWire audio),
 * and only the thread running lifted guest code ever pushes a frame. Frames
 * are stack-allocated inside the lifted body (RECOMP_EH_FRAME), so a frame
 * dies when its body returns; recomp_eh_pop tolerates a frame a longjmp
 * already dropped from the list.
 */
#include <stdint.h>
#include "recomp_types.h"

static __thread recomp_ehframe_t *t_frames;   /* newest first */

void recomp_eh_push(recomp_ehframe_t *f) { f->prev = t_frames; t_frames = f; }

void recomp_eh_pop(recomp_ehframe_t *f) {
    /* A longjmp past this frame already dropped it. */
    for (recomp_ehframe_t *p = t_frames; p; p = p->prev)
        if (p == f) { t_frames = f->prev; return; }
}

/* The newest frame entered above the guest esp a setjmp saved: the body that
 * called setjmp (native32/eh32.c:97-101). */
recomp_ehframe_t *recomp_eh_owner(uint32_t esp) {
    for (recomp_ehframe_t *f = t_frames; f; f = f->prev)
        if (f->entry_esp > esp) return f;
    return NULL;
}

/* Back into the body at `resume`, with the guest registers already set by the
 * caller. Never returns. Frames above f are dropped: the guest unwound them. */
void recomp_eh_resume(recomp_ehframe_t *f, uint32_t resume) {
    t_frames = f;
    f->resume = resume;
    g_cur_func = f->func;
    longjmp(f->jb, 1);
}
