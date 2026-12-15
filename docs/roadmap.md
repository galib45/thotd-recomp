# Roadmap

Plans that are not done yet. Nothing here is implemented unless it says so.

## zig as the only build dependency (no uv, no Python)

Goal: a player needs only zig (and, on Linux, the SDL2, X11 and D-Bus libraries) to go from the disc
image to the game. Today the launcher's steps 2 to 4 run Python through uv, with two Python packages:
`capstone` (the x86 decoder) and `pefile`. Not started.

What runs Python today, on the way from the disc to the game:

| Step | Code | Lines |
|---|---|---|
| 2. patch the exe (no CD check) | `scripts/lifter/patch_nocd.py` | 70 |
| 3. find the code addresses | `scripts/lifter/scan_missing.py` | 118 |
| 4. lift to C | `scripts/lifter/run_lift.py`, `exe_tools.py`, `seeds.py` (data) | 885 |
| 4. lift to C (pcrecomp) | `tools/pe/pe_analyze.py`, `tools/disasm/disasm32.py`, `tools/lift/drive32.py`, `eh32.py`, `lift32.py`, `generate.py` | 7769 |

Plus `capstone` and `pefile` under them. Outside the player's path: `scripts/build_android.py` (the
Android build, which needs Gradle and a JDK anyway) and `scripts/resize_logo.py` (developers only,
after a logo change).

Steps:

1. **Our scripts first.** Port `patch_nocd.py` and `scan_missing.py`, then `run_lift.py`,
   `exe_tools.py` and `seeds.py` (a table), to C or zig, built by `build.zig` as a `lifter` program.
   The launcher runs it in place of `uv run python ...`. `patch_nocd.py` is the smallest and a good
   first test of the approach.
2. **pcrecomp's lifter, as our own port.** Nothing in `third_party/pcrecomp` is changed (`AGENTS.md`,
   rule 1). The port lives in our tree (for example `src/lifter/`) and covers only the parts this game
   uses: PE analysis, the 32-bit disassembler and function finder, the lifter (with its Watcom and
   exception-frame handling) and the C generator. pcrecomp is MIT-licensed, so a port is allowed with
   its copyright notice kept.
3. **The decoder.** `capstone` is a C library: vendor its C sources, built by `build.zig`, or use
   another C or zig x86 decoder. `pefile` becomes plain PE parsing (pcrecomp's runtime already parses
   PE headers in C).
4. **The acceptance test:** the port's `src/recomp/gen/` is byte for byte the same as the Python
   lifter's for this game's exe, and the game built from it runs as before. Keep the Python path
   until it passes.
5. Then remove uv and Python from the launcher's Requirements, `pyproject.toml`, `uv.lock` and the
   README.

Risks: about 9,000 lines of Python to port, most of them pcrecomp's lifter. The port stops following
upstream: a lifter fix in pcrecomp then has to be ported by hand, and the generated C must keep
matching the pcrecomp commit the runtime comes from (updating pcrecomp needs a re-lift). Proposing
the port to pcrecomp's maintainer, so it lives upstream, would avoid that.

## zig in place of CMake for the desktop builds

The launcher already builds with zig (`docs/building.md`). Still open: whether CMake stays for the
desktop builds at all, and what replaces it for `compile_commands.json` (clangd) and the
`update_deps` target. Android keeps CMake, which Gradle runs.

## Proposed changes for pcrecomp

For its maintainer. This project does not change `third_party/`.

- **`native32.c`: no C values live in registers across the `__asm` calls.** In `native_bridge`, keep
  the saved `StackBase`/`StackLimit` (and anything else read back after the call) in `volatile`
  locals, or make the call in a separate `noinline` function. The same check for `gen_bridge`,
  `cb_run` and `lin_run`. MSVC never keeps values in registers across `__asm`, so nothing changes
  there, and clang and clang-cl become safe without `-fno-slp-vectorize`.
- **Guest memory reads that are defined C.** `MEM16`/`MEM32` and the lifter's `*(double*)ADDR(...)`
  through `memcpy` or a 1-byte-aligned typedef, so a sanitizer or an optimiser does not assume
  alignment. Not needed today: nothing fails with UBSan off. Worth doing if an optimised build ever
  faults on it.
- **The `_MSC_VER` guard in `native32.c`**: accept clang with `-fms-extensions -fasm-blocks` on the
  gnu target, so the `-D_MSC_VER` define and the union shim are no longer needed.

## Game features

The game's modes and menus, using
[The House of the Dead ReWrithe](https://github.com/TawhidI-602/The-House-of-the-Dead-ReWrithe) as a
guide (see the README's Credits). Open ideas with notes: widescreen and resolution support
(`research/resolution-plan.md`), upscaled textures (`research/texture-upscale-feasibility.md`).
