# Implementation Plan

Audience: an AI coding agent working in `/home/galib/recomp-builds/thotd-recomp`. Read this file alongside the source. Sources: `PROJECT_REPORT.md` plus files inspected while writing this plan. Every claim is tagged **[V]** verified (by reading a file or running a command), **[H]** hypothesis, or **[U]** unverified or unknown.

---

## 1. Project Overview

**Objective.** A static recompilation of *The House of the Dead* (1998) as a native Linux binary. No Wine, Proton or translation layer. Tooling is the vendored `pcrecomp`; the host is its `runtime/win32hle` (Win32 HLE on libc/POSIX/SDL2/PipeWire).

**Current state.** [V]
- Lift: 0 errors, 27,055 dispatch entries (exe 26,746: 15,678 lifted + 11,068 alias stubs; gamebios 309: 257 lifted + 52 alias stubs).
- Build is clean. Imports bind: 172 exe + 38 gamebios, 0 unresolved.
- The game reaches DirectDraw init (640x480x8) and DirectSound init (PipeWire 44.1 kHz), then segfaults in `sub_0043E354` (`src/recomp/gen/recomp_0017.c:2466`, `mov edx,[edx+0x1C]` with `edx == 0`).

**Target state.** The game runs past that point into its menus with no segfault; the CD check passes; remaining dispatch misses and shim gaps are closed iteratively.

**Hard constraints (from the user; do not relax).**
1. **Never edit anything under `pcrecomp/`.** Changes go in `src/`, the project root, or `CMakeLists.txt`. Work around pcrecomp defects from outside and say so.
2. Python only through `uv run python`.
3. `run_lift.py` is project-specific and takes **no CLI flags**. Seeds live in `seeds.py` (`EXE_SEEDS` tuple), not JSON.
4. `game/` is copyrighted data: never commit, publish, or paste its contents.
5. Do not set GDB breakpoints/watchpoints on guest addresses. They write `0xCC` into guest memory and invalidate the run (this happened once; those results are void).
6. Do not claim a root cause without evidence. Label hypotheses.

---

## 2. Architecture and Current Implementation

### 2.1 Files

| Path | Role |
|---|---|
| `CMakeLists.txt` | Builds `thotd_recomp` from `src/main.c`, `src/watcom_sections.c`, the `pcrecomp/runtime/win32hle/*.c` glob (minus `*_selftest.c`), generated code via `pcrecomp_gen_sources()`, SDL2 + SDL2_ttf via pkg-config |
| `run_lift.py` | Lift driver: rebases gamebios, runs `disasm32.py` per image, then `drive32.lift_image`, then writes the merged `recomp_funcs.h`/`recomp_dispatch.c`. Imports `EXE_SEEDS` from `seeds.py`; `DLL_SEEDS = ()` |
| `seeds.py` | `EXE_SEEDS`: 15,722 sorted addresses |
| `scan_missing.py` | Static scanner (`push imm32`, `mov r32,imm32`, data dwords in the code range, filtered against the dispatch table, probed with `probes_as_function_body`). Rewrites `EXE_SEEDS` in `seeds.py` |
| `src/main.c` | Host entry (see 2.2) |
| `src/watcom_sections.c` | `thotd_fix_watcom_sections(path, img)`: after `recomp_pe_map`, copies raw section data for sections with `VirtualSize == 0`; refuses images not mapped at their ImageBase |
| `src/gamebios_exports.h` | 30 gamebios exports with guest VAs |
| `src/recomp/gen/` | Generated: `recomp_NNNN.c`, `recomp_funcs.h`, `recomp_dispatch.c`, `gamebios/`, plus a stale `recomp_part.c` (see §6) |
| `work/` | Intermediates: rebased `gamebios.dll`, `*.functions.json`, `*.seeds.json`, logs |
| `PROJECT_REPORT.md`, `IMPLEMENTATION_PLAN.md` | Documentation |

### 2.2 Control flow [V]
1. `recomp_host_init()`. Map `work/gamebios.dll` at 0x02000000, run `thotd_fix_watcom_sections`, bind imports. Map `game/thotd_nocd.exe` at 0x00400000, same.
2. Import resolution (`resolve()` in `main.c`): gamebios exports, then `hle_resolve_or_stub`, which gives a self-naming stub for anything unimplemented.
3. `chdir` into `game/`, `hle_set_drive('C', ".")`, `hle_set_command_line("thotd.exe")`, then `hle_call_guest(exe.entry, 2, {argc, argv0})`.
4. Dispatch: `hle_call_guest` binary-searches `recomp_dispatch_table`; a miss prints `FATAL: no lifted function at 0x%08X` and aborts.
5. Generated code: `-O0 -w -fwrapv`; 64-bit "based" guest memory (`g_mem_base`); registers are locals (`l_eax`...) synced to globals (`g_eax`...) around calls; `ret` is a C `return`; calls push `RECOMP_RETADDR` (0xDEAD0000) as a dummy return address.

### 2.3 Established decisions
- Rebase gamebios to 0x02000000 (a static recomp cannot relocate at run time).
- Bind gamebios exports to guest VAs (code stays lifted C).
- 64-bit based guest memory (no 32-bit SDL2 multilib on the system).
- Watcom section fix lives in `src/` and runs after pcrecomp's mapper.
- Binary patches are done by the user: CD check `cmp eax,5 -> cmp eax,3` at VA 0x0041199C and 0x0057A5B4; `gbInitDeviceDriver` at 0x020010B5 stubbed to success.

### 2.4 Key addresses
Exe base 0x00400000, code 0x00410000-0x00597000, entry 0x0057AC42. gamebios base 0x02000000, code 0x02001000-0x02005400. `SHIM_BASE` 0x7F000000. Window proc 0x005631B0.

---

## 3. Problems and Technical Challenges

### P1. Crash in `sub_0043E354`: Watcom `setjmp`/`longjmp` is not modelled (CRITICAL, blocker)

**Evidence.**
- [V] `sub_0043E354` (0x43E354) copies the buffer at 0xD6C9EC, calls `sub_00579744` (Watcom `__setjmp`, call at 0x43E3B2) with `eax = 0xD6C9EC`, then branches on `eax`: `==2`/`<2` go to the list-walk loop at 0x43E3C7-0x43E3DA (`edx=[0xD6C9E0]; edx=[edx+0x1C]; [0xD6C9E0]=edx; call [edx]; jmp 0x43E3CD`, with no exit but the crash); `==3` goes to 0x43E3E4 (restore state and leave). The loop is a task scheduler (pcrecomp's own `eh32.c:96` comment: "House of the Dead's task scheduler (sub_0043E354) is run this way").
- [V] `sub_00579744` stores `ebx,ecx,edx,esi,edi,ebp` to `buf+0,4,8,0xC,0x10,0x14`; the return address to `buf+0x18`; post-return esp to `buf+0x1C`; seg regs to `+0x20..0x2A`; `fs:[0]` to `buf+0x2C`; returns `eax = 0`.
- [V] `sub_00579783` (the longjmp: `eax = buf`, `edx = value`) restores registers from the buffer, sets `esp = buf[0x1C]`, pushes `buf[0x18]` (the return address), sets `eax = value` (or 1 if 0), then `ret`. It is reached by `jmp 0x579783` from many sites, e.g. 0x43E333 (inside vtable function `sub_0043E308`: `mov edx,3; mov eax,0xD6C9EC; jmp 0x579783`), 0x43E34E, 0x43E43B, 0x43E44B, 0x43E670, 0x43E6B0.
- [V] In the lifted code, `sub_00579783` ends in `esp += 4; return;`, a plain C return. It cannot resume in the middle of `sub_0043E354` on the host stack.
- [V] pcrecomp has a mechanism for exactly this: the lifter wraps a function that calls `setjmp` in a landing pad (`RECOMP_EH_ENTER()` / `RECOMP_EH_FRAME`, label after the call; `generate.py:416-468`, `drive32.py:174-182`) and the runtime longjmps into it (`recomp_eh_owner`/`recomp_eh_resume`, `eh32.c:97-108`, POSIX version at `ntposix.c:220-238`).
- [V] That mechanism does **not** trigger here. `drive32.py:136` recognises setjmp only by IAT import name `_setjmp3`/`_setjmp`/`setjmp`; Watcom's `__setjmp` is statically linked and called by direct `call 0x579744`. `grep RECOMP_EH_FRAME|RECOMP_EH_ENTER src/recomp/gen/*.c` finds nothing: no landing pads exist in any generated code.
- [V] `src/` defines no `recomp_eh_*` functions. The built binary has only the weak variable `recomp_eh_jump_hook`. `native32/eh32.c` and `native32/ntposix.c` implement these but are not part of the win32hle build.
- [V] At crash: `g_eax = 3`, `g_edx = 0`; the node at `[0xD6C9E0]` is valid at entry (`[obj]=0x43E308`, `[obj+0x18]=[obj+0x1C]=obj`, `[obj+0x28]=0x5D1EEC`).
- [V] Only two direct callers of `0x579744`: `0x43E3B2` (in `sub_0043E354`) and `0x563616` (in a function in `recomp_0055.c`, around line 43591).

**Root cause (hypothesis, strongly supported, not yet runtime-proven) [H].** The throw (`jmp 0x579783`) returns as a C `return` into the list-walk loop's back edge instead of resuming at `0x43E3B7` with `eax = 3`. The loop then follows a list the throw should have abandoned until `[node+0x1C]` is 0.

**Recommended resolution.** Reproduce pcrecomp's landing-pad scheme for the Watcom pair, entirely outside `pcrecomp/`:
1. In `run_lift.py`, make the lifter emit a landing pad for the functions that call `sub_00579744`, resume point = instruction after the call (`0x43E3B7`; the other caller's equivalent).
2. Supply a host runtime (`recomp_eh_push/pop/owner/resume`) in a new `src/` file.
3. Replace the longjmp half (`sub_00579783`) with a host function that restores registers and calls `recomp_eh_resume`.

Details in Tasks T2-T5.

**Alternatives.**
- A. Post-process the generated C for the two caller functions (text-insert the landing pad after generation). Simpler to reason about, but breaks on any lift change; use only if the monkeypatch (T3) fails.
- B. Host-only: wrap `sub_0043E354` in a host function that runs a C `setjmp`. Rejected: the resume point is mid-function with live lifted locals, so a wrapper cannot return into it.
- C. Edit `pcrecomp/tools/lift/drive32.py` to add Watcom `__setjmp` detection. **Forbidden** by constraint 1. Only mention it to the user as the cleanest long-term option if A and the monkeypatch both fail.

**Diagnostic approach (T1).** Host-side only, gated by env var `THOTD_TRACE_SJ`. Log: `sub_00579744` entry (`buf`, return address, saved esp, caller `g_cur_func`); every entry to `sub_00579783` (`buf`, value, saved esp/retaddr read from the buffer, `g_esp`, `g_cur_func`); whether it returns normally. Do not use GDB breakpoints on guest memory.

**Verification criteria.**
- Before the fix: trace shows `sub_00579783` entered with a `buf` equal to one recorded by `sub_00579744` and then returning normally (confirms [H]).
- After the fix: trace shows the resume at `0x43E3B7` with `eax = 3` (or the recorded value); no segfault at `recomp_0017.c:2466`; the run continues to either a new named failure or a stable state for 25 s.

### P2. `RtlUnwind` / `sub_00596EAA` (MEDIUM, unknown)
- [V] `sub_00596EAA` is a thunk `jmp [0x1390640]`; IAT slot 0x1390640 is `RtlUnwind`.
- [V] `sub_00579783` calls it only if `[buf+0x2C] != fs:[0]` (the SEH chain changed since setjmp).
- [U] Whether the win32hle host implements `RtlUnwind` (not checked; the import binds either way because of the self-naming stub).
- Diagnostic: `grep -rn RtlUnwind pcrecomp/runtime/win32hle`; run with the trace from T1 and watch for the stub's name message. Resolution: if reached and unimplemented, write a no-op/chain-unlink shim in `src/` and register it. If never reached, record that and move on.

### P3. CD check not verified at run time (MEDIUM)
- [V] `hle_set_drive('C', ".")` is in `src/main.c`; `k_GetDriveTypeA` returns 3 only if `hle_host_path("C:\\")` resolves.
- [U] The game's actual drive probe path, and whether `disk1.id` or other files are read.
- Diagnostic: after P1, watch for a CD-related message or exit; trace `GetDriveTypeA` calls (`THOTD_TRACE_API`, see T9). Verify: the game proceeds past the CD check with no dialog.

### P4. Iterative dispatch misses and shim gaps (HIGH, expected, ongoing)
- Pattern seen twice: 0x567720 (EnumDisplayModes callback), 0x5631B0 (wndproc): both only reachable as `push/mov` immediates, found by `scan_missing.py`.
- Resolution loop: run, read the fatal, add VA to `seeds.py` (or run `scan_missing.py`), `uv run python run_lift.py`, rebuild, rerun.
- [U] The `run_lift.py --log` feedback loop was removed at the user's request, so every miss is manual.
- Self-naming stubs print the missing API name when called; implement missing shims in `src/` (a `src/` shim file registered at init), not in `pcrecomp/`.

### P5. Seed drift and probe trust (LOW)
- [V] `scan_missing.py` added 38 seeds in its last run (15,684 to 15,722) because candidates depend on the dispatch table.
- [V] `scan_missing.py` writes `seeds.py` without review. A bad probe could add junk (harmless extra dispatch entries, but extra build time).
- Resolution: review `git diff`-style (see T10) after each run; keep the count in the commit message.

### P6. Housekeeping problems from the report (LOW to MEDIUM; see T10-T15)
No version control at the project root; 165 MB generated tree in `src/`; binary patches not scripted or hash-checked; no tests; ad hoc logging; `RECOMP_ICALL_TRACE` on by default; `-O0` performance; stale `recomp_part.c`.

---

## 4. Implementation Roadmap

Order: Phase 0 (safety) first, then Phase 1 (the blocker), then 2 (iteration), then 3-4 (hardening). Phase 0 is small and protects the work; do it before touching code.

### Phase 0: Safeguard the work

**T0. Version control and ignore rules** (Priority: High)
- Objective: the project root is not a git repo; nothing but `pcrecomp/` is tracked.
- Do: `git init` at the root. Add `.gitignore` for `build/`, `work/`, `.venv/`, `__pycache__/`, `src/recomp/gen/`, `game/`, `*.core`. Do NOT add `game/` under any circumstances. Add `pcrecomp/` as a plain ignored directory or a submodule pinned to its current commit (record `git -C pcrecomp rev-parse HEAD` in `PROJECT_REPORT.md`); do not commit it flattened.
- Pitfall: committing `game/` or generated code. Check `git status` before the first commit.
- Done when: `git status` is clean after a commit and `git ls-files` contains no path under `game/`, `build/`, `work/`, or `src/recomp/gen/`.

### Phase 1: Fix P1 (blocker)

**T1. Host-side setjmp/longjmp trace** (Priority: Critical)
- Objective: confirm or refute [H] without touching guest memory.
- Files: new `src/trace.c` (+ declarations in a small `src/trace.h`), CMake source list.
- How: the lifted functions are ordinary C symbols, so the cleanest hook is a wrapper at dispatch time rather than editing generated code. Options, in order: (a) `ltrace`-style: a gated wrapper function installed for VAs 0x579744 and 0x579783 by overriding their dispatch entries; (b) a read-only `fprintf` helper called from a post-processed copy of the two lifted functions (see T3 for how run_lift.py can post-process). Log fields listed in P1.
- Gate: `getenv("THOTD_TRACE_SJ")` read once; no cost when unset.
- Dependencies: none.
- Pitfalls: reading guest memory is fine (`MEM32(...)`); writing is not. Do not use GDB watchpoints.
- Done when: a run with `THOTD_TRACE_SJ=1` prints setjmp and longjmp records and shows whether `sub_00579783` returned to the loop. Record the output in the "Discoveries" section of this file (see §7).

**T2. Host runtime for landing pads** (Priority: Critical)
- Objective: provide `recomp_eh_push`, `recomp_eh_pop`, `recomp_eh_owner`, `recomp_eh_resume` (the POSIX-portable half, modelled on `pcrecomp/runtime/native32/ntposix.c:220-238` / `eh32.c:82-108`; read them, do not copy blindly).
- Files: new `src/eh_host.c`; add to `RUNTIME_SOURCES` in `CMakeLists.txt`.
- Type: `recomp_ehframe_t` is declared in `recomp_types.h` (~line 1562): `prev, jb, entry_esp, resume, func, off, resume_at`.
- Behaviour: a per-thread (`static __thread`) frame list; `push` links; `pop` unlinks (tolerating frames already dropped by a longjmp); `owner(esp)` returns the newest frame with `entry_esp > esp`; `resume(f, va)` sets list head to `f`, `f->resume = va`, `g_cur_func = f->func`, `longjmp(f->jb, 1)`.
- Pitfalls: the game uses worker threads (the host created 2 audio threads); the scheduler runs on the guest main thread, so thread-local is correct but confirm that guest threads each run their own frames. `-O0` is on, so `setjmp`/locals are safe; if optimisation is ever enabled, re-verify.
- Done when: the project links with the new symbols (and still links with the generated code unchanged).

**T3. Emit a landing pad for the Watcom setjmp callers** (Priority: Critical)
- Objective: the lifted `sub_0043E354` (and the other caller) must contain `RECOMP_EH_ENTER()` and a resume label after the `call 0x579744`.
- Files: `run_lift.py` only.
- How: `drive32.lift_image` builds `sj` from IAT names only. `lift()` calls the module-level `lift_function_linear(...)` through `drive32`'s globals [V: `drive32.py:183`]. In `run_lift.py`, before calling `lift_image`, wrap `drive32.lift_function_linear` so that for these functions `eh_resume` includes the post-call address and `eh_off` is 1:
  ```
  # pseudocode
  orig = drive32.lift_function_linear
  def patched(lifter, name, insns, leaders, addr, **kw):
      sj = [i.address + i.size for i in insns
            if i.mnemonic == 'call' and i.operands[0].imm == 0x579744]   # direct call
      if sj:
          kw['eh_resume'] = sorted(set(kw.get('eh_resume') or ()) | set(sj))
          kw['eh_off'] = 1 if kw.get('eh_off') is None else kw['eh_off']
      return orig(lifter, name, insns, leaders, addr, **kw)
  drive32.lift_function_linear = patched
  ```
  Mirror `drive32.py:174-182`. Check the real parameter names/positions in `generate.py:416-418` before writing this.
- This is a runtime monkeypatch from outside `pcrecomp/`; no file under it changes. Trade-off: it depends on drive32's internals staying as they are; pcrecomp is pinned, so acceptable. Say so in a comment.
- Verify after relift: `grep -n "RECOMP_EH_FRAME\|RECOMP_EH_ENTER\|RECOMP_EH_LEAVE" src/recomp/gen/recomp_0017.c` shows the pad in `sub_0043E354`; `_ljump` switch contains `case 0x0043E3B7u`; the same for the caller at 0x563616. If the monkeypatch does not apply (name not looked up at call time), fall back to Alternative A (post-process the generated text).
- Dependencies: T2 (symbols must exist for linking).
- Pitfalls: the landing pad runs `RECOMP_REGS_IN()` and `_flag_k = FK_NONE`: registers come from the globals, so the host longjmp shim must set `g_e*` before resuming (T4). Confirm `RECOMP_EH_LEAVE()` is emitted on every return path of those functions (the generator does this at `generate.py:659`).
- Done when: the relift has 0 errors and the pads are present in both callers.

**T4. Replace the Watcom longjmp (`sub_00579783`)** (Priority: Critical)
- Objective: a throw must resume at the setjmp return point instead of C-returning.
- Files: new `src/watcom_setjmp.c`; `run_lift.py` (override); `CMakeLists.txt`.
- Behaviour of the host function (called with `g_eax = buf`, `g_edx = value`; entered by `jmp`, so it must not assume a return address on the guest stack):
  ```
  buf   = g_eax;  val = g_edx;
  esp   = MEM32(buf + 0x1C);  retaddr = MEM32(buf + 0x18);
  f     = recomp_eh_owner(esp);
  if (!f) fatal("no setjmp frame for buf 0x%08X esp 0x%08X");   // never guess
  g_ebx=MEM32(buf); g_ecx=MEM32(buf+4); g_esi=MEM32(buf+0xC); g_edi=MEM32(buf+0x10); g_ebp=MEM32(buf+0x14);
  g_edx = MEM32(buf + 8);          // the original stub restores edx from buf+8
  g_eax = val ? val : 1;
  g_esp = esp;                     // setjmp stored esp after popping the return address
  recomp_eh_resume(f, retaddr);
  ```
  Re-read `sub_00579783` (0x579783-0x579807) and re-derive the exact register and esp semantics before coding. In particular, whether the resume `esp` should include the pushed return address (the original does `esp=[buf+0x1C]; push [buf+0x18]` then `ret`, i.e. returning with esp = saved esp). The values above are the planned reading, [H].
- Segment registers, `RtlUnwind` (P2) and the unwind hook at `[0xC685C0]` (= 0x586AFA, called at 0x5797B4) are guest-OS-level details: determine whether 0x586AFA does anything that matters (disassemble it) and replicate or skip with a comment.
- Override mechanism: in `run_lift.py`, for address 0x579783 emit `void sub_00579783(void) { thotd_watcom_longjmp(); }` instead of the lifted body (via the same wrapped `lift_function_linear`, or by post-writing the file). Keep the lifted `sub_00579744` as is; it works.
- Important: other lifted code reaches 0x579783 by `jmp` (ITAIL) through the dispatch table, so the symbol name `sub_00579783` must keep resolving.
- Pitfalls: `recomp_eh_owner(esp)` picks the newest frame with `entry_esp > esp`; verify with the trace that it picks `sub_0043E354`'s frame. A throw issued from within a nested scheduler call (deeper `sub_0043E354` activation) must pick the right one. Nested setjmp buffers (callers 0x43E3B2 and 0x563616) share this mechanism.
- Done when: with T1's trace on, the log shows `sub_00579783` resuming at `0x43E3B7` and `eax = 3` (or the actual value) with no normal return.

**T5. Rebuild and run** (Priority: Critical)
- `uv run python run_lift.py && cmake --build build -j$(nproc) && timeout 25 ./build/thotd_recomp > /tmp/run.log 2>&1; echo $?`
- Capture the exact output. If it crashes again, get the backtrace with `coredumpctl`/`gdb -batch -ex bt` (post-mortem only).
- Done when: the original segfault is gone or replaced by a **named** different failure. Report which. Stop and report; do not chain fixes beyond the next obvious dispatch miss without reporting.

### Phase 2: Iterate to the menu

**T6. Dispatch-miss loop** (Priority: High). For each `no lifted function at 0xXXXXXXXX`: add to `seeds.py` (insert in sorted order, or run `uv run python scan_missing.py`), `uv run python run_lift.py`, rebuild, rerun. Record each VA and what it was (callback? vtable?) in Discoveries. Done when a run no longer ends in a dispatch fatal.

**T7. Unresolved-stub loop** (Priority: High). When a self-naming stub fires, implement the API in a `src/shims_thotd.c` registered at init (follow how win32hle shims register by name; read `host.h`/`win32hle.h` first). Never edit `pcrecomp/runtime`. Done when no stub fires in a 25 s run.

**T8. Verify the CD check** (Priority: Medium). See P3. Done when the run proceeds past the drive check; if a failure names a file (`disk1.id`, etc.), fix the path mapping in `main.c`.

**T9. Optional API trace** (Priority: Low). `THOTD_TRACE_API=1` logging `GetDriveTypeA`, `CreateFileA`, `RtlUnwind` etc., implemented only if needed for T8/P2.

### Phase 3: Reproducibility and quality

**T10. Seed review aid** (Low): `scan_missing.py` prints the number added; commit `seeds.py` diffs separately. Done when each seed change is reviewable.
**T11. Script the binary patches** (Medium): `tools/patch_game.py` (run with `uv run python`) takes the original `thotd.exe`/`gamebios.dll`, verifies SHA-256, applies the patches listed in §2.3, verifies output hashes. The original hashes are [U]: compute them from the user's files; do not invent them. `game/gamebios.dll.orig` exists.
**T12. Smoke test** (Medium): a script that runs the binary headless (`SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy`) for N seconds and asserts the milestone lines (`[ddraw] SetDisplayMode`, `[dsound]`, and later ones as reached) and no `FATAL`/signal. Also a lift check: `0 errors` and dispatch count at least 27,000.
**T13. Generated tree as build output** (Medium): consider moving `src/recomp/gen/` to the build tree via a CMake custom command running `run_lift.py`. Needs the user's agreement because the lift takes minutes.
**T14. Logging levels** (Low): `THOTD_LOG` env var; keep the current messages at info.
**T15. Performance options** (Low): CMake option for `-O1` and for `RECOMP_NO_ICALL_TRACE`; re-verify the landing pads at higher optimisation (setjmp locals).

---

## 5. Testing and Validation

| Level | What | Expected |
|---|---|---|
| Lift | `uv run python run_lift.py` | exit 0; `errors 0` for both images; dispatch count at least 27,055 (grows with seeds) |
| Static check | `grep RECOMP_EH_ enter/frame/leave` in the two caller bodies | present after T3; label `L_0043E3B7` and `case 0x0043E3B7u` in `_ljump` |
| Build | `cmake -S . -B build && cmake --build build -j$(nproc)` | no errors, no undefined `recomp_eh_*` |
| Unit-ish | A tiny host test for `eh_host.c`: push two fake frames, check `owner()`, `resume()` jumps and drops the inner frame (model: `native32_selftest.c:252-270`) | passes |
| Integration | `timeout 25 ./build/thotd_recomp` | reaches past DirectSound init; no segfault at `recomp_0017.c:2466` |
| Trace | `THOTD_TRACE_SJ=1` | setjmp/longjmp records pair up; the longjmp resumes at the post-call address |
| Regression | Re-run the first-run milestones | `[pe] bound 172 imports, 0 unresolved`; `[watcom] ... 7 section(s)`; `[ddraw] SetDisplayMode(640x480x8)` still appear |
| Manual | Run with a display | window appears; no hang; note what is on screen and what the audio does |

Baseline outputs (current run, [V]): `[watcom] work/gamebios.dll: 5 section(s)`, `[watcom] game/thotd_nocd.exe: 7 section(s)`, `bound 38/172 imports, 0 unresolved`, `[ddraw] SetDisplayMode(640x480x8)`, `[ddraw] CreateSurface ... primary`, `[dsound] pipewire, 44100 Hz`, then SIGSEGV.

---

## 6. Risks and Unresolved Questions

**Risks**
- R1. The monkeypatch (T3) relies on `drive32` internals (module-global lookup of `lift_function_linear`, its keyword names). If drive32 binds differently, fall back to Alternative A.
- R2. Resume semantics (esp and register restore in T4) are inferred from reading the stub; an off-by-4 in `esp` corrupts the scheduler silently. Validate with the trace and by comparing the resumed `esp` against the value `sub_00579744` saw.
- R3. Other Watcom runtime paths may use the same pattern (any `jmp 0x579783` caller, the function at 0x579810 called from 0x440AEE and 0x5946A0, 0x579847 and others near 0x5798xx). [U] whether they are more setjmp/longjmp, C++ EH, or ordinary CRT.
- R4. A throw issued while the guest stack has moved (coroutine-like tasks) may find no owner frame: handled by the fatal in T4; do not guess a frame.
- R5. Multi-thread: DirectSound/PipeWire threads exist; frame lists must be per thread.
- R6. Generated code is large (~165 MB); every relift plus rebuild takes minutes. Batch seed additions.
- R7. Legal: `game/` is copyrighted; never commit or share it.

**Unverified assumptions**
- [U] The scheduler is the only throw user at this point; other tasks may crash next.
- [U] `RtlUnwind` reachability and implementation (P2).
- [U] Original SHA-256 of `thotd.exe` and `gamebios.dll` (T11).
- [U] That nothing between `sub_00579744` callers needs `fs:[0]` handling beyond what the lift already does with `FS_BASE`.
- [U] The meaning of `[0xC685C0]` = 0x586AFA (called at 0x5797B4, pre-restore).
- [U] Whether the game ever calls `GetDriveTypeA` after the patch.

**Investigation required before implementing T4**
1. Disassemble 0x586AFA and decide whether it can be skipped.
2. Disassemble the second caller at 0x563616 (find its function and resume label).
3. Run T1 and confirm the pairing of setjmp and longjmp records.

**Previously tried / do not repeat**
- GDB breakpoints/watchpoints on guest data: wrote `0xCC` into guest memory and changed the crash (line 2470 instead of 2466). Void.
- An early statement that the root cause was "confirmed" was premature; it is [H] until T1.
- Editing `pcrecomp/runtime/win32hle/pe_loader.c` (reverted at the user's request); the fix is now `src/watcom_sections.c`.
- JSON seed files and `run_lift.py` CLI flags/`--log` loop: removed at the user's request.
- Stale artifact: `src/recomp/gen/recomp_part.c` (about 936 KB, a drive32 output) is excluded from the build by `pcrecomp_gen.cmake:22`; it contains a duplicate dispatch table. Harmless; do not "fix" it by deleting generated files blindly.

---

## 7. Execution Instructions for the Coding Agent

**Where to start.** T0 (git and ignores, five minutes), then T1 (trace). Read first: `src/main.c`, `run_lift.py`, `CMakeLists.txt`, `pcrecomp/tools/lift/drive32.py` lines 136-195, `pcrecomp/tools/lift/generate.py` lines 416-470 and 650-670, `pcrecomp/runtime/native32/ntposix.c` lines 220-246, `pcrecomp/runtime/native32/eh32.c` lines 82-108 and 320-358, and the lifted bodies of `sub_00579744`, `sub_00579783`, `sub_0043E354`.

**Implement in this order:** T1, T2, T3, T4, T5. Do not skip T1; the plan's reading of the stubs is [H] until the trace shows it.

**Must not change.** Anything under `pcrecomp/`; `game/`; the Watcom section fix semantics (it refuses non-ImageBase maps for a reason); the user's rules in §1 (no CLI flags on `run_lift.py`, seeds in `seeds.py`, `uv run`).

**Debugging approach.**
- Prefer host-side tracing gated by environment variables over debuggers.
- Post-mortem gdb is fine: `coredumpctl list | grep thotd_recomp`, `coredumpctl dump <pid> --output=x.core`, `gdb -batch -ex "bt 15" build/thotd_recomp x.core`. Generated functions have line info (`recomp_NNNN.c:LINE`); the generated line comments carry the guest VA.
- To read guest state in gdb, `g_eax`, `g_edx`, `g_esp`, `g_mem_base` are globals; guest address `A` is host `(char*)g_mem_base + A`. Read only.
- Disassemble guest bytes with Capstone from the PE file (`pe.get_data(va - 0x400000, n)`), not from the lifted C.

**Validate each change.** Lift (0 errors) then build (clean) then 25 s run, comparing the first lines to the baseline in §5. Show the actual output in your report.

**Stop and report instead of guessing when:**
- T1 contradicts [H] (the longjmp does not return normally, or buffers do not pair).
- `recomp_eh_owner` returns NULL for a throw.
- The monkeypatch does not take effect and Alternative A would be needed (tell the user; it is a design trade-off).
- The next failure is not a dispatch miss or a clearly missing shim (a new crash site, a hang, an unexpected import).
- Any change would need an edit under `pcrecomp/`.

**Report format.** What changed (files and why); what was verified (command and output); what was not verified; the next blocker.

**Progress log.** Append dated entries to a "Discoveries" section at the end of this file: each new dispatch miss VA and its nature, each trace result, each dead end. Keep entries short and factual.

### Discoveries
(none yet)

---

### Coverage check: every outstanding issue from `PROJECT_REPORT.md`
| Report item | Where handled |
|---|---|
| SEH crash in `sub_0043E354` | P1, T1-T5 |
| `RtlUnwind` unknown | P2 |
| CD check not verified | P3, T8 |
| Dispatch-miss loop / `--log` removed | P4, T6 |
| Shim gaps / stubs | P4, T7 |
| No version control | T0 |
| Large generated tree | T13 |
| Binary patches not scripted/hash-checked | T11 |
| No tests | T12, §5 |
| Ad hoc logging | T14 |
| `RECOMP_ICALL_TRACE` default on / `-O0` | T15 |
| `scan_missing.py` blind writes, seed drift | P5, T10 |
| GDB detour problem | Constraint 5, T1 |
| Legal (`game/`) | Constraint 4, R7, T0 |
| gamebios has no extra seeds | Left as is (`DLL_SEEDS = ()`); revisit only if a gamebios dispatch miss appears |
