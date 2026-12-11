# Native 2x: plan (chosen 2026-12-11)

Branch `feature/internal-2x`. Goal: the game's own picture (2D and 3D) is drawn at 1280x960 by
the game's renderer, not 640x480 scaled. Chosen on purpose: the same method is meant for other
old low-resolution games, so the tools below are kept generic and the game-specific parts are
listed separately.

Evidence labels: **run**, **read**, **inferred**, as before.

## 0. What is known (see `internal-2x-inventory.md` for the evidence)

- The title, attract and gameplay pictures are drawn by **the game's own lifted code**, straight
  into the DirectDraw surface. Direct3D is not called on the title or attract path (run).
- The screen writers are polygon and span routines (`sub_0058830D`, `sub_005894EC`, `sub_00589E40`,
  `sub_0058AB88`, `sub_0058B5AC`), reached through `sub_005661A0` (the game's graphics object at
  `0xDA8980`, slot `+0x80`, returns the pixel base; pitch in `0xC65380`) (run, read).
- Their horizontal bounds are register values from vertex or span limits. No 640 or 480
  constant and no single clip global controls them (read). Open: where the clip box comes from.
- A sprite blitter `sub_005880F0` does not run on the title path (run). It may run in gameplay.
- Chapters, bosses and gameplay are not yet traced for the writer set (open).

## 1. The reusable parts (generic, for other games)

| Part | What it does | Status |
|---|---|---|
| **R1. Reference frames** | `THOTD_DUMP=<dir>` writes the game's own 8-bit frames (`src/linux/framedump.c`). Ground truth for every change. | **done, run**: 45 frames in 28 s |
| **R2. Frame comparison** | `tools/frame_diff.py`: compare two frame sets; for a 2x build, downsample 2x2 and count mismatching pixels against the 1x set. Report per frame. | planned |
| **R3. Function replacement** | The lifter's post-process (`tools/patch_2x.py`, run after each lift) replaces the body of named lifted functions with a call into host C, the way `run_lift.py` already replaces the Watcom longjmp. The post-process checks the function's bytes before writing. | planned |
| **R4. 2x surface model** | Host surfaces at 2x; blits and fills scaled in the host (`src/linux/internal2x.c` is the prototype). | prototype, striped (see inventory 5c) |
| **R5. Call-graph trace** | `--calltrace` (trace build) and the writer log (`THOTD_WRITERLOG`) to find which functions run and what they read. | done (trace build only) |

Game-specific parts: the writer list, their clip and bounds sources, and the palette handling.

## 2. Phases

### Phase A: the writer set (read + run)

- Trace the whole game (title, attract, chapter 1 start, a boss, a chapter end) with the trace
  build and `--calltrace`, using xdotool on Xvfb `:99` as before. Output: the set of functions that
  write pixels. Each writer must be reached by a pixel-base read (`0xC64CDC`) or a pitch read
  (`0xC65380`) or a blit.
- For each writer: inputs (record fields, globals), outputs (rows written), and the call site.
- **Done when:** every writer reached in those five scenes is in a table in the inventory, with
  its inputs.

### Phase B: the clip box (read + run)

- Find where the writers' span limits come from. Method: from each writer's compare instructions,
  trace the register back to a load (a record field or global). Log the values in a run.
- **Done when:** each writer's horizontal bounds are named (for example "viewport from record
  +0x..", or "constant 640 in the caller").

### Phase C: 1x replacement, checked exactly (run)

- Replace one writer (the smallest first) with host C that does the same job at 1x (640 pitch).
  The replacement must reproduce the reference frames exactly (R2, zero mismatching pixels).
  This proves the replacement before any 2x change.
- Repeat for each writer in Phase A's table.
- **Done when:** a full scene (title, then chapter 1 start) matches the reference frames exactly
  with every writer replaced at 1x.

### Phase D: 2x replacement (run)

- Each replacement writes a 2x surface: pitch 1280, rows at 2y, pixels at 2x. The span and polygon
  maths run at 2x coordinates (so triangle edges are native 2x, not doubled pixels).
- Acceptance (R2): downsampling the 2x frame 2x2 (taking the top-left pixel of each block) must
  match the 1x reference except along triangle and span edges. Report the mismatch fraction per
  scene. Threshold to agree on before starting (proposal: under 1% of pixels, outside edges).
- **Done when:** every scene in Phase A passes the threshold.

### Phase E: the rest of the pipeline (run)

- Flip and the presenter: the primary is 1280x960 (already the prototype's job).
- Blits and fills that the game does into 2x surfaces: scaled in the host (R4).
- Mouse and light gun: game coordinates stay 640x480; the host maps window points to them.
- Menus and the text (these may be blits or writers; list them in Phase A).

### Phase F: Windows (compile-checked only until run on Windows)

- The same replacements on the Windows build (the same lifted code, `native32`).

## 3. Risks and what-ifs

- **Scope:** the writer set may be large (the 0x58xxxx area is big). Phase A decides the size. If
  it is too large for one session, the fallback is per-scene: native 2x for the 3D only, 2D stays
  1x and scaled (the H model in `internal-2x-plan.md`).
- **Clip box unknown (Phase B):** if the bounds come from data files, a 2x build needs the data
  scaled too. Check before Phase C.
- **Exactness (Phase C) is the hard gate.** If a host replacement cannot reproduce the 1x frames
  exactly, the difference is a misread of the original, and it must be fixed before 2x.
- **Performance:** a 2x software renderer does 4x the pixel work. Measure at Phase D.
- **The re-lift:** every replacement goes through R3 after each lift. The post-process checks the
  function bytes first, so a changed lift fails loudly instead of silently.
- **Reuse:** a second game will have a different renderer. R1, R2, R3 and R5 carry over; the
  writer list (Phase A) and the bounds (Phase B) do not.

## 3b. Phase A, first result (run: boot and gameplay start, two traces)

- 33 lifted functions read the pixel base (`0xC64CDC`) or the pitch (`0xC65380`) (static search).
- **7 of them ran** in the boot and early-gameplay traces: `sub_0058AB88`, `sub_005894EC`,
  `sub_00589E40`, `sub_0058B5AC`, `sub_0058830D` (the renderer writers), and `sub_005661A0`,
  `sub_005661F0` (the graphics-object accessors that hand out the pixel base).
- The other 26 did not run in these two traces. They may run in a boss, a chapter end, or menus,
  so Phase A is not finished until those scenes are traced too.
- Entry counts (boot / gameplay start): `sub_0058AB88` 19,954 / 133,599; `sub_005894EC` 9,729 /
  144,174; `sub_00589E40` 6,660 / 39,187; `sub_0058B5AC` 4,109 / 24,923; `sub_0058830D` 665 /
  15,945; `sub_005661F0` 2,479 / 6,091 (the accessors).
- **Open in Phase A:** the other scenes; and whether the 26 unused functions include blitters that
  do run in menus (for example the 0x5824xx and 0x5880xx families).

## 3c. Phase A, second result (run: about 2 minutes of play and the pause menu)

- Trace: title, Chapter 1 start, about 40 clicks, then Escape to the pause menu. The pause menu
  is a flat 2D picture with the "Are you sure?" Yes/No dialog over a dimmed scene. (My clicks
  had chosen Yes on that dialog, which explains the silent exit seen earlier: the game was
  quitting, not crashing.)
- The same seven writers ran, and no others. The 26 others still did not run.
- **Not reached:** a boss fight and a chapter end. Reaching them needs more play, or a scripted
  route. Phase A stays open until they are traced.

## 3d. 2D or 3D? (the split for Phase A)

- **3D (game's own software renderer):** the characters, zombies and the mansion. Likely the
  polygon span routines: `sub_0058AB88`, `sub_005894EC`, `sub_00589E40`, `sub_0058B5AC`,
  `sub_0058830D`. Not yet confirmed by reading each one.
- **2D (flat artwork and overlays):** the HUD (player label, bullets, torches), the menus and
  their pictures, the title logo, and the text. Likely the sprite blitter family (for example
  `sub_005880F0`, which is record-based and steps by a table: a scaled sprite), and the screen
  bitmaps. `sub_005880F0` did not run on the title path, so the HUD and menus may use another
  routine. To be identified in Phase A.
- **The accessors** `sub_005661A0` and `sub_005661F0` only hand out the pixel base and pitch.
  They are neither 2D nor 3D.

## 3e. Where the 2D is drawn (run: blit log, `THOTD_BLITLOG=1`)

- A log of every DirectDraw `Blt` and `BltFast` (`src/linux/blitlog.c`) recorded **no blits** during
  boot, the title, and about 30 seconds of Rogan in a scene (no HUD on screen in that scene).
- So in those scenes the game does not use DirectDraw blits. Its 2D art (the title logo, the
  menu pictures and, presumably, the HUD) is written by **lifted code** straight into the surface.
- Consequence: a host-side blit scaler (the internal-2x prototype's approach) cannot reach the 2D.
  The 2D writers must be replaced in the lifted code, as the 3D writers must.
- Not yet found: the routine that draws the HUD. It did not appear among the 33 functions that
  read the pixel base or pitch by name. Likely it gets the base another way (a copy in a struct,
  or a register from an accessor). To find: a trace with the HUD on screen (gameplay with the
  1P label visible) against one without, and the functions that run only in the first.

## 3f. Looking for the HUD routine (run): result and next approach

- Set comparison: the functions that ran in gameplay (with the HUD on screen) and never ran in the
  title trace. Only **two** entries: `sub_00565E10` (calls `sub_00571C79`, and one import through a
  timer slot) and `sub_00571C79` (no calls, local jumps only, reads no pixel data). Neither draws.
  **run; read.**
- So the HUD routine is **also run during attract** (where the HUD is off). The HUD is switched on by
  game state, not by a different code path. A plain set comparison cannot find it.
- Next approach (not yet run): add a frame marker to the call trace (a line written at each present,
  from `framedump`'s frame hook), then compare the calls in one frame with the HUD and in one frame
  without it, in the same scene. The HUD is drawn after the 3D in each frame, so the functions in the
  last part of a frame are the candidates. Verify each candidate by its pixel effect in the dumped
  frames (the HUD pixels appear and disappear with it).

## 3g. Frame tails (run): candidates, not yet verified

- Added `#FRAME n` markers to the call trace (`calltrace.c`, chained on the frame hook; the trace
  options are now parsed after the hotkeys install, so the hook chains). Dumps every second frame
  (`THOTD_DUMP_EVERY=2`) in the same run. 1,955 frames marked.
- For each frame, the last 12 calls before the next marker, counted over 1,904 frames:
  - Frame-end routines, in almost every frame (1,607): `sub_00579FA0`, `sub_00579FD0`,
    `sub_005626C0`, `sub_0057CA60`. Probably timing or present code, not the HUD.
  - About two-thirds of frames (1,100 to 1,332): `sub_00589D67`, `sub_00589C7B`, `sub_00576350`,
    `sub_0057DA58`, `sub_0057DBB0`. **Candidates for the HUD, not verified.**
  - Smaller counts: `sub_005626D0`, `sub_0057CCE0`, `sub_00567950` (about 470 each), `sub_00562400`
    (297), `sub_0058B497` (175).
- **Not yet done:** the verification. A candidate counts only if its pixel effect is seen in the
  dumped frames: the HUD region (about x 15-280, y 380-455 in the 640x480 picture) changes in the
  frames where the candidate runs and does not change where it is absent. The HUD region also holds
  3D background, so the check needs the bullet or torch changes, not just any change.

## 3h. Pixel check on the candidates (run): not supported

- 976 consecutive frame pairs (dumps every second frame). The HUD region (x 15-280, y 380-455)
  changed in a median 24% of pixels between frames. That is mostly the 3D background moving behind
  the HUD, not the HUD itself, so the region is a poor signal.
- Frames split at the median change: each candidate's frequency in changed frames minus unchanged
  frames. The five candidates from 3g score **negative** (about -0.11 to -0.14): they run slightly
  more often in frames where the HUD region did not change. **Not the HUD routine.**
- The top-scoring functions (for example `sub_00594640`, `sub_00568F10`, `sub_005797F7`) score high
  because they run in busy frames, which also change more pixels. This is noise from the 3D work,
  not evidence of the HUD.
- **Conclusion:** this method cannot isolate the HUD while the 3D moves behind it. A clean test needs a
  scene where the 3D is still (or a HUD element that changes without the 3D changing), so the change
  in the HUD region can only come from the HUD.

## 3i. The 3D writers' caller: Phase B, started (read)

- The five renderer writers (`sub_0058830D`, `sub_005894EC`, `sub_00589E40`, `sub_0058AB88`,
  `sub_0058B5AC`) are all called from inside **`sub_0057CCE0`** (`recomp_0024.c`, about 0x0057D21E to
  0x0057D68E), at evenly spaced call sites. It looks like a dispatcher that picks the writer by
  primitive type. **read.**
- `sub_0057CCE0` takes a view object in `eax` (kept in `edi`). It reads fields at `+0x5C`, `+0x64`,
  `+0x68`, `+0x38`, `+0x3C`, `+0x48`, `+0x4C`, and does float maths (a perspective divide, `1.0/z`)
  before calling `sub_005788C0`, `sub_005788B0`, `sub_00562400` and the writers. **read.** So the
  bounds the writers test are computed here from the view object, not from a constant.
- The view object's bounds fields are written in many places (the generic stores are not
  separable by reading alone). **Open:** which code sets the view's screen extent, and whether it
  takes the mode (640x480) or a fixed value. The next step is a run-time log of those fields at the
  dispatcher's entry (the trace build can read guest memory; the object pointer is in a global at
  entry, which needs checking).
- The record that each writer gets (its `[ebp+8]` argument) has a byte at `+0x7` and a pointer at
  `+0x18`, consistent with a per-primitive colour and vertex list. **read.**

## 3j. Where the 3D view's size comes from (run + read): Phase B, answered in part

- **View object (run):** at the dispatcher `sub_0057CCE0` (`eax` = the object, read from `g_eax` at
  entry), fields `+0x64` and `+0x68` are `65536` (1.0 in 16.16 fixed point) and `+0x5C` varies. So the
  object holds fixed-point transform values, not the screen size.
- **Writer records (run):** each writer's `[esp+4]` record has a colour byte at `+0x7` (0 to 75) and a
  count at `+0x18` (4 or 5). Neither is a screen extent.
- **Float constants (read):** the screen centre and half-size are float immediates: `320.0`
  (`0x43A00000`), `240.0` (`0x43700000`), their negatives (`0xC3A00000`, `0xC3700000`), `4.0`
  (`0x40800000`) and `0.25` (`0x3E800000`). Searching for the integers 640 and 480 missed them.
- **Where they are (run + read):** `sub_00418FE0` (`recomp_0001.c`) uses 320.0 and 240.0 and builds a
  structure around them, which looks like the projection matrix or viewport of the 3D view. It runs
  **501 times in boot and 1,421 times in gameplay**, so it is on the live path. Its first lines call
  through the object at `0xC649E0` (`+0x34`), and it sets `0x5CE68C` and some state from `0xDA0CB8`.
  **read; not yet confirmed as the projection.**
- The other places with these constants (`sub_00578EE0`, `sub_00583BE4` and neighbours, and
  `sub_0057D7B1`, a range check that calls a debug printer) **never run** on the title or gameplay
  paths. `sub_0057D7B1` compares the record's `+0x2C`/`+0x4C` with 640.0 and 480.0 and then reports:
  it is a validation, not the clip.
- **Why this matters:** if the 3D projection is built from these constants, then doubling them
  (320 → 640, 240 → 480, and the negatives) would make the projected vertices cover 1280x960. The
  writers would still need the 1280 pitch and the 2x clip, but the geometry would be right. This is a
  constant-level patch, much smaller than rewriting the writers.
- **Not yet tested:** whether `sub_00418FE0` is the projection, whether the writers' bounds come from
  the projected vertices, and whether the 2D overlays also use these constants (they would need the
  1x coordinates kept).

## 4. Status and next step

- R1 (reference frames): done, run.
- Next: Phase A. Trace the full scene set (title, attract, chapter 1 start, a boss, a chapter end)
  with `--calltrace` and the xdotool sequence, and list the writers reached.
- Nothing in the lifted code has changed yet on this branch. The prototype (`THOTD_INTERNAL2X`) is
  still striped and stays off.

## 3k. Projection test in a still scene (run): not possible yet

- Pausing does not give a still scene: consecutive frames while paused changed by 13% to 46% of
  pixels (`/tmp/pauseA`, frames 1155-1165). The background keeps moving.
- The game's clock comes from `ticks_ms()` in pcrecomp's `kernel32.c` (static, so it cannot be
  wrapped from our side). Runs are therefore not repeatable, and an A/B comparison of the
  projection constants cannot be exact.
- Doubling the four constants of `sub_00418FE0` in a scratch copy (restored exactly afterwards)
  changed nothing visible in a live scene. Inconclusive, because the scene was not repeatable.
- **Needed first:** a deterministic harness. Candidates: a preload library that supplies
  `clock_gettime` from the frame count, and input replay keyed to frames rather than wall time.
  This is generic and useful for the other low-resolution games too.

## 3l. Deterministic harness (run): in place

- `src/linux/replay.c`, enabled with `THOTD_REPLAY=<script>`: a virtual clock (`clock_gettime` and
  `time` wrapped at link time; the clock advances 1000/60 ms per shown frame) and scripted input
  keyed to frame numbers (key, motion and button events pushed to SDL's queue from the frame hook).
- Test: `tools/replays/title_to_gameplay.txt` (menu start, then clicks every 20 frames). Two runs
  with `THOTD_DUMP=<dir> THOTD_DUMP_EVERY=30`: **100 of 100 frames identical** (30,720,000 pixels),
  and all 100 frames distinct, so the game progresses. **run.**
- `tools/frame_diff.py A B [--down2]`: compares two frame folders (exit 0 when all match). Used for
  the reference runs and, later, for the 2x builds (`--down2`).
- Limits: the game's worker threads (audio, video) still run in real time; this was not tested
  with audio on. The frame count is the clock, so a run that falls behind real time still
  replays the same frames.

