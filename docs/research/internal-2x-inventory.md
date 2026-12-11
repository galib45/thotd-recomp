# Internal 2x: step 1 inventory (read only)

Branch `feature/internal-2x`. Evidence: **read** = lifted code / exe data; **run** = observed.
Nothing here changes the code. Companion to `internal-2x-plan.md`.

## 1. The game's own screen modes (the 320x240 question)

- The exe's data has the switch names `fullscreen`, `nfullscreen`, `lowres`, `highres` and
  the command-line strings `-lowres`, `-highres` (exe data at `0x5A0CB8`-`0x5A0CD8`).
  **read.**
- `sub_00418364` reads those switches (through `sub_00573A20`) and sets bits of the byte at
  `0x5CE534`: `0x10` = fullscreen (the default: `mov [0x5CE534], 0x10` when neither
  fullscreen switch is given), `0x20` = lowres. **read.**
- **Possible bug in the game (to verify by run):** after the `lowres` test, the code calls
  the `highres` switch and then clears bit `0x20` (`and bl, 0xdf`, then the store) with no
  conditional branch around that store. If the lifted flow is right, `-lowres` cannot take
  effect in this build, and the 320x240 path is unreachable. **read; not run.**
- The screen wrappers `sub_00418434`, `sub_004184E1` and `sub_00418550` choose the lock size
  from that bit: 640x480 (`edx = 0x280`, `ebx = 0x1E0`) by default, or 320x240 (`0x140`,
  `0xF0`) when bit `0x20` is set. They then call `Lock` (vtable `+0x68`) on a surface taken
  from the global at `0xC649E0`. **read.**
- Run: the default run requests 640x480x8 only (see `resolution-plan.md`). The 320x240 branch
  was not reached.

## 2. How the 2D reaches the screen

- `IDirectDrawSurface` calls in the lifted code, by vtable offset (approximate, not yet traced to
  the surface): `Blt` (`+0x18`) 30 sites, `BltFast` (`+0x20`) 12, `Flip` (`+0x30`) 10, `Lock`
  (`+0x68`) 4, all in the functions listed below. **read, approximate.**
- Most 2D is therefore a blit. Blits are host code (pcrecomp `ddraw.c`, reached through the
  vtable), so they can be scaled in a host shim without touching the lifted code.
- The direct pixel writers are the row-step functions (`add reg, 0x280` after a row loop):
  `sub_005824D7`, `sub_005824E3`, `sub_005824EA`, `sub_0058251A`, `sub_00582611`,
  `sub_005828D3`, `sub_005828DF`, `sub_005828E9`, `sub_005828EE`, `sub_00582903`,
  `sub_00582A4C`, `sub_00582B57`, `sub_00582B60`, `sub_00582B94`, `sub_00562076`,
  `sub_00562187`, `sub_00562192`, `sub_00562209`. **read.**
- **Unresolved:** how those row-step functions are reached. No direct `call` to them exists
  in the lifted code, and a search of the exe data for their addresses found no real pointer
  table (the few hits are probably byte matches inside code). They are most likely called
  through function pointers or the dispatch table. Resolving this is part of step 1 still open.
- The Lock path (`sub_00418434` family) is the one place where the game takes a raw pointer to a
  surface. Whether the row-step functions write through that pointer is not yet traced.

## 3. Which constants are real screen sizes

| Constant | Where it is a screen size | Where it is not |
|---|---|---|
| 640 (`0x280`) | Row step (above); the `Lock` wrapper; the rect in `sub_00582C90` (`0x00582E5B`-`0x00582E82`, role not named) | Stride in tables are not separately checked |
| 480 (`0x1E0`) | `Lock` wrapper; `mov ebx, 0x1e0` in `sub_00418434`, `sub_00418550`, `sub_0041F70B`, `sub_00422318`, `sub_00422B90` | Many grep hits are addresses (`0x1E00BF6D`) |
| 320 (`0x140`) | The lowres `Lock` branch only (see section 1) | Control widths (`sub_0041B584`) |
| 240 (`0xF0`) | The lowres `Lock` branch only | Table sizes |

## 4. What this means for the design

- The 2D is mostly blits, so a 2x back buffer with host-scaled blits covers most of the 2D
  without touching the lifted code. This is what makes the plan cheaper than option F as first
  written.
- Lifted code only needs patches where it writes pixels directly into a surface (the row-step
  functions, if they are reached from a locked surface) and where it uses constant strides.
- The 3D (`win32hle/d3d.c`) draws into the back buffer, so a 2x back buffer makes the 3D 2x too.
- The lowres path, if it works at all, is the game's own 320x240 mode. It is a switch
  (`-lowres`), not a display option. Goal 2 (no 320x240 or 640x480 choices) is then a launcher
  and host matter, not a game matter.

## 5. Call trace (run): who reaches the row steps

- Diagnostic added on this branch: `src/linux/calltrace.c` and `--calltrace FILE` in `main.c`,
  live only in a `-DRECOMP_TRACE` build (`build-trace/`, ignored by git). pcrecomp's own
  `recomp_trace.c` is Windows-only, so it is not used.
- Run: `build-trace/thotd_recomp game/thotd.exe --calltrace /tmp/ct.txt`, headless (dummy
  video), 25 s, from boot to the attract mode. **run.** 1,246,549 function entries.
- **None of the 19 row-step entries (`sub_005824D7` ... `sub_00582C90`, `sub_00562076`, `sub_00562187`,
  `sub_00562192`, `sub_00562209`) was entered** in that run.
- The screen `Lock` wrappers were entered rarely: `sub_00418434` once, `sub_004184E1` once,
  `sub_00418550` twice (called from `sub_0057BAFC`/`sub_00593C27`, `sub_0043D900`,
  `sub_00566FD0`/`sub_00578940`, `sub_00562C00`). **run.**
- The most frequent entries are `sub_00562400`, `sub_0058B497`, `sub_00578F60`, `sub_0057DBB0`,
  `sub_00579110`: game logic and drawing, none of them row steps.
- **Conclusion (boot to attract only):** the row-step blitters are not used on that path. The
  attract and menus draw through blits and 3D. **Whether gameplay reaches them is not known:** the
  run had no input, so no game was started. A gameplay trace needs input. Options: (a) you play
  for about a minute with `build-trace/thotd_recomp game/thotd.exe --calltrace /tmp/ct_play.txt`,
  or (b) a virtual X server (Xvfb, not installed; installing it needs your approval).

## 5b. Call trace with input (run, Xvfb :99)

- Xvfb `:99` (1920x1080), the trace build, `--calltrace /tmp/ct_play.txt`. Input from xdotool:
  Enter, `1` (P1 start), Enter, then about 35 mouse clicks in Chapter 1.
- Reached: the intro cut-scene, then the Chapter 1 gameplay screen with the 1P HUD (screenshots
  taken). **run.**
- Trace: about 8.8 million entries, from boot through gameplay. **run.**
- **Still none of the 19 row-step entries.** The three screen `Lock` wrappers appeared only
  once or twice each (`sub_00418434` 1, `sub_004184E1` 1, `sub_00418550` 2). **run.**
- The game then exited on its own during the clicks, with no error message. Cause not found:
  the click sequence came after my window-ID change; a menu click may have chosen Quit, or the
  window closed. **run; cause unknown.**
- **Conclusion:** through boot, attract, and the start of Chapter 1 gameplay, the 2D picture is
  drawn by blits (host code) and 3D. The 640-byte row-step routines are not on that path, and
  the direct `Lock` writers are rare. The patch list for the 2x work is therefore much smaller
  than step 1 first assumed. Still to check: the other chapters, the boss fights, and the
  320x240 path (`-lowres`).

## 5c. Prototype (step 2): `THOTD_INTERNAL2X=1` (run, Xvfb :99)

- `src/linux/internal2x.c`: grows every 640x480 8-bit surface to 1280x960 in host memory when the
  game first touches it (the game's descriptor is unchanged), and does nearest-neighbour blits
  in the host for grown surfaces (`hle_dd_blit_hook`). Off by default. **compiled; run.**
- Results so far:
  - The game boots, shows the title (`THE HOUSE OF THE DEAD`, `Arcade`), and accepts input. **run.**
  - The picture is **striped**: every other row is dark, and the title is dim. The same
    sequence without the prototype is clean. **run.**
  - Found and fixed on the way: a sampling bug (rows doubled wrongly for 2x sources), and a
    grow rule that grew only the primary (the back buffer is a separate surface, so a Flip
    swapped in a 640-pitch buffer). **run.**
  - Not fixed: the striping remains after both fixes. The likely cause is a direct writer
    with constant 640-byte rows (the screen `Lock` wrappers `sub_00418434`, `sub_004184E1`,
    `sub_00418550`, which ran during boot in the trace). **not confirmed.**
- Known gaps (by design): COLORFILL with an explicit rectangle covers only the game-space area;
  Direct3D's viewport is still in 640x480 coordinates (3D fills a quarter of the 2x target);
  mouse coordinates are 2x (the presenter maps to the primary's size).
- **Why it is hard to finish host-side:** `Unlock` calls no hook, and `Lock` cannot be told apart
  from `Blt` at the hook, so a shadow-buffer scheme (1x while locked, 2x after) has no clean
  trigger. The reliable fix is to patch the direct writers in the lifted code, which needs the
  re-lift and the writers identified (next step).

## 5d. Correction: vtable slots, and who writes the screen (run)

- **Earlier slot numbers were wrong.** pcrecomp's `IDirectDrawSurface` order (ddraw.c, the vtable
  names): Blt 5 (`+0x14`), BltFast 7 (`+0x1C`), Flip 11 (`+0x2C`), GetDC 17 (`+0x44`), Lock 25
  (`+0x64`), ReleaseDC 26 (`+0x68`), Unlock 32 (`+0x80`). **read.**
  So the "Lock" wrappers `sub_00418434`, `sub_004184E1`, `sub_00418550` call **ReleaseDC**, not Lock.
  The earlier per-slot counts (Blt 30, Lock 4 ...) are not reliable. Many `+0x64` calls in the
  lifted code are on the game's own objects, not on surfaces.
- **Who touches the primary (run, debug log from the sync hook):** `g_cur_func` at each touch is
  `sub_005661F0` (27 times) and `sub_00567300` (3 times). **run.**
- `sub_005661F0` locks the primary (Lock on the object at `0xDA8980`, descriptor at `0xDA8900`),
  stores the descriptor's pitch (`+0x10`) in `0xC65380`, and the pixel pointer (`+0x24`) in
  `0xC64CDC`. **read.** The pitch comes from the descriptor, which the grow step sets to 1280.
- The screen writers that then use `0xC64CDC` and `0xC65380` are in `recomp_0022.c`
  (`sub_00567F21`-`sub_00568214`) and `recomp_0025.c` (`sub_005881A8`-`sub_0058B662`). They multiply
  by the pitch variable, so the row addressing is right. **read.** They contain no constant 640 row
  step in the functions listed in section 4. Whether their x-loops use a 640 bound is **not checked.**
- **Status of the striping:** the cause is still open. The likely places are the x-loop bounds of the
  writers above, or a 640-based clip or stride in another routine that draws through the same pointer.
- Debug output is temporary: `THOTD_I2X_DEBUG=1` prints the sync and blit logs in `internal2x.c`.
  Remove it before merging.

## 5e. The screen writer is a sprite blitter (read)

- No constant 640 or 480 appears in the writer ranges (`recomp_0022.c` 22280-22800,
  `recomp_0025.c` 9400-18300). The bounds come from variables, not immediates.
- `sub_005880F0` (`recomp_0025.c` 9347) is a sprite blitter. It reads the pitch from `0xC65380`,
  and computes `pitch - x` (the bytes left in the row) and stores it in `0xC6ACE0`. It adds
  sprite offsets (record fields `+0x18`, `+0x1A`, `+0x1C`) to the pixel base `0xC64CDC`. So the
  pitch is used as the **row width**, and the game's x and y are used directly as pixel positions.
- With a 1280 pitch, that is wrong in two ways: the row width is 1280 instead of 640, and game
  coordinates land on the wrong rows. Both are per-function changes (coordinate scaling and a
  separate row width), not a single constant.
- **Consequence for the plan:** the direct screen writers need patching in the lifted code.
  That work is per function, with the width and the stride held separately, and needs the
  re-lift. The host-only route cannot fix it, because the blitter writes before any hook sees it.
- The debug logs and the grown-surface prototype remain as they were (env-gated).

## 5f. `sub_005880F0` in full (read)

Inputs: the record at `ebx` (fields `+0x12`, `+0x14`, `+0x16`, `+0x18` (x), `+0x1A` (y), `+0x1C`
(source width), `+0x1E` (count), `+0x20`, `+0x24`, `+0x28`, `+0x2C`), the pitch in `0xC65380`, the
pixel base in `0xC64CDC`, and a DDA over source columns with a per-column table at `0xC68698`
(`0xC69C78`/`0xC69C7C` are the fixed-point steps). Output: `base + y·pitch + x` for `count` rows,
each row advanced by `pitch − width`.

- Output placement: `y·pitch` uses game y against a 1280 pitch, and x is game x. **Wrong at 2x.**
- Output per source pixel: one pixel per iteration. **A native 2x needs two.**
- Row advance: `pitch − width` (`0xC6ACE0`). **Needs the 2x row width.**
- The routine is called from `sub_0058824E`-family entries (the neighbouring functions in
  `recomp_0025.c`); these are the same blitter with different inputs. Not yet listed.

**Approach (decided here, not built):** replace the body of each blitter with a call into host C,
as `run_lift.py` already does for the Watcom longjmp (`sub_00579783`). The host routine reads the
same inputs from guest memory (MEM32/MEM8 on the record and the globals), writes 2x output (two
pixels per source pixel, two rows per source row, rows at 1280 pitch), and returns. The lifter
post-processing step (`tools/patch_2x.py`) makes the replacement and checks the function's bytes
before writing it. This keeps the 2x logic in readable C.

## 5g. Which writers run on the title and menu path (run + read)

- `sub_005880F0` (the blitter in 5f) **never runs** in the boot, attract or gameplay traces. It is
  not the title writer. **run.**
- The functions that run on that path and reference the pixel base (`0xC64CDC`) or the pitch
  (`0xC65380`), by trace count: `sub_0058830D` (16,610 entries in the boot run), `sub_0058850D`
  (70,263; no pixel refs, but its neighbour), `sub_005894EC`, `sub_00589E40`, `sub_0058AB88`,
  `sub_0058B5AC`. **run** (counts); **read** (references).
- `sub_005661A0` (8,570 entries) calls a method at `+0x80` on the game's object at `0xDA8980` and
  stores the returned pointer as the pixel base and pitch. It is the game's graphics layer, not
  DirectDraw's Unlock. **read.**
- None of the five writers has a 640 or 480 immediate. Their widths and clip bounds come from
  variables. **read.** The likely source is the mode table entry (`0xDA7EF4`, filled from our
  `EnumDisplayModes`), so the game's own width is 640 while the pitch is 1280. **inferred, not
  checked.** If that is right, the rows are written 640 wide into 1280-wide rows, and that alone
  would produce the partial-row artefacts.
- Two ways to test the inference: (a) log the mode-table entry and the clip globals when the title
  draws; (b) run with the mode table reporting 1280x960 and see which globals change.

## 5h. Check (a): the values the writers read (run, trace build, title)

Logged at each entry of `sub_005661A0`, `sub_0058830D`, `sub_005894EC`, `sub_00589E40`,
`sub_0058AB88`, `sub_0058B5AC` (first three entries each), with `THOTD_WRITERLOG=1` in the trace
build (`src/linux/calltrace.c`, temporary):

- Mode table entry 0 (`0xDA7EF4`, `0xDA7EF8`) = 640, 480. Chosen index `0xDA8984` = 0.
- Current mode (`0xC64A0C`, `0xC64A10`, `0xC64A14`) = 640, 480, 8.
- Pitch (`0xC65380`) = 640 (baseline, no prototype). Pixel base (`0xC64CDC`) changes between frames.
- The clip-like variables the writers read (`0xC69xxx`, `0xC6867C`, `0xC6ACE0`) do **not** hold
  640 or 480. Several are float bit patterns (`0x47800000` = 65536.0, `0x3F800000` = 1.0), so
  these writers look like the game's own polygon or texture code, not a rectangle blitter.
- **Conclusion:** the mode-table hypothesis is **not supported**. The writers' horizontal bounds
  come from somewhere the log does not show (a scene or record structure passed in), or from a
  constant inside the writers' loops that the immediate search did not catch.

## 5i. Check (b): not run as planned

- Setting the mode table to 1280x960 is blocked: the game's `EnumDisplayModes` callback keeps only
  modes up to 1024x768 (`sub_005676D0`), so 1280 cannot enter the table without patching that filter.
- The writers do not read the mode globals (5h), so the experiment would not isolate them anyway.
- Replacement test (next): log the writers' loop bounds, from the compare instructions inside
  `sub_0058830D` and `sub_005894EC`, and the variables those compares read.

## 5j. The writers are the game's own software renderer (run)

- Loop bounds: `sub_005894EC` and `sub_0058830D` compare register values (vertex or span limits)
  against each other, with no constant 640 or 480 and no single clip global. **read.**
- With the host's Direct3D trace on (`HLE_D3DTRACE=1`), the title and attract run made **no
  Direct3D calls at all**. So `win32hle/d3d.c` (the viewport and target work in 5b-5c) is **not on
  this path**. **run** (title and attract only; gameplay not checked this way).
- **Consequence:** the 3D and the 2D are both drawn by the game's own lifted code, straight into
  the DirectDraw surface. A native 2x picture means changing that renderer's pixel output (spans,
  texture mapping, sprites), which is a large rewrite of lifted code, not a viewport change.
- The pragmatic alternatives are presenter-level: scale the game's 640x480 picture with a better
  filter (sharp, an xBRZ-style shader, or CRT), which needs no game change. This is the same
  choice as before, now with the cost of native 2x made clear.

## 6. Open items for step 1

1. Trace the row-step functions' callers (function-pointer table or dispatch).
2. Confirm by run whether `-lowres` reaches the 320x240 `Lock` branch (needs a run with that
   switch, which our host does not pass yet).
3. Name `sub_00582C90` and the `0x00574535` five-argument call.
4. Check whether the row-step functions read the pitch from the surface descriptor or use the
   constant (the decisive question for patching).
