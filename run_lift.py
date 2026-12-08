#!/usr/bin/env python3
"""Lift The House of the Dead (1998) into C for the thotd_recomp host.

    game/thotd_nocd.exe   -> src/recomp/gen/
    work/gamebios.dll     -> src/recomp/gen/gamebios/   (rebased to 0x02000000)

Run from anywhere:  uv run python run_lift.py

Writes src/recomp/gen/recomp_funcs.h and recomp_dispatch.c over both images.
The extra function seeds for the exe live in seeds.py (EXE_SEEDS); scan_missing.py
maintains that file.
"""
import json
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
PCRECOMP_TOOLS = os.path.join(ROOT, "pcrecomp", "tools")
for _sub in ("pe", "disasm", "lift"):
    sys.path.insert(0, os.path.join(PCRECOMP_TOOLS, _sub))
sys.path.insert(0, ROOT)

from drive32 import lift_image  # noqa: E402
from seeds import EXE_SEEDS  # noqa: E402

EXE = os.path.join(ROOT, "game", "thotd_nocd.exe")
DLL_SRC = os.path.join(ROOT, "game", "gamebios.dll")
DLL = os.path.join(ROOT, "work", "gamebios.dll")       # rebased copy
DLL_BASE = 0x02000000        # exe occupies 0x00400000-0x013F0000
WORK = os.path.join(ROOT, "work")
GEN = os.path.join(ROOT, "src", "recomp", "gen")
SPLIT = 400                  # functions per generated C file


DLL_SEEDS = ()               # gamebios.dll has no extra seeds yet


def log(msg):
    print(msg, flush=True)


def run(cmd):
    log("[*] " + " ".join(cmd))
    r = subprocess.run(cmd, cwd=ROOT)
    if r.returncode != 0:
        sys.exit(f"command failed ({r.returncode}): {' '.join(cmd)}")


def catalog(image, seeds, out_json):
    """disasm32 catalog for one image. disasm32 takes its seeds as a JSON
    file, so the seeds are written to a build intermediate under work/."""
    seed_file = out_json + ".seeds.json"
    with open(seed_file, "w") as f:
        json.dump([{"address": hex(a)} for a in seeds], f)
    run([sys.executable, os.path.join(PCRECOMP_TOOLS, "disasm", "disasm32.py"),
         image, "--output", out_json, "--seed-functions", seed_file])


def write_merged(out_dir, entries):
    """recomp_funcs.h + recomp_dispatch.c over every entry of every image."""
    os.makedirs(out_dir, exist_ok=True)
    with open(os.path.join(out_dir, "recomp_funcs.h"), "w", newline="\n") as f:
        f.write("/* Auto-generated function declarations - DO NOT EDIT */\n")
        f.write("#pragma once\n\n#include <stdint.h>\n\n")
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


def main():
    os.makedirs(WORK, exist_ok=True)

    # gamebios.dll rebased so it does not collide with the exe
    if not os.path.exists(DLL):
        run([sys.executable, os.path.join(PCRECOMP_TOOLS, "pe", "rebase.py"),
             os.path.dirname(DLL_SRC), WORK,
             f"{os.path.basename(DLL_SRC)}={hex(DLL_BASE)}"])

    entries = []
    for name, image, seeds, out_dir in (
        ("exe", EXE, EXE_SEEDS, GEN),
        ("gamebios", DLL, DLL_SEEDS, os.path.join(GEN, "gamebios")),
    ):
        cat = os.path.join(WORK, f"{name}.functions.json")
        catalog(image, seeds, cat)
        log(f"[*] {name}: {len(seeds)} extra seeds")
        _, found = lift_image(image, cat, out_dir, seeds=list(seeds),
                              split=SPLIT, log=log)
        entries += found

    entries.sort()
    write_merged(GEN, entries)
    log(f"[*] done: {len(entries)} dispatchable entries")


if __name__ == "__main__":
    main()
