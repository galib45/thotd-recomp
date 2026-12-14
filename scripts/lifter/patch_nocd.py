"""Makes the no-CD copy of THOTD.EXE that the lifter reads.

    python scripts/lifter/patch_nocd.py <THOTD.EXE> [<out.exe>]      (out: work/thotd_nocd.exe)
    python scripts/lifter/patch_nocd.py --check <THOTD.EXE>          (report only, write nothing)

The game asks Windows for the type of the drive it runs from (GetDriveTypeA)
and quits unless it is a CD-ROM (5). The patch changes that 5 to 3, a fixed
disk, at each such comparison. Where they are is found in the file (see
exe_tools.py), so any build of the game works, not one with known offsets.

It refuses, and writes nothing, when it finds no check, or a call to
GetDriveTypeA whose result it does not recognise: those need a person.
Exit status: 0 done (or already patched), 1 refused, 2 bad arguments.
"""
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import exe_tools  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))   # scripts/lifter/ -> the project


def main(argv):
    check_only = "--check" in argv
    args = [a for a in argv if a != "--check"]
    if not args or len(args) > 2:
        print(__doc__)
        return 2
    src = args[0]
    dst = args[1] if len(args) > 1 else os.path.join(ROOT, "work", "thotd_nocd.exe")
    try:
        pe = exe_tools.load(src)
    except (OSError, ValueError, Exception) as e:  # noqa: BLE001 -- pefile raises its own errors
        print(f"patch_nocd: cannot read {src}: {e}")
        return 1
    print(f"{src}: PE timestamp 0x{exe_tools.pe_stamp(pe):08X}")
    try:
        sites, unrecognized = exe_tools.find_cd_checks(pe)
    except LookupError as e:
        print(f"patch_nocd: {e}")
        return 1
    for s in sites:
        print(f"  CD check: {s}")
    for va in unrecognized:
        print(f"  GetDriveTypeA called at 0x{va:08X}, result not compared with a drive type: not patched")
    if unrecognized or not sites:
        print("patch_nocd: refused: " + ("no CD check found" if not sites else "a call whose check is not recognised")
              + "; nothing written")
        return 1
    todo = [s for s in sites if s.value == exe_tools.DRIVE_CDROM]
    if not todo:
        print("already patched (every check compares with 3)")
    if check_only:
        print(f"{len(todo)} of {len(sites)} check(s) need the patch")
        return 0
    data = bytearray(open(src, "rb").read())
    for s in todo:
        assert data[s.file_offset] == exe_tools.DRIVE_CDROM
        data[s.file_offset] = exe_tools.DRIVE_FIXED
    os.makedirs(os.path.dirname(os.path.abspath(dst)), exist_ok=True)
    with open(dst, "wb") as f:
        f.write(data)
    print(f"wrote {dst}: {len(todo)} byte(s) changed ({', '.join('0x%X' % s.file_offset for s in todo)})")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
