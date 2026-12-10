"""Analysis of the game's 32-bit PE executable, with no addresses of its own.

Two things the build needs, found from the file instead of written down:

  find_cd_checks(pe)     where the game asks Windows whether it runs from a CD:
                         each call to GetDriveTypeA and the `cmp eax, 5`
                         (DRIVE_CDROM) after it. patch_nocd.py changes that 5 to
                         3 (DRIVE_FIXED), so a hard-drive install is accepted.

  find_data_in_code(pe)  ranges inside the code section that are data. Watcom
                         puts tables in its code section, and the disassembler
                         takes bytes that happen to decode for code, so the lift
                         carried 113 copies of one table (46 MB). Found by their
                         relocations: instructions that hold an address have
                         irregularly spaced relocations, a table has dozens at
                         one stride.

Both need pefile and capstone (the lifter's own requirements).
"""
import struct

import pefile
from capstone import Cs, CS_ARCH_X86, CS_MODE_32

DRIVE_CDROM, DRIVE_FIXED = 5, 3
IMAGE_SCN_CNT_CODE = 0x20
IMAGE_SCN_MEM_EXECUTE = 0x20000000


def load(path):
    """The PE at `path`, with its imports and relocations parsed."""
    pe = pefile.PE(path)
    pe.parse_data_directories()
    if pe.FILE_HEADER.Machine != 0x14C:
        raise ValueError(f"{path}: not a 32-bit x86 executable")
    return pe


def code_sections(pe):
    """The sections that hold code (Watcom's BEGTEXT, MSVC's .text)."""
    return [s for s in pe.sections
            if s.SizeOfRawData and (s.Characteristics & (IMAGE_SCN_CNT_CODE | IMAGE_SCN_MEM_EXECUTE))]


def _va(pe, s, off_in_section):
    return pe.OPTIONAL_HEADER.ImageBase + s.VirtualAddress + off_in_section


def _file_offset(pe, va):
    base = pe.OPTIONAL_HEADER.ImageBase
    for s in pe.sections:
        if s.SizeOfRawData and base + s.VirtualAddress <= va < base + s.VirtualAddress + s.SizeOfRawData:
            return va - base - s.VirtualAddress + s.PointerToRawData
    return None


def _import_slot(pe, name):
    """The IAT slot's address of an imported function, or None."""
    base = pe.OPTIONAL_HEADER.ImageBase
    for entry in getattr(pe, "DIRECTORY_ENTRY_IMPORT", []):
        for imp in entry.imports:
            if imp.name == name:
                return imp.address if imp.address >= base else base + imp.address
    return None


# ---------------------------------------------------------------------------
# The CD check
# ---------------------------------------------------------------------------

class CdSite:
    """One `cmp eax, imm` on GetDriveTypeA's result."""

    def __init__(self, call_va, cmp_va, file_offset, value, text):
        self.call_va, self.cmp_va, self.file_offset = call_va, cmp_va, file_offset
        self.value, self.text = value, text

    def __repr__(self):
        return (f"call 0x{self.call_va:08X}, {self.text} at 0x{self.cmp_va:08X} "
                f"(file 0x{self.file_offset:X}, value {self.value})")


def find_cd_checks(pe):
    """Every call to GetDriveTypeA, with the comparison of its result.

    Returns (sites, unrecognized): sites are CdSite objects; unrecognized are the
    VAs of calls whose result is not compared the way this knows (nothing is
    patched there: a person should look). Raises LookupError if the executable
    does not import GetDriveTypeA at all."""
    slot = _import_slot(pe, b"GetDriveTypeA")
    if slot is None:
        raise LookupError("the executable does not import GetDriveTypeA: no CD check of that kind")
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    sites, unrecognized, calls = [], [], []
    data = pe.__data__
    for s in code_sections(pe):
        raw = data[s.PointerToRawData:s.PointerToRawData + s.SizeOfRawData]
        direct = b"\xff\x15" + struct.pack("<I", slot)          # call dword ptr [slot]
        thunk = b"\xff\x25" + struct.pack("<I", slot)           # jmp  dword ptr [slot] (a stub others call)
        i = raw.find(direct)
        while i >= 0:
            calls.append(_va(pe, s, i))
            i = raw.find(direct, i + 1)
        j = raw.find(thunk)
        while j >= 0:                                            # calls to such a stub: E8 rel32
            stub = _va(pe, s, j)
            for s2 in code_sections(pe):
                raw2 = data[s2.PointerToRawData:s2.PointerToRawData + s2.SizeOfRawData]
                for k in range(len(raw2) - 4):
                    if raw2[k] == 0xE8 and _va(pe, s2, k) + 5 + struct.unpack_from("<i", raw2, k + 1)[0] == stub:
                        calls.append(_va(pe, s2, k))
            j = raw.find(thunk, j + 1)
    for call_va in sorted(set(calls)):
        off = _file_offset(pe, call_va)
        found = None
        for ins in list(md.disasm(data[off:off + 64], call_va))[1:9]:
            if ins.mnemonic in ("ret", "jmp") and not ins.op_str.startswith("0x"):
                break
            if ins.mnemonic == "cmp" and ins.op_str.startswith("eax, "):
                b = bytes(ins.bytes)
                if b[:2] == b"\x83\xf8":                          # cmp eax, imm8
                    found = CdSite(call_va, ins.address, _file_offset(pe, ins.address) + 2, b[2],
                                   f"cmp eax, {b[2]}")
                elif b[0] == 0x3D:                                # cmp eax, imm32
                    found = CdSite(call_va, ins.address, _file_offset(pe, ins.address) + 1, b[1],
                                   f"cmp eax, {struct.unpack_from('<I', b, 1)[0]}")
                break
        if found and found.value in (DRIVE_CDROM, DRIVE_FIXED):
            sites.append(found)
        else:
            unrecognized.append(call_va)
    return sites, unrecognized


# ---------------------------------------------------------------------------
# Data in the code section
# ---------------------------------------------------------------------------

MIN_RUN = 32          # a table: at least this many relocations at one stride
MAX_STRIDE = 256


def _import_thunks(pe, raw, s):
    """Offsets (in the section) where `jmp [iat]` import stubs start, 3 in a row or more."""
    base = pe.OPTIONAL_HEADER.ImageBase
    lo = hi = None
    for entry in getattr(pe, "DIRECTORY_ENTRY_IMPORT", []):
        for imp in entry.imports:
            a = imp.address if imp.address >= base else base + imp.address
            lo = a if lo is None else min(lo, a)
            hi = a if hi is None else max(hi, a)
    out = []
    if lo is None:
        return out
    k = 0
    while k + 6 <= len(raw):
        run = 0
        while k + 6 * (run + 1) <= len(raw) and raw[k + 6 * run:k + 6 * run + 2] == b"\xff\x25" \
                and lo <= struct.unpack_from("<I", raw, k + 6 * run + 2)[0] <= hi:
            run += 1
        if run >= 3:
            out.append(k)
            k += 6 * run
        else:
            k += 1
    return out


def _run_is_code(raw, sec_va, relocs, stride):
    """True when the relocations of a run belong to instructions, not to records.

    An instruction that holds an address (mov [abs], reg; jmp [abs]) repeats at a
    constant stride when it is unrolled, and its relocation sits at the address
    field. So: at most 24 sampled relocations, and for each, is there an
    instruction starting a few bytes earlier, no longer than the stride, with its
    displacement or immediate exactly at the relocation? Three in four is code.
    A table's record (16 bytes, or a bare 4-byte pointer) never decodes like
    that: no instruction is that long, or that short with a 4-byte field."""
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    md.detail = True
    step = max(1, len(relocs) // 24)
    sample = relocs[::step][:24]
    hits = 0
    for r in sample:
        at = r - sec_va
        for o in range(1, 11):
            if at - o < 0:
                break
            ins = next(md.disasm(raw[at - o:at - o + 16], at - o), None)
            if ins and o + 4 <= ins.size <= stride and (ins.disp_offset == o or ins.imm_offset == o):
                hits += 1
                break
    return hits * 4 >= len(sample) * 3


def find_data_in_code(pe):
    """Ranges (lo, hi) of virtual addresses in the code section that are data.

    Each is a table found by its relocations, widened back over the zero
    padding to the last instruction before it, and forward to the import stubs
    if they follow close behind. Returns [] when there is no relocation table
    (nothing to go on). Prefer a narrow answer: only runs of MIN_RUN or more."""
    if not hasattr(pe, "DIRECTORY_ENTRY_BASERELOC"):
        return []
    base = pe.OPTIONAL_HEADER.ImageBase
    data = pe.__data__
    ranges = []
    for s in code_sections(pe):
        sec_lo, sec_hi = s.VirtualAddress, s.VirtualAddress + s.SizeOfRawData
        rel = sorted(e.rva for blk in pe.DIRECTORY_ENTRY_BASERELOC for e in blk.entries
                     if e.type == pefile.RELOCATION_TYPE["IMAGE_REL_BASED_HIGHLOW"] and sec_lo <= e.rva < sec_hi)
        raw = data[s.PointerToRawData:s.PointerToRawData + s.SizeOfRawData]
        thunks = _import_thunks(pe, raw, s)
        i = 0
        while i + 1 < len(rel):
            stride = rel[i + 1] - rel[i]
            j = i + 1
            while j + 1 < len(rel) and rel[j + 1] - rel[j] == stride:
                j += 1
            if 4 <= stride <= MAX_STRIDE and j - i + 1 >= MIN_RUN \
                    and not _run_is_code(raw, s.VirtualAddress, rel[i:j + 1], stride):
                first, last = rel[i] - s.VirtualAddress, rel[j] - s.VirtualAddress
                lo = first
                while lo > 0 and raw[lo - 1] == 0:               # the padding after the last instruction
                    lo -= 1
                hi = last + stride                               # one past the last record
                near = [t for t in thunks if hi <= t <= hi + 512]
                if near:
                    hi = near[0]                                 # a header and padding, then the stubs
                ranges.append((base + s.VirtualAddress + lo, base + s.VirtualAddress + hi, stride, j - i + 1))
            i = max(j, i + 1)
    # merge overlaps
    ranges.sort()
    merged = []
    for lo, hi, stride, n in ranges:
        if merged and lo <= merged[-1][1]:
            merged[-1] = (merged[-1][0], max(hi, merged[-1][1]), merged[-1][2], merged[-1][3] + n)
        else:
            merged.append((lo, hi, stride, n))
    return merged


# The Watcom runtime's own setjmp/longjmp, linked into the exe (no import).
# setjmp: mov [eax],ebx; mov [eax+4],ecx; mov [eax+8],edx; mov [eax+0Ch],esi;
#         mov [eax+10h],edi; mov [eax+14h],ebp; pop [eax+18h]; mov [eax+1Ch],esp
# longjmp: push edx; push eax; mov ebp,esp; push eax; mov eax,[eax+2Ch];
#          cmp eax,fs:[0]
WATCOM_SETJMP_SIG = bytes.fromhex("8918 894804 895008 89700c 897810 896814 8f4018 89601c")
WATCOM_LONGJMP_SIG = bytes.fromhex("52 50 89e5 50 8b402c 643b0500000000")


def _find_unique(pe, sig, what):
    hits = []
    for s in code_sections(pe):
        raw = s.get_data()[:s.SizeOfRawData]
        at = raw.find(sig)
        while at >= 0:
            hits.append(_va(pe, s, at))
            at = raw.find(sig, at + 1)
    if len(hits) != 1:
        raise ValueError(f"Watcom {what}: expected one match of its code, found {len(hits)}"
                         + (" at " + ", ".join(f"0x{h:08X}" for h in hits) if hits else ""))
    return hits[0]


def find_watcom_setjmp(pe):
    """(setjmp VA, longjmp VA) of the statically linked Watcom runtime pair.
    Raises if either is missing or ambiguous: the lift must not go on without
    them (longjmp would lift as a plain return and crash the scheduler)."""
    return (_find_unique(pe, WATCOM_SETJMP_SIG, "setjmp"),
            _find_unique(pe, WATCOM_LONGJMP_SIG, "longjmp"))


def pe_stamp(pe):
    """The PE TimeDateStamp: which build of the executable this is."""
    return pe.FILE_HEADER.TimeDateStamp
