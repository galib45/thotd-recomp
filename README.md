# The House of the Dead: recompilation

A native port of SEGA's *The House of the Dead* (1998, Windows). The game's x86
code is translated ahead of time into C and compiled into a native program. It
runs its own code, not an emulator. Win32 and DirectX calls go to a host layer
that uses SDL2 for the window, sound and input on Linux.

> **Status: early alpha.** On Linux the game starts, runs the attract mode, the
> menus and Arcade mode, and the mouse aims. It also has a host settings panel
> (F9) and an optional native re-renderer that redraws the 3D at 2x to 4x. Nobody
> has played it start to finish yet. The Windows build is not tested yet. Please
> report what you find.

This repository contains **no game files**. You need your own copy of the game.

## What you need

- **The game.** Either the CD (the disc image as a `.cue` sheet with its `.bin`),
  or the installed game folder that contains `thotd.exe`. The launcher can read the
  disc image and copy the files it needs.
- **Linux, 64-bit.** Windows is not tested yet (see below).
- **Build tools:** git, CMake 3.20 or newer, Ninja, and a C compiler (clang is
  recommended; gcc works but is slower).
- **Libraries:** SDL2 and SDL2_ttf (the game), libx11 and libdbus-1 development
  files (the launcher). Package names on Debian and Ubuntu:

  ```sh
  sudo apt install git cmake ninja-build clang libsdl2-dev libsdl2-ttf-dev libx11-dev libdbus-1-dev
  ```

- **[uv](https://docs.astral.sh/uv/)** with Python 3.12 or newer. The launcher uses
  it to run the lifter, which turns the game's code into C. You need it only for
  the first setup, not to play.
- Optional: `zenity` or `kdialog`, if your desktop's file chooser portal is not
  available. The launcher then uses its own chooser.
- A sans-serif system font. The F10 overlay and the F9 panel find one with
  `fc-match` (part of fontconfig, installed with the desktop). If none is found,
  they use a small built-in bitmap font instead.

## Get it and build it

1. Clone the repository with its two submodules (`pcrecomp` and `CUI`):

   ```sh
   git clone --recursive https://github.com/galib45/thotd-recomp
   cd thotd-recomp
   ```

   If you forgot `--recursive`: `git submodule update --init --recursive`.

2. Configure and build the launcher. It is the default target:

   ```sh
   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
   cmake --build build
   ```

3. Start the launcher:

   ```sh
   ./build/thotd_launcher
   ```

4. In the launcher:
   - **Select CUE file** picks your disc image (`.cue`). The game folder defaults
     to `game/` in this project. If the game folder already has `thotd.exe`, the
     `.cue` is not needed.
   - **Recompile** copies the game files, patches the executable so it runs
     without the CD, lifts it to C, and builds the game. This takes several
     minutes the first time. The status bar shows the step; **Show log** lists
     every line the steps print.
   - **Launch game** runs the game once Recompile has finished.

![The launcher](docs/screenshots/launcher.png)

You can also build the game without the launcher:

```sh
cmake --build build --target thotd_recomp
./build/thotd_recomp
```

The game looks for its `game/` folder beside the program first, then in the
folder you start it from.

## Playing

| Input | Action |
|---|---|
| Mouse | Aim |
| Left click | Fire |
| Right click | The other button |
| F11 | Fullscreen on / off |
| F9 | Host settings panel on / off (window mode, native scale, picture filter) |
| F10 | On-screen overlay on / off (shows the FPS, and the fullscreen and mouse grab state) |
| Ctrl+G | Mouse grab on / off (on: the mouse stays in the game window) |
| Ctrl+Super | Release the mouse from the window (Linux) |

On the launcher, **Show log** shows what each step did. If the game stops
unexpectedly, the log of the game is printed to the terminal you started it from.

The main menu:

![The main menu](docs/screenshots/menu.png)

Arcade mode:

![Arcade mode](docs/screenshots/gameplay.png)

F10 draws a small box in the corner with the frame rate and the fullscreen and
mouse grab state:

![The F10 overlay](docs/screenshots/overlay.png)

The screenshots show the game running through this port. The game's own imagery
is © SEGA.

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

![The F9 settings panel over the game](docs/screenshots/settings-panel.png)

### Native re-rendering (2x to 4x, Linux)

The game draws its 3D polygons with its own software rasterizer into a 640x480
8-bit picture. Native mode records those polygons and redraws them at 2x, 3x or
4x, so the 3D is sharp instead of scaled up. The game's own rasterizer is then
skipped, which also saves about 60% of the game's frame work (measured on the
timing line).

Turn it on in the F9 panel, or start the game with `THOTD_NATIVE=2` (or `3`, `4`).
It is off by default. Frames that draw no polygons (the movies) still show the
game's own picture. The 2D (HUD, menus, text) is still the game's 640x480
picture, scaled up.

## Windows (not tested yet)

The Windows build runs the same lifted code on the real Windows API. It needs
Visual Studio 2022 with the C++ x86 tools, because the game is 32-bit. Configure
and build from an **x86 Native Tools Command Prompt for VS 2022**:

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
build\thotd_launcher.exe
```

We have not yet run the Windows build on a real Windows machine. The
developer notes in [`docs/research/windows-zig-native32.md`](docs/research/windows-zig-native32.md)
describe the open memory-layout question that a Windows test has to answer.

The Linux-only features, the F9 panel, native re-rendering, the F10 overlay, the
replay harness and the capture tools, are **not** in the Windows build yet.
[`AGENTS.md`](AGENTS.md) lists each one with the work its port needs.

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
- **You want the defaults back.** Delete the settings file named in "Host settings
  panel" above, or edit it by hand; it is three `key=value` lines.

## For developers

- `src/launcher/`: the launcher window (CUI), the recompile steps and the file
  chooser client (D-Bus, xdg-desktop-portal).
- `src/linux/`, `src/windows/`, `src/common/`: the host for each platform.
  On Linux, `overlay.c` draws the F10 overlay and the F9 panel (it wraps
  `SDL_RenderPresent`), `hostpanel.c` and `hostmenu.c` are the panel's input and
  its settings, and `nxrender.c` is the native 2x to 4x renderer.
- `run_lift.py`, `scan_missing.py`, `seeds.py`, `tools/`: the lifter driver and
  the patch tool. `src/recomp/gen/` is the generated C; it is never committed.
- `third_party/pcrecomp/` and `third_party/CUI/`: submodules. Update both to
  their newest commits with `cmake --build build --target update_deps`.
  Nothing updates them unless you run that.
- `docs/research/`: investigation notes, including the Windows memory-layout
  question.
- Tools for testing on Linux, all run on the game itself:
  `THOTD_REPLAY=<script>` plays a scripted run with a virtual clock (examples in
  `tools/replays/`); `THOTD_DUMP=<dir>` writes reference frames, compared with
  `tools/frame_diff.py`; `THOTD_CAPDIR=<dir>` captures a frame on `SIGUSR1`,
  with `tools/cap_render.py` and `tools/cap_tune.py`; `--calltrace FILE` writes
  every lifted function entry (needs a `-DRECOMP_TRACE` build). Frame times are
  in `docs/research/performance.md`.
- `AGENTS.md` is the guide for AI agents working here, and the place where the
  Linux-only features and the Windows port order are listed.
- `.clangd` points clangd at `build/compile_commands.json`. Configure with Ninja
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
  not been run on Windows yet.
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
