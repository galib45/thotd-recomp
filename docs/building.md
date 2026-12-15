# Building: how the zig build works

For developers. Players only need the README's "Install and build".

`build.zig` builds the game (`recomp`) and the launcher (`launcher`) for the host it runs on:

- **Windows**: the 32-bit game, `x86-windows-gnu`, on pcrecomp's `native32` runtime (the real Win32 API).
- **Linux**: the 64-bit game on pcrecomp's `win32hle` runtime, with SDL2 and SDL2_ttf found by
  `pkg-config`; the launcher with X11 and D-Bus.

The launcher's Recompile runs `zig build recomp`. CMake (`CMakeLists.txt`) still builds the same
programs, and it is what the Android build uses (`scripts/build_android.py`, through Gradle).

## Commands

```sh
zig build launcher -Drelease --prefix build/linux --cache-dir build/linux/zig-cache
zig build recomp   -Drelease --prefix build/linux --cache-dir build/linux/zig-cache
```

| Option | Effect |
|---|---|
| `-Drelease` | ReleaseFast. Without it the build is Debug. |
| `-Dgen-opt=false` | `src/recomp/gen/` at `-O0`: a fast build, a slow game. The launcher's "Optimise the recompiled code" box sets it. |
| `-Dtrace=true` | The call-trace hooks (`RECOMP_TRACE`), for `--calltrace FILE`. Rebuilds all of the lifted code. |
| `--prefix build/<platform>` | Where the programs go: the launcher and the game side by side. |
| `--cache-dir` | `build/<platform>/zig-cache`; under WSL `~/.cache/thotd-recomp/zig-cache`, because zig's cache fails with AccessDenied on a Windows drive (`/mnt/...`). |

`recomp` needs the lift first (`src/recomp/gen/`, made by the launcher's Recompile or by
`scripts/lifter/run_lift.py`). `build.zig` lists the generated files itself, so a new lift needs no
change to it.

## What `build.zig` must keep

The investigation behind each point is in
[`research/windows-zig-native32.md`](research/windows-zig-native32.md).

1. **No UBSan for the game** (`.sanitize_c = .off`). zig turns it on in Debug builds, and the lifted
   code reads guest memory through misaligned `double*` and `uint32_t*`, as x86 allows. UBSan stops
   the game at the first one (exit code 3).
2. **`native32.c` without the SLP vectoriser** (`-fno-slp-vectorize` on that file only). Optimised,
   clang kept `native_bridge`'s saved TEB stack bounds in `xmm0` across the `__asm` block that calls
   Windows. The call clobbers `xmm0`, but clang's MS-style asm counts as clobbered only the registers
   the asm names. The TEB got garbage bounds and the game died in `CreateWindowExA` (exit code
   `0x80000001`). Found with `-mllvm -opt-bisect-limit`: the first bad step is
   `slp-vectorizer on native_bridge`.
3. **A baseline CPU**: Pentium 4 (SSE2) on Windows, generic x86-64 on Linux, not zig's default of
   the build machine's CPU, so the programs run on other PCs. SSE2 also keeps `double` at 64 bits, as
   the lifted x87 code expects.
4. **Windows: MSVC-style C for native32.** `-fms-extensions -fasm-blocks -fwrapv`,
   `-D_MSC_VER=1944 -D_M_IX86=600` (native32.c accepts only MSVC), the header shim
   `src/windows/zig/zig_msvc_compat.h` (keeps mingw's unions anonymous, as MSVC's headers have them)
   and `src/windows/zig/intrin/intrin.h` (`__rdtsc`, `__cpuidex`).
5. **Windows: the layout.** Image base `0x60000000`, no dynamic base, a 256 KB main-thread stack:
   the game's own image must sit at `0x00400000`, so the host stays away from it.
6. **Linux: renames instead of the linker's `--wrap`.** zig's build system has no `--wrap`, which
   CMakeLists.txt uses for the overlay (`SDL_RenderPresent`), the replay's virtual clock
   (`clock_gettime`, `time`) and the five renderer writers. `build.zig` renames at compile time: the
   callers are compiled with `X` renamed to `__wrap_X`, and the file that defines `__wrap_X` with
   `__real_X` renamed to `X`. Windows already renames the writers' calls this way (to `nx_sub_X`).
   The file that defines the writers is found by its definition line and is not renamed.

## State (zig 0.17.1)

- **Windows** (the maintainer's Windows 11 machine): a Debug build played the menus, a stage and the
  hotkeys (reported by the maintainer). A release build shows the attract mode at 55 to 60 game
  frames/s with native 2x (20 s runs).
- **Linux** (WSL Arch on the same machine, under Xvfb): release builds of both; the game runs the
  attract mode with native 2x at 60 game frames/s (25 s), and the launcher opens. Not yet run on a
  native Linux desktop.

Still to do: a full play-through of each release build, and the Windows checks listed in
`AGENTS.md`.
