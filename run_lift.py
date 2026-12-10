#!/usr/bin/env python3
"""Lift The House of the Dead (1998) into C for the thotd_recomp host.

    work/thotd_nocd.exe   -> src/recomp/gen/   (the CD-patched exe, README step 2-3)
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
from pe_analyze import analyze_pe  # noqa: E402
from drive32 import lift_image  # noqa: E402
from seeds import EXE_SEEDS  # noqa: E402

# ---------------------------------------------------------------------------
# Watcom setjmp/longjmp (IMPLEMENTATION_PLAN.md T3/T4).
#
# The exe's Watcom C runtime statically links its own __setjmp and __longjmp
# (0x005796F4 / 0x00579733 in the disc build, 0x00579744 / 0x00579783 in the
# 1998 retail build). Their addresses are found from the image's code
# (exe_tools.find_watcom_setjmp) in main(), so any build works and a build
# without them fails the lift loudly. drive32 only recognises setjmp reached through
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
WATCOM_SETJMP = None         # set by main() from the image
WATCOM_LONGJMP = None
WATCOM_PADS = []             # (function, resume VA) of every landing pad made
WATCOM_SHIMMED = []          # functions replaced by the longjmp shim
_orig_lift_function_linear = drive32.lift_function_linear


def _patched_lift_function_linear(lifter, name, insns, leaders, addr, **kw):
    if WATCOM_LONGJMP is not None and addr == WATCOM_LONGJMP:
        # Reached only by tail `jmp` (never `call`ed): no return address to
        # honour; the host shim reads eax/edx from the globals.
        WATCOM_SHIMMED.append(addr)
        return ('void %s(void) { thotd_watcom_longjmp(); }\n' % name)
    sj = [i.address + i.size for i in insns
          if WATCOM_SETJMP is not None
          and i.mnemonic == 'call' and i.operands
          and i.operands[0].type == 2  # capstone X86_OP_IMM
          and (i.operands[0].imm & 0xFFFFFFFF) == WATCOM_SETJMP]
    if sj:
        WATCOM_PADS.extend((addr, r) for r in sj)
        kw['eh_resume'] = sorted(set(kw.get('eh_resume') or ()) | set(sj))
        if kw.get('eh_off') is None:
            kw['eh_off'] = 1
    return _orig_lift_function_linear(lifter, name, insns, leaders, addr, **kw)


drive32.lift_function_linear = _patched_lift_function_linear

# The executable to lift: the game with its CD check already patched (README,
# "How to patch"), placed in work\ by hand. The lifter only lifts; it patches nothing.
EXE = os.path.join(ROOT, "work", "thotd_nocd.exe")
DLL_SRC = os.path.join(ROOT, "game", "gamebios.dll")
DLL = os.path.join(ROOT, "work", "gamebios.dll")       # rebased copy
DLL_BASE = 0x02000000        # exe occupies 0x00400000-0x013F0000
WORK = os.path.join(ROOT, "work")
GEN = os.path.join(ROOT, "src", "recomp", "gen")
SPLIT = 400                  # functions per generated C file


DLL_SEEDS = ()               # gamebios.dll has no extra seeds yet

# ---------------------------------------------------------------------------
# Data in the code section. Watcom keeps tables in its code section, and the
# disassembler takes any bytes that happen to decode for code. One table here
# (256 sixteen-byte records of relocated pointers, then a descriptor) was lifted
# as 113 overlapping functions: 46 MB of a 47 MB file, and nothing runs it. The
# ranges are found from the executable's relocations (tools/exe_tools.py), so
# any build works; the catalogued entries and seeds inside them are dropped.
# ---------------------------------------------------------------------------
sys.path.insert(0, os.path.join(ROOT, "tools"))
import exe_tools  # noqa: E402


def lift_catalog(src, dst, seeds, data_ranges):
    """A copy of the disassembler's catalog without the entries inside the data
    ranges, and the seed list without them. src is left as it is (it is cached)."""
    def in_data(a):
        return any(lo <= a < hi for lo, hi, _, _ in data_ranges)
    with open(src) as f:
        data = json.load(f)
    kept = [fn for fn in data["functions"] if not in_data(fn["address"])]
    dropped = len(data["functions"]) - len(kept)
    data["functions"] = kept
    with open(dst, "w") as f:
        json.dump(data, f)
    kept_seeds = [a for a in seeds if not in_data(a)]
    log(f"[*] lift catalog: {len(kept)} entries ({dropped} inside data dropped), "
        f"{len(seeds) - len(kept_seeds)} seed(s) dropped, {len(kept_seeds)} seeds")
    return kept_seeds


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


def write_merged(out_dir, entries, entry_va):
    """recomp_funcs.h + recomp_dispatch.c over every entry of every image. entry_va: the
    lifted image's entry point (its PE header's), where the host starts the game."""
    os.makedirs(out_dir, exist_ok=True)
    with open(os.path.join(out_dir, "recomp_funcs.h"), "w", newline="\n") as f:
        f.write("/* Auto-generated function declarations - DO NOT EDIT */\n")
        f.write("#pragma once\n\n#include <stdint.h>\n\n")
        # The Watcom longjmp's body calls the host's shim
        # (src/common/watcom_setjmp.c); declare it for the generated file.
        f.write("void thotd_watcom_longjmp(void);  /* src/common/watcom_setjmp.c */\n\n")
        f.write(f"/* {len(entries)} recompiled functions */\n\n")
        # the lifted image's entry point: the host starts the game here, whichever exe it loaded for resources
        f.write("extern const uint32_t recomp_entry_va;\n\n")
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
        f.write(f"const uint32_t recomp_entry_va = 0x{entry_va:08X}u;\n")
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
    if not os.path.isfile(EXE):
        sys.exit(f"{EXE} is missing: put the CD-patched game executable there first (README, Build)")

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
        pe = exe_tools.load(image)
        global WATCOM_SETJMP, WATCOM_LONGJMP
        try:
            WATCOM_SETJMP, WATCOM_LONGJMP = exe_tools.find_watcom_setjmp(pe)
        except ValueError as e:
            sys.exit(f"{image}: {e}")
        log(f"[*] watcom: setjmp 0x{WATCOM_SETJMP:08X}, longjmp 0x{WATCOM_LONGJMP:08X}")
        data_ranges = exe_tools.find_data_in_code(pe)
        for lo, hi, stride, n in data_ranges:
            log(f"[*] data in the code section: 0x{lo:08X}-0x{hi:08X} ({n} records of {stride} bytes): not lifted")
        seeds = lift_catalog(cat, fixed, seeds, data_ranges)
        _, found = lift_image(image, fixed, out_dir, seeds=list(seeds),
                              split=SPLIT, log=log)
        entries += found

    # Without these the longjmp lifts as a plain return into the host's call
    # chain and the task scheduler (sub_0043E304) walks a null list: fail here.
    pads = sorted(set(WATCOM_PADS))
    log(f"[*] watcom: {len(pads)} setjmp landing pad(s): "
        + ", ".join(f"sub_{f:08X}@0x{r:08X}" for f, r in pads))
    if not pads or not WATCOM_SHIMMED:
        sys.exit("watcom setjmp/longjmp hooks did not apply "
                 f"(pads {len(pads)}, longjmp shim {len(WATCOM_SHIMMED)}): refusing to write a lift that crashes")

    entries.sort()
    info = analyze_pe(EXE)
    entry_va = info.image_base + info.entry_point_rva
    log(f"[*] entry point 0x{entry_va:08X}")
    write_merged(GEN, entries, entry_va)
    keep_unchanged_mtimes(snap)
    log(f"[*] done: {len(entries)} dispatchable entries")


if __name__ == "__main__":
    main()
