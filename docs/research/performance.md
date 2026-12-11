# Performance: where the game's frame time goes

Evidence labels: **run**, **read**, **inferred**.

## Goal

The game paces itself to 60 frames a second (light scenes measure exactly 60.0 game frames/s, **run**),
and its logic very likely advances one step per frame (arcade port), so removing the cap would make the
game run fast, not smooth. The target is CPU time per frame: a steady 60 with headroom for native N x,
not a frame rate above 60.

## Profile 1 (run, 2026-12-11)

Build: `build/`, Release, `PCRECOMP_GEN_OPT=On` (the generated code optimized). Run: attract mode,
50 s, no input, `SDL_VIDEODRIVER=dummy`, `THOTD_NATIVE=1` (timing only, no re-rendering),
`perf record -F 999` (user space). CPU: i3-1215U (hybrid; samples on both core types).

- Frame pacing: 57-60 game frames/s in these scenes; heavier attract scenes earlier measured 46-48.
- Main thread busy about **61%** of the time (about 30,500 samples of a possible ~50,000), so about
  **10 ms of each 16.7 ms frame** on average; heavy scenes exceed the budget.

| Where | Share of samples | Notes |
|---|---|---|
| `sub_0058AB88` | **43-53%** | the game's perspective-textured span filler (mode `0x8A2`) |
| `sub_005894EC`, `sub_00589E40`, `sub_0058B5AC` | 10-14% together | the other polygon writers |
| `present` (pcrecomp `screen.c`) | 5-7% | 8-bit to 32-bit conversion and scaling |
| SDL3 (one tight loop) | ~15-18% | the dummy driver's software renderer scaling the picture; on a GPU this is a texture upload instead, so partly an artefact of the test (**inferred**) |
| `__vdso_clock_gettime` | ~3% | the frame pacer polling the clock |
| the rest | ~10% | game logic, transforms (`sub_005792B0` 2.5%, `sub_0057CCE0` 1-1.5%, `sub_00419168` 1.5%) |

**The game's software rasterizer is about 60% of the game thread's work, about 6 ms a frame on
average.** Game logic and 3D transforms are small.

## Consequences

1. **Native mode draws every polygon twice**: the game at 1x, then ours at N x. Skipping the original
   writers when native mode is on removes the largest cost outright. Check first: nothing reads the 1x
   frame back (the capture tools can verify); and uncovered pixels need a defined colour, because the
   1x frame would no longer contain the polygons.
2. **At 1x as well**, our rasterizer could replace the game's (97-98% of pixels within one texel, not
   bit-exact), which is a visible but tiny change in texture sampling: an option, not a default.
3. Moving our N x rasterizing to a worker thread (planned) keeps the game thread free.
4. Compiler-level options (`-march`, PGO, LTO, local registers) now matter less: the hot code is one
   routine that is being replaced anyway. Measure again after 1-3.
5. Re-profile on a real display: the SDL share here is the dummy driver's software scaling.

## Changes 1-2 and profile 2 (run, 2026-12-11)

- **Skip mode** (default with `THOTD_NATIVE>=2`; `THOTD_NATIVE_KEEP1X=1` restores the old behaviour):
  the wrapped writers record their polygon and return without running the game's rasterizer
  (`g_esp += 4`, as their own `leave; ret`; they save every register they use and the caller pops the
  argument, **read**). Frames without polygons (movies) show the game's 1x frame; uncovered pixels in a
  polygon frame are black. In native mode pcrecomp's own scaling is set to `nearest` and its bars to
  black (the 1x picture under ours is hidden, and in skip mode it no longer holds the polygons).
- **Worker thread**: at the Flip the polygon list, the palette and a copy of the 1x frame go to a worker,
  which rasterizes with 4 band threads; the picture is uploaded only when a new one is ready.
- Seen on Xvfb (skip mode, 2x): title, desk close-up during a fade, Dr. Curien in the lab, the Chapter 1
  tutorial with the HUD, a tip box and a zombie losing its head to the demo's shots (game logic and hits
  unaffected by the missing 1x rasterizer). Open: "Press SPACE to skip Demo" looked doubled in one frame
  (likely a blink or fade transition; to check).
- Dummy driver, attract mode, 120-frame windows: **57-60 game frames/s** in most windows (was 27-54 with
  the 2x renderer on the game thread); worker rasterize 4-8.6 ms (off the game thread); upload+draw on
  the game thread 0.6-1.5 ms.
- Game thread (perf, `--tid`): busy about 44% (about 7 ms a frame) under the dummy driver, of which game
  logic is only about 12%. The rest is display plumbing: pcrecomp's `present` (8-bit to 32-bit
  conversion of the hidden 1x picture) about 16%, `memcpy` (texture upload) about 15%, and SDL's
  software renderer about 30%, which on a GPU becomes GPU work. Dummy-driver profiles of the attract
  mode vary run to run by more than the effects being measured now: **the next measurement must be on
  the real display** (the `[native]` timing line on stderr).

## Remaining options (not done)

- pcrecomp still converts and uploads the hidden 1x picture each frame (about 16% of the game thread).
  Avoiding it needs a pcrecomp hook (proposal for the maintainer; pcrecomp is not changed here).
- Compiler options for the generated code (`-march`, PGO with the replay harness): game logic is now
  about 1-2 ms a frame, so the gain would be small.
