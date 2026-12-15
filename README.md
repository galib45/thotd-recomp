# THOTD Recomp

<p align="center"><img src="assets/logo.svg" width="160" alt="THOTD Recomp logo"></p>

SEGA's *The House of the Dead* (1998, Windows), recompiled to a native program for Linux,
Windows and Android.

The game's x86 code is translated ahead of time into C and compiled into a native program. It runs
the game's own code, not an emulator. Its Win32 and DirectX calls go to a host layer: SDL2 on Linux
and Android, the real Windows API on Windows. One launcher builds it and runs it.

This repository contains **no game files**. You need your own copy of the game.

## Screenshots

The launcher screenshots are from the Linux build. The game's own imagery is © SEGA.

| | |
|---|---|
| ![The launcher](docs/screenshots/launcher.png) | ![The launcher's Requirements list](docs/screenshots/launcher-requirements.png) |
| The launcher: choose the disc image and the game folder, then Recompile. | Requirements: the build tools found on this machine (an older list, from before zig). |
| ![The main menu](docs/screenshots/menu.png) | ![Arcade mode](docs/screenshots/gameplay.png) |
| The main menu. | Arcade mode. |
| ![The F10 overlay](docs/screenshots/overlay.png) | ![The F9 settings panel over the game](docs/screenshots/settings-panel.png) |
| The F10 overlay: FPS, score, fullscreen and mouse grab state. | The F9 settings panel, drawn inside the game window. |

## Status

**Early alpha.** Nobody has played it from start to finish yet. Please report what you find.

| Platform | What has run |
|---|---|
| Linux | The attract mode, the menus and Arcade mode, with the mouse aiming, F9, F10, F11 and native 2x to 4x. Long runs without crashing. |
| Windows | One Windows 11 machine, windowed: the menus, a stage and the hotkeys (reported by the maintainer); a steady 60 frames/s with native rendering on. The exclusive `--fullscreen` mode has not been checked, and some host features are not checked yet (listed in [`AGENTS.md`](AGENTS.md)). Wine does not work. |
| Android | One phone (2400x1080, Android 14): the menus and stages. Settings and the name entry are not checked yet. |

## Quick start

1. Install [zig 0.17.1](https://ziglang.org/download/), [uv](https://docs.astral.sh/uv/) and git
   (on Linux also the libraries below).
2. `git clone --recursive https://github.com/galib45/thotd-recomp && cd thotd-recomp`
3. Build the launcher and start it:
   `zig build launcher -Drelease --prefix build/linux --cache-dir build/linux/zig-cache`, then
   `./build/linux/thotd_launcher` (Windows: `build\windows` in both places).
4. In the launcher: **Browse** for your disc image (`.cue`) or game folder, **Recompile**, then
   **Launch game**.

The steps below explain each part.

## Install and build

### What you need

- **The game**: the disc image (a `.cue` sheet with its `.bin`), or the installed game folder with
  `thotd.exe`. The launcher reads the disc image and copies what it needs.
- **64-bit Linux, or Windows 10 or 11.**
- **[zig](https://ziglang.org/download/) 0.17.1**: it builds the launcher and the game, with its own C
  compiler. No Visual Studio, CMake or Ninja is needed.
- **[uv](https://docs.astral.sh/uv/)**: it runs the lifter (Python) that turns the game's code into C,
  and fetches the Python it needs. Only needed to build, not to play.
- **git**, to get the project.
- Linux only: the SDL2, SDL2_ttf, X11 and D-Bus development packages, and `pkg-config`.
- Optional on Linux: `zenity` or `kdialog`, when your desktop's file chooser portal is missing, and a
  sans-serif font found by `fc-match` for the F10 and F9 text (otherwise a small built-in font is used).

### 1. Install the tools

**Linux** (Debian or Ubuntu; other distributions have the same packages):

```sh
sudo apt install git pkg-config libsdl2-dev libsdl2-ttf-dev libx11-dev libdbus-1-dev
curl -LsSf https://astral.sh/uv/install.sh | sh
```

Then unpack [zig 0.17.1](https://ziglang.org/download/) and put the `zig` program on your `PATH`.

**Windows:**

```bat
scoop install zig git
winget install --id=astral-sh.uv -e
```

(Or unpack zig from https://ziglang.org/download/ and put `zig.exe` on your `PATH`.)

### 2. Get the project

```sh
git clone --recursive https://github.com/galib45/thotd-recomp
cd thotd-recomp
```

If you forgot `--recursive`: `git submodule update --init --recursive`.

### 3. Build the launcher

Build it once. On Linux:

```sh
zig build launcher -Drelease --prefix build/linux --cache-dir build/linux/zig-cache
./build/linux/thotd_launcher
```

On Windows:

```bat
zig build launcher -Drelease --prefix build\windows --cache-dir build\windows\zig-cache
build\windows\thotd_launcher.exe
```

**WSL:** on Windows you can also build the Linux version inside WSL, in the project's folder under
`/mnt`, with `--prefix build/wsl --cache-dir ~/.cache/thotd-recomp/zig-cache` (zig's cache does not
work on a Windows drive). The launcher does this for you when **Build for** is set to WSL.

CMake (`CMakeLists.txt`) still builds the same programs; see [`AGENTS.md`](AGENTS.md).

### 4. Use the launcher

- **Browse** picks your disc image (`.cue`) and the game folder (default: `game/` in this project).
  If the game folder already has `thotd.exe`, the `.cue` is not needed.
- **Build for** chooses the platform. Linux builds for Linux and Android; Windows builds for Windows,
  Android, and Linux under WSL (when WSL is installed).
- **Optimise the recompiled code** (on by default): the game runs at full speed, but the first build
  takes much longer, and changing the box rebuilds all of the game's code. Turn it off only for quick
  test builds.
- **Requirements** lists the tools found on this machine, and how to install a missing one. Restart
  the launcher after installing one.
- **Recompile** copies the game files, patches the exe to run without the CD, lifts it to C, and
  builds the game (or, for Android, the APK). The first time takes several minutes. **Show log**
  lists every line the steps print.
- **Launch game** runs the game; **Stop game** ends it. The game is built beside the launcher
  (`thotd_recomp` next to `thotd_launcher`).

The launcher remembers its settings in `~/.config/thotd-recomp/launcher.conf` (Windows:
`%APPDATA%\thotd-recomp\launcher.conf`).

You can also build and start the game without the launcher, once the lift exists:

```sh
zig build recomp -Drelease --prefix build/linux --cache-dir build/linux/zig-cache
./build/linux/thotd_recomp
```

The game looks for its `game/` folder beside the program first, then in the current folder.

### Desktop icon on Linux (optional)

To add the launcher to your application menu with the logo:

```sh
mkdir -p ~/.local/share/icons/hicolor/256x256/apps ~/.local/share/applications
cp assets/linux/thotd-recomp.png ~/.local/share/icons/hicolor/256x256/apps/
cp assets/linux/thotd-recomp.desktop ~/.local/share/applications/
```

Then set `Exec=` in `~/.local/share/applications/thotd-recomp.desktop` to the full path of
`build/linux/thotd_launcher`.

## Playing

| Input | Action |
|---|---|
| Mouse | Aim |
| Left click | Fire |
| Right click | The other button |
| F11 | Fullscreen on / off |
| F10 | Overlay on / off: frame rate, score, fullscreen and mouse grab state |
| F9 | Host settings panel on / off |
| Ctrl+G | Mouse grab on / off (on: the mouse stays in the game window) |
| Ctrl+Super | Release the mouse from the window (Linux) |

If the game stops unexpectedly, its log is in the terminal you started it from (or the launcher's
**Show log**).

### Overlay (F10)

A small box in the corner with the frame rate, the score (player 2's follows player 1's when it is
not 0), and the fullscreen and mouse grab state. The score is read from the game's memory.

### Host settings panel (F9)

A settings panel drawn inside the game window. While it is open the game keeps running but gets no
keyboard or mouse input. Up and Down choose a row, Left and Right change it, Enter or Space changes it
forward; a click on `<` or `>` changes a row, and Close (or Escape, or F9) closes the panel.

| Row | What it sets |
|---|---|
| Window | Windowed or fullscreen. Windowed is the largest whole multiple of 640x480 that fits the screen (up to 4x). F11 does the same. |
| Native | Off, 2x, 3x or 4x: redraw the 3D at that size (below). |
| Filter | How the game's 640x480 picture is scaled while Native is off. Linux: sharp, smooth, CRT, nearest, integer. Windows: nearest, smooth. |

Changes apply at once and are saved to `~/.config/thotd-recomp/settings.conf` (or under
`$XDG_CONFIG_HOME`; Windows: `%APPDATA%\thotd-recomp\settings.conf`). Delete the file to get the
defaults back. On Windows, fullscreen is a borderless window over the monitor; the display mode is not
changed.

### Native re-rendering (2x to 4x)

The game draws its 3D with its own software rasterizer into a 640x480 picture. Native mode records
the game's polygons and redraws them at 2x, 3x or 4x, so the 3D is sharp instead of scaled up. The
game's own rasterizer is then skipped, which also saves about 60% of its frame work.

Turn it on in the F9 panel, or start the game with `THOTD_NATIVE=2` (or `3`, `4`), which wins over the
saved setting. It is off by default. The 2D (HUD, menus, text) and frames without polygons (the movies)
are still the game's 640x480 picture, scaled up. On Windows it works in the windowed mode only.

## Android

The Android build runs the same lifted code with SDL2, and its controls are on the screen around the
picture.

**Building** needs an Android SDK with NDK 27.2.12479018, CMake 3.22.1 and platform 35 (install them
with `sdkmanager`), and a JDK 17 or newer. Run Recompile once for Linux or Windows first (the lift in
`src/recomp/gen/` must exist), or pick Android in the launcher. By hand:

```sh
uv run python scripts/build_android.py --sdk ~/android-sdk
adb install -r build/android/thotd.apk
```

The SDK is `ANDROID_HOME` when `--sdk` is not given; `--java` names the JDK; `--game DIR` the game
folder (default `game/`). The APK is for arm64-v8a and x86_64 phones.

The APK carries the game (about 450 MB): on the first start the app unpacks it into its own storage
and starts it, so the phone needs nothing else. **The APK contains the game, so it is for your own
devices only. Do not share it.**

**Controls:**

| Control | Action |
|---|---|
| Joystick (bottom left) | Moves the cursor by as far as you push the stick from where your thumb went down. Holding it still holds the cursor still. |
| Shoot (bottom right) | Fire (Click in the menus) |
| Reload (middle right, in a stage) | Reload |
| Start / Pause (top right) | Start in the menus, Pause in a stage |
| Keyboard (top right) | The soft keyboard, for the high-score name |
| Settings (top left) | Aiming and the other host settings |
| FPS (top left) | The frame rate and the score |
| Back | Closes the settings or the keyboard; opens the settings in a game |

**Aiming** (in Settings): **joystick** (the default), **drag** (slide anywhere off the buttons) or
**touch point** (the cursor goes where you touch). The picture is 4:3 and centred; the bars beside it
hold the controls.

## Troubleshooting

- **Recompile fails.** Open **Show log** and find the first error; the status bar names the step.
  For the lifting steps, check that `uv` is installed; for the build step, that `zig version` prints
  0.17.1.
- **The launcher offers no Windows or WSL target.** It found no zig (Windows), or no WSL. Check
  **Requirements**.
- **WSL: zig is not found** although it is installed. The launcher runs WSL's login shell: put zig's
  folder on `PATH` in `~/.profile` or `~/.bash_profile`, not only in `~/.bashrc`.
- **`AccessDenied` in zig's cache under WSL.** The cache was on a Windows drive (`/mnt/...`); use
  `--cache-dir ~/.cache/thotd-recomp/zig-cache`.
- **`cannot map ... at 00400000`.** The Windows build was started under Wine, which uses the address
  the game needs. Wine is not supported; on Linux use the Linux build.
- **No file chooser** (Linux). Install `zenity` or `kdialog`, or make sure `xdg-desktop-portal` runs.
- **No sound** (Linux). Check that PipeWire or PulseAudio is running.
- **The mouse is stuck in the game window.** Ctrl+G releases it. Opening the F9 panel also does.
- **The APK does not install.** `adb devices` must list the phone as `device` (accept the prompt on
  the phone).
- **The Android build fails in Gradle.** Check the SDK's NDK, CMake and platform (above) and that
  `--java` is a JDK 17 or newer.

## Roadmap

- **zig as the only build tool**: rewrite the Python lifter steps (ours and pcrecomp's lifter) so
  neither uv nor Python is needed. Not started.
- **Changes proposed to pcrecomp** that would remove the zig build's workarounds.
- **Game features**: the game's modes and menus, widescreen, upscaled textures.

Details: [`docs/roadmap.md`](docs/roadmap.md).

## For developers

- [`docs/building.md`](docs/building.md): the zig build, its options, and what `build.zig` must keep
  (each item fixed a real failure).
- [`AGENTS.md`](AGENTS.md): the guide for AI agents and contributors. The CMake builds, every host
  feature and its state on each platform, and the testing rules.
- [`docs/research/`](docs/research/): investigation notes (performance, the native renderer, the
  Windows memory layout, the zig build, Android aiming).
- Source layout:
  - `src/launcher/`: the launcher (CUI window, the recompile steps, the file chooser).
  - `src/common/`: the host logic every platform shares: the native renderer (`nxcore.c`), the
    renderer writers' capture (`capcore.c`), the F10 box and F9 panel (`ovdraw.c`), hotkeys, replay
    and frame dumps.
  - `src/linux/`, `src/windows/`, `src/android/` (with the Gradle project in `android/`): each
    platform's host.
  - `scripts/lifter/`: the lifter driver and its helpers. `src/recomp/gen/` is the generated C; it is
    never committed.
  - `third_party/pcrecomp/` and `third_party/CUI/`: submodules, updated only on purpose
    (`git submodule update --init --remote --recursive`).
- Test tools built into the game: `THOTD_REPLAY=<script>` (a scripted run with a virtual clock),
  `THOTD_DUMP=<dir>` (the game's frames), `THOTD_CAPDIR=<dir>` (one-frame capture: `SIGUSR1` on Linux,
  F8 on Windows), `--calltrace FILE` (a build with `-Dtrace=true`). Details in `AGENTS.md`.
- The logo: `assets/logo.svg`. After editing it, run
  `uv run --with resvg-py python scripts/resize_logo.py` and commit the icons it rewrites.

## Credits

This project builds on the work of these repositories. Thank you.

- **[sp00nznet/pcrecomp](https://github.com/sp00nznet/pcrecomp)**: the static recompilation toolkit.
  Its lifter turns the x86 code into C, and its runtime (`win32hle` for Linux, `native32` for
  Windows) runs the Win32 calls. Our host and lifter driver are built on it.
- **[sp00nznet/hotd-recomp](https://github.com/sp00nznet/hotd-recomp)**: the same game on pcrecomp,
  by the same author. Its build options, its host and its notes on the game's memory layout were the
  reference for our build and the Windows investigation.
- **[TawhidI-602/The-House-of-the-Dead-ReWrithe](https://github.com/TawhidI-602/The-House-of-the-Dead-ReWrithe)**:
  a fan-made C++ rewrite of the arcade and PC versions of the game. We use it as a guide for the
  features we plan to add. It is a separate project; this repository does not copy its code. Check its
  license before reusing any of it.
- **[yappologistic/CUI](https://github.com/yappologistic/CUI)**: the UI library the launcher is drawn
  with.
- **[SubmitGame/awesome-decomp-games](https://github.com/SubmitGame/awesome-decomp-games)**: the list
  of recompilation projects we used to compare approaches.
- Other recompilation projects we read for ideas about toolchains, Windows hosts and installers:
  [sp00nznet/tiberiansun-recomp](https://github.com/sp00nznet/tiberiansun-recomp),
  [sp00nznet/ut99-recomp](https://github.com/sp00nznet/ut99-recomp),
  [MattSG/midtown-madness-3-recomp](https://github.com/MattSG/midtown-madness-3-recomp),
  [reG2-project/reG2](https://github.com/reG2-project/reG2),
  [yassinsolim/cod4-recomp](https://github.com/yassinsolim/cod4-recomp).
- [zig](https://ziglang.org/) builds everything; the launcher's file chooser uses the
  xdg-desktop-portal interface through libdbus.

## AI use disclosure

Parts of this project were written with AI models, under the maintainer's direction: Claude (made by
Anthropic), DeepSeek, and Qwen (Qwen 4, 35B A3B). They contributed to the launcher and host code, the
build files, the documentation and the investigation notes in `docs/research/`, in varying amounts.
The maintainer chose the approach, ran the builds and reviewed the changes, but not every line has
been checked by a person.

- AI-written code can contain mistakes. Test it on your own machine and report anything that looks
  wrong.
- Only what the Status section lists has been run.
- The generated C in `src/recomp/gen/` comes from the lifter, not from an AI, and is produced from
  your own copy of the game.
- No warranty is given for any of this.

## License and legal

This project's own code (the build files, the hosts, the launcher and the scripts) has no license
chosen yet. The submodules and other dependencies keep their own licenses (see their repositories).

*The House of the Dead* is © SEGA. This repository contains none of its files. The C code that the
lifter generates from your copy of `thotd.exe` is a derivative of that executable: it is generated on
your machine, never committed, and not covered by this project's license.
