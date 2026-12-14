# Native 2x: review of the plan, and a revised approach

Review of the native 2x plan (as of its section 3l; the plan itself was removed, see git history before the
removal). Evidence labels as before: **run**, **read**,
**inferred**. Nothing here has been built yet unless it says **run**.

## 1. What the current plan gets right

- **Ground truth first.** Reference frames (R1), the frame comparison (R2) and the deterministic
  harness (3l: 100 of 100 frames identical across runs) are the right foundation. Keep them.
- **The writer set is small.** Seven functions write the screen on the traced paths, and the five
  renderer writers are all called from one dispatcher, `sub_0057CCE0` (3b, 3i). That is a narrow,
  well-defined seam.
- **Honest evidence labels.** Keep that discipline.

## 2. Problems with the current plan

1. **It is a findings journal, not a plan.** Sections 3b-3l are appended after the phases, section 4
   ("Status") sits in the middle and is stale (it still says R2 is planned and Phase A is next). A
   reader cannot tell what the current plan is. Split: plan (short, current) and journal (append-only).

2. **The core design reimplements a 1998 rasterizer twice.** Phase C asks for host C versions of the
   five writers that reproduce the 1x frames *bit-exactly*, then Phase D rewrites each again at 2x.
   Bit-exact reproduction of a fixed-point span rasterizer (rounding, fill rules, perspective or
   affine stepping, colour-table shading) is the most expensive part of the whole project, and it is
   done for output that the original lifted code already produces for free.

3. **The design is hard-wired to 2x.** "Pitch 1280, rows at 2y" bakes the factor into every writer.
   The stated goal is a method for other low-resolution games, and those will want 3x, 4x or the
   window's size. Resolution should be a parameter of one renderer, not of five rewritten routines.

4. **The 2D/HUD search is on the critical path, and it is stalled** (3f-3h). The plan needs every 2D
   writer identified and rewritten. Most 2D art is 1x bitmaps; rewriting its writers at 2x gains
   almost nothing visually (the art is still 1x). The plan pays a large cost for no visible benefit.

5. **The payoff has not been measured.** Native 2x only helps if the 3D vertices reach the writers
   with sub-pixel precision. If the projection snaps vertices to the 640x480 grid before the writers,
   a 2x rasterizer draws the same staircase edges twice as large. Nothing in the plan checks this, and
   it should be the very first check (it can kill the project in an afternoon).

6. **It patches the lifted code when it does not need to.** R3 (a post-lift script that replaces
   function bodies, then a re-lift) is heavy and fragile. Every call to the five writers crosses a
   file boundary (the callers are in `recomp_0024.c` and the dispatch tables; the writers are in
   `recomp_0025.c`, and no writer is called from its own file) (**read**). So the linker can redirect
   them with `-Wl,--wrap=sub_0058830D` etc., exactly as the project already does for
   `SDL_RenderPresent`. No patch script and no re-lift; the lifted files stay untouched.
   (**Not yet tried**: confirm with a one-line wrap that counts calls.)

7. **No timebox or kill criteria.** The plan can run indefinitely. It needs a vertical slice (one
   scene visibly better on screen) early, and explicit go/no-go gates.

## 3. Recommended alternative: capture and re-render (resolution-independent)

The standard way to raise the resolution of a software-rendered game, used by Glide wrappers and by
most PC and console ports, is to intercept the game's **primitives** (screen-space polygons with
their texture and shading) and rasterize them yourself at any resolution. The game's own maths
(transform, lighting, clipping, sorting) is untouched; only the final pixel fill is replaced.

```
game logic -> transform/clip -> sub_0057CCE0 -> writer(record)  --(original)-->  640x480 8-bit frame
                                                 |
                                       __wrap_writer: capture record
                                                 v
                                   display list for this frame
                                                 v
                    our rasterizer at N x (same palette and shade tables) -> 3D layer at N x
```

### 3.1 Keep the original 1x frame, always

The wrapped writer **records the primitive and then calls the original** (`__real_sub_...`). So the
game's own 640x480 frame is still produced, unchanged. This gives:

- the ground truth for every frame, in the same process (no second run needed);
- a fallback: if anything goes wrong, show the 1x frame;
- the 2D, HUD, menus and text for free (see 3.3).

### 3.2 Verify the rasterizer in-process, per primitive

Render the captured list at **1x** with our rasterizer and compare it with the game's 3D output, in the
same frame. A mismatch names the exact primitive (and record) that differs, instead of "frame 412
has 0.3% wrong pixels". The acceptance is "equal except on polygon edges" (a different fill rule is
fine at Nx), not bit-exact, which removes problem 2.

### 3.3 The 2D needs no reverse engineering: the overlay mask

Our 1x re-render of the 3D, with a coverage buffer, is compared with the game's final 1x frame:

- pixel equal to our 3D render, and covered by our 3D: use our **Nx 3D**;
- pixel not covered by our 3D (background art drawn before the 3D): use the game's 1x pixel, scaled;
- pixel covered but different (2D drawn over the 3D: HUD, text, menus, the title logo): use the game's
  1x pixel, scaled.

So the HUD, menus and logos come out exactly as the game drew them (scaled 1x art, which is all the
art is anyway), and the 3D is native Nx. The HUD routine never has to be found (problem 4 goes away).
Edge pixels where our 1x fill rule differs from the game's need a small tolerance (for example,
ignore differences on pixels adjacent to a polygon edge), which 3.2 measures.

Not covered by the mask, to check case by case: effects that read the frame back (transparency through
colour tables, screen flashes, fades done by rewriting pixels rather than the palette). Fades by
palette are fine: the output stays 8-bit and the palette is applied by the presenter.

### 3.4 Output stays 8-bit

Rasterize to an 8-bit Nx buffer with the game's palette indices, using the game's own shade and colour
tables (the record's colour byte at `+0x7` is 0-75, **run**, likely an index into them). The presenter,
palette fades and the frame dumps keep working unchanged. A GPU version can come later; a scalar C
rasterizer at 2x (4x the pixels of a 1998 software renderer) is very likely fast enough on a modern CPU.

### 3.5 Why this generalizes to other games

| Piece | Game-specific? |
|---|---|
| Deterministic harness, frame dumps, frame diff, call trace | no |
| Link-time wrapping of lifted functions | no (needs the writer names) |
| Display-list capture + Nx 8-bit rasterizer (affine/perspective, palette, shade table) | mostly no |
| Overlay-mask compositor (1x frame + Nx 3D) | no |
| Decoding the game's primitive record | **yes**, about a day per game |

## 4. Revised phases (each ends with something on screen or a go/no-go)

**Gate 0 - payoff check (half a day).** Wrap one writer (`--wrap`) and log its records for one frame:
vertex format, and whether x/y carry sub-pixel bits (16.16 or float) or are integers. Also confirm the
wrap catches every call (count vs. the trace). **Kill or reshape** if the vertices are integer pixels
at 640x480: native 2x would then give only doubled edges, and the better move is the projection
constant change (3j) or the presenter route.

**Step 1 - offline spike (one or two days).** Dump one frame's display list (records + texture pages +
palette + tables) to a file. A Python script rasterizes it at 1x and at 2x. Diff the 1x render against
the game's frame; show the 2x render to the maintainer. This answers "is it worth it" with a picture,
before any C is written.

**Step 2 - in-process capture + 1x rasterizer (C).** `__wrap_` the five writers, build the per-frame
list, rasterize at 1x into a shadow buffer, report per-primitive mismatches. Done when mismatches are
edges only, on the replay script's 100 frames.

**Step 3 - Nx + overlay mask + presenter.** Render at N (start with 2), composite with the mask, hand
the Nx 8-bit frame to the presenter (pcrecomp's `hle_dd_frame_hook` can supply the shown pixels; check
the presenter accepts a size different from the surface). Mouse and gun stay in game coordinates.
Done when the replay frames show native 2x 3D with the HUD intact.

**Step 4 - coverage of the game.** Replay scripts for a boss, a chapter end, menus and cut-scenes. Any
writer not yet wrapped shows up as "pixels the game drew that our list does not explain", which the
mask already handles by falling back to 1x (graceful, not broken).

**Step 5 - performance, then Windows.** Measure frame time at 2x and 4x. Port the same host code to
the Windows build (link-time wrap in the MSVC/zig toolchains differs; check there).

## 5. What to drop or park

- Phase C/D as written (bit-exact host rewrites of each writer): replaced by Steps 2-3.
- R3 (post-lift patch script and re-lift): not needed if `--wrap` works (Gate 0 checks it).
- The internal-2x prototype (`src/linux/internal2x.c`, the grown surfaces): the surfaces stay 640x480
  in this design. Remove it, and its debug logging, before any merge.
- The HUD search (3f-3h): not needed; the overlay mask covers the 2D.

## 6. Widescreen (the later goal)

Capture happens after the game clips to its 640-wide screen, so geometry outside the 4:3 view never
reaches the writers. Widescreen therefore still needs the projection/clip change (the 320.0 and 240.0
constants of 3j, or the clip that produces the 4/5-vertex records). Once that is found, the same
capture-and-re-render path draws the wider view, and the overlay mask keeps the 4:3 HUD in the middle
(moving HUD pieces to the edges, as ReWrithe does, is a later refinement).

## 7. Decisions for the maintainer

1. Adopt capture-and-re-render instead of rewriting each writer at 2x?
2. OK to run Gate 0 first, and stop native 2x if the vertices are integer pixels?
3. Target factor: 2x only, or a parameter (2x, 3x, window size) from the start? (Recommended: parameter.)

## 8. Gate 0 result (run, 2026-12-11): PASS

Method: the five writers wrapped at link time (`src/linux/capture.c`, `-Wl,--wrap=sub_...` in
CMakeLists.txt); `THOTD_CAPLOG=1` reads each record before the original code runs. Gameplay reached
on Xvfb (Chapter 1, a zombie, the HUD and a tutorial box on screen).

- **The link-time wrap works.** Every call reaches the wrapper, the lifted files are untouched, no
  re-lift. With the deterministic replay, logging on and off gave identical frames (100 of 100).
- **Record layout** (per vertex `i`, `n` = vertex count at `+0x18`, 3 to 5): x float at `+0x2C+4i`,
  y float at `+0x4C+4i`, a value of 1.0 at `+0x6C+4i` (likely 1/z or w), u float at `+0x8C+4i`,
  v float at `+0xAC+4i`. The writer rounds y to whole rows itself (`frndint`), so the precision is
  thrown away only at fill time.
- **Sub-pixel precision** (one gameplay run, real clock):

| Writer | Calls | Vertices | y fractional | x fractional | Kind |
|---|---|---|---|---|---|
| `sub_0058AB88` | 26,945 | 107,223 | 96% | 94% | 3D |
| `sub_0058B5AC` | 4,676 | 18,701 | 95% | 100% | 3D |
| `sub_0058830D` | 624 | 2,808 | 67% | 44% | 3D (smaller polygons, more on whole pixels) |
| `sub_005894EC` | 2,874 | 11,496 | 0% | 0% | 2D, screen-aligned |
| `sub_00589E40` | 124,881 | 499,524 | 0% | 0% | 2D, screen-aligned (backgrounds, HUD, text likely) |

- **Conclusion:** the 3D reaches the rasterizer with sub-pixel x and y, so a 2x (or Nx) re-render gives
  real detail on polygon edges. The 2D writers draw on whole pixels, as expected for 1x art, which
  fits the overlay-mask plan: leave them to the game's 1x frame.
- Bonus: this splits the writers into 3D and 2D without finding the HUD routine by name.

### Problems found while running Gate 0

- **Harness liveness bug.** With `THOTD_REPLAY`, the virtual clock only moves when a frame is shown. The
  "1998.12.18" prologue waits on the clock between frames, so it ran at about 4 frames a second. Fix:
  also advance the clock when the game sleeps or polls time on the main thread (to be designed so it
  stays deterministic).
- **Relative replay paths fail**: the host changes into the game folder before reading the script.
  Use absolute paths (or resolve the path before the chdir).
- **Test runs must force Xvfb**: after a reboot Xvfb was gone and SDL fell back to the maintainer's
  Wayland session. Always run with `env -u WAYLAND_DISPLAY SDL_VIDEODRIVER=x11 DISPLAY=:99`.

### Next: Step 1 (offline spike)

Dump one gameplay frame's 3D records (with texture page, palette and shade-table pointers), render
them in Python at 1x and 2x, diff the 1x render against the game's frame, and show the 2x picture.
Still to decode: which record fields select the texture page and the shade (the byte at `+0x7`, the
dword at `+0x8`, `+0xC`).

## 9. Step 1 result: offline spike (run, 2026-12-11)

Tools: `src/linux/capture.c` (`THOTD_CAPDIR=<dir>`, then `kill -USR1`: the next frame's writer calls,
each with its record as received and the exact pixels it changed; texture pages; palette; the shown
frame) and `tools/cap_render.py` (standard-library Python rasterizer, `--compare`, `--scale N`).
Captures and pictures stay in `/tmp` (they contain game art; never committed).

### Decoded (run, measured against the game's own pixels, one gameplay frame, about 640 polygons)

- Texture: page index at `+0x14`; page = `[0x12E27D4] + (page << 16)`, 256x256 8-bit; texel =
  `page[(v & 255) * 256 + (u & 255)]`. The main span loop writes texels straight to the screen,
  two per step, with a perspective divide every 16 pixels (read).
- The **records are edited in place** by the writers (y rounded, u/v rescaled), so they must be
  copied before the call. The Gate 0 table above read them before the call and stands, except
  the 2D label: in gameplay `sub_005894EC` and `sub_00589E40` also draw depth-sorted 3D polygons.
  The five writers are polygon types chosen by the mode bits at `+0x08` (`0x62`, `0xA2`, `0x4A2`,
  `0x8A2`, `0xCA2`), not 2D versus 3D.

| Writer | Mode | Pixels | Coverage IoU | Model | Colour match |
|---|---|---|---|---|---|
| `sub_0058AB88` | `0x8A2` | 563k | 0.95 | perspective: interpolate u/z, v/z, 1/z (`+0x8C`, `+0xAC`, `q`=z at `+0x6C`) | 72% |
| `sub_005894EC` | `0xA2` | 59k | 0.85 | affine, u/v in texels | 77% |
| `sub_00589E40` | `0x4A2` | 2k | 0.66 | affine | 49% |
| `sub_0058B5AC` | `0xCA2` | 1.4k | 0.57 | perspective | 51% |
| `sub_0058830D` | `0x62` | 178 | 0.77 | **none fits** (likely flat colour or a shade table; the blood specks) | ~0% |

The remaining colour mismatch is expected to be texel rounding, the 16-pixel subdivision and the
fill rule (top-left versus centre sampling); not yet tuned.

### The picture (seen)

A cut-scene frame (Rogan, a zombie, the corridor) rendered at 2x from the captured records, with the
game's own pixels wherever the final frame does not match the last writer value (the overlay mask;
100% of pixels were 3D in this frame, no HUD). Compared with the game's 640x480 frame scaled 2x:
sharper polygon edges and **visibly more texture detail** (the face gains an eye and shading, the gun
and hand gain shape), because at 1x the game skips texels on small polygons. Defect: the
`sub_0058830D` primitives (blood specks) come out wrong.

### Next

- Tune the fill rule and texel rounding until each writer's 1x colour match is near 100%.
- Decode `sub_0058830D` (and the `+0x07` byte, `+0x0C` and `+0x10`: likely colour, sort key and
  cull/transparency flags).
- Capture a frame with the HUD to test the overlay mask.
- Then Step 2: the same rasterizer in C, in-process, rendering every frame at N x.

## 10. Step 1 tuning and Step 2 (live, in C): done on Linux (run, 2026-12-11)

### The model, finished (run, against the game's own pixels)

- Mode bits at `+0x08`: `0x80` textured (else flat colour `+0x07`), `0x800` perspective (u/z, v/z and
  z at `+0x8C`, `+0xAC`, `+0x6C`; interpolate 1/z), `0x400` texel 0 transparent. The five writers are
  `0x62`, `0xA2`, `0x4A2`, `0x8A2`, `0xCA2`.
- At 1x, against each polygon's exact pixels: flat 100% exact; textured writers 92-98% of pixels within
  one texel (main writer 70.6% exact, 97.9% within one texel). The rest is sub-texel rounding from the
  game's 16-pixel perspective steps and fixed point; not chased (invisible at N x).
- Coverage rule: y rounded, spans sampled at row centres, ends rounded (IoU 0.958 on the main writer;
  the figure undercounts, because pixels rewritten with the same value do not show as changed).
- **All on-screen content seen so far goes through the five writers**, including the title logo, the
  SEGA mark, "Press SPACE to skip Demo" and the 2D art: the game draws 2D as screen-aligned polygons.
  The overlay mask is therefore a fallback (uncovered pixels keep the game's own pixel), not a 2D path.

### Live renderer: `src/linux/nxrender.c`, `THOTD_NATIVE=<2..4>`

- Each writer call (link-time wrap, `capture.c`) copies its polygon, then the original runs: the game's
  640x480 frame is still made. At the game's Flip (`hle_dd_flip_hook`) the frame's list is complete;
  at the presenter's frame hook it is rasterized at N x with the game's palette (fades work, they are
  palette changes) and drawn over the game's picture in the same 4:3 rectangle, just before
  `SDL_RenderPresent` (overlay.c's wrap, so the F10 overlay stays on top). No pcrecomp change, no
  re-lift; mouse and gun stay in 640x480 game coordinates.
- Seen on Xvfb: the title (mansion, bridge, logo), the attract demo (Rogan, a zombie, the corridor) at
  2x, no band seams, text and fades right.
- Cost (i3-1215U, 4 threads, rasterize + compose, 120-frame averages): **2x 2.3-4.9 ms**, 3x 5.2-9.1 ms
  a frame. Steps that got there: per-pixel `floorf` replaced (a library call at the default x86-64
  target), perspective divided every 8 pixels (the original: every 16), rows split across threads.
- FPS on Xvfb is limited by its software OpenGL (11-15 FPS with or without native rendering); not a
  measure of the game. Needs a run on the maintainer's real display.

### Not done / known limits

- Not run on a real display or with audio; the Windows build has none of this (same approach applies:
  the wraps would need the MSVC/zig link equivalents).
- The window still opens at 1280x960; at 3x or 4x the picture is scaled down to the window unless it is
  fullscreen (F11). F12's integer mode is not followed by the native picture (it always fits 4:3).
- Movies (Bink) and anything not drawn by the five writers fall back to the game's 1x pixels: correct,
  not upscaled.
- Debug code to remove before merging: `internal2x.c` (the striped prototype), `THOTD_I2X_DEBUG`,
  the writer log in `calltrace.c`, the 120-frame timing line (or keep it behind a variable).
- Harness: the virtual clock's slow prologue (section 8) is still open.
