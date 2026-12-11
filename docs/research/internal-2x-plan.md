# Internal 2x: detailed plan and what-ifs

Branch `feature/internal-2x`. Goal: the game's picture is rendered at 1280x960 (4:3, 2x the
game's 640x480), not 640x480 scaled up. Widescreen comes later (its own branch or a follow-up).
Status: **planning. No code changed.** Evidence labels as in `resolution-plan.md`: **run**,
**read**, **inferred**.

## 0. What is known (read)

| Fact | Evidence |
|---|---|
| The game sets 640x480x8 from a table it fills from EnumDisplayModes. | read: `sub_005676D0`, `sub_005663D0`; run: one `SetDisplayMode(640x480x8)` |
| The 2D goes through DirectDraw blits far more than through raw pixel pointers. | read, approximate: `Blt`-slot calls 30, `BltFast` 12, `Flip` 10, `Lock` 4 (matched by vtable offset; not traced to the surface yet) |
| Some lifted routines copy rows with a hard-coded 640-byte step (`add reg, 0x280`). | read: about 34 functions, list in `resolution-plan.md` section 4 |
| The 3D is drawn by pcrecomp's software rasteriser `win32hle/d3d.c` into the surface, with the game's viewport (default 640x480). | read |
| pcrecomp's presenter sizes its picture from the primary surface (`g_src_w/h`) and maps mouse and gun input through it. | read: `screen.c` `to_game()` |
| The lifter writes `src/recomp/gen/` directly and has no patch step. | read: `run_lift.py` |

## 1. The core design question

"Upscale the buffer" can mean three different things. Only one of them gives more detail.

| Model | What the game draws | What the screen gets | Gain over option 1 (presenter 2x) | Lifted-code work |
|---|---|---|---|---|
| **P. Presenter** (already possible) | 640x480 | 2x scaled by the presenter | none | none |
| **H. Hybrid** | 2D at 640x480 (blitted 2x), 3D at 1280x960 | 2D nearest-expanded and 3D native, composited | 3D edges only | 3D target and viewport in the host; the 2D stays as it is |
| **F. Full** | 1280x960 everywhere, the game told 1280x960 | native 2x | 2D (text, HUD, 3D) | the row steps, the Lock users, and the 640 coordinates in the game logic that draw |

Pixel art does not gain from F or H: the sprites are 1x art, so a 2x draw of them is the 1x
art expanded. The gain is in the 3D (triangle edges) and in text or lines drawn at 2x.

**Recommendation:** start with H if the 3D edges are the goal, F if the whole picture must be
native 2x. Decide after step 1 below, which tells us how much work F really is.

## 2. Steps (for model F, with H as the cheaper fallback)

### Step 1: trace the 2D data flow (read only)

For each lifted function with a 640 constant, find where it writes pixels:
- into a surface pointer from `Lock` (4 sites, see above),
- into an offscreen 640-wide buffer that is later blitted,
- or into a host buffer through a `Blt` argument.

Output: a table, function by function, of the destination and the step. This decides whether
F needs a re-lift of many routines or only a handful.
**Done when:** every function in section 4 of `resolution-plan.md` has a destination and a
step recorded in `docs/research/internal-2x-inventory.md`.

### Step 2: host surfaces at 2x (no re-lift yet)

- Decide what the game is told: a 640x480 `GetDisplayMode` with 1280x960 memory is
  inconsistent (the game's pitch and row maths would disagree). So F means the game is told
  1280x960 and every surface it creates is 2x. Our shim overrides the mode and
  `CreateSurface` in `src/linux/` and `src/common/`, through the shim registration order (our
  shims before pcrecomp's), not by editing pcrecomp.
- Blits (`Blt`, `BltFast`) get their rectangles and sources scaled 2x, with nearest expansion.
  This is a host shim on the COM vtable, as the Windows presenter does for `SetDisplayMode`.

**Test (run):** a menu frame. With the 2x host surfaces but still 1x art, the picture must be
exactly the 1x frame expanded 2x nearest. Use `hle_screen_frame_hook` to hash both. Any
difference is a bug in the blit scaling, not a change in art.

### Step 3: lifter patches for the direct writers

For each row-step function from step 1 that writes directly into a 2x surface:
- change the 640-byte row step to the surface's pitch (1280), read from the surface
  descriptor, not a constant;
- where a routine writes one pixel per loop iteration, expand to 2x2 blocks (this is the
  expensive case; see what-if A).

Patches go in a post-lift script in `tools/` (for example `tools/patch_2x.py`) that is run
after every lift, so the generated code is reproducible. The script must refuse to run on
code it did not expect (a check that the lifted function bytes or text match before patching).

**Re-lift (approved):** back up `work/` and `src/recomp/gen/` first, then run `run_lift.py`
and `patch_2x.py`. The lifter's own checks (Watcom setjmp hooks) must still pass.

### Step 4: 3D at 2x

- The d3d target and viewport at 2x: scale the game's viewport (`d3d.c:637`) and the projected
  vertex positions in our shim, or set the target size from the primary, so the rasteriser draws
  at 1280x960.
- Under H: the 3D target is 2x and the 2D is composited over it at 2x (blit with nearest).

**Test (run):** a 3D frame. Compare with the 1x frame expanded 2x: the difference must be only
along triangle edges (the native edges are sharper), not in flat fills or in the 2D.

### Step 5: input and presentation

- Mouse and light gun: the game's coordinates stay 640x480 (its logic is unchanged), so the
  host divides the window position by the scale before calling `hle_input_mouse`. If
  `to_game()` keeps using the surface size, it would hand the game 1280-based coordinates:
  this must be checked (see what-if F).
- Presenter: with a 1280x960 picture in a 1280x960 window, the presenter's scaling is 1:1.
  The `nearest` mode gives the exact picture; `sharp` and `smooth` change it.

### Step 6: verification and records

- Menu and attract frames: exact match of the 2x hash (step 2 test).
- 3D frames: only edge differences (step 4 test).
- Gun and mouse: fire at targets at the corners of the picture (an `--input-test` run exists
  in ReWrithe's approach; ours: the existing input test in `src/`, to be checked).
- Mark every result as run, compiled or not run, in this document.

## 3. What-ifs

**A. A routine writes one pixel per iteration.** Expanding it to 2x2 means changing the inner
loop, not only the row step. This is the expensive case, and it is what decides whether F is
feasible. If there are many such routines, prefer H for those parts (leave them at 1x and
upscale their output) and do the 3D at 2x.

**B. The game's logic uses 640 coordinates for drawing.** Sprite positions, clip rectangles
and HUD positions are probably game-space numbers. Under F they must be doubled at draw time
(in the blitter, step 2) and not in the logic. If some are used in the logic too (for example a
hit test or a clip used to decide what to draw), changing them would change the gameplay. Keep
the logic in 640 space and only double at the draw. Checking this is part of step 1.

**C. Performance.** The software 3D rasteriser (`d3d.c`) fills 4x the pixels. The game already
ran slowly on a Surface Pro 7 (a friend's report, in ReWrithe's notes, not ours). If 1280x960 is
too slow, the fallback is H (3D at 2x only where it matters) or a lower target such as 960x720.
Measure before deciding: frame time at 640x480 and at 1280x960 on the same machine.

**D. The game's art has a fixed 640 layout (menus, the mansion picture).** If an image is
stored at 640 and only drawn at 1280, it is upscaled. Expected, not a bug, but it means the menu
can look like the 1x one expanded. That is still better than the presenter only if the text and
lines are drawn at 2x, which needs F.

**E. The re-lift changes more than we intend.** The lifter is deterministic from the exe, but
any change to the lifter inputs (seeds, the pcrecomp commit) changes the output. Check the
diff of `src/recomp/gen/` against the backup after the lift: only the 2x patch sites should differ.
If other functions changed, stop and find out why.

**F. Mouse and light gun break.** If `to_game()` uses the surface size (1280) while the game
expects 640 coordinates, aim is scaled wrong by 2x: targets are hit in the wrong place. This is
the most likely silent bug, and the test in step 5 must catch it.

**G. The Windows build cannot be run here.** Everything Windows-side (the presenter and the
Windows enumeration) is compile-checked only, and the same 2x work has to be repeated there.
Plan: a Linux-first implementation, then the Windows presenter mirror, with the Windows side marked
"not run".

**H. What if the game can't be told 1280x960?** The mode table is filled from `EnumDisplayModes`
with a filter (8-bit, up to 1024x768, `sub_005676D0`). 1280x960 is not in it. The shim must
override the mode the game asks for and the table, both in our layer. If the game's own code checks
the table count or index (`0xDA8970`, `0xDA8984`), the shim must keep those consistent. This is a
host change, not a lifter change.

**I. What if the change is not worth it?** The 2x re-render's main gain is the 3D edges and text.
If step 1 shows most 2D is blits and 3D is the only real gain, model H is most of the benefit for
a fraction of the work. Tell me the result of step 1 and I will recommend F or H.

## 4. Decisions needed

1. After step 1: F (full native 2x) or H (3D at 2x, 2D blitted 2x)?
2. Target: 1280x960 (2x) only, or also 1024x768 (1.6x, bars)?
3. If performance is poor at 1280x960: accept 960x720, or keep 640x480 and the presenter?

## 5. Run record

Nothing run yet on this branch. Each step's result goes here with "run", "compiled" or "not run".
