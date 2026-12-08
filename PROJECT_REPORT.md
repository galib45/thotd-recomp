# Project report: thotd-recomp

## 1. Goal

Build a **static recompilation** of *The House of the Dead* (1998) that runs as a **native Linux binary** with no Wine, Proton, or other translation layer.

- Input: the user's patched `game/thotd_nocd.exe` and `game/gamebios.dll` (originals kept as `gamebios.dll.orig`).
- Method: lift the x86 PE code to C with the vendored **pcrecomp** toolchain, then compile the C with a Win32 HLE host (`pcrecomp/runtime/win32hle`) that implements the Windows APIs on libc, POSIX, SDL2, and PipeWire.
- Constraints from the user:
  - Use `uv` for all Python (`uv run`, never bare `python`).
  - Do not modify anything inside `pcrecomp/`. Project changes go in `src/`, the project root, or `CMakeLists.txt`.
  - `run_lift.py` is project-specific and takes no CLI flags.
  - Seeds live in Python (`seeds.py`), not JSON.

## 2. Current layout

```
thotd-recomp/
  CMakeLists.txt            build: src/ + win32hle glob + generated code + SDL2/SDL2_ttf (pkg-config)
  run_lift.py               lift driver (no flags): exe + rebased gamebios -> src/recomp/gen/
  seeds.py                  EXE_SEEDS: 15,722 extra function addresses for the exe
  scan_missing.py           static scanner; probes candidates, appends survivors to seeds.py
  src/
    main.c                  host entry: map gamebios, map exe, bind imports, chdir, C: drive, run
    watcom_sections.c       Watcom fix: copies raw section data after pcrecomp maps the image
    gamebios_exports.h      30 gamebios exports with their guest VAs
    recomp/gen/             generated C: recomp_funcs.h, recomp_dispatch.c, ~70 recomp_NNNN.c, gamebios/
  pcrecomp/                 vendored toolchain (git checkout, currently clean, DO NOT EDIT)
  work/                     build intermediates: rebased gamebios.dll, *.functions.json, logs
  game/                     user's game data and patched binaries (copyrighted; never publish)
  build/                    CMake build tree
```

**Commands** (run from project root):
- Lift: `uv run python run_lift.py`
- Find missing functions: `uv run python scan_missing.py`
- Build: `cmake -S . -B build && cmake --build build -j$(nproc)`
- Run: `./build/thotd_recomp` (about 25 s timeout is typical while debugging)
- Core dumps: `coredumpctl` and `gdb -batch -ex bt build/thotd_recomp <core>`

## 3. How the pipeline works

1. **Binary patches already applied by the user:**
   - Exe CD check: `cmp eax,5` changed to `cmp eax,3` at VA 0x0041199C and 0x0057A5B4. This accepts a fixed-drive install.
   - `gamebios.dll`: `gbInitDeviceDriver` at 0x020010B5 stubbed to succeed.
2. **gamebios.dll is rebased** to 0x02000000 (`work/gamebios.dll`) because the exe occupies 0x00400000 to 0x013F0000 and a static recomp cannot relocate at run time.
3. **Lift** (`run_lift.py`): for each image, `pcrecomp/tools/disasm/disasm32.py` builds a function catalog with the seeds, then `drive32.lift_image` emits C. The merged dispatch table (`recomp_dispatch.c`) is sorted by VA and binary-searched by the host.
4. **Host** (`src/main.c`):
   - Maps gamebios at 0x02000000, then the exe at 0x00400000, each via `recomp_pe_map`.
   - Calls `thotd_fix_watcom_sections` on each image (see section 5).
   - Binds imports: gamebios exports resolve to lifted guest VAs first, then win32hle shims, then a self-naming stub.
   - `chdir` to `game/`, maps `C:` to the game directory, enters the PE entry point via `hle_call_guest`.
5. **Guest memory** is 64-bit "based" (`RECOMP_MEM_BASE`-style, `g_mem_base` set by `hle_mem_init`). The generated code is compiled at `-O0 -w -fwrapv` via `pcrecomp_gen.cmake`.
6. **Missing functions** are found in two ways:
   - Static: `scan_missing.py` collects `push imm32` / `mov r32,imm32` immediates and data dwords in code range, filters out those already in the dispatch table, probes the rest with `probes_as_function_body`, and appends the survivors to `seeds.py`.
   - Runtime: a `no lifted function at 0x...` fatal from the host names a VA. Currently the only way to add it is to put it in `seeds.py` by hand or with the scanner. The old `--log` feedback loop was removed.

## 4. Current state

**Working:**
- The lift completes with 0 errors. Exe: 15,678 lifted functions, 11,068 alias stubs, 26,746 entries. gamebios: 257 lifted, 52 alias stubs, 309 entries. Merged dispatch table: 27,055 entries.
- Build is clean.
- All imports bind: 172 in the exe, 38 in gamebios, 0 unresolved.
- Watcom section fix runs: 5 sections loaded for gamebios, 7 for the exe.
- The Watcom C runtime starts.
- The window and window proc (0x5631B0) are created and dispatched.
- DirectDraw init succeeds (640x480x8, primary surface created).
- DirectSound init succeeds (PipeWire, 44.1 kHz).
- `C:` is mapped to the game directory, which should answer `GetDriveTypeA` with DRIVE_FIXED (3) for the patched CD check. **This is not verified at run time.**

**Not working:**
- The game segfaults right after DirectSound init, in `sub_0043E354` (`src/recomp/gen/recomp_0017.c:2466`), inside a Watcom C++ exception-dispatch loop. See section 6.

## 5. Decisions made

| Decision | Reason |
|---|---|
| Rebase gamebios to 0x02000000 | Both images link at 0x400000; static recomp can't relocate at run time |
| Bind gamebios exports to guest VAs, not host shims | Keeps gamebios code as lifted C |
| 64-bit based guest memory, not 32-bit flat | System has no 32-bit SDL2 multilib |
| `-O0 -w -fwrapv` for generated code | Debuggable; optimise later |
| Watcom fix in `src/watcom_sections.c`, not in pcrecomp | The user forbids edits in `pcrecomp/`. The fix runs after `recomp_pe_map` and copies raw data for the sections the mapper skipped (`min(SizeOfRawData, VirtualSize)` is 0 for every Watcom section). It refuses images not mapped at their ImageBase, because relocation after the copy would be wrong |
| Seeds in `seeds.py`, not JSON | User request, for maintainability |
| `scan_missing.py` for seed discovery | Static, reproducible, no run needed; the runtime path is manual for now |

## 6. Blocker: Watcom SEH in `sub_0043E354`

**What the code does** (exe addresses):
- `sub_0043E23C` (caller) builds an object with a vtable at 0x43E308 and links it to a list head at 0xD6C9E0. It then calls `sub_0043E354`.
- `sub_0043E354` calls `__setjmp`-like `sub_00579744` to save the register context to 0xD6C9EC. It then walks the list at `[0xD6C9E0]`, calling each node's vtable entry, following `[node+0x1C]`.
- A throw (`sub_00579783`, the restore/unwind stub) resumes at the setjmp point by restoring registers and `ret`ing. The setjmp return code is `eax`: 2 or 3 selects one of two branches.

**What breaks:** the list walk reaches a null `edx` and dereferences `[0+0x1C]`.

**Evidence collected:**
- At the crash, `g_eax = 3`. That is the throw code, so the throw path ran.
- `edx = 0`.
- The object at entry is well formed: `[obj]` = vtable 0x43E308, `[obj+0x18]` and `[obj+0x1C]` point to itself, `[obj+0x28]` = 0x5D1EEC.
- A call inside the walk (ICALL into `sub_0043E308`, then `sub_004C0D40`) modifies the list.

**Current hypothesis (unconfirmed):** in pcrecomp's model, `RECOMP_RETADDR` is the sentinel `0xDEAD0000` and a lifted `ret` is a plain C `return`. The longjmp restore stub therefore cannot resume the setjmp point. The throw returns to the loop's back edge instead, and the loop keeps walking a list that the throw should have abandoned. This would affect every Watcom C++ throw, not just this one.

**What has NOT been established:**
- That this is the cause. The earlier "root cause confirmed" wording was too strong.
- Whether `sub_00596EAA` (the `RtlUnwind` import thunk, IAT 0x1390640) is part of the unwind path. Its target is the Win32 `RtlUnwind` import; the host may or may not implement it.

**Caveat about the debugging so far:** GDB breakpoints or watchpoints placed at guest data addresses wrote `0xCC` into guest memory and changed the crash. Results from those runs are invalid. Only runs with no breakpoints in guest memory are reliable.

**Next step:** confirm the hypothesis without touching guest memory. Options:
- Log the restore stub's target ESP and EIP against the saved context, through a host-side trace enabled by an environment variable.
- Check whether the host implements `RtlUnwind`.

If it is confirmed, the fix is a host-side setjmp/longjmp model for the Watcom runtime entry points, or a dispatcher that resumes at the captured EIP. Both belong in `src/`.

## 7. Other problems and risks

- **No version control at the project root.** The only repo is `pcrecomp/`. Nothing else is tracked.
- **Large generated tree** under `src/recomp/gen/` (about 165 MB). It should be a build output, not source.
- **Binary patches are not scripted.** The two patches exist only as the user's edited files. The original `thotd.exe` is not hash-checked.
- **No tests.** Nothing checks that the game reaches a given milestone.
- **Logging is ad hoc** (`printf`/`fprintf`). There is no log level.
- **`RECOMP_ICALL_TRACE` is on by default.** It costs a few stores per indirect call.
- **`-O0`** will make the game slow. Not yet a problem.
- **Legal:** `game/` contains copyrighted data and must not be published.
- **`scan_missing.py` writes into `seeds.py`.** That is intentional, but a bad probe result would enter the seed list silently. Review the diff after each run.
- **The seed count moved.** The lift now produces 38 additional seeds beyond the earlier 15,684, because the scanner finds more candidates once the dispatch table changes. Each run should be checked for regressions.
- **Generic debugging detours.** Several runs used GDB in ways that corrupted state. Build a trace facility instead.

## 8. Known facts for quick reference

- Exe base 0x00400000, code 0x00410000 to 0x00597000, entry 0x0057AC42.
- gamebios base 0x02000000 (rebased), code 0x02001000 to 0x02005400.
- Guest `SHIM_BASE` 0x7F000000 (host-side shims).
- Dispatch misses print `FATAL: no lifted function at 0x%08X` and abort.
- The Watcom PE quirk affects every section of both images: VirtualSize is 0.
- Sound is WINMM MCI over `.rbh` files in `game/sound/`. PipeWire is the audio backend.
- The game reads its data from its own directory (`art/`, `sound/`, `cam/`, `evt/`, `*.pal`, `*.tbl`, `thotd.cfg`), so the host chdirs there.

---

# Handoff prompt (for the next model)

## System prompt

```
You are working on thotd-recomp: a static recompilation of The House of the Dead
(1998) to a native Linux binary, using the vendored pcrecomp toolchain and a
Win32 HLE host. You have shell, file read/edit, and search tools.

Hard rules (from the user, do not relax):
- Never edit anything under pcrecomp/. Put every change in src/, the project
  root, or CMakeLists.txt. If pcrecomp has a defect, work around it in src/ and
  say so.
- Use `uv run python` for Python. Never bare `python` or `python3`.
- run_lift.py takes no CLI flags. Seeds live in seeds.py (EXE_SEEDS tuple).
- Do not publish or commit anything under game/. It is copyrighted.
- Do not run GDB breakpoints or watchpoints on guest memory addresses. They
  write 0xCC into the guest and corrupt the state being examined. Use a
  host-side trace instead.
- Report failures with their actual output. Do not claim a root cause unless
  you have shown it. Mark hypotheses as hypotheses.

Stack facts: C17, CMake, -O0 generated code, 64-bit based guest memory
(RECOMP_MEM_BASE style). Exe at 0x00400000, gamebios at 0x02000000.
```

## Task instructions

```
Goal: the game runs past DirectSound init into its menus with no segfault.

Current state: build and lift are clean (27,055 dispatch entries, 0 errors,
172 + 38 imports bound). The game crashes at sub_0043E354
(src/recomp/gen/recomp_0017.c:2466), in a Watcom C++ exception-dispatch loop
that walks a node list at 0xD6C9E0. The crash dereferences a null edx.

Working hypothesis (NOT confirmed): the longjmp-style restore in
sub_00579783 cannot resume at the setjmp point, because pcrecomp models ret as a
plain C return with RECOMP_RETADDR = 0xDEAD0000. The throw then returns to the
loop's back edge.

Steps, in order:
1. Confirm or refute the hypothesis with a host-side trace that does not touch
   guest memory. Gate it behind an environment variable. Log the restore stub's
   target ESP and EIP, the ESP recorded at setjmp time, and the path taken.
   Check whether the host implements RtlUnwind (IAT 0x1390640, reached through
   sub_00596EAA) and whether that matters.
2. If confirmed, implement the fix in src/ (for example a host-side
   setjmp/longjmp for the Watcom runtime entry points). Keep it narrow: one
   file and a clear comment.
3. Rebuild, run ./build/thotd_recomp for 25 s, and report the exact output.
4. If a new dispatch miss appears ("no lifted function at 0x..."), add the VA to
   seeds.py via scan_missing.py or by hand, then rerun run_lift.py.

Done means: the crash is gone or replaced by a different, named cause, and the
output you show proves it. Then stop and report: what changed, what was
verified, what was not, and the next blocker.

Before any edit, read the file. After any edit, rebuild and run.
```
