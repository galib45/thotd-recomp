# thotd-recomp

A static recompilation of *The House of the Dead* (1998, Sega/Watcom build) for
Linux. The game's x86 code is translated to C ahead of time and compiled into a
native `thotd_recomp` binary. Nothing is interpreted at run time: the Windows
API calls go to a Linux host layer (SDL2 for the display, sound and input).

**Status: work in progress.** The game starts, runs its menus and stages with
sound and graphics, and the mouse works. Feel free to report any bugs/errors.

This repository contains no game files. You need your own legally obtained copy.

## Requirements

- Linux, x86-64
- Git, CMake 3.20+, Ninja, a C compiler (clang recommended; gcc works but
  builds about twice as slowly)
- SDL2 and SDL2_ttf development packages
- [uv](https://docs.astral.sh/uv/) with Python 3.12+ (the lifter's tools)

## Setup

1. Clone this repository and the pinned `pcrecomp` runtime next to it:

   ```sh
   git clone https://github.com/galib45/thotd-recomp
   cd thotd-recomp
   git clone https://github.com/sp00nznet/pcrecomp
   ```

2. Put your game files in `game/`:

   - `game/thotd_nocd.exe`: a copy of `thotd.exe` with the CD check patched so
     it accepts a hard-drive install. This repository does not include the
     patched executable or the patch.
   - The data folders and files: `art/`, `sound/`, `sprite/`, `evt/`, `cam/`,
     and the `*.pal`, `*.tbl` and `*.cfg` files.

   `gamebios.dll` is not needed: its four imports are provided by the host.

3. Generate the C code from the executable (about 2–3 minutes):

   ```sh
   uv run python run_lift.py
   ```

   This writes `src/recomp/gen/`, which is ignored by git and regenerated on
   demand.

## How to patch
```sh
    cp thotd.exe thotd_nocd.exe
    printf '\x03' | dd of=thotd_nocd.exe bs=1 seek=$((0x1D9E)) conv=notrunc status=none
    printf '\x03' | dd of=thotd_nocd.exe bs=1 seek=$((0x16A9B4)) conv=notrunc status=none
```

## Build

```sh
CC=clang cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
```

## Run

From the project root:

```sh
./build/thotd_recomp
```

The binary looks for `game/` beside itself first, then in the working directory.
To ship it, copy `thotd_recomp` and the `game/` folder to the same directory and
run it there.

Controls: move the mouse to aim, left click to fire, right click for the other
button, F11 for fullscreen, Ctrl+Super releases the mouse from the window.

## Windows (32-bit, runs on Windows 10 / 11)

The Windows build runs the lifted game on pcrecomp's `native32` host, so the
game's Win32 calls go to the real Windows (DirectDraw, DirectSound, the mouse).
Files: `src/windows/main.c` (boot, file and resource shims), `src/windows/gamebios.c`
(the four gamebios.dll imports). One `CMakeLists.txt` builds both the Windows and the
Linux host; it picks by platform.

Needs: Visual Studio 2022 with the C++ x86 tools, CMake, [uv](https://docs.astral.sh/uv/),
and the `pcrecomp` checkout next to the project (`git clone https://github.com/sp00nznet/pcrecomp`).
Put the patched exe and the data in `game\` as above (`thotd_nocd.exe` plus `art\`,
`sound\`, `sprite\`, `evt\`, `cam\`, the `*.pal`, `*.tbl` and `*.cfg` files).

```bat
uv run python run_lift.py
cmake -S . -B build-win -G "Visual Studio 17 2022" -A Win32
cmake --build build-win --config Release --parallel 4
build-win\Release\thotd_recomp.exe
```

Run it from the project root (or from anywhere, with `game\` beside the exe).

The game runs in a window by default and the display mode is left alone: the
picture is scaled to the largest whole multiple of 640x480 that fits, keeps 4:3
when the window is resized, and the mouse stays in the window while it has the
focus. `thotd_recomp.exe --fullscreen` (or `set THOTD_FULLSCREEN=1`) runs it as
it was made, in a 640x480 8-bit exclusive mode: the desktop's display mode and
the other windows' positions are read before the game starts and put back when
it ends.

Windows may attach its `DWM8And16BitMitigation` compatibility layer to the exe
by itself after a full-screen run (it shows under
`HKCU`/`HKLM\Software\Microsoft\Windows NT\CurrentVersion\AppCompatFlags\Layers`).
The windowed mode works with or without it.
Diagnostics: `set THOTD_TRACE_IMPORTS=1` logs every import the game calls. The
game's `ExitProcess` and message boxes are always logged as `[host]` lines.

Known limits: the CD music (MCI `cdaudio`) is not mapped to `game\Music\TrackNN.wav` yet,
so there is no music on Windows; a 16-bit relaunch may leave a child process
running if the parent is killed (end it with `taskkill /F /IM thotd_recomp.exe`).

## Regenerating after changes

Most changes only touch the host code in `src/`; rebuild with
`cmake --build build`. Changes to `seeds.py` (extra function addresses found at
run time) or to `run_lift.py` need `uv run python run_lift.py` first.

## Repository layout

- `run_lift.py`: lifts `game/thotd_nocd.exe` to C.
- `seeds.py`: function entry points the disassembler cannot find on its own.
- `src/common/`: shared by both hosts. `game_files.c` (finding the exe, the `C:\` paths,
  the PE entry point), `gamebios.c` (the four `gamebios.dll` imports' logic), `trace.c`
  and `watcom_setjmp.c` (setjmp/longjmp for the Watcom runtime).
- `src/linux/`: `main.c` (boot), `gamebios.c` (win32hle glue), `eh_host.c` (landing pads),
  `watcom_sections.c` (initialized data the Watcom linker leaves out).
- `src/windows/`: `main.c` (native32 boot, file and resource shims), `gamebios.c` (native32 glue).
- `pcrecomp/`: the vendored runtime and lifter (pinned, not modified here).
