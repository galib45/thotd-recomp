# Resolution support: plan and status

Status: **Phase 1 (investigation) done for the mode path and the surface size. Layout
constants partly done (see "Phase 1 results"). No game or launcher code changed for this topic.**

## Goal

1. Support modern PC resolutions, in 4:3 and 16:9 (16:10 optional).
2. Do not offer the original low modes (320x240, 640x480) as display choices.
3. Widescreen without stretching and without pillarboxing: the picture is wider,
   not scaled, and the HUD and menus stay anchored to the edges.

Open question for the user: does "do not support these low res" mean the window and
fullscreen output only, or also the game's internal rendering? The plan assumes the
output only at first; internal rendering may stay 640x480 for 4:3.
**The findings below make this question more important: see "Consequence for goal 2".**

## Phase 1 results (read-only)

Evidence labels: **run** = observed by running the game; **read** = read in the lifted
code (`src/recomp/gen/`) or pcrecomp; **inferred** = follows from reading, not run.

### 1. How the game sets and chooses a mode

All addresses are the original exe's (`work/thotd_nocd.exe`), as the lifter writes them.

| Step | Address | Function | What it does | Evidence |
|---|---|---|---|---|
| Enumerate modes | `0x0056784A` | the function containing `0x00567833` (after `sub_00567300`, not named), `call [ebx+0x20]` | `IDirectDraw::EnumDisplayModes`, callback `0x005676D0` | read |
| Fill mode table | `0x005676D0` | `sub_005676D0` (the callback) | Keeps a mode only if **bpp == 8**, **width <= 0x400 (1024)** and **height <= 0x300 (768)** (unsigned `ja` tests). Writes 16-byte entries at `0xDA7EF4` (`+0` width, `+4` height). Count in `0xDA8970`, at most 33 entries | read |
| Pick a mode | `0x005663D0` | `sub_005663D0` | Looks for the table entry closest to the requested area (`abs(w*h - entry.w*entry.h)`), and sets the chosen index in `0xDA8984` | read (the compare-and-keep loop is read; the exact tie rule is inferred) |
| Request source | `0x00566047` | `sub_00565E90` | Passes the requested w/h/bpp from globals `0xC64A00/04/08` (and `0xC64A2C/30/34`) | read |
| Where the requests come from | `0x00574405`-`0x0057445D` | `sub_005743A0` | Copies w/h from a struct at `ebx+0xC` / `ebx+0x8` (`ebx` is the argument). That struct comes through the dispatch table (`recomp_dispatch.c`); **not yet traced to its data** | read |
| Cooperative level | `0x005665BD` | `sub_005663D0` | `SetCooperativeLevel(hwnd, 0x53)`, vtable `+0x50` | read |
| **Set mode** | `0x005665F6` | `sub_005663D0` | `SetDisplayMode(w, h, bpp)`, vtable `+0x54`. The args come from `0xC64A0C`, `0xC64A10`, `0xC64A14`, which are the chosen table entry | read |
| Windowed path | `0x0056650E`-`0x00566539` | `sub_005663D0` | Reads the desktop's bpp and planes with `GetDC` and `GetDeviceCaps` (indexes 12, 14), used instead of the table. Not traced further | read |

The only `SetDisplayMode` call site found is `0x005665F6`. A search for other
`call [reg+0x54]` sites found one more, at `0x00574535`, with five arguments on
a different object. It is not checked.

**Run result:** `SetDisplayMode(640x480x8)` is the only mode call in a 25-second headless
run that reached the attract mode, followed by `CreateSurface 640x480 8 bpp`. (Run with
`SDL_VIDEODRIVER=dummy`, so no window was shown on the desktop.)

### 2. Is 320x240 ever used?

**Not in the default path.** Evidence:

- The run requested 640x480 only.
- `SetDisplayMode` takes its size from the table entry the nearest-area search chose.
  A 640x480 request matches the 640x480 entry exactly, so 320x240 is not chosen for it.
- But the table is filled from `EnumDisplayModes`, and the two backends differ:

  **Windows (`src/windows/ddraw_window.c`, `dd_EnumDisplayModes`, line ~477):** lists
  8/16/32-bit modes of `320x200`, `320x240`, `512x384`, `640x400`, `640x480`, `800x600`,
  `1024x768`. All the 8-bit ones pass the game's filter (<= 1024x768). **So on Windows,
  `320x240x8` (and `320x200`, `512x384`, `640x400`) enter the game's mode table.** The
  game does not pick them for its normal 640x480 request, but they are in its list.
  **read; the Windows build has never been run.**

  **Linux (pcrecomp `win32hle/ddraw.c`, `hle_dd_modes`, `g_modes` starting at 640x480):**
  no 320x240 is listed. After the game's filter, the 8-bit modes are **640x480, 800x600,
  1024x768** (plus the desktop size if it is <= 1024x768). **inferred from reading the
  list; the table itself was not dumped at run time.**

### 3. Presenter and window size (Linux)

- pcrecomp's `screen.c` sizes its picture from the **game's primary surface**
  (`g_src_w/h`, set on each present). The surface is 640x480 for this game.
- The window opens at **1280x960** (`hle_screen_open`, `SDL_CreateWindow`), which is 2x.
  The picture is then scaled into the window (`g_dst`), in the scaling modes that F12
  cycles (sharp, smooth, crt, nearest, integer).
- Mouse mapping uses the same surface size: `to_game()` and `warp()` use `g_src_w/h` and
  `g_dst`. So a larger window needs **no change to the mouse code**.
- `hle_set_screen_size` (`user32.c`) moves top-level windows to fill a new display mode.
- **So changing only the output size on Linux is a pcrecomp-free change in our code:** the
  window size, and F11 fullscreen. The game's 640x480 surface can stay as it is.

### 4. Layout constants (partial)

- **Row stride is hard-wired to 640 bytes.** In many functions, after a per-row loop the
  game steps a pixel pointer with `add reg, 0x280` (640). Examples: `sub_005824D7`,
  `sub_005824E3`, `sub_005824EA`, `sub_0058251A`, `sub_00582611`, `sub_005828D3`,
  `sub_005828DF`, `sub_005828E9`, `sub_005828EE`, `sub_00582903` (`recomp_0024.c`, around
  `0x005825EF` and `0x00582A2F`), and `sub_00562076`, `sub_00562187`, `sub_00562192`,
  `sub_00562209` (`recomp_0022.c`). **Any widening of the surface breaks these first.**
  **read.** A full list of the 640-pixel uses is in the grep notes below.
- `0x00582C90` (`sub_00582C90`) takes `0x280` and `0x1E0` (640 and 480) into a rectangle
  calculation (`0x00582E5B`-`0x00582E82`). Its role is not yet named. **read.**
- `push 0x140 / 0x64 / 0x10` at `0x0041B5FC` (`sub_0041B584`) is a control's width, not
  a screen size. **read.**
- **3D:** pcrecomp's `gpu3d` (`third_party/pcrecomp/runtime/gpu3d/`) has `gpu3d_view(w, h,
  wide)`, with a "Hor+" option for a wider 3D view. Our tree does not call it (`grep` of
  `src/` finds no `gpu3d` use). Whether this game's 3D goes through it is **not checked**.
- Mouse and light gun on Windows (`src/windows/gamebios.c`, lines ~25-41) map the cursor
  to 640x480 by the client size (`p.x * 640 / cw`). It needs the surface size, not a fixed
  640, if the surface changes. **read.**

### Grep notes (immediates, counts of matches only)

Counts from `src/recomp/gen/` (instruction lines with the hex immediate, `grep`): `0x280`
(640) 59, mostly in `recomp_0024.c` (39) and `recomp_0001.c` (10); `0x1E0` (480) 18; `0x140`
(320) 40, spread across many files; `0xF0` (240) 64 or more, spread across many files
(the `grep` output was cut off at 12 files). Most are not screen sizes. Only the ones
above were read.

### 5. The 3D renderer and the ReWrithe reference

- The game's Direct3D 6 calls (the exe has `D3DDRIVERSELECT` and the "does not support
  rendering at this bit depth" string) run through **`win32hle/d3d.c`**, a software
  rasteriser that draws into the 640x480 DirectDraw surface. The viewport and projection
  are the game's own (`d3d.c:637`, default 640x480). **read.**
- pcrecomp's `gpu3d` (D3D11, with the Hor+ option `gpu3d_view(w, h, wide)` and `d3d6.c`)
  is **not linked** in our build: `CMakeLists.txt` has no `pcrecomp_gpu3d`, and
  `grep` finds no call from `src/`. Enabling it would be a build change; the D3D6 shim
  that feeds it is in pcrecomp (`g_d3d6.wide` is `extern`, so the host could set it).
  **read; not tried.**
- **ReWrithe** ([TawhidI-602/The-House-of-the-Dead-ReWrithe](https://github.com/TawhidI-602/The-House-of-the-Dead-ReWrithe),
  read from a shallow clone in `/tmp/rewrithe_ref`, not copied into this tree). It is a C++
  rewrite with its own renderer, so it is not a direct model for the lifted code. What it does:
  - **Does not upscale an internal buffer.** The picture is drawn at the window's size
    (`src/util/resolution.h`: "The picture is drawn at the window's size as before (render
    scale / internal resolution unchanged)").
  - **Widescreen is hor+**: the vertical view stays, the horizontal view widens, and the 3D
    fills the window (`docs/teaser_status/display.md`, section 3).
  - **The 2D is one 4:3 picture, centred.** Only the per-player HUD sprites move to the left and
    right edges, by their distance from the original screen's edge (`display2.md`, section 1).
    Centred text is not split, so corners are not anchored everywhere.
  - Off-screen gun tests use the game area, not the window (`display.md`, section 4).

  The lesson for us: widen the 3D view and keep the 2D as one 4:3 picture, with only the HUD
  pieces moved. Our lifted 2D routines assume 640-byte rows (section 4), so the HUD move
  needs the lifter's patch list, as Phase 3 says.

### 6. Internal 2x (branch `feature/internal-2x`): status

Approved: re-lift, target 1280x960. Dropped: "scale only the blitter" (same picture as
the 2x presenter, so no gain).

- **The lifter has no patch step.** `run_lift.py` writes `src/recomp/gen/` directly
  (gitignored), so any change to the lifted code has to be a reproducible post-lift step
  kept in the repo (for example `tools/`), run after each lift.
- **A re-lift rewrites `work/` and `src/recomp/gen/`.** Back both up before running it.
- **Inventory (not finished):** a grep count of the constants is not reliable. The hex
  appears in each instruction's comment as well as in the code, and bare addresses such as
  `0x1E00BF6D` match `0x1E0`. A per-instruction inventory needs a classifier that skips
  comments and addresses. Function-level hits so far: `0x280` in about 34 functions (the
  row-step list in section 4), `0x1E0` in about 13 (mostly `mov reg, 0x1e0` in
  `sub_00418434`, `sub_00418550`, `sub_0041F70B`, `sub_00422318`, `sub_00422B90`), and
  `0x140`/`0xF0` mostly in tables and control sizes (not screen sizes so far).
- **Not inventoried yet:** the 3D viewport and projection values (the game's own, sent to
  `win32hle/d3d.c`), and the mouse and light-gun mapping constants.
- **Nothing in the code has changed on this branch.** No patch, no re-lift, no build.

## Consequence for goal 2

Goal 2 says not to offer 320x240 and 640x480 as display choices. The findings show:

- **The game's own mode is 640x480x8.** It asks for it, and the surface is 640x480. If
  640x480 is removed from the game's mode list, the nearest match becomes **800x600** or
  **1024x768** (both are in the Linux list). The game's surface would change size, and
  the 640-pixel code above would break. So 640x480 must stay **inside** the game.
- Goal 2 can only apply to the **user's choices**: the window size, F11 fullscreen, and any
  picker we add. It can't apply to the game's internal `EnumDisplayModes` list without
  changing what the game renders.
- On Windows, our enumeration offers `320x240` and `320x200` to the game. Removing them
  from the list is safe (the game asks for 640x480), and it keeps the game's list clean.
  That is a separate choice from the user's display options.

## What we know so far (kept from the earlier draft)

- The game asks DirectDraw for 640x480 8-bit (run, see section 1).
- The game draws its 3D scene and HUD itself, into that surface. The aspect ratio is
  set by constants in the game's code, not by the window.
- Linux: pcrecomp's screen layer sizes the SDL window. Our code can resize it with
  `SDL_SetWindowSize` on `hle_screen_sdl_window()` without changing pcrecomp.
  `hle_screen_fullscreen` and `hle_screen_settings` already exist.
- Windows: our presenter (`src/windows/ddraw_window.c`) sizes the window to the largest
  whole multiple of 640x480 that fits, and scales the picture to the client area with 4:3
  bars. Fullscreen (F11) is borderless. The exclusive `--fullscreen` path is not checked.
- pcrecomp's `ddraw.c` keeps the mode list (`g_modes`, from 640x480 up to 3840x2160). That
  list is pcrecomp's, not ours. The game's filter cuts it to the 1024x768-and-under modes.

## Plan

### Phase 1: investigation (read-only): done, except the items listed as open

Open items:
- Trace the dispatch struct at `sub_005743A0` to its data (the game's requested default).
- Name `sub_00582C90` (the 640x480 rectangle).
- Check the Linux mode table at run time (dump `hle_dd_modes` output or the game's table).
- Check whether the 3D goes through `gpu3d`.
- The HUD, menu and cut-scene anchors (Phase 4).
- The `0x00574535` call site (five arguments) and the windowed path at `0x0056650E`.

### Phase 2: modern 4:3 output (no game-code change)

- Offer 4:3 sizes: 1024x768, 1280x960, 1600x1200, 1920x1440, and the fullscreen size of
  the monitor. Only **1280x960 (2x)** and **1920x1440 (3x)** are whole multiples of
  640x480. 1024x768 is 1.6x and 1600x1200 is 2.5x, so they need a non-integer scale or
  bars. Decide which sizes count as "integer" before offering them under that name.
- Hide 320x240 and 640x480 from the display choices (see "Consequence for goal 2").
- Linux: `SDL_SetWindowSize` and fullscreen through our key layer.
- Windows: the presenter's first placement and the F11 path. Also decide whether to remove
  `320x200`, `320x240`, `512x384` and `640x400` from `dd_EnumDisplayModes`.
- Check mouse and light-gun mapping at the new sizes.

### Phase 3: widescreen

- Make the game's surface wider (for example 854x480 for 16:9), instead of stretching.
  The 640-pixel stride (`0x280`) in the functions listed in section 4 must change first.
- Patch the code that assumes 640 pixels per row, the projection and viewport, and the
  screen centre. Patches go in the lifter's patch list (see `run_lift.py`, which already
  patches the setjmp/longjmp pair). This needs a re-lift.
- Check every place the game uses a fixed screen size, including buffers.
- Also check whether pcrecomp's `gpu3d_view` Hor+ path can give the 3D a wider view
  without changing the game's 2D.

### Phase 4: HUD, menus, and cut-scenes

- Anchor the HUD and menus to the left and right edges.
- Cut-scenes or movies made for 4:3 may still need framing. Decide with the user.

### Phase 5: verification

- Screenshots and pixel checks on Linux, and a Windows test on the user's machine.
- Record results in this file, marked as run or only compiled, as in AGENTS.md.

## Risks

- The lifted code is generated. Every change to it goes through the patch list and a
  re-lift. Mistakes show up only at run time.
- A wider surface changes row strides. The 640-byte step (`0x280`) in the functions
  above breaks silently.
- Mouse aim and light-gun calibration depend on the screen size.
- The Windows build has never been run, so phase 2 there is compile-checked only.
- The Windows enumeration (`dd_EnumDisplayModes`) feeds the game's table. Changing it
  changes the game's list, not only ours.

## Decisions needed from the user

1. Output only, or internal rendering too? (See "Consequence for goal 2": the game's own
   640x480 has to stay internally, so this is now the core question.)
2. Widescreen: 16:9 only, or 16:10 too?
3. Is a re-lift and patches to the game's code acceptable for phase 3?
4. Cut-scenes: frame them for 16:9, or keep 4:3 with bars?
5. Phase 2 choices: should the Windows enumeration drop the 320-wide and 400-high modes
   (it is compile-checked only), and should the Linux window open at a size other than
   1280x960?

## Next step

Phase 2 is ready to start on Linux, with the output-only change (window size and F11),
which needs no game-code change. Waiting for the answers to decisions 1 and 5 before
touching the Windows enumeration or the internal size. The open items in Phase 1 can go on
in parallel. Run record: one 25-second headless run with `SDL_VIDEODRIVER=dummy` (see
section 1). Not run: the Windows build, the menus, a full game session.
