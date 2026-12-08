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

## Regenerating after changes

Most changes only touch the host code in `src/`; rebuild with
`cmake --build build`. Changes to `seeds.py` (extra function addresses found at
run time) or to `run_lift.py` need `uv run python run_lift.py` first.

## Repository layout

- `run_lift.py`: lifts `game/thotd_nocd.exe` to C.
- `seeds.py`: function entry points the disassembler cannot find on its own.
- `src/main.c`: host entry point, loading and binding.
- `src/gamebios_shim.c`: host implementations of the four `gamebios.dll` imports.
- `src/watcom_setjmp.c`, `src/eh_host.c`: setjmp/longjmp support for the Watcom runtime.
- `src/watcom_sections.c`: loads initialized data sections the Watcom linker leaves out.
- `pcrecomp/`: the vendored runtime and lifter (pinned, not modified here).
