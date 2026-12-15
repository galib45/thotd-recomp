# THOTD Recomp

<p align="center"><img src="assets/logo.svg" width="160" alt="THOTD Recomp logo"></p>

The House of the Dead (1998), recompiled to a native program.

A native port of SEGA's *The House of the Dead* (1998, Windows). The game's x86
code is translated ahead of time into C and compiled into a native program. It
runs its own code, not an emulator. The Win32 and DirectX calls go to a host layer:
SDL2 for the window, sound and input on Linux, and the real Windows APIs on Windows.
The same launcher builds and runs it on Linux, Windows (and WSL) and Android.

> **Status: early alpha.** The game starts, runs the attract mode, the menus and
> Arcade mode, and the mouse aims, on Linux and on Windows 11. The native renderer
> redraws the 3D at 2x to 4x on both; on Windows it holds a steady 60 frames per
> second. The host settings panel (F9) is tested on Linux; on Windows it is built but
> not yet checked. Android
> has been run on one phone (see "Android" below). Nobody has played it start to
> finish yet. Please report what you find.

This repository contains **no game files**. You need your own copy of the game.

## What you need

- **The game.** Either the CD (the disc image as a `.cue` sheet with its `.bin`),
  or the installed game folder that contains `thotd.exe`. The launcher can read the
  disc image and copy the files it needs.
- **Linux, 64-bit, or Windows** (run on one Windows 11 machine so far; see "Windows" below).
- **The build tools and libraries** (git, [zig](https://ziglang.org/download/) 0.17.1, and on
  Linux SDL2, SDL2_ttf, X11 and D-Bus) are listed in step 1 of "Get it and build it".
- **[uv](https://docs.astral.sh/uv/)**, which runs the lifter that turns the game's code
  into C. You need it only for the first setup, not to play.
- Optional: `zenity` or `kdialog`, if your desktop's file chooser portal is not
  available. The launcher then uses its own chooser.
- A sans-serif system font. The F10 overlay and the F9 panel find one with
  `fc-match` (part of fontconfig, installed with the desktop). If none is found,
  they use a small built-in bitmap font instead.

## Get it and build it

The game is built on your machine from your own copy of it. You need the tools
first, then the project, then the launcher, which does the rest.

### 1. Install the tools

**Linux** (Debian or Ubuntu; other distributions have the same packages):

```sh
sudo apt install git pkg-config libsdl2-dev libsdl2-ttf-dev libx11-dev libdbus-1-dev
```

and [zig 0.17.1](https://ziglang.org/download/) (unpack it and put the `zig` program on your `PATH`).

Install [uv](https://docs.astral.sh/uv/) too: `curl -LsSf https://astral.sh/uv/install.sh | sh`.
It runs the lifter, which needs Python 3.12 or newer, and uv fetches that for you.

**Windows 10 or 11:**

- zig 0.17.1: `scoop install zig`, or unpack it from https://ziglang.org/download/ and put
  `zig.exe` on your `PATH`. It brings its own C compiler: no Visual Studio is needed.
- uv: `winget install --id=astral-sh.uv -e`.
- Git for Windows, to clone the project.

### 2. Get the project

```sh
git clone --recursive https://github.com/galib45/thotd-recomp
cd thotd-recomp
```

If you forgot `--recursive`: `git submodule update --init --recursive`.

### 3. Build the launcher

The launcher is the program you use to build and run the game. Build it once.

On Linux:

```sh
zig build launcher -Drelease --prefix build/linux --cache-dir build/linux/zig-cache
./build/linux/thotd_launcher
```

On Windows, in the project folder:

```bat
zig build launcher -Drelease --prefix build\windows --cache-dir build\windows\zig-cache
build\windows\thotd_launcher.exe
```

On Windows you can also build the Linux version inside WSL: run the Linux commands
above in a WSL shell, in the project's folder under `/mnt`, with `--prefix build/wsl` and
`--cache-dir ~/.cache/thotd-recomp/zig-cache` (zig's cache does not work on a Windows drive). The
launcher can do that too, with its **Build for** choice set to WSL.

CMake still works as before (`CMakeLists.txt`; on Windows with Visual Studio's x86 tools,
`scripts\build_windows.ps1`), and the Android build uses it.

### 4. Use the launcher

- **Browse** picks your disc image (`.cue`) and the game folder. The game folder
  defaults to `game/` in this project. If the game folder already has `thotd.exe`,
  the `.cue` is not needed. The launcher remembers both paths and the target
  platform between starts (in `~/.config/thotd-recomp/launcher.conf`, or
  `%APPDATA%\thotd-recomp\launcher.conf` on Windows).
- **Build for** chooses the platform. A Linux machine builds for Linux and Android.
  A Windows machine builds for Windows (with zig), Android,
  and Linux under WSL (when WSL is installed).
- **Optimise the recompiled code** (on by default) compiles the generated C with
  the compiler's optimisations. The game then runs at full speed, but the build
  takes much longer: the first build of the generated code is long, and changing
  this option rebuilds all of it. Turn it off only for quick test builds; the game
  is then much slower. The launcher remembers the choice.
- **Requirements** lists the build tools the launcher found on this machine, with
  their versions. A missing tool shows how to install it. Restart the launcher
  after installing one.
- **Recompile** copies the game files, patches the executable so it runs
  without the CD, lifts it to C, and builds the game (or, for Android, the APK).
  This takes several minutes the first time. The status bar shows the step;
  **Show log** lists every line the steps print.
- **Launch game** runs the game once Recompile has finished. **Stop game** ends
  it. The game is built in the folder the launcher runs from, so `thotd_recomp`
  lands beside `thotd_launcher`.

The game looks for its `game/` folder beside the program first, then in the folder
you start it from. You can also start it without the launcher:

```sh
zig build recomp -Drelease --prefix build/linux --cache-dir build/linux/zig-cache
./build/linux/thotd_recomp
```

### Desktop icon on Linux (optional)

A Linux program has no icon of its own in the file manager, but the launcher and the
game show the logo in their windows and in the taskbar. To add the launcher to your
application menu with the logo:

```sh
mkdir -p ~/.local/share/icons/hicolor/256x256/apps ~/.local/share/applications
cp assets/linux/thotd-recomp.png ~/.local/share/icons/hicolor/256x256/apps/
cp assets/linux/thotd-recomp.desktop ~/.local/share/applications/
```

Then edit `Exec=` in `~/.local/share/applications/thotd-recomp.desktop` to the full path
of `build/linux/thotd_launcher`. The launcher's window is matched to that file by name,
so the taskbar shows the logo too.

## Playing

| Input | Action |
|---|---|
| Mouse | Aim |
| Left click | Fire |
| Right click | The other button |
| F11 | Fullscreen on / off |
| F9 | Host settings panel on / off (window mode, native scale, picture filter) |
| F10 | On-screen overlay on / off (shows the FPS, the score, and the fullscreen and mouse grab state) |
| Ctrl+G | Mouse grab on / off (on: the mouse stays in the game window) |
| Ctrl+Super | Release the mouse from the window (Linux) |

On the launcher, **Show log** shows what each step did. If the game stops
unexpectedly, the log of the game is printed to the terminal you started it from.

The menus and Arcade mode are shown in the [screenshots](#screenshots).

F10 draws a small box in the corner with the frame rate, the score (player 2's
follows player 1's on the same line when it is not 0), and the fullscreen and
mouse grab state. The score is read from the game's memory, so it is shown on
every platform:

### Host settings panel (F9)

F9 opens a settings panel drawn inside the game window. It is not a second
window. While it is open, the game keeps running but gets no keyboard or mouse
input. Escape or F9 closes it. Up and Down choose a row; Left and Right change
it; Enter or Space changes it forward; a click on the `<` or `>` buttons changes a row, and
the Close button closes the panel.

| Row | What it sets |
|---|---|
| Window | Windowed or fullscreen. Windowed uses the largest whole multiple of 640x480 that fits the screen (up to 4x). F11 does the same. |
| Native | Off, 2x, 3x or 4x: redraw the 3D at that size (see below). |
| Filter | How the game's own 640x480 picture is scaled (sharp, smooth, CRT, nearest, integer). It has no effect while Native is on. |

Each row shows a one-line description of its current option. Changes apply at
once and are saved to `$XDG_CONFIG_HOME/thotd-recomp/settings.conf`, or
`~/.config/thotd-recomp/settings.conf` when `XDG_CONFIG_HOME` is not set. They
are read at the next start. `THOTD_NATIVE` still wins over the saved Native
value.

On Windows the panel is the same, with two differences: the
settings are saved to `%APPDATA%\thotd-recomp\settings.conf`, and Filter has two
options, nearest and smooth. Fullscreen there is F11's borderless window over the
whole monitor; the display mode is not changed.

### Native re-rendering (2x to 4x)

The game draws its 3D polygons with its own software rasterizer into a 640x480
8-bit picture. Native mode records those polygons and redraws them at 2x, 3x or
4x, so the 3D is sharp instead of scaled up. The game's own rasterizer is then
skipped, which also saves about 60% of the game's frame work (measured on the
timing line).

Turn it on in the F9 panel, or start the game with `THOTD_NATIVE=2` (or `3`, `4`).
It is off by default. Frames that draw no polygons (the movies) still show the
game's own picture. The 2D (HUD, menus, text) is still the game's 640x480
picture, scaled up. On Windows it works in the windowed mode only.

Speed, as reported on the maintainer's Windows 11 machine with the optimised
build: a steady 60 frames per second with native rendering on, and 50 to 60
without it. The game paces itself to 60. An unoptimised build (see "Optimise the
recompiled code" above) is much slower.

## Screenshots

The launcher screenshots are from the Linux build. The game's own imagery is © SEGA.

| | |
|---|---|
| ![The launcher](docs/screenshots/launcher.png) | ![The launcher's Requirements list](docs/screenshots/launcher-requirements.png) |
| The launcher: choose the disc image and the game folder, then Recompile. | Requirements: the build tools the launcher found on this machine. |
| ![The main menu](docs/screenshots/menu.png) | ![Arcade mode](docs/screenshots/gameplay.png) |
| The main menu. | Arcade mode. |
| ![The F10 overlay](docs/screenshots/overlay.png) | ![The F9 settings panel over the game](docs/screenshots/settings-panel.png) |
| The F10 overlay: FPS, score, fullscreen and mouse grab state. | The F9 settings panel, drawn inside the game window. |

## Android (tested on one phone)

The Android build runs the same lifted code with SDL2 and a Compose interface
over the game's picture. Its controls are on the screen, around the picture.
The maintainer has played it on one phone (a 2400x1080 landscape screen,
Android 14), in the menus and in stages. Settings and the name entry have not
been checked on the phone yet.

**Building** needs an Android SDK with NDK 27.2.12479018, CMake 3.22.1 and
platform 35 (install them with `sdkmanager`), and a JDK 17 or newer. The SDK
location is `ANDROID_HOME`, or `--sdk`:

```sh
python scripts/build_android.py --sdk ~/android-sdk
```

The same command works on Windows (with `--sdk` pointing at the SDK folder). It
writes `build/android/thotd.apk`, for arm64-v8a and x86_64 phones. The lift in
`src/recomp/gen/` must exist first (see "Get it and build it"), and the game folder
(`game/`, or `--game DIR`) must hold the game.

The APK always carries the game: the build packs the game folder into it (about
450 MB), so the phone needs nothing else. On the first start the app unpacks the
game into its own storage (with a loading screen) and then starts it. There is no
import step on the phone. The APK is for your own devices and must not be shared.

**Controls:**

| Control | Action |
|---|---|
| Joystick (bottom left) | Moves the cursor by as far as you push the stick from where your thumb went down. Holding it still holds the cursor still, so nothing repeats. |
| Shoot (bottom right) | Fire (Click in the menus) |
| Reload (middle right, a stage) | Reload |
| Start / Pause (top right) | Start in the menus, Pause in a stage |
| Keyboard (top right) | Opens the soft keyboard for the high-score name |
| Settings (top left) | The host settings: Aiming, and the rest |
| FPS (top left) | The frame rate and the score |
| Back | Closes the settings or the keyboard; opens the settings in a game |

**Aiming** (in Settings) has three choices: **joystick** (the default), **drag**
(sliding anywhere off the buttons moves the cursor by the finger's movement) and
**touch point** (the cursor goes to where you touch the picture). Your choice is
saved on the phone.

**High-score name:** tap **Keyboard**, type the name, and tap **Enter** (or the
key on the keyboard). Each key goes to the game as a key press. Whether the game
accepts every key in its name field is not yet checked on the phone.

**Known limits:** the picture is 4:3 and is centred; the bars beside it hold the
controls. The score on the FPS line is the only HUD addition, the game's own HUD
is unchanged.

## Windows (run on one machine)

The Windows build runs the same lifted code on the real Windows API. Build it as in
"Get it and build it": the launcher with `zig build launcher`, and the game through the
launcher's Recompile (`zig build recomp`). The game is 32-bit; zig builds it for
`x86-windows-gnu` with its own C compiler. `-Dgen-opt=false` is an unoptimised test build.

The game has run on the maintainer's Windows 11 machine in its windowed mode
(the default), at the speeds given under "Native re-rendering". The F9 panel,
native re-rendering, the F10 overlay in the system font, the replay harness, the
frame dumps and the capture tools are in the Windows build, in the windowed mode
only (`--fullscreen` has none of them). Native rendering is the one confirmed so
far; [`AGENTS.md`](AGENTS.md) lists what each feature does there and what is
still unchecked. The exclusive `--fullscreen` mode has not been checked. Under
Wine the build still cannot run (see Troubleshooting).

### The zig build (`build.zig`)

`build.zig` builds the game and the launcher on Windows and on Linux, for the host it runs on, and
the launcher's Recompile uses it. CMake stays for Android and as an alternative. The investigation
is in [`docs/research/windows-zig-native32.md`](docs/research/windows-zig-native32.md).

State with zig 0.17.1:

- Windows (the maintainer's Windows 11 machine): a Debug build played the menus, a stage and the
  hotkeys (the maintainer's run). Release (`-Drelease`) shows the attract mode at 55 to 60 game
  frames/s with native 2x (20 s runs). Not yet played through.
- Linux (WSL Arch on the same machine, Xvfb): release builds of both; the game runs the attract
  mode with native 2x at 60 game frames/s (25 s run), and the launcher opens. Not played; not yet
  run on a native Linux desktop.

What the Windows build needs, all in `build.zig`, none in `third_party/`:

1. **No UBSan for the game** (`.sanitize_c = .off`). zig turns it on in Debug builds, and the lifted
   code reads guest memory through misaligned `double*` and `uint32_t*`, as x86 allows; UBSan stops
   the game at the first one.
2. **`native32.c` without the SLP vectoriser** (`-fno-slp-vectorize` on that file only). Optimised,
   clang kept `native_bridge`'s saved TEB stack bounds in `xmm0` across the `__asm` block that calls
   Windows. The call clobbers `xmm0`, but clang's MS-style asm only counts the registers the asm names
   as clobbered. The TEB got garbage bounds and the game died in `CreateWindowExA` (exit code
   `0x80000001`, a stack guard page Windows no longer recognised). Found with
   `-mllvm -opt-bisect-limit`: the first bad step is `slp-vectorizer on native_bridge`.
3. **A baseline CPU** (Pentium 4 with SSE2 on Windows, generic x86-64 on Linux), not zig's default
   of the build machine's own CPU, so the exe runs on other PCs.
4. `-fms-extensions -fasm-blocks -fwrapv`, `-D_MSC_VER=1944 -D_M_IX86=600`, a header shim for
   mingw's named unions (`src/windows/zig/zig_msvc_compat.h`) and one for two intrinsics
   (`src/windows/zig/intrin/intrin.h`).

On Linux, zig's build system has no linker `--wrap`, which CMakeLists.txt uses for the overlay
(`SDL_RenderPresent`), the virtual clock (`clock_gettime`, `time`) and the renderer writers. `build.zig`
does the same with compile-time renames: callers are compiled with `X` renamed to `__wrap_X`, and the
file that defines `__wrap_X` with `__real_X` renamed to `X`. (Windows already renames the writers'
calls this way.)

Still to do: a full play-through of each release build; the Windows checks listed in `AGENTS.md`;
deciding whether zig replaces CMake for the desktop builds.

Proposed changes for pcrecomp (for its maintainer; this project does not change `third_party/`):

- **`native32.c`: no C values live in registers across the `__asm` calls.** In `native_bridge`, keep
  the saved `StackBase`/`StackLimit` (and anything else read back after the call) in `volatile`
  locals, or do the call in a separate `noinline` function. Same check for `gen_bridge`, `cb_run`
  and `lin_run`. MSVC never keeps values in registers across `__asm`, so this changes nothing there,
  and it makes clang and clang-cl safe without `-fno-slp-vectorize`.
- **Guest memory reads that are defined C.** `MEM16`/`MEM32` and the lifter's `*(double*)ADDR(...)`
  through `memcpy` or a 1-byte-aligned typedef, so a sanitizer or an optimiser does not assume
  alignment. Not needed today: nothing fails with UBSan off. Worth doing only if an optimised build
  ever faults on it.
- **The `_MSC_VER` guard in `native32.c`**: accept clang with `-fms-extensions -fasm-blocks` on the gnu
  target, so the `-D_MSC_VER` define and the union shim are no longer needed.

## Troubleshooting

- **`cannot map ... at 00400000`.** This message comes from the Windows build
  (`native32`) when it runs under Wine: the game image needs the address
  `0x00400000`, and Wine uses that range. The Linux build is not affected. See
  the research notes for the details.
- **Recompile fails.** Open **Show log** and find the first error. The step name
  in the status bar tells you where it stopped. Missing `uv` or Python is the most
  common cause for the lifting step.
- **No file chooser.** Install `zenity` or `kdialog`, or make sure your desktop's
  `xdg-desktop-portal` is running.
- **No sound.** The game is played with sound on Linux through SDL2. Check that
  your audio server (PipeWire or PulseAudio) is running.
- **The mouse is stuck in the game window.** Ctrl+G releases it. Opening the F9
  panel also releases it, and closing the panel puts the grab back as it was.
- **The Android build does not install.** Check that `adb devices` lists the phone
  as `device` (not `unauthorized`; accept the prompt on the phone), then run
  `adb install -r build/android/thotd.apk`.
- **The Android build fails in Gradle.** Check that the SDK has the NDK, CMake and
  platform named under "Android", and that `--java` points at a JDK 17 or newer.

- **You want the defaults back.** Delete the settings file named in "Host settings
  panel" above, or edit it by hand; it is three `key=value` lines.

## For developers

- `src/launcher/`: the launcher window (CUI), the recompile steps and the file
  chooser client (D-Bus, xdg-desktop-portal).
- **The logo.** `assets/logo.svg` is the logo; everything else is made from it by
  `uv run --with resvg-py python scripts/resize_logo.py`: the launcher's header logo
  (`assets/launcher-logo.png`), the Android app icons and loading logo, the Windows
  executables' icon (`assets/app.ico`, embedded by `assets/app.rc` as resource 1, which
  CUI's window also uses), the Linux game window's icon (`src/common/app_icon.h`) and
  the desktop icon (`assets/linux/`). Run the script after editing the SVG, and commit
  the outputs it changes.
- `src/linux/`, `src/windows/`, `src/common/`: the host for each platform.
  The shared parts are in `src/common/`: `nxcore.c` (the native 2x to 4x
  renderer), `capcore.c` (the renderer writers' interception and the capture),
  `ovdraw.c` (the F10 box and the F9 panel), `replaycore.c` and `framedump.c`.
  On Linux, `overlay.c` shows the box and the panel (it wraps
  `SDL_RenderPresent`), `hostpanel.c` and `hostmenu.c` are the panel's input and
  its settings, and `nxrender.c` shows the native picture. On Windows,
  `ddraw_window.c` composes each frame (the picture, native or not, and the box or
  the panel), `input.c` is the game's input (blocked under the panel, or the
  replay's), `ovtext.c` is the GDI text, and `writers.c` takes the renderer
  writers' calls.
- `src/android/`: the Android host. `controls.c` maps the joystick, the touch aiming
  and the buttons to the game's cursor and keys, and sends typed characters
  (`controls_type`). `bridge.c` is the JNI side; `android/` is the Gradle project
  (Compose screens in `Ui.kt`, the settings in `ThotdActivity.kt`).
  `scripts/build_android.py` builds the APK into `build/android/`.
- `src/common/hotkeys.c`: the F10 overlay's text and `hk_score()`, which reads the
  players' scores from the game's memory (addresses are for this disc build; see the
  comment there). The Linux, Windows and Android hosts all use it.
- `scripts/lifter/run_lift.py` (the lifter driver), `scripts/lifter/scan_missing.py` (finds the
  function addresses the disassembler misses) and `scripts/lifter/seeds.py` (the addresses it
  keeps). The launcher runs the first two. The same folder holds the disc patch
  (`patch_nocd.py`) and the helper the lifter imports (`exe_tools.py`).
  `src/recomp/gen/` is the generated C; it is never committed.
- `third_party/pcrecomp/` and `third_party/CUI/`: submodules. Update both to
  their newest commits with `cmake --build build/linux --target update_deps` (any platform's folder).
  Nothing updates them unless you run that.
- `docs/research/`: investigation notes, including the Windows memory-layout
  question.
- Tools for testing on Linux, all run on the game itself:
  `THOTD_REPLAY=<script>` plays a scripted run with a virtual clock (examples in
  replays; `THOTD_DUMP=<dir>` writes reference frames, compared with `frame_diff.py`
  (the comparison and capture tools were removed from the tree; see git history); `THOTD_CAPDIR=<dir>` captures a frame on `SIGUSR1`
  (F8 on Windows), with the capture tools that were removed (see git history); `--calltrace FILE` writes
  every lifted function entry (needs a build configured with `-DRECOMP_TRACE=ON`). Frame times are
  in `docs/research/performance.md`. The same variables are in the Windows build
  (not yet checked there); a replay script's keys are SDL scancodes on both.
- `AGENTS.md` is the guide for AI agents working here: how to build on each host for
  each target (the build folders and targets), and the state of each host feature on
  Linux and Windows.
- `.clangd` points clangd at `build/linux/compile_commands.json`. Configure with Ninja
  first so the database exists.

## Credits

This project builds on the work of these repositories. Thank you.

- **[sp00nznet/pcrecomp](https://github.com/sp00nznet/pcrecomp)**: the static
  recompilation toolkit. Its lifter turns the x86 code into C, and its runtime
  (`win32hle` for Linux, `native32` for Windows) runs the Win32 calls. Our host
  and lifter driver are built on it.
- **[sp00nznet/hotd-recomp](https://github.com/sp00nznet/hotd-recomp)**: the same
  game, built on pcrecomp by the same author. Its CMake options, its host and its
  notes on the game's memory layout were the reference for our build and for the
  Windows investigation.
- **[TawhidI-602/The-House-of-the-Dead-ReWrithe](https://github.com/TawhidI-602/The-House-of-the-Dead-ReWrithe)**:
  a fan-made C++ rewrite of the arcade and PC versions of the game. It combines
  the game logic of both, with its own tools, menus and documentation. We use it as
  a guide for the extra features we plan to add (for example, the game's modes and
  menus). It is a separate project; this repository does not copy its code. Check
  its license before reusing any code from it.
- **[yappologistic/CUI](https://github.com/yappologistic/CUI)**: the immediate-mode
  UI library the launcher window is drawn with.
- **[SubmitGame/awesome-decomp-games](https://github.com/SubmitGame/awesome-decomp-games)**:
  the list of recompilation projects we used to compare approaches.
- Other recompilation projects we read for design ideas about toolchains, Windows
  hosts and installers:
  [sp00nznet/tiberiansun-recomp](https://github.com/sp00nznet/tiberiansun-recomp),
  [sp00nznet/ut99-recomp](https://github.com/sp00nznet/ut99-recomp),
  [MattSG/midtown-madness-3-recomp](https://github.com/MattSG/midtown-madness-3-recomp),
  [reG2-project/reG2](https://github.com/reG2-project/reG2),
  [yassinsolim/cod4-recomp](https://github.com/yassinsolim/cod4-recomp).
- The launcher's file chooser uses the **xdg-desktop-portal** interface, through
  libdbus.

## AI use disclosure

Parts of this project were written with AI models, working under the direction of
the maintainer. The models used were Claude (made by Anthropic), DeepSeek, and
Qwen (Qwen 4, 35B A3B). They contributed to launcher and host code, build scripts,
documentation, and the investigation notes in `docs/research/`, in varying amounts.
The maintainer chose the approach, ran the builds, and reviewed the changes, but
not every line has been checked by a person.

What this means for you:

- AI-written code can contain mistakes. Test it on your own machine before you rely
  on it, and report anything that looks wrong.
- Only what is marked as tested in this README has been run. The Windows build has
  run on one Windows 11 machine; not every Windows feature has been checked.
- The generated C in `src/recomp/gen/` comes from the lifter, not from an AI. It is
  produced from your own copy of the game.
- No warranty is given for any of this (see the license below).

## License and legal

The code in this repository is for the build files, the host, the launcher and
the tools. The dependencies keep their own licenses (see their repositories).

*The House of the Dead* is © SEGA. This repository contains none of its files.
The C code that the lifter generates from your copy of `thotd.exe` is a
derivative of that executable. It is generated on your machine, is never
committed, and is not covered by this project's license.
