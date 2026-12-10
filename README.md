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

The steps run in this order, because each one needs the output of the one before:

1. **Clone this repository and the pinned `pcrecomp` runtime next to it:**

   ```sh
   git clone https://github.com/galib45/thotd-recomp
   cd thotd-recomp
   git clone https://github.com/sp00nznet/pcrecomp
   ```

2. **Build the launcher only.** It needs no generated code, so you can build it
   before the lift:

   ```sh
   CC=clang cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
   cmake --build build --target thotd_launcher
   ```

3. **Extract the game from your disc image.** The launcher writes `THOTD.EXE`
   (as `game/thotd.exe`) into `game/`, and the CD audio into `game/Music/`. Use
   `--game game` so the files land in the project's `game/` folder, where the
   patch step and the game's data look for them. See the launcher section below.

   ```sh
   ./build/thotd_launcher "/path/to/HOTD.cue" --game game
   ```

4. **Patch the extracted exe.** The game quits unless it runs from a CD; the
   patch makes it accept a hard disk. The patched copy goes to `work/`, where the
   lifter reads it. The patcher finds the CD check in the file, so it works on
   any build of `THOTD.EXE`, and refuses, writing nothing, if it does not find
   the check it knows:

   ```sh
   uv run python tools/patch_nocd.py game/thotd.exe            # writes work/thotd_nocd.exe
   uv run python tools/patch_nocd.py --check game/thotd.exe    # report only
   ```

   The generated code is for the one build of the exe it was lifted from; the
   game runs it with the resources of the exe in `game/`, whichever build
   that is, but the closer the builds, the better it works. So lift from the
   `game/thotd.exe` you just extracted.

5. **Generate the C code from the patched exe** (about 2–3 minutes; the first run
   also builds a function catalogue, about 75 seconds more):

   ```sh
   uv run python scan_missing.py      # finds the code addresses only pointers refer to: writes seeds.py
   uv run python run_lift.py          # the lift
   ```

   `scan_missing.py` reads the exe's relocation table: every address stored in
   the file has an entry there, so the pointers to code are told from numbers
   that merely look like addresses. It only needs `work/thotd_nocd.exe`.

   The lift writes `src/recomp/gen/`, which is ignored by git and regenerated on
   demand. It needs only `work/thotd_nocd.exe` (step 4), and stops with a message
   if that is missing. It patches nothing. It finds the
   data tables Watcom keeps in the code section from the file's relocations
   (`tools/exe_tools.py`) and leaves them out; nothing in it is tied to one build's
   addresses. `work/` is not committed.

6. **Build the game:**

   ```sh
   cmake --build build -j"$(nproc)"
   ```

   Then run it as described under **Run** below.

## Set up the game folder from the disc (launcher)

The game needs its files in `game/`. The launcher makes that folder from the
PC CD image: the `.cue` sheet and its `.bin`, which must sit where the `.cue`
names it. Setup step 3 is this section's command with `--game game`.

```sh
./build/thotd_launcher "/path/to/HOTD.cue" --game game      # Linux, from the project root
build\Release\thotd_launcher.exe "C:\path\to\HOTD.cue" --game game      # Windows
```

Without `--game`, the launcher writes to `game\` beside its own program
(`build/game/`), which the patch step does not read. So pass `--game game` from
the project root when you set up for lifting.

It writes the disc's files (lowercase names) into the game folder, including
`thotd.exe` and `gamebios.dll`, and the CD audio as `Music/Track02.wav` ..
`Track12.wav`. Options:
`--game <folder>` (another place), `--force` (replace files already there),
`--no-music`. A file already in the game folder is kept, so running it again is
safe. The launcher only reads the disc and writes into the game folder.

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
The Setup steps apply here too, with the Windows paths. Extract the game with the
launcher, patch `game\thotd.exe` into `work\`, then lift and build. The launcher
must be built first, as in Setup step 2:

```bat
cmake -S . -B build-win -G "Visual Studio 17 2022" -A Win32
cmake --build build-win --config Release --target thotd_launcher
build-win\Release\thotd_launcher.exe "C:\path\to\HOTD.cue" --game game
uv run python tools\patch_nocd.py game\thotd.exe
uv run python scan_missing.py
uv run python run_lift.py
cmake --build build-win --config Release --parallel 4
build-win\Release\thotd_recomp.exe
```

The launcher's `Release\` output path is set by the Visual Studio generator; if
the `--target` build puts it somewhere else, use that path.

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

Known limits: the CD music is played from `game\Music\TrackNN.wav` (the launcher
makes these); set `THOTD_MUSIC_TRACE=1` to log the game's CD commands.

Known limits (earlier): the CD music (MCI `cdaudio`) was not mapped to
so there is no music on Windows; a 16-bit relaunch may leave a child process
running if the parent is killed (end it with `taskkill /F /IM thotd_recomp.exe`).

## Regenerating after changes

Most changes only touch the host code in `src/`; rebuild with
`cmake --build build`. Changes to `seeds.py` (extra function addresses found at
run time) or to `run_lift.py` need `uv run python run_lift.py` first.

## Repository layout

- `run_lift.py`: lifts `work/thotd_nocd.exe` (the CD-patched exe) to C.
- `seeds.py`: function entry points the disassembler cannot find on its own.
- `src/common/`: shared by both hosts. `game_files.c` (finding the exe, the `C:\` paths,
  the PE entry point), `gamebios.c` (the four `gamebios.dll` imports' logic), `trace.c`
  and `watcom_setjmp.c` (setjmp/longjmp for the Watcom runtime).
- `src/linux/`: `main.c` (boot), `gamebios.c` (win32hle glue), `eh_host.c` (landing pads),
  `watcom_sections.c` (initialized data the Watcom linker leaves out).
- `src/windows/`: `main.c` (native32 boot, file and resource shims), `gamebios.c` (native32 glue).
- `pcrecomp/`: the vendored runtime and lifter (pinned, not modified here).
