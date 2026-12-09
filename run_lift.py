#!/usr/bin/env python3
"""Lift The House of the Dead (1998) into C for the thotd_recomp host.

    game/thotd_nocd.exe   -> src/recomp/gen/
    work/gamebios.dll     -> src/recomp/gen/gamebios/   (rebased to 0x02000000)

Run from anywhere:  uv run python run_lift.py

Writes src/recomp/gen/recomp_funcs.h and recomp_dispatch.c over both images.
The extra function seeds for the exe live in seeds.py (EXE_SEEDS); scan_missing.py
maintains that file.
"""
import hashlib
import json
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
PCRECOMP_TOOLS = os.path.join(ROOT, "pcrecomp", "tools")
for _sub in ("pe", "disasm", "lift"):
    sys.path.insert(0, os.path.join(PCRECOMP_TOOLS, _sub))
sys.path.insert(0, ROOT)

import drive32  # noqa: E402
from drive32 import lift_image  # noqa: E402
from seeds import EXE_SEEDS  # noqa: E402

# ---------------------------------------------------------------------------
# Watcom setjmp/longjmp (IMPLEMENTATION_PLAN.md T3/T4).
#
# The exe's Watcom C runtime statically links its own __setjmp (0x00579744)
# and __longjmp (0x00579783); drive32 only recognises setjmp reached through
# the IAT (drive32.py:136), so neither call site got a landing pad and the
# longjmp lifted as a plain C `ret` that cannot resume mid-function. Two
# changes, both from outside pcrecomp/ (pinned checkout; the monkeypatch
# depends on drive32's module-global lookup of lift_function_linear and its
# keyword names -- if that ever changes, fall back to post-processing the
# generated text, Alternative A in the plan):
#
#   1. Every function with a direct `call 0x579744` gets the instruction
#      after the call in its eh_resume list (eh_off 1), so generate.py emits
#      RECOMP_EH_FRAME + a resume label there. The runtime half is src/
#      eh_host.c + src/watcom_setjmp.c.
#   2. sub_00579783's lifted body is replaced by a call into the host's
#      thotd_watcom_longjmp (src/watcom_setjmp.c), which restores the saved
#      registers and longjmps into the landing pad. The symbol name stays in
#      the dispatch table: other lifted code reaches 0x579783 by `jmp`.
#
# generate.py resolves lift_function_linear as a module global at call time
# (drive32.py:183 calls it unqualified), so rebinding the attribute here
# takes effect for every lift.
# ---------------------------------------------------------------------------
WATCOM_SETJMP = 0x00579744
WATCOM_LONGJMP = 0x00579783
_orig_lift_function_linear = drive32.lift_function_linear


def _patched_lift_function_linear(lifter, name, insns, leaders, addr, **kw):
    if addr == WATCOM_LONGJMP:
        # Reached only by tail `jmp` (never `call`ed): no return address to
        # honour; the host shim reads eax/edx from the globals.
        return ('void %s(void) { thotd_watcom_longjmp(); }\n' % name)
    sj = [i.address + i.size for i in insns
          if i.mnemonic == 'call' and i.operands
          and i.operands[0].type == 2  # capstone X86_OP_IMM
          and (i.operands[0].imm & 0xFFFFFFFF) == WATCOM_SETJMP]
    if sj:
        kw['eh_resume'] = sorted(set(kw.get('eh_resume') or ()) | set(sj))
        if kw.get('eh_off') is None:
            kw['eh_off'] = 1
    return _orig_lift_function_linear(lifter, name, insns, leaders, addr, **kw)


drive32.lift_function_linear = _patched_lift_function_linear

EXE = os.path.join(ROOT, "game", "thotd_nocd.exe")
DLL_SRC = os.path.join(ROOT, "game", "gamebios.dll")
DLL = os.path.join(ROOT, "work", "gamebios.dll")       # rebased copy
DLL_BASE = 0x02000000        # exe occupies 0x00400000-0x013F0000
WORK = os.path.join(ROOT, "work")
GEN = os.path.join(ROOT, "src", "recomp", "gen")
SPLIT = 400                  # functions per generated C file


DLL_SEEDS = ()               # gamebios.dll has no extra seeds yet

# ---------------------------------------------------------------------------
# Two fixes to what the disassembler hands the lifter (both measured on the
# exe; see the notes in README.md, "Generated code size").
#
# TABLE: 0x595A30..0x596A48 is data, not code. It is 256 sixteen-byte records
# (a relocated pointer to 0x00C6DF78 and a few small fields), then a 24-byte
# descriptor that points back at 0x595A30. The code check accepted it (it
# decodes cleanly for 4 KB), so it became a function; each of the bytes that
# decode as a jump into the middle of a record became a new function, and
# those ran over the table again. 113 copies of the same 8,800 lines of
# `ffreep` and `add [eax], al`: 46 MB of the 47 MB file. Nothing runs it, so
# the catalogued entries inside the range are dropped, and seeds there too.
#
# SPAN: 0x58FD94..0x590A01 is one unrolled span loop of the rasteriser, inside
# sub_0058F7A6's body. 75 seeds point into it (the game reaches them through
# pointers, so each must stay dispatchable). A seed is a start, and a start
# stops the walk of the body that contains it, so each became its own copy of
# the loop to its end: 12.5 MB, and 51 copies of the hottest code competing
# for the instruction cache. Marked as aliases instead, drive32 makes each a
# stub that enters sub_0058F7A6's own labelled body.
# ---------------------------------------------------------------------------
# The same block the twin project's driver excludes (its DATA_IN_CODE): from the
# last function's ret to the import thunks. Records, descriptor and padding.
TABLE_LO, TABLE_HI = 0x00595A2C, 0x00596AD8     # data, not code: never lifted
SPAN_LO, SPAN_HI = 0x0058FD94, 0x00590A02       # span loop: seeds become aliases


def lift_catalog(src, dst, seeds):
    """A copy of the disassembler's catalog with the two fixes applied, and the
    seed list without the table's addresses. src is left as it is (it is cached)."""
    with open(src) as f:
        data = json.load(f)
    # The lowest span seed stays a start: it is the one body the loop is lifted
    # as (its walk reaches the other seeds, which then get labels in it). The
    # rest are aliases of that body.
    span = sorted(a for a in seeds if SPAN_LO <= a < SPAN_HI)
    alias = set(span[1:])
    if span:
        seeds_keep_start = {span[0]}
    else:
        seeds_keep_start = set()
    kept, have = [], set()
    dropped = 0
    for fn in data["functions"]:
        a = fn["address"]
        if TABLE_LO <= a < TABLE_HI:
            dropped += 1
            continue
        if a in alias:
            fn = dict(fn, entry_kind="alias")
        elif a in seeds_keep_start:
            fn = dict(fn, entry_kind="start")
        have.add(a)
        kept.append(fn)
    for a in sorted(alias - have):
        kept.append({"address": a, "name": "sub_%08X" % a, "entry_kind": "alias"})
    data["functions"] = kept
    with open(dst, "w") as f:
        json.dump(data, f)
    seeds = [a for a in seeds if not (TABLE_LO <= a < TABLE_HI)]
    log(f"[*] lift catalog: {len(kept)} entries ({dropped} in the data table dropped), "
        f"{len(alias)} span-loop seeds as aliases, {len(seeds)} seeds")
    return seeds


def log(msg):
    print(msg, flush=True)


def run(cmd):
    log("[*] " + " ".join(cmd))
    r = subprocess.run(cmd, cwd=ROOT)
    if r.returncode != 0:
        sys.exit(f"command failed ({r.returncode}): {' '.join(cmd)}")


def catalog_key(image, seeds):
    """What the catalog depends on: the image bytes, the seed list, and the
    disassembler's own sources. Same key -> the cached catalog is still right."""
    h = hashlib.sha256()
    with open(image, "rb") as f:
        h.update(f.read())
    h.update(json.dumps([hex(a) for a in seeds]).encode())
    for sub in ("disasm", "pe"):
        d = os.path.join(PCRECOMP_TOOLS, sub)
        for name in sorted(os.listdir(d)):
            if name.endswith(".py"):
                with open(os.path.join(d, name), "rb") as f:
                    h.update(f.read())
    return h.hexdigest()


def catalog(image, seeds, out_json):
    """disasm32 catalog for one image. disasm32 takes its seeds as a JSON
    file, so the seeds are written to a build intermediate under work/.
    The catalog is cached: disasm32 is single-threaded pure Python and takes
    about 75 s on the exe, so it only reruns when its inputs change."""
    key_file = out_json + ".key"
    key = catalog_key(image, seeds)
    if os.path.exists(out_json) and os.path.exists(key_file):
        with open(key_file) as f:
            if f.read() == key:
                log(f"[*] {os.path.basename(out_json)}: catalog cached (inputs unchanged)")
                return
    seed_file = out_json + ".seeds.json"
    with open(seed_file, "w") as f:
        json.dump([{"address": hex(a)} for a in seeds], f)
    run([sys.executable, os.path.join(PCRECOMP_TOOLS, "disasm", "disasm32.py"),
         image, "--output", out_json, "--seed-functions", seed_file])
    with open(key_file, "w") as f:
        f.write(key)


def write_merged(out_dir, entries):
    """recomp_funcs.h + recomp_dispatch.c over every entry of every image."""
    os.makedirs(out_dir, exist_ok=True)
    with open(os.path.join(out_dir, "recomp_funcs.h"), "w", newline="\n") as f:
        f.write("/* Auto-generated function declarations - DO NOT EDIT */\n")
        f.write("#pragma once\n\n#include <stdint.h>\n\n")
        # sub_00579783's body calls the host's Watcom longjmp shim
        # (src/watcom_setjmp.c); declare it for the generated file.
        f.write("void thotd_watcom_longjmp(void);  /* src/watcom_setjmp.c */\n\n")
        f.write(f"/* {len(entries)} recompiled functions */\n\n")
        for a in entries:
            f.write(f"void sub_{a:08X}(void);  /* 0x{a:08X} */\n")
    with open(os.path.join(out_dir, "recomp_dispatch.c"), "w", newline="\n") as f:
        f.write("/* Auto-generated dispatch table - DO NOT EDIT */\n\n")
        f.write('#include "recomp_types.h"\n#include "recomp_funcs.h"\n\n')
        f.write("const recomp_dispatch_entry_t recomp_dispatch_table[] = {\n")
        for a in entries:
            f.write(f"    {{ 0x{a:08X}u, sub_{a:08X} }},\n")
        f.write("};\n\n")
        f.write(f"const uint32_t recomp_dispatch_count = {len(entries)};\n")
    log(f"[*] wrote recomp_funcs.h and recomp_dispatch.c ({len(entries)} entries)")


def snapshot_gen(gen):
    """{path: (sha256, mtime_ns)} for the generated .c/.h files before a lift."""
    snap = {}
    for root, _, files in os.walk(gen):
        for f in files:
            if f.endswith((".c", ".h")):
                p = os.path.join(root, f)
                with open(p, "rb") as fh:
                    digest = hashlib.sha256(fh.read()).digest()
                snap[p] = (digest, os.stat(p).st_mtime_ns)
    return snap


def keep_unchanged_mtimes(snap):
    """A relift rewrites every file, which makes make recompile all 69 of them
    (-O0, serially) even where the text did not change. Where the content is
    identical to the snapshot, put the old mtime back so make skips the file.
    Files whose text changed keep their new mtime and rebuild as before."""
    kept = changed = 0
    for p, (digest, mtime_ns) in snap.items():
        try:
            with open(p, "rb") as fh:
                same = hashlib.sha256(fh.read()).digest() == digest
        except FileNotFoundError:
            changed += 1
            continue
        if same:
            os.utime(p, ns=(mtime_ns, mtime_ns))
            kept += 1
        else:
            changed += 1
    log(f"[*] generated files: {changed} changed, {kept} unchanged (mtime kept, not rebuilt)")


def main():
    os.makedirs(WORK, exist_ok=True)
    snap = snapshot_gen(GEN) if os.path.isdir(GEN) else {}

    # gamebios.dll is not lifted: its four imports are host shims
    # (src/gamebios_shim.c), so the build needs no DLL and no rebased copy.
    gb_gen = os.path.join(GEN, "gamebios")
    if os.path.isdir(gb_gen):
        import shutil
        shutil.rmtree(gb_gen)

    entries = []
    for name, image, seeds, out_dir in (
        ("exe", EXE, EXE_SEEDS, GEN),
    ):
        cat = os.path.join(WORK, f"{name}.functions.json")
        catalog(image, seeds, cat)
        log(f"[*] {name}: {len(seeds)} extra seeds")
        fixed = os.path.join(WORK, f"{name}.lift.functions.json")
        seeds = lift_catalog(cat, fixed, seeds)
        _, found = lift_image(image, fixed, out_dir, seeds=list(seeds),
                              split=SPLIT, log=log)
        entries += found

    entries.sort()
    write_merged(GEN, entries)
    keep_unchanged_mtimes(snap)
    log(f"[*] done: {len(entries)} dispatchable entries")


if __name__ == "__main__":
    main()
