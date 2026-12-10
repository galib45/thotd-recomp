# The House of the Dead — Recompilation Status Report

**Date:** 2026-12-10
**Scope:** Windows (native32) playable build, Linux (win32hle) build, bin/cue launcher, CD audio, lift pipeline.
**Last commit:** `3bdde63 make windowed mode the default mode` (all work below is uncommitted).

---

## 0. Resolution (2026-12-10)

**Fixed.** `tools/exe_tools.py` gained `find_watcom_setjmp(pe)` (byte-signature
search, must match exactly once); `run_lift.py` uses it instead of hardcoded
addresses, logs the result and **fails the lift** if no landing pad or longjmp
shim was produced. `src/common/watcom_setjmp.c` now also puts the guest's
`fs:[0]` back to the setjmp's saved SEH head when it changed (what the skipped
`RtlUnwind` leaves behind). No `pcrecomp/` edits.

- Detection: disc build `0x005796F4`/`0x00579733`, 1998 build `0x00579744`/`0x00579783`.
- Lift: same 10,839 entries; 2 landing pads (`sub_0043E304@0x0043E367`,
  `sub_00563440@0x005635CB`); `sub_00579733` is the shim; 4 generated files changed.
- Windows Debug: runs 60 s+ (was ~6 s), ~3,500 longjmp→resume cycles all at
  `0x0043E367`, guest esp stable (no leak), the throw path
  (`sub_0043E5F0`/`sub_0043E628`) resumes too, no unresolved ICALL/ITAIL,
  attract demo renders, music cues `12` then `3 to 4` are issued.
- Linux (WSLg): rebuilt and ran 40 s to the timeout with the same resume path
  and music cues.

Remaining from §6: the `-cd_nocheck`-without-patch test, duplicated rasteriser
bodies, committing, by-ear audio confirmation, interactive play-testing.

---

## 1. Summary (before the fix)

The Windows port builds, boots the lifted disc build, runs windowed with real
DirectDraw, plays the game's own CD-audio commands, and gets past the CD check
with `-cd_nocheck`. It then **crashes after ~6 seconds** with an access
violation. The crash is not a game-data problem: it is the lifted Borland/Watcom
`longjmp` failing to resume at the post-`setjmp` address.

The host already has a complete setjmp/longjmp shim (`run_lift.py` +
`src/common/watcom_setjmp.c` + the EH landing-pad runtime), **but it is keyed to
the 1998 retail exe's addresses**. The current lift uses the *disc* build, whose
runtime routines are 0x50 bytes lower. The shim therefore never fires — the
current lift contains **zero** `RECOMP_EH_FRAME` landing pads. This is the
immediate blocker.

The fix is to re-point (or, better, auto-detect) the setjmp/longjmp addresses
for the disc build, re-lift, and rebuild. The earlier hypothesis that the
terminal `ret` should dispatch to a saved guest return address is **necessary
but not sufficient**: the saved slot in the lifted build contains
`RECOMP_RETADDR` (`0xDEAD0000`), not `0x43E367`. The resume address has to come
from the call site, which is exactly what the existing landing-pad machinery
does.

---

## 2. State of the plan

### Done and verified

| Area | State |
| --- | --- |
| Windows host | Builds with MSVC, Windows Debug target, boots lifted entry `0x0057ABF2`. |
| Windowed DirectDraw | Default on Windows; DWM mitigation vtables re-hooked after `DirectDrawCreate` and `QueryInterface`. |
| Fullscreen + restore | `--fullscreen` / `THOTD_FULLSCREEN=1`; desktop mode and other windows saved/restored by the launcher. |
| Sound | DirectSound path restored; earlier silence was a persisted per-app mute from `PCRECOMP_MUTE=1` (scripts now set `0`). |
| CD audio | `src/common/cdmusic.c` implements `mciSendStringA("cdaudio")`; verified commands for 12 tracks, e.g. `play cdaudio from 12 to 12:04:52:09`. |
| CD check | Game runs with its own `-cd_nocheck`; CD message box is gone; frames present. |
| Launcher CLI | `src/launcher/` builds on Windows and Linux; extracts 224 data files + 11 audio tracks from the real disc (audio byte-identical to `game/Music`); idempotent; bad args exit 2. |
| Lift (disc build) | 10,839 dispatch entries (6,610 lifted, 4,229 aliases, 0 errors, 99 without terminator), 28 numbered generated files; data-in-code ranges excluded; 2,608 non-boundary entries dropped. |
| Lifter discipline | Lifts only; input is `work/thotd_nocd.exe`; shipped binary/launcher does not require `work/`; no PE timestamp/build checks. |
| Builds | `build-win-dev/Debug/thotd_recomp.exe` (Windows, 2026-12-10 03:16) and `build-linux-dev/thotd_recomp` (Linux, 03:18) both compiled against the current lift. |

### In progress

- **Fix the Windows crash** (this report, §3–§4), then re-lift and rebuild both platforms.
- **Confirm whether `-cd_nocheck` alone makes `patch_nocd.py` unnecessary.** Note that the runtime resource exe in `build-win-dev/Debug/game/` is the *unpatched* disc build, while the lifted image came from the *patched* `work/thotd_nocd.exe`. The recompiled host passes `-cd_nocheck` to the guest command line. If a lift from the unpatched exe boots to the title and plays, retire `patch_nocd.py` from the required Setup (keep the tool).
- **Linux runtime verification** under WSLg (build exists; not yet run this round).

### Blocked / deferred

- None blocked. Deferred: GUI launcher, AppImage/exe packaging, true widescreen, Android/ARM and web targets (generate on a PC; install the APK).

---

## 3. The problem at hand

### 3.1 Symptom

`thotd_recomp.exe` exits after ~6 s with `0xC0000005`
(`EXCEPTION_ACCESS_VIOLATION`). Reproduced with and without input. Earlier
"30-second successful" tests were false positives — the harness killed an
already-dead process.

### 3.2 Fault and backtrace (cdb, x86 build)

```
eax=00000000 ebx=00000000 ecx=00000000 edx=00000000
eip=603ce390 esp=0b0bf2c8 ebp=0b0bf324
thotd_recomp!sub_0043E304+0x330:
  603ce390 8b481c  mov ecx,dword ptr [eax+1Ch]   ds:0000001c=????????
```

Stack (child frame → caller):

```
sub_0043E304+0x330
sub_0043E1EC+0x241     (call at guest 0x43E237)
sub_004586B4+0x357     (call at guest 0x4586DA)
sub_00458588+0x7f1
sub_00458578+0x19b
sub_0043B6E0+0x2bf
...
sub_00586F3B
entry sub_0057ABF2
```

At the fault the handler-list head `MEM32(0xD6C9E0)` is `0`, and the code is
executing the loop at guest `0x43E377` / `0x43E37D`:

```
0x43E377  mov edx, [0xD6C9E0]
0x43E37D  mov edx, [edx + 0x1C]     <-- fault, edx = 0
0x43E380  mov [0xD6C9E0], edx
0x43E386  mov eax, edx
0x43E388  call [edx]
0x43E38A  jmp 0x43E37D
```

### 3.3 Root-cause chain

This is the game's Borland/Watcom exception/scheduler machinery:

1. `sub_0043E1EC` allocates the handler object, sets vtable `0x43E2B8`, stores
   it in `0x5D1A68` and `[obj+0x28] = 0x5D3668` (callback table), then calls
   `sub_0043E304`.
2. `sub_0043E304` copies the global jmp_buf `0xD6C9EC..` to its stack, calls
   the guest `setjmp` at **`0x005796F4`**, then enters the handler walk.
3. The object's handler `sub_0043E2B8` runs the callback table, sets
   `[obj] = 0x43E3E0`, `edx = 3`, `eax = 0xD6C9EC`, and **tail-jumps to the
   guest `longjmp` wrapper** at **`0x00579733`**, which tail-jumps to the body
   at **`0x00579753`**.
4. The longjmp body restores registers from the buffer, sets
   `esp = [buf+0x1C]`, pushes `[buf+0x18]`, and executes `ret` at
   **`0x005797B7`**.
5. In the recompiled build that `ret` is emitted as a plain host return:

   ```c
   /* 0x005797B7: ret  */
   RECOMP_FLAGS_OUT(); esp += 4; { RECOMP_REGS_OUT(); return; }
   ```

   So instead of resuming at `0x43E367` (the instruction after the `setjmp`
   call), it unwinds through the *host* call chain back into
   `sub_0043E304`'s handler loop with `edx = 0` (restored from the jmp_buf),
   and `0x43E37D` dereferences null.
6. A data breakpoint confirmed `0xD6C9E0` is written correctly
   (`0x0bdab150`) and is not zeroed before the fault. The zero is the bogus
   continuation, not corrupted game data.
7. `sub_0043E5F0` (the guest unwind path) was never hit, so this is not a
   thrown exception; it is the normal longjmp return path.

### 3.4 Why the existing setjmp/longjmp fix does not run

`run_lift.py` already implements a host-side workaround for exactly this
sequence:

- `WATCOM_SETJMP = 0x00579744` — give every function that directly `call`s it a
  `RECOMP_EH_FRAME` landing pad at the post-call instruction (`eh_resume`,
  `eh_off = 1`).
- `WATCOM_LONGJMP = 0x00579783` — replace that function body with
  `void sub_...() { thotd_watcom_longjmp(); }`.
- `src/common/watcom_setjmp.c` restores the saved registers, finds the owning
  landing pad (`recomp_eh_owner(esp)`), reads its resume address, and
  `recomp_eh_resume`s there.
- `src/linux/eh_host.c` provides `recomp_eh_push/pop/owner/resume` for the
  win32hle host.

Those constants are the **1998 retail build's** addresses. Verified by
disassembling the backup exe:

| Routine | 1998 retail | Disc build (what is lifted now) |
| --- | --- | --- |
| `setjmp` | `0x00579744` | **`0x005796F4`** |
| `longjmp` entry | `0x00579783` | **`0x00579733`** (body `0x00579753`, `ret` `0x005797B7`) |

The entry points are shifted by exactly `-0x50`; the internal layout (the
`fs:[0]` check, optional `RtlUnwind`, then the restore body) is the same.
Consequences in the current lift:

- The direct-call scan never matches `call 0x5796F4`, so `sub_0043E304` (and every
  other setjmp caller) got **no** landing pad. `grep RECOMP_EH_FRAME
  src/recomp/gen/*.c` returns **0** matches.
- The dispatch override for `0x579783` never applies (that address is a
  mid-function instruction in this build, not the longjmp entry), so
  `thotd_watcom_longjmp` is never called and `sub_00579733` is lifted as plain
  code.
- The trace hooks in `src/common/trace.c` are likewise silent (the comments
  there still name the 1998 addresses).

This is a silent regression, not a broken design: the shim was correct for the
image it was written against. Changing the lifted image without re-checking the
addresses defeated it.

### 3.5 Corrected diagnosis vs. the earlier "ret dispatch" hypothesis

The earlier next-step note said the lifted `ret` must dispatch to the guest
return address saved on the stack. That is the right *shape* of fix, but
`[buf+0x18]` is **not** `0x43E367` in the recompiled build:

- The guest `setjmp` pops its return address from the host stack with
  `POP32(esp, MEM32(eax+0x18))`.
- The call site emitted `RECOMP_CALL(sub_005796F4)`, and `RECOMP_CALL` pushes
  the marker `RECOMP_RETADDR = 0xDEAD0000`, not a guest address.
- Therefore `[buf+0x18] = 0xDEAD0000`, and the longjmp's `push [buf+0x18]; ret`
  returns to the marker (which this lift treats as a plain return).

So simply enabling `computed_ret` (lift32's "a `ret` to an address the code
pushed is a jump" mode) would still see `0xDEAD0000` and still return. The real
continuation (`0x43E367`) is only known at the call site, and the landing pad
already records it. The existing design is the correct one; only its addresses
are stale.

---

## 4. Fix plan

### Step 1 — Re-point the Watcom hooks (host side, no `pcrecomp/` edit)

Preferred: **detect the routines from the image**, so the 1998 and disc builds
both work and a future image cannot silently skip them.

- `setjmp` signature (the six register stores, then `pop [eax+0x18]`,
  `mov [eax+0x1C], esp`):
  `89 18 89 48 04 89 50 08 89 70 0C 89 78 10 89 68 14 8F 40 18 89 60 1C`
- `longjmp` signature (prologue): `52 50 89 E5 50 8B 40 2C 64 3B 05 ...`
  (`push edx; push eax; mov ebp, esp; push eax; mov eax, [eax+0x2C];
  cmp eax, fs:[0]`).

Minimal fallback: change the two constants to the disc build's
`0x005796F4` / `0x00579733` and **assert the bytes match**, so a mismatch is a
loud lift failure instead of a silent no-op.

The replacement must target the longjmp **wrapper** at `0x00579733`. Its body
`0x00579753` is a separate catalog entry in this lift, but the only route to it
is the wrapper's tail jump (verified in the generated bodies); if a future image
routes to the body directly, replace that entry too (or make the shim
idempotent).

Also update the stale comments/addresses in:

- `run_lift.py` (the T3/T4 block),
- `src/common/watcom_setjmp.c`,
- `src/common/trace.c`.

Leave `computed_ret` off; it is not the fix and costs a compare on every `ret`.

### Step 2 — Make the lift report the hook status

Add one log line so this cannot regress silently, e.g.:

```
[*] watcom: setjmp 0x005796F4, longjmp 0x00579733, 2 landing pad site(s)
```

### Step 3 — Re-lift

```
.venv/Scripts/python run_lift.py
```

Check that `grep -c RECOMP_EH_FRAME src/recomp/gen/*.c` is now non-zero, that
`sub_00579733` is `{ thotd_watcom_longjmp(); }`, and that `sub_0043E304`
contains a landing pad whose resume list includes `0x0043E367`.

### Step 4 — Rebuild Windows Debug

The generated source count may change, so reconfigure before building:

```
cmake -S . -B build-win-dev -G "Visual Studio 17 2022" -A Win32
cmake --build build-win-dev --config Debug --target thotd_recomp --parallel 4
```

### Step 5 — Run past the old crash

- Run >60 s with no input and with input; the previous crash was at ~6 s.
- `THOTD_TRACE_SJ=1` should show `setjmp`, `longjmp`, and
  `resume at 0x0043E367 in sub_0043E304`.
- Watch for new `ICALL`/`ITAIL` misses or unknown-VA reports; the lift entry
  set should be unchanged except for alias/stub effects.
- Confirm the window presents frames and CD audio still starts.

### Step 6 — Rebuild and run Linux under WSLg

```
cmake --build build-linux-dev -j$(nproc) --target thotd_recomp
```

Confirm the same resume path fires and CD music is audible.

---

## 5. Verification checklist

- [x] Lift log names the correct setjmp/longjmp addresses and landing-pad count.
- [x] Generated code contains `RECOMP_EH_FRAME` in `sub_0043E304`.
- [x] `sub_00579733` dispatches to `thotd_watcom_longjmp`.
- [x] Windows Debug survives >60 s idle. (With input: not yet tested.)
- [x] `THOTD_TRACE_SJ=1` shows longjmp → resume `0x0043E367`.
- [x] No new unresolved `ICALL`/`ITAIL` in the log.
- [x] Windowed rendering works; CD audio commands are issued (by-ear check pending).
- [x] Linux build reaches the same point under WSLg.
- [ ] `-cd_nocheck` test without the exe patch decides the fate of `patch_nocd.py`.

---

## 6. Open items / backlog

1. **`-cd_nocheck` without the exe patch.** Copy the unpatched disc build
   (`%TEMP%/thotd_disc_build.exe`) to `work/thotd_nocd.exe`, re-lift/build, run.
   If it works, remove `patch_nocd.py` from the required Setup (keep it as an
   analysis tool). The native unpatched exe exits with code 1 immediately, so
   the recompiled host is the only meaningful test.
2. **Duplicated rasteriser bodies.** 53 ~150–290 KB bodies begin at
   `0x58FD94`; a seed inside another body should become an alias, not a second
   copy. Fix in the lift seed/alias handling (seed → enclosing body), not by
   post-editing generated code.
3. **Commit the pending work**, including the `winmm.c` MCI hook in the nested
   `pcrecomp/` checkout (the one approved vendored edit, still uncommitted).
4. **GUI launcher** and packaging (exe/AppImage).
5. **Launcher placeholders.** The disc's `.cfg` and `TEXTURE.VMC` are 2-byte
   placeholders; decide whether the launcher should skip them.
6. **Console-attach logging** on Windows is still broken (the relaunched child
   does not reliably inherit the console); `THOTD_LOG` works.
7. Deferred: true widescreen, Android/ARM, web.

---

## 7. Repository and build state

```
M  .gitignore  CMakeLists.txt  README.md  run_lift.py  scan_missing.py  seeds.py
M  src/common/game_files.h  src/linux/main.c  src/windows/main.c
?? game.bak/  src/common/cdmusic.c  src/common/cdmusic.h  src/launcher/
?? src/linux/music.c  tools/exe_tools.py  tools/patch_nocd.py
```

- `pcrecomp/` is a nested checkout; only `runtime/win32hle/winmm.c` is modified
  (MCI hook).
- Current generated lift: 28 numbered `recomp_00NN.c` + `recomp_dispatch.c` +
  `recomp_part.c` (45 MB total).
- Windows Debug: `build-win-dev/Debug/thotd_recomp.exe` (33.8 MB) +
  112 MB PDB. Linux: `build-linux-dev/thotd_recomp` (45.4 MB).
- Build commands and env flags are unchanged from the checkpoint:
  `THOTD_LOG`, `THOTD_MUSIC_TRACE=1`, `THOTD_TRACE_IMPORTS=1`,
  `THOTD_FULLSCREEN=1`, `THOTD_WINDOWED=0`, `PCRECOMP_MUTE=0`,
  `PCRECOMP_FAULTTRACE`, `HLE_MAX_FPS`, `HLE_DITRACE`, `THOTD_TRACE_SJ=1`.

---

## 8. Debugging notes (Windows)

- Do **not** use `NATIVE32_HELD=1`: the host is linked at `0x00400000`, so the
  guest image cannot map there and the run fails before the game starts. Debug
  the **relaunched child**.
- cdb ships inside the WinDbg Store package:
  `C:\Program Files\WindowsApps\Microsoft.WinDbg_1.2612.1001.0_x64__8wekyb3d8bbwe\x86\cdb.exe`
  (x86 build for the 32-bit target).
- Attach after the launcher relaunches (~1.2 s), then `sxd av; g` and inspect
  the second-chance AV. Example command file used:

  ```
  sxd av
  bp thotd_recomp!sub_0043E304 ".echo === E304; g"
  bp thotd_recomp!sub_00579733 ".echo === LJMP; g"
  g
  .echo === CRASH
  r
  kb 24
  q
  ```

- WER LocalDumps did not produce a dump for the relaunched child; attaching with
  cdb is the reliable path.
- Relevant guest addresses in the disc build:
  setjmp `0x005796F4`, longjmp `0x00579733`, terminal `ret` `0x005797B7`,
  post-setjmp resume `0x0043E367`, handler `0x0043E2B8`, scheduler body
  `0x0043E304`, entry `0x0057ABF2`.

---

## 9. Assumptions and risks

- The disc build's setjmp/longjmp are byte-identical in behaviour to the 1998
  build (same Watcom runtime, shifted by `-0x50`); disassembly supports this.
- The landing-pad design requires the setjmp call to be a direct relative
  `call` to the lifted function. Both builds satisfy this at the sites seen so
  far; the pattern scan should cover any additional sites.
- `src/common/trace.c` and `src/common/watcom_setjmp.c` comments are stale until
  updated; this is documentation, not behaviour.
- Enabling `computed_ret` globally is explicitly **not** part of the fix; it
  would not address the `RECOMP_RETADDR` slot and adds per-`ret` overhead.
