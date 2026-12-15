# Windows build with zig cc: research notes

**Status: runs.** The zig-built game (`x86-windows-gnu`) runs on the Windows 11 build machine
(2026-12-15). Debug: the menus, a stage and the hotkeys work (the maintainer's longer run). Release
(`-Drelease`): the attract mode at 58 to 60 game frames/s with native 2x (20 s runs), after the fix in
"The release crash" below. The earlier exit code 3 was zig's C sanitizer (UBSan), not the FPU.
`build.zig` (in the repository root, branch `zig-build`) now builds Windows and Linux, and the
launcher's Recompile uses it; `docs/building.md` has the state, `docs/roadmap.md` the proposed pcrecomp
changes. The research below was done in a scratch tree, `D:\galib\projects\thotd-zig`.

---

## The crash and its fix

zig turns on UBSan (`sanitize_c = .full`) for C in Debug and ReleaseSafe builds. A `build.zig` with
`preferred_optimize_mode` offers only `-Drelease`, so a plain `zig build` is Debug, with UBSan on.

The lifted code reads guest memory through casts such as `*(double*)ADDR(esp + 8)` and
`MEM32(...)`. The guest's esp is only 4-byte aligned, as x86 allows, and UBSan stops the process at
the first misaligned load. The log (`THOTD_LOG=<file>`) shows it:

```
thread 19840 panic: load of misaligned address 0x3ffffe24 for type 'double', which requires 8 byte alignment
src\recomp\gen\recomp_0026.c:2142 in sub_0058DD1C
    fp_push(*(double*)ADDR(esp + 0x8)); /* 0x0058DD4A: fld qword ptr [esp + 8] */
```

The panic ends the process with exit code 3. The call trace (`--calltrace`) ends at `sub_0058DD1C`
because that is the first lifted function to load a misaligned `double`, nothing more.

Fix, in `build.zig`, on the game's module only:

```zig
.root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true, .sanitize_c = .off }),
```

## The release crash

With UBSan off, the ReleaseFast build still ended inside the game's `CreateWindowExA`, the first
native call during which Windows calls back into the game's window procedure. Bash showed exit code
1, the low byte of `0x80000001` (STATUS_GUARD_PAGE_VIOLATION, unhandled). A first-chance exception
logger saw only that one exception.

- Only `native32.c` matters: with it at `-O0` and the rest at ReleaseFast, the game runs.
  `-fno-omit-frame-pointer` alone does not help.
- `-mllvm -opt-bisect-limit=N` on `native32.c` (37735 steps, 16 build-and-run rounds): last good 19320,
  first bad 19321, `slp-vectorizer on native_bridge`.
- The assembly: in `native_bridge`'s in-place path, the vectoriser merges the saves of the TEB's
  `StackBase` and `StackLimit` into one `movsd` to `xmm0` before the `__asm` block and writes `xmm0`
  back after it. The asm's `call eax` runs Windows and the lifted window procedure, which clobber
  `xmm0`; clang's MS-style asm lists as clobbered only the registers the asm text names. The TEB is
  left with garbage stack bounds, so Windows no longer extends the thread's stack at its guard page.
- MSVC never keeps a value in a register across `__asm`, so its build is not affected.
- Fix in the zig build: `-fno-slp-vectorize` on `native32.c` only. The proper fix belongs in
  pcrecomp (no C values live across the asm call); see `docs/roadmap.md`.

### What the earlier notes got wrong

- **"x87 vs SSE2".** MSVC's x86 compiler also does `double` arithmetic in SSE2 by default (since
  VS2012), and the default MXCSR does not flush denormals. pcrecomp's x87 is plain C `double` code
  under both compilers. With UBSan off, the two checks the notes blamed give the right answers:
  `sub_00593666` compares `-inf` with `inf` (-1, a 387) and `sub_0058DD1C` (Watcom's Pentium FDIV
  check, 4195835 / 3145727) finds no bug.
- **"al = 3 is the exit code".** `sub_00593666` returns the FPU type in `al` (2 or 3). The process's
  exit code 3 came from the UBSan panic.
- **"Release also crashes the same way".** The release build crashed for a different reason (above).

---

## The zig build (Windows side)

- `build.zig` is written by hand. It lists `src/recomp/gen/` and pcrecomp's `win32hle/` itself, and
  finds the file that defines the renderer writers by its definition line, as CMakeLists.txt does.
  (The scratch tree generated `build.zig` from the MSVC Ninja build's commands, which cannot work on
  Linux.) `zig build recomp`, `zig build launcher`, `-Drelease`, `-Dgen-opt`, `-Dtrace`.
- Target `x86-windows-gnu` with `-D_MSC_VER=1944 -D_M_IX86=600`, `-fms-extensions -fasm-blocks
  -fwrapv`, and `-include src/windows/zig/zig_msvc_compat.h` (empty `DUMMYUNIONNAME` and
  `DUMMYSTRUCTNAME`, so mingw's headers keep MSVC's anonymous unions). `src/windows/zig/intrin/intrin.h`
  supplies `__rdtsc` and `__cpuidex`; `__readfsdword` and `__writefsdword` are clang builtins there.
- Links against the UCRT DLLs (`api-ms-win-crt-*`, Windows 10+), not a static CRT.
- Base 0x60000000, no dynamic base, 256 KB main stack, GUI subsystem: the MSVC build's layout.
- A baseline CPU (Pentium 4, SSE2), not the build machine's.

### `x86-windows-msvc` (tried earlier, compile and link only)

zig defines `_MSC_VER` and `_M_IX86` itself and uses MSVC's header layout, so no shim is needed, but
it links Microsoft's static CRT from an installed Visual Studio, so it does not remove that
dependency. It needs a definition of `__writefsdword`. Never run.

---

## Still to check

1. A long run of the release build (a stage, the F9 panel), and its frame rate against MSVC's
   `PCRECOMP_GEN_OPT=ON` build. clang optimises with strict aliasing, which the lifted code's type
   punning breaks in principle; the Linux clang build runs without `-fno-strict-aliasing`, so this
   is a risk, not a known fault.
2. `src/recomp/gen/recomp_0026.c` has two hand-added `fprintf` traces (`[trace-DD66]`,
   `[trace-DD1C]`) from this investigation. The next lift removes them.

---

## Wine

Unchanged and unrelated to zig: under Wine (GE-Proton 11-7 and 11-12) `0x00332000` to about
`0x00430000` is committed in every new process, so the game's `0x00400000` is never free, and no link
option moves it. The probes are in `docs/research/probes/` (`vq.c`, `mods.c`).
