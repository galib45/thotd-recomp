# AGENTS.md

Guidance for AI coding agents working in this repository. Read it before changing anything.

## What this project is

A static recompilation of *The House of the Dead* (SEGA, 1998, Win32, Watcom C). The
game's x86 code is lifted to C ahead of time and compiled into a native program.
Linux is the working target; the Windows build exists but has never been run on
Windows. The game binary and its data are never in the repository.

Parts:
- **Lifter** (Python, `run_lift.py`, `scan_missing.py`, `seeds.py`, `tools/`), which
  reads `work/thotd_nocd.exe` and writes `src/recomp/gen/` (about 877k lines, generated,
  gitignored, never committed).
- **Runtime/host**: `src/linux/` (win32hle, SDL2), `src/windows/` (native32, DirectDraw
  presenter), `src/common/` (shared logic, including `hotkeys.c`).
- **Launcher** (`src/launcher/`): a CUI window that extracts the game from a disc image,
  patches the exe, lifts, builds and launches. `pipeline.c` runs the steps on a worker
  thread. `portal.c` is the xdg-desktop-portal file-chooser and colour-scheme client
  (Linux only, libdbus).
- **Submodules**: `third_party/pcrecomp` (sp00nznet, the lifter and Win32 runtime) and
  `third_party/CUI` (yappologistic, the launcher's UI library).
- **Docs**: `README.md` (for players), `docs/research/windows-zig-native32.md` (open
  Windows memory-layout investigation, with probe sources in `docs/research/probes/`).

## Hard rules

1. **Do not modify `third_party/pcrecomp` or `third_party/CUI`.** The user has asked for
   this repeatedly. Work around pcrecomp in our own code (hooks such as
   `hle_screen_key_hook`, `hle_screen_frame_hook`, `hle_screen_confine`, shim
   registration order). If something needs a change there, propose it and wait for
   approval. Update submodules only with `cmake --build build --target update_deps`,
   and only when asked.
2. **Never commit or publish game files, generated C (`src/recomp/gen/`), `work/`,
   `game/`, `build*/`, or disc images.** Check `git status` before any commit.
3. **Do not run the full Recompile (lift and build) on the user's tree without asking.**
   It rewrites generated files, `seeds.py` and `work/`. Earlier an interrupted run did
   exactly that. Prefer targeted builds (`cmake --build build --target thotd_recomp`).
4. **Outward-facing or hard-to-reverse actions need approval**: pushing, publishing
   releases, installing system packages (`apt`, flatpak), installing Wine, changing
   the system's audio or input setup.
5. Report outcomes faithfully. Say what was run, what was only compiled, and what was
   never run (for example, the Windows build). Do not describe untested behaviour as
   verified.

## Build and run

Single build folder `build/`, Ninja on both platforms. The default target is the
launcher; the game is `thotd_recomp` and is excluded from the default build.

```sh
git submodule update --init --recursive        # after a fresh clone
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build                            # build/thotd_launcher
cmake --build build --target thotd_recomp      # the game (needs work/thotd_nocd.exe and src/recomp/gen/)
./build/thotd_launcher                         # GUI: pick .cue, Recompile, Launch game
./build/thotd_recomp                           # runs game/thotd.exe beside it (Linux)
```

Windows: configure and build only from an **x86 Native Tools Command Prompt for VS
2022** (the game is 32-bit).

Linux dependencies: clang or gcc, Ninja, CMake 3.20+, SDL2, SDL2_ttf, libx11-dev,
libdbus-1-dev, uv with Python 3.12+ (lifter only).

`.clangd` points at `build/compile_commands.json`. Configure with Ninja first.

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
- The Linux overlay is drawn into the game's 8-bit primary surface by a frame hook,
  saving and restoring the pixels it covers. It is a workaround: pcrecomp has no
  post-present hook. Its side effects are not fully characterised.

Written, compile-checked with zig (`x86-windows-gnu`), not run on Windows:
- `src/windows/ddraw_window.c`: F11 borderless fullscreen in the windowed presenter,
  F10 overlay drawn into the DIB, Ctrl+G grab, and the shared FPS count. The exclusive
  `--fullscreen` path has not been checked against these keys.

Not verified on Windows at all. The open question is memory layout:
- The Windows build uses pcrecomp `native32`. It needs the game's image at
  `0x00400000` (the game has a relocation table, but the lifted code uses absolute
  addresses, so the image must not move).
- Under Wine (GE-Proton 11-7 and 11-12), `0x00332000` to about `0x00430000` is always
  committed in a new process, so `0x00400000` is never free there. Build options
  (`--stack`, `--image-base`, `--no-dynamicbase`) do not change this.
- Upstream `sp00nznet/hotd-recomp` links `/STACK:0x1000000` and maps the image in
  `main()`, with no process-start hold. Our tree uses a 256 KB stack and a relaunch
  that holds the range. Our comment says a 16 MB stack takes `0x00400000`, which
  contradicts upstream. Neither is verified on Windows.
- The fix must be decided by running on a real Windows machine. See section 8 of
  `docs/research/windows-zig-native32.md` for the test plan.

Zig as a bundled Windows toolchain was explored. native32 compiles and links with
`zig cc -target x86-windows-gnu -fms-extensions -fasm-blocks`, after a guard in
pcrecomp's `native32.c` is relaxed. The guard change is not in the repository. The
user chose to stay with the current toolchain for now.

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

## Things not to assume

- The Windows build behaves like the MSVC build. It has not been run.
- The zig toolchain works end to end. Only compile and link were checked.
- `thotd.exe` on disc equals `work/thotd_nocd.exe` except for the CD check. Only the
  two bytes the patch changes are known.
- `gamebios.dll` is needed. The lifter no longer uses it. The launcher still copies it.
- The generated code matches the current pcrecomp commit. Updating pcrecomp requires
  a re-lift.

## Credits and licensing

Dependencies and reference projects are credited in `README.md`. Some references are
not licensed for reuse (see the ReWrithe note in the README). Check a repository's
license before copying code from it. The project's own code has no license file yet.
The README states how the generated C is treated (derivative, never committed).

## AI use

Parts of this repository were written by AI models (Claude, DeepSeek, Qwen), directed
by the maintainer. Human review is partial. Say so in changes that touch behaviour
you could not run.
