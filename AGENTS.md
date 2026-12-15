# AGENTS.md

Guidance for AI coding agents working in this repository. Read it before changing anything.

## What this project is

A static recompilation of *The House of the Dead* (SEGA, 1998, Win32, Watcom C). The
game's x86 code is lifted to C ahead of time and compiled into a native program.
Linux is the main target. The Windows build has run on the maintainer's Windows 11
machine (windowed, native N x on). The game binary and its data are never in the repository.

Parts:
- **Lifter** (Python, `scripts/lifter/`: `run_lift.py`, `scan_missing.py`, `seeds.py`, and
  `exe_tools.py` and `patch_nocd.py`), which
  reads `work/thotd_nocd.exe` and writes `src/recomp/gen/` (about 877k lines, generated,
  gitignored, never committed).
- **Runtime/host**: `src/linux/` (win32hle, SDL2), `src/windows/` (native32, DirectDraw
  presenter, input, GDI text), `src/common/` (the logic both hosts share: `hotkeys.c`, the native
  renderer `nxcore.c`, the writers' capture `capcore.c`, the overlay and panel drawing `ovdraw.c`,
  the replay harness `replaycore.c`, frame dumps `framedump.c`, the settings `hostmenu.h`/`hostpanel.h`).
- **Launcher** (`src/launcher/`), "THOTD Recomp" in its window: extracts the game from a disc
  image, patches the exe, lifts, builds for the chosen platform (Linux, Windows, WSL or
  Android) and launches; it can stop the game. `pipeline.c` runs the steps on a worker
  thread, `tools.c` finds the build tools, `config.c` remembers the paths and the target.
  `portal.c` is the xdg-desktop-portal file-chooser and colour-scheme client (Linux only,
  libdbus). The logo is `assets/logo.svg`; see "Icons (the logo)" under Build and run.
- **Android app** (`android/`, `src/android/`): the game is in the APK (always: the build
  packs the game folder), unpacked on the first start, then started. No launcher or import
  on the phone. The controls are Compose (`Ui.kt`).
- **Submodules**: `third_party/pcrecomp` (sp00nznet, the lifter and Win32 runtime) and
  `third_party/CUI` (yappologistic, the launcher's UI library).
- **Docs**: `README.md` (for players). `docs/building.md` (the zig build, for developers) and
  `docs/roadmap.md` (the plans: no Python, the pcrecomp proposals, game features).
  `docs/research/` holds the investigation notes:
  - `performance.md`: the frame-time profiles and the measurements the speed claims rest on.
  - `native-2x-review.md`: the design of the native N x renderer (its writers, the worker, what is
    not bit-exact). Referenced by the code.
  - `windows-zig-native32.md`: the Windows memory-layout investigation and the test plan.
  - `probes/`: the low-memory layout probes (`vq.c`, `mods.c`) that the Windows notes cite.
  - `android-port-plan.md` and `android-cursor-report.md`: the Android port's plan and the touch
    aiming measurements. `controls.c` cites both.
  - `resolution-plan.md` and `texture-upscale-feasibility.md`: open ideas (widescreen and resolution
    support; upscaling the game's textures offline). Not implemented.
  Plans for dropped branches are removed (their history is in git); a note stays while the code or
  another note cites it.

## Hard rules

1. **Do not modify `third_party/pcrecomp` or `third_party/CUI`.** The user has asked for
   this repeatedly. Work around pcrecomp in our own code (hooks such as
   `hle_screen_key_hook`, `hle_screen_frame_hook`, `hle_screen_confine`, shim
   registration order). If something needs a change there, propose it and wait for
   approval. Update submodules only with `cmake --build build/linux --target update_deps` (any platform's folder),
   and only when asked.
2. **Never commit or publish game files, generated C (`src/recomp/gen/`), `work/`,
   `game/`, `build/`, or disc images.** Check `git status` before any commit.
3. **Do not run the full Recompile (lift and build) on the user's tree without asking.**
   It rewrites generated files, `scripts/lifter/seeds.py` and `work/`. Earlier an interrupted run
   did exactly that. Prefer targeted builds (`cmake --build build/linux --target thotd_recomp`).
4. **Outward-facing or hard-to-reverse actions need approval**: pushing, publishing
   releases, installing system packages (`apt`, flatpak), installing Wine, changing
   the system's audio or input setup.
5. Report outcomes faithfully. Say what was run, what was only compiled, and what was
   never run (for example, most of the Windows host features). Do not describe untested
   behaviour as verified. A result the maintainer reports from their own run is "reported by
   the maintainer", not something you ran.

## Build and run

One build folder per platform under `build/`, Ninja everywhere. Debug and release share a
folder: configure it again with another `-DCMAKE_BUILD_TYPE`. The folders:

| Folder | What | Made by |
|---|---|---|
| `build/linux` | native Linux | you (below) |
| `build/wsl` | Linux under WSL | you (below) |
| `build/windows` | Windows (x86 Native Tools prompt) | you (below) |
| `build/android` | the APK | `python scripts/build_android.py` |

The launcher configures and builds in the folder it runs from, so `build/<platform>/` holds
the launcher and the recompiler beside each other. A folder made with another generator
(for example Unix Makefiles) must be deleted first: CMake refuses to switch generators.

Two CMake targets: `thotd_launcher` (the default) and `thotd_recomp` (the game; it needs the lift,
`work/thotd_nocd.exe` and `src/recomp/gen/`, which the launcher's Recompile makes, or the lifter
scripts by hand). After a fresh clone: `git submodule update --init --recursive`.

### zig (`build.zig`, the launcher's build)

`build.zig` builds `recomp` (the game) and `launcher` for the host it runs on: Windows gives the
32-bit `x86-windows-gnu` game (native32), Linux the native game (win32hle, SDL2 by pkg-config).
`-Drelease` is ReleaseFast (without it: Debug); `-Dgen-opt=false` compiles `src/recomp/gen/` at -O0;
`-Dtrace=true` is `RECOMP_TRACE`. Always pass `--prefix build/<platform>` and `--cache-dir`:
`build/<platform>/zig-cache` on Windows and Linux, `~/.cache/thotd-recomp/zig-cache` under WSL
(zig's cache renames fail with AccessDenied on `/mnt/...`). The launcher's Recompile runs
`zig build recomp -Drelease -Dgen-opt=<box> --prefix <its folder> --cache-dir ...` for Windows, Linux
and WSL; Android still goes through `build_android.py` and CMake. What `build.zig` must keep (no
UBSan, `-fno-slp-vectorize` on native32.c, a baseline CPU, the renames that replace the linker's
`--wrap` on Linux) is explained in `docs/building.md` and
`docs/research/windows-zig-native32.md`. The CMake rows below still work.

### Which host builds which target (CMake)

| Host | Target | Folder | How |
|---|---|---|---|
| Linux | Linux | `build/linux` | `cmake -S . -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release`, then `cmake --build build/linux [--target thotd_recomp]` |
| Linux | Android | `build/android` | `python scripts/build_android.py --sdk <sdk> [--java <jdk>]` |
| Windows | Windows | `build/windows` | `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_windows.ps1 [-Target thotd_recomp] [-Config Debug] [-GenOpt ON\|OFF]` from any shell; or plain `cmake` from an x86 Native Tools prompt |
| Windows | Linux (WSL) | `build/wsl` | inside WSL: `cmake -S . -B build/wsl -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build/wsl [--target thotd_recomp]`; from Windows: `wsl -e bash -lc 'cd /mnt/<drive>/<path> && ...'` |
| Windows | Android | `build/android` | `python scripts\build_android.py --sdk <sdk> --java <jdk>` |
| WSL | Linux | `build/wsl` | as Linux, in `build/wsl` (never share `build/linux` with a native Linux) |

The launcher builds with zig instead (above; `src/launcher/pipeline.c`, `build_steps` and
`android_build`): it lists only the targets its host can build (`available_targets` in
`main.c`; Windows needs zig found).

Notes per target:
- **Windows** is 32-bit only: the x86 environment (`-arch=x86`), never x64. CMake stops with a
  message on x64. `build_windows.ps1` finds Visual Studio with `vswhere`; an agent shell can run it
  directly (redirect its output to a file and read the file: PowerShell's stderr handling hides
  lines otherwise). A running `thotd_launcher.exe` or `thotd_recomp.exe` locks the file, and the
  link fails with LNK1104: ask the user to close it rather than killing it.
- **WSL**: run the build inside WSL on the `/mnt/...` path of the same tree. The launcher writes
  `build/wsl/step.sh` and runs it with `wsl -e bash -l`.
- **Android**: `build_android.py` fetches SDL2 and SDL2_ttf, packs the game folder (`--game`,
  default `game/`) into the APK, and runs Gradle (`assembleRelease`), which runs CMake with
  `-DCMAKE_BUILD_TYPE=Release` and `-DPCRECOMP_GEN_OPT=ON` (`--no-gen-opt` passes OFF). The SDK needs
  NDK 27.2.12479018, CMake 3.22.1 and platform 35; a JDK 17+. Install on a phone with
  `adb install -r build/android/thotd.apk`.

### Icons (the logo)

`assets/logo.svg` is the logo. `uv run --with resvg-py python scripts/resize_logo.py` makes every
generated icon from it, and the outputs are committed: `assets/launcher-logo.png` (the launcher's
header), the Android icons and loading logo under `android/app/src/main/res/`, `assets/app.ico` (the
Windows executables' icon, embedded by `assets/app.rc` as resource 1, which CUI's window also reads),
`src/common/app_icon.h` (a 64 px RGBA array for the Linux game window; `src/linux/overlay.c` sets it),
and `assets/linux/thotd-recomp.png` (the desktop entry's icon, with `assets/linux/thotd-recomp.desktop`).
The Windows game window gets the icon from resource 1 in `ddraw_window.c`. The launcher's Linux window
is matched to the `.desktop` file by its app ID, `thotd-recomp`. After changing the SVG, run the
script and rebuild the executables; `src/common/app_icon.h` is generated, never edited.

### PCRECOMP_GEN_OPT (the generated code optimised)

pcrecomp compiles `src/recomp/gen/` at `/Od` or `-O0` unless `PCRECOMP_GEN_OPT` is ON, and that
build is far too slow to play. CMakeLists.txt turns it ON by default in a new Release folder; an
explicit `-DPCRECOMP_GEN_OPT=ON|OFF` wins, and a folder that cached OFF before keeps it until one is
passed. The launcher has an "Optimise the recompiled code" box (saved as `gen_opt` in
`launcher.conf`, on by default) and passes the switch on every configure. Changing it rebuilds all
of the generated code: the optimised first build is long (tens of minutes). Debug folders stay
unoptimised unless it is passed.

Linux dependencies: clang or gcc, Ninja, CMake 3.20+, SDL2, SDL2_ttf, libx11-dev,
libdbus-1-dev, uv with Python 3.12+ (lifter only). Windows: Visual Studio 2022 or its Build Tools
with the C++ x86 tools, CMake and Ninja (Visual Studio brings both), uv.

`.clangd` points at `build/linux/compile_commands.json`; change it to `build/wsl` or
`build/windows` as needed.

## Current state (as of the last session)

Working on Linux, verified by running:
- The launcher builds with no warnings. The file chooser and the colour scheme follow
  the desktop through the portal. The window follows the system dark/light setting
  by polling the portal every two seconds.
- The game (`thotd_recomp`) starts, shows the attract mode and the menus, and runs
  for long periods without crashing.
- Host keys (`src/linux/hotkeys.c`, shared logic in `src/common/hotkeys.c`): F11
  fullscreen, F10 overlay showing FPS, the grab state and the fullscreen state, Ctrl+G
  mouse grab. Verified with xdotool plus screenshots. Keys need the window focused
  before each press.
- The Linux overlay is drawn by `src/linux/overlay.c`, which is linked with
  `-Wl,--wrap=SDL_RenderPresent` (CMakeLists.txt). The wrap runs just before pcrecomp's
  present call and draws the overlay on the renderer. pcrecomp is not changed, and the
  game's memory is not touched. Verified by running the game and taking screenshots.
  The frame hook now only counts frames for the FPS.

Run on Windows (reported by the maintainer, Windows 11, MSVC Release with
`PCRECOMP_GEN_OPT=ON`, the windowed presenter):
- The game starts and plays in a window. With native N x on: a steady 60 frames/s. Without
  native: 50 to 60 frames/s. Before `PCRECOMP_GEN_OPT` was on, the game was much slower.
- So the memory layout works there with the current tree (256 KB main stack, the
  `native32_hold_image` relaunch, the game on its own 16 MB thread). How native was switched on
  (F9 panel or `THOTD_NATIVE`) and the scale were not recorded.
- The launcher (MSVC build) runs, and Recompile builds the game. The maintainer reported a blank
  window at start (the tool check) and console windows during Recompile; both were changed (the
  check on a thread; the steps through `CreateProcess` with `CREATE_NO_WINDOW`). The changes are
  compiled, not yet confirmed on Windows.

Written, compiled with MSVC, not confirmed on Windows:
- `src/windows/ddraw_window.c`: F11 borderless fullscreen, the F10 overlay and the F9 panel
  (composed into the window's frame), Ctrl+G grab, F8 capture. The exclusive `--fullscreen` path
  has not been checked. The host features are listed below.

Memory layout notes (kept for reference):
- The Windows build uses pcrecomp `native32`. It needs the game's image at
  `0x00400000` (the game has a relocation table, but the lifted code uses absolute
  addresses, so the image must not move).
- Under Wine (GE-Proton 11-7 and 11-12), `0x00332000` to about `0x00430000` is always
  committed in a new process, so `0x00400000` is never free there. Build options
  (`--stack`, `--image-base`, `--no-dynamicbase`) do not change this. Wine is still unsupported.
- Upstream `sp00nznet/hotd-recomp` links `/STACK:0x1000000` and maps the image in
  `main()`, with no process-start hold. Our tree's approach (above) is the one that has run;
  upstream's has not been tried here. See `docs/research/windows-zig-native32.md`.

Zig as a bundled Windows toolchain was explored. native32 compiles and links with
`zig cc -target x86-windows-gnu -fms-extensions -fasm-blocks`, after a guard in
pcrecomp's `native32.c` is relaxed. The guard change is not in the repository. The
user chose to stay with the current toolchain for now.

## Host features on Linux and Windows

The shared logic is in `src/common/`; each host adds its glue. On Linux all of it was built and run
under Xvfb (re-checked after the move to `src/common/`: native 2x at about 60 game frames/s, the F10
box and the F9 panel). **On Windows all of it is written and compiled with MSVC; only native N x has
been confirmed (reported by the maintainer: a steady 60 frames/s).** Mark another Windows item "run"
only after it ran on a real Windows machine. Everything on
Windows is in the windowed presenter (the default); `--fullscreen` (DirectDraw's exclusive mode) has
none of it, and Native stays off there.

1. **Native N x re-rendering** (`src/common/nxcore.c`; `THOTD_NATIVE=2|3|4`, or the F9 panel). The
   five polygon writers (`sub_0058830D`, `sub_005894EC`, `sub_00589E40`, `sub_0058AB88`,
   `sub_0058B5AC`) go through `cap_writer` (`src/common/capcore.c`): each call records its polygon,
   then, in native mode, the game's own rasterizer is skipped and ours draws the polygon at N x on a
   worker thread with band threads (`src/common/hostthread.h`: pthreads, or SRW locks and condition
   variables).
   Linux: `-Wl,--wrap=...` (CMakeLists.txt) into `src/linux/capture.c`; the flip is
   `hle_dd_flip_hook` (`src/linux/nxrender.c`); the picture is an SDL texture drawn in `overlay.c`'s
   present wrap.
   Windows: the generated files that call a writer but do not define it are compiled with
   `-Dsub_X=nx_sub_X` (CMakeLists.txt finds the defining file by its definition line; today
   `recomp_0025.c`), so the calls reach `src/windows/writers.c`. The flip is `s1_Flip` in
   `src/windows/ddraw_window.c`, which hands the frame to `nx_flip`, and `show_frame` draws the newest
   picture with `StretchDIBits` (nearest). Run there (reported): a steady 60 frames/s. Unchecked:
   that the picture matches Linux's pixel for pixel; the cost at 4x specifically.
2. **Host settings panel** (F9; layout and hit test in `src/common/ovdraw.c`, settings in
   `hostmenu.c` and input in `hostpanel.c` per host). Drawn inside the game window, in the place of the
   F10 box. Up and Down move through the rows and the Close button; Left, Right, Enter and Space change
   a row; Escape or F9 closes; a click on "<" or ">" changes a row, on a row's label selects it, on
   Close closes. Settings: Window, Native (off, 2x, 3x, 4x), Filter (used only while Native is off).
   `THOTD_NATIVE` wins over the saved Native value.
   Linux: an SDL event filter takes the game's keys and mouse while it is open (checked on Xvfb: with
   the panel open, two F12 presses reached the game 0 times). Saved to
   `$XDG_CONFIG_HOME/thotd-recomp/settings.conf` (or `~/.config/...`).
   Windows: the window procedure gives the panel the window's keys and clicks and does not pass them
   on; the game's other input is blocked in `src/windows/input.c` (native32's synthetic DirectInput
   switched on while the panel is open, `GetAsyncKeyState` and `GetKeyboardState` answering no key,
   the gun keeping its last position, the game's `ClipCursor` ignored). Escape, and Enter or Space on
   Close, act on key release, and clicks on release, so the game does not find them held after the
   panel closes. Window is F11's borderless full screen; Filter is nearest or smooth (GDI
   `COLORONCOLOR` or `HALFTONE`). Saved to `%APPDATA%\thotd-recomp\settings.conf`. Unchecked there:
   whether DirectInput's buffered data (if the game reads `GetDeviceData`) delivers keys pressed
   while the panel was open after it closes.
3. **Overlay text** (`src/common/ovdraw.c`, the font per host). The rounded translucent box is sized
   to its text. Linux: the system's sans-serif font through SDL_ttf (`fc-match`, or
   `THOTD_OVERLAY_FONT=<file>`). Windows: the system's message font (Segoe UI) through GDI,
   grey-scale antialiased (`src/windows/ovtext.c`; `THOTD_OVERLAY_FONT=<face name>`). Both:
   `THOTD_OVERLAY_FONT=bitmap` selects the built-in 5x7 font, which lacks some letters. On Windows the
   window's frame is composed off screen and copied in one `BitBlt` (`show_frame`).
4. **Deterministic replay** (`src/common/replaycore.c`; `THOTD_REPLAY=<script>`; the example
   scripts were in `tools/replays/`, removed from the tree, see git history). A virtual clock advancing
   1000/60 ms per shown frame, and scripted key and mouse events keyed to the frame count. Script keys
   are SDL scancodes on both hosts.
   Linux: `clock_gettime` and `time` wrapped with `--wrap`; events pushed to SDL's queue.
   Windows (`src/windows/input.c`): the game's `GetTickCount` and `timeGetTime` imports redirected
   (`native32_redirect`); keys and mouse through native32's synthetic DirectInput, the gun and
   `GetAsyncKeyState` from the script's state; motion coordinates are the game's 640x480 picture.
   Keys missing from the scancode table are skipped with a message. The game's multimedia timer
   (`timeSetEvent`) stays real time on Windows.
5. **Reference frames** (`src/common/framedump.c`: `THOTD_DUMP=<dir>`, `THOTD_DUMP_EVERY=N`;
   `tools/frame_diff.py`, removed from the tree, see git history). Linux: the frame hook. Windows: each
   present of the windowed presenter.
6. **One-frame capture and statistics** (`src/common/capcore.c`: `THOTD_CAPDIR=<dir>`, and
   `THOTD_CAPLOG=1`; `tools/cap_render.py`, `tools/cap_tune.py`, removed from the tree, see git
   history). Armed by `SIGUSR1` on Linux, by F8 on Windows (only when `THOTD_CAPDIR` is set).
7. **Call trace** (`--calltrace FILE`). Needs a build configured with `-DRECOMP_TRACE=ON` (CMakeLists.txt
   now passes it to the compiler; before, the option was documented but not read). It rebuilds the
   whole lift; configure again without it afterwards. Linux: `src/linux/calltrace.c` (pcrecomp's
   `recomp_trace.c` includes `<windows.h>`). Windows: pcrecomp's `recomp_trace.c`, whose options
   `main()` now passes on. Neither trace build has been built since the option was added.
8. **Watcom sections** (`src/linux/watcom_sections.c`). Linux only, and not needed on Windows:
   native32 sizes a section by `SizeOfRawData` when `VirtualSize` is 0 (`sec_size` in `native32.c`).

Windows checks still to do (the game start and native N x are done): F10 (the font); F9 (the
panel, its keys and clicks, the game gets no input while it is open, the settings file in
`%APPDATA%`); each native scale and the `[native]` timing line; F11 and Ctrl+G; then `THOTD_DUMP`,
F8 with `THOTD_CAPDIR`, and a replay; last, `--fullscreen`.

## Conventions

- C is C99/C17. Keep platform code behind `#if defined(_WIN32)` or in the platform
  directory. Shared logic goes in `src/common/`.
- Keep host keys and overlay code in `src/common/hotkeys.*` and the per-platform key
  files. Do not add key handling elsewhere.
- Our own code comments explain *why*, as the existing ones do. Keep them accurate:
  several comments in `src/windows/main.c` describe the stack layout, and they are
  disputed (see above).
- The launcher's pipeline builds shell commands. Start each command with `cd` so the
  same string works in `cmd.exe` and `sh`. Quote every path. Use `2>&1`.
- In CUI, distinct buttons with the same label share an id. Use `Label###key` to
  give them distinct ids.
- The Linux host registers its own shims before `recomp_host_init()`: the first
  registration of a name wins.

## Testing notes

- `xdotool` works against the XWayland window. A fast `xdotool click` can be missed by
  CUI and the game, so press and release with a short sleep between them. Keys go to
  the focused window, so call `windowactivate` first.
- `import -window <id>` captures a window. `import -window root` does not work here.
- `wtype` drives Wayland dialogs (the portal file chooser). Only use it when the user
  is not using the same screen.
- A GUI test that clicks Recompile or Launch runs the pipeline or the game. Do not do
  that unasked.
- The probes in `docs/research/probes/` are the reference for low-memory layout.
- Never test with the user's own input devices or screen while they are working.
- Virtual display for Linux tests: run `Xvfb :99 -screen 0 1920x1080x24 -nolisten tcp`, then start
  the game with `env -u WAYLAND_DISPLAY DISPLAY=:99 SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=dummy`.
  A run without that once opened on the maintainer's Wayland screen (after a reboot had removed
  Xvfb). Never start a game without it.
- Settings-file tests: set `XDG_CONFIG_HOME` to a temporary folder (for example
  `XDG_CONFIG_HOME=/tmp/thotdcfg`), so a test never reads or writes the maintainer's settings.
- Replay scripts and any path given to the game must be absolute: the host changes folder to the
  game's directory before it reads them.
- Timing numbers and profiles live in `docs/research/performance.md`. Measure with the
  `[native]` timing line (it prints every 120 frames when native is on), and profile per thread
  with `perf record` (the worker and band threads share the game's process name).

## Things not to assume

- A Windows feature works because the game runs on Windows. Only native N x and the frame rate
  were reported; the rest of the list above is unchecked there.
- The zig toolchain works end to end. Only compile and link were checked.
- `thotd.exe` on disc equals `work/thotd_nocd.exe` except for the CD check. Only the
  two bytes the patch changes are known.
- `gamebios.dll` is needed. The lifter no longer uses it. The launcher still copies it.
- The generated code matches the current pcrecomp commit. Updating pcrecomp requires
  a re-lift.
- In native mode the game's own 1x writers are skipped. Anything that reads the game's 1x frame
  back, or expects its polygons to be drawn there, gets the copy instead, and the frame shows black
  wherever no polygon covered it.
- The Windows build's virtual clock and input blocking behave like Linux's. They are written and
  compiled, not run. (The worker and band threads ran, as native N x ran.)

## Credits and licensing

Dependencies and reference projects are credited in `README.md`. Some references are
not licensed for reuse (see the ReWrithe note in the README). Check a repository's
license before copying code from it. The project's own code has no license file yet.
The README states how the generated C is treated (derivative, never committed).

## AI use

Parts of this repository were written by AI models (Claude, DeepSeek, Qwen), directed
by the maintainer. Human review is partial. Say so in changes that touch behaviour
you could not run.
