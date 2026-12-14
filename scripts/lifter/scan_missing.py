#!/usr/bin/env python3
"""scan_missing.py - find callable addresses the disassembler's own walk misses.

A function reached only through a pointer (a callback table, a vtable, a handler
stored in a variable) has no CALL naming it, so recursive descent never gets
there and it fails at run time ("ICALL: unresolved VA ...").

Every absolute address stored in the image, in data or inside an instruction,
has an entry in the executable's relocation table. So the pointers to code are
exactly the relocated dwords whose value lands in the code section: a function
pointer table, `push offset f`, `mov [var], offset f`, a jump table. A byte
pattern that merely looks like an address has no relocation and is ignored.
(An earlier version took every dword at every byte offset and accepted junk;
a seed in the middle of an instruction made the next catalogue decode its
neighbourhood at the wrong alignment, and the real functions vanished.)

Each candidate is then probed with disasm32's probes_as_function_body, and the
survivors are written to seeds.py, which they replace: the file is generated.
Then run `uv run python scripts/lifter/run_lift.py`. It needs the executable in work/ and
nothing generated; run it again after a different executable is put there.

Usage:  uv run python scripts/lifter/scan_missing.py
"""
import os
import sys

SCRIPTS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(SCRIPTS))  # the project root
sys.path.insert(0, SCRIPTS)
sys.path.insert(0, os.path.join(ROOT, "third_party", "pcrecomp", "tools", "disasm"))

import pefile  # noqa: E402
import disasm32 as dis  # noqa: E402
import exe_tools  # noqa: E402
import run_lift  # noqa: E402

EXE = run_lift.EXE
SEEDS_FILE = os.path.join(SCRIPTS, "seeds.py")


class Section:
    """The section shape Disassembler reads (see its demo _Sec)."""

    def __init__(self, name, va, raw_off, raw_size, is_code):
        self.name, self.virtual_address = name, va
        self.raw_offset, self.raw_size = raw_off, raw_size
        self.virtual_size, self.is_code = raw_size, is_code


def code_range(pe):
    """[lo, hi) over every code section, as virtual addresses."""
    base = pe.OPTIONAL_HEADER.ImageBase
    secs = exe_tools.code_sections(pe)
    return (min(base + s.VirtualAddress for s in secs),
            max(base + s.VirtualAddress + s.SizeOfRawData for s in secs))


def relocated_code_pointers(pe, lo, hi):
    """{address: where it is stored}: the relocated dwords that point into [lo, hi)."""
    if not hasattr(pe, "DIRECTORY_ENTRY_BASERELOC"):
        sys.exit(f"{EXE} has no relocation table: its pointers cannot be told from other numbers")
    base = pe.OPTIONAL_HEADER.ImageBase
    data = pe.__data__
    out = {}
    for blk in pe.DIRECTORY_ENTRY_BASERELOC:
        for e in blk.entries:
            if e.type != pefile.RELOCATION_TYPE["IMAGE_REL_BASED_HIGHLOW"]:
                continue
            off = pe.get_offset_from_rva(e.rva)
            if off is None or off + 4 > len(data):
                continue
            v = int.from_bytes(data[off:off + 4], "little")
            if lo <= v < hi:
                out.setdefault(v, base + e.rva)
    return out


def write_seeds(seeds):
    """Rewrite the EXE_SEEDS tuple in seeds.py with the given addresses."""
    s = sorted(seeds)
    lines = ["    " + ", ".join(f"0x{a:08X}" for a in s[i:i + 8]) + ","
             for i in range(0, len(s), 8)]
    with open(SEEDS_FILE) as f:
        text = f.read()
    head, sep, _ = text.partition("EXE_SEEDS = (")
    if not sep:
        sys.exit("EXE_SEEDS not found in seeds.py")
    with open(SEEDS_FILE, "w", newline="\n") as f:
        f.write(head + "EXE_SEEDS = (\n" + "\n".join(lines) + "\n)\n")


def main():
    if not os.path.isfile(EXE):
        sys.exit(f"{EXE} is missing: make it with scripts/lifter/patch_nocd.py first (README)")
    pe = pefile.PE(EXE)
    base = pe.OPTIONAL_HEADER.ImageBase
    sections = []
    for s in pe.sections:
        name = s.Name.decode(errors="replace").strip("\0")
        # virtual_address stays an RVA: Disassembler adds image_base itself.
        sections.append(Section(name, s.VirtualAddress, s.PointerToRawData, s.SizeOfRawData,
                                bool(s.Characteristics & exe_tools.IMAGE_SCN_CNT_CODE)))
    D = dis.Disassembler(pe.__data__, base, sections)

    lo, hi = code_range(pe)
    cands = relocated_code_pointers(pe, lo, hi)
    in_data = {v for v, at in cands.items() if not lo <= at < hi}
    print(f"code 0x{lo:08X}-0x{hi:08X}: {len(cands)} relocated pointers into it "
          f"({len(in_data)} stored in data, {len(cands) - len(in_data)} in instructions)")

    ok = sorted(v for v in cands if D.probes_as_function_body(v))
    print(f"probed OK: {len(ok)} of {len(cands)}")
    write_seeds(ok)
    print(f"wrote seeds.py EXE_SEEDS: {len(ok)} seeds")


if __name__ == "__main__":
    main()
