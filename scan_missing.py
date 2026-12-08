#!/usr/bin/env python3
"""scan_missing.py — find callable VAs the lift missed, statically.

The runtime dies at the first dispatch miss (hle_call_guest from a shim:
wndproc, thread entry, timer callback...). Rather than relift once per crash,
collect every plausible function reference in one pass:

  1. code immediates: `push imm32` (0x68) and `mov r32, imm32` (0xB8-0xBF)
     in the code section — callback addresses the game passes to CreateWindowEx
     / CreateThread / SetTimer without ever `call`ing them.
  2. data dwords in the data sections — vtables, handler tables. (disasm32's
     own scan covers this, but it probes against decoded code; a second look
     with the same probe costs nothing.)

Candidates in the code range that are NOT in the dispatch table are probed
with disasm32's probes_as_function_body (decodes to a ret/tail-jmp, rejects
strings/tables/zero-fill). The survivors are merged into EXE_SEEDS in
seeds.py. Then run `uv run python run_lift.py`.

Usage:  uv run python scan_missing.py
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(ROOT, "pcrecomp", "tools", "disasm"))

import pefile  # noqa: E402
import disasm32 as dis  # noqa: E402
import run_lift  # noqa: E402
from seeds import EXE_SEEDS  # noqa: E402

EXE = run_lift.EXE
GEN = run_lift.GEN
CODE_LO, CODE_HI = 0x00410000, 0x00597000


class Section:
    """The section shape Disassembler reads (see its demo _Sec)."""

    def __init__(self, name, va, raw_off, raw_size, is_code):
        self.name, self.virtual_address = name, va
        self.raw_offset, self.raw_size = raw_off, raw_size
        self.virtual_size, self.is_code = raw_size, is_code


def dispatch_vas(gen_dir):
    vas = set()
    pat = re.compile(r"\{\s*(0x[0-9A-Fa-f]+)u,")
    with open(os.path.join(gen_dir, "recomp_dispatch.c")) as f:
        for line in f:
            m = pat.search(line)
            if m:
                vas.add(int(m.group(1), 16))
    return vas


def code_imm32_candidates(pe_data, code_sec):
    """push imm32 / mov r32, imm32 immediates in the code section."""
    out = set()
    base = CODE_LO  # absolute VA of the code section start
    data = pe_data[code_sec.raw_offset: code_sec.raw_offset + code_sec.raw_size]
    for i in range(len(data) - 4):
        b = data[i]
        if b == 0x68:                                   # push imm32
            v = int.from_bytes(data[i + 1:i + 5], "little")
            if CODE_LO <= v < CODE_HI:
                out.add(v)
        elif 0xB8 <= b <= 0xBF:                        # mov r32, imm32
            v = int.from_bytes(data[i + 1:i + 5], "little")
            if CODE_LO <= v < CODE_HI:
                out.add(v)
    return out


def data_dword_candidates(pe_data, sections):
    """Every dword in every non-code section that lands in the code range."""
    out = set()
    for s in sections:
        # .bss and friends: no raw data in the file (PointerToRawData == 0).
        if s.is_code or not s.raw_size or not s.raw_offset:
            continue
        data = pe_data[s.raw_offset: s.raw_offset + s.raw_size]
        for i in range(0, len(data) - 3):
            v = int.from_bytes(data[i:i + 4], "little")
            if CODE_LO <= v < CODE_HI:
                out.add(v)
    return out


SEEDS_FILE = os.path.join(ROOT, "seeds.py")


def write_seeds(seeds):
    """Rewrite the EXE_SEEDS tuple in seeds.py with the given addresses."""
    s = sorted(seeds)
    lines = [f"    " + ", ".join(f"0x{a:08X}" for a in s[i:i + 8]) + ","
             for i in range(0, len(s), 8)]
    with open(SEEDS_FILE) as f:
        text = f.read()
    head, sep, _ = text.partition("EXE_SEEDS = (")
    if not sep:
        sys.exit("EXE_SEEDS not found in seeds.py")
    with open(SEEDS_FILE, "w", newline="\n") as f:
        f.write(head + "EXE_SEEDS = (\n" + "\n".join(lines) + "\n)\n")


def main():
    pe = pefile.PE(EXE)
    base = pe.OPTIONAL_HEADER.ImageBase
    sections = []
    for s in pe.sections:
        name = s.Name.decode(errors="replace").strip("\0")
        # virtual_address stays an RVA: Disassembler adds image_base itself.
        sections.append(Section(name, s.VirtualAddress,
                                s.PointerToRawData, s.SizeOfRawData,
                                name == "BEGTEXT"))
    D = dis.Disassembler(pe.__data__, base, sections)

    have = dispatch_vas(GEN)
    code_sec = next(s for s in sections if s.is_code)

    imm = code_imm32_candidates(pe.__data__, code_sec)
    dat = data_dword_candidates(pe.__data__, sections)
    allc = imm | dat
    misses = sorted(v for v in allc if v not in have)
    print(f"code immediates: {len(imm)}, data dwords: {len(dat)}, "
          f"total candidates: {len(allc)}, missing from dispatch: {len(misses)}")

    ok = []
    for v in misses:
        if D.probes_as_function_body(v):
            ok.append(v)
            print(f"  SEED  0x{v:08X}{'  (imm)' if v in imm else ''}{'  (data)' if v in dat else ''}")
    print(f"probed OK: {len(ok)}")

    if ok:
        merged = set(EXE_SEEDS) | set(ok)
        write_seeds(merged)
        print(f"wrote seeds.py EXE_SEEDS: {len(merged)} seeds ({len(ok)} new)")


if __name__ == "__main__":
    main()