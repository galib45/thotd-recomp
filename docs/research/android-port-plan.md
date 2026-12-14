# Android port: feasibility and plan

Status: **Stage 1 passed** (2026-12-12): the game boots and runs its attract
mode in an x86_64 emulator; nothing tested on a phone or on arm64 yet. The
deliverable is a game APK (`thotd_recomp`), not the launcher; the launcher,
the lifter and the disc extraction stay on the desktop.

## Stage 1 result (2026-12-12)

Built with `scripts/build_android.sh x86_64` (3 min 41 s cold, `-O3` lift),
pushed `game/` without `Music/`, ran on the AVD `thotd_test` (Android 16
x86_64, 2400x1080, headless) (**run**):

- APK 19 MB: `libmain.so` 16.9 MB, `libSDL2.so`, `libSDL2_ttf.so`, no game data.
  Linked with `--no-undefined`, LOAD segments aligned to 16 KB.
- logcat: exe mapped at `0x00400000`, 172 imports bound, 0 unresolved;
  `SetDisplayMode(640x480x8)`; renderer `opengles2`; audio `openslES 44100 Hz`.
  The attract demo draws correctly (screenshots), the F10 overlay draws with
  `/system/fonts/Roboto-Regular.ttf`, and the process was alive after 4 minutes
  with no fatal lines.
- Problems found and fixed: (1) folders made by `adb push` are owned by the
  shell user, mode 0770, so the app could not read `thotd.exe`:
  `scripts/android_push_game.sh` pushes and then runs `chmod -R a+rwX`;
  (2) SDL ignored the manifest's landscape for a resizable window: fixed with
  `SDL_HINT_ORIENTATIONS` in `src/android/main.c`.
- Open: the emulator's host-side GL (`-gpu swiftshader_indirect`) segfaulted
  the emulator process when the game started drawing; `-gpu guest` works.
  Not seen on a device (none tested). The status bar covers the overlay's
  first line (immersive mode, Stage 6). Whether `adb shell input keyevent`
  SPACE reached the game was not confirmed. No frame rate measured yet.

## Game data in the APK (2026-12-12, at the maintainer's request)

This replaces the earlier "no game data in the APK" decision. `scripts/build_android.sh`
now packs `game/` into the APK by default (`--no-music` leaves out `Music/`,
`--no-data` packs nothing and the folder is pushed with
`scripts/android_push_game.sh`). The disc's installer files are left out. An
APK's assets are zip entries, not files, and the game opens its data with
ordinary file calls, so `src/android/bundle.c` unpacks them on the first start
into the app's internal storage (`<internal>/game`), behind a progress bar.
`assets/game.list` carries a stamp, which is written last, so an interrupted
unpack runs again and so does an APK with changed data. Existing `*.cfg` files
(settings, scores) are never overwritten.

Measured (**run**, x86_64 emulator, all data including Music): 209 files, APK
429 MB (WAVs stored, the rest deflated), `adb install` 26 s, first-start
unpack of 522 MB in 8.1 s, a second start skips it. The device then holds the
data twice (APK + unpacked, about 950 MB). A phone's flash will unpack more
slowly than this PC's SSD; not measured.

**Found: the CD music is silent on Android.** SDL2's Android audio allows one
open device; pcrecomp's `dsound.c` opens it first, so `music.c` gets "Audio
device already open". Bundled `Music/` costs 360 MB and plays nothing until
the music is mixed into the effects device (a host change, e.g. wrapping the
device's callback at link time; pcrecomp unchanged). Until then `--no-music`
is the sensible build.

## Disc import, music, arm64 (2026-12-12, later)

- **arm64**: the first phone test (a realme 8, arm64) refused the APK as "not
  compatible": it was built for x86_64 only. `scripts/build_android.sh` builds
  `arm64-v8a,x86_64` by default; the universal APK is 36 MB. Not yet run on a phone.
- **Disc import is now the default** (the bundled data above is `--with-data`).
  With no game data, the app asks for the player's `.cue` and `.bin` in the system
  file picker (`ACTION_OPEN_DOCUMENT`, both selected; a folder picker is not used
  because Android 11+ refuses the Download folder's root). `ThotdActivity.java`
  opens the `.bin` and writes the app's copy of the cue sheet naming it
  `/proc/self/fd/N`; `src/launcher/disc.c` (one Android addition: it `dup`s that
  descriptor) writes the data track and `Music/TrackNN.wav` to `<internal>/game`
  on a thread while `src/android/ui.c` draws progress; `.import_done` is written
  last. The exe is not patched: the lifted code (already patched) runs, the disc's
  exe is mapped for its resources. **run** (x86_64 emulator, the user's
  `HOTD.cue`/`HOTD.bin`, picker driven with adb): 224 files and 11 tracks in 2.2 s,
  the game boots to the SEGA logo; a second start skips the import. On the device:
  the disc's 513 MB once (no second copy in the APK).
- **Music**: `-Wl,--wrap=SDL_OpenAudioDevice` (Android only) gives dsound's device
  a callback that runs dsound's mixer and then adds the CD track
  (`src/android/audio_mix.c`, `music_mix_into` in `src/linux/music.c`), clipped.
  **run**: logcat shows the hook and "the track plays through the effects device"
  (samples mixed). The emulator ran with `-no-audio`: **not heard**.

## Stages 2 and 3: settings, touch, on-screen buttons (2026-12-12)

- **Settings** (`hostmenu.c`): on Android no Window row; full screen applied at the
  first present (it also hides the status bar); Native 2x on a first start. The
  panel and the F10 box are drawn `touch_ui_scale` (height / 540) times larger and
  `hp_hit` scales back; the panel's height follows its rows; the F10 box shows the
  FPS only and sits under the buttons. Back opens and closes the panel
  (`SDL_HINT_ANDROID_TRAP_BACK_BUTTON`, `hotkeys.c`).
- **Touch** (`src/android/touch.c`): an event filter chained in front of the panel's
  queues `SDL_FINGER*` and drops SDL's mouse copies; pcrecomp's poll hook (game
  thread) turns them into input. A finger on the picture aims and fires; beside it
  (the bars) is the right button, which reloads; buttons Settings, FPS, Pause (Esc),
  Start (Enter) in the bars.
- **Finding: the game's cursor is its own.** It is the sum of the DirectInput
  movement it reads (`GetDeviceState`, non-exclusive), held inside the screen, and it
  starts a menu at its top left. Placing the pointer by position (pcrecomp's absolute
  mouse) moves it by the difference from pcrecomp's cursor, not to the place; on the
  desktop too (**run**, Xvfb: one jump of the pointer to a menu item left the hand
  where it was; gradual movement worked; one frame's movement of a full screen width
  is taken whole and stops at the edge). Touch therefore aims by movement only: far
  to the top left (the edge stops it at 0,0), then the finger's point, each in its own
  frame (frames counted at each present), then the button, held at least 60 ms.
  Cost: two frames from a tap to the shot.
- **run** (x86_64 emulator, adb taps): Start button opens the menu; a tap on "PC Mode"
  opens it with the hand under the tap; a tap on a small arrow changes the character;
  in a stage two taps empty G's two-round chamber ("RELOAD"), a tap in the bar
  reloads; the panel opens by touch, ">" sets Native 3x, Back closes it. The desktop
  panel is unchanged (Xvfb). Not done on a phone; the two-frame delay is not tuned;
  the game is not paused while the panel is open (as on the desktop).

## Compose screens, launcher, joystick controls (2026-12-12, on the phone)

Device: realme 8 (RMX3085, LineageOS, Android 14, Helio G95, 8 GB, 2400x1080 at 480 dpi).

- **Performance (run, phone):** 60 game frames/s at native 2x in the attract demo, the
  menus and a stage (`[native]` 59.6-60.1, dips to 48-56 while a scene loads);
  the worker rasterizes in 7-16 ms. Stage 4's question is answered for this phone.
- **Compose:** the host's screens are Jetpack Compose (Kotlin) in a `ComposeView`
  over SDL's surface. SDLActivity is a plain Activity: `ThotdActivity.kt` gives the
  view tree a lifecycle and a saved-state registry. SDL's Java is unchanged. Removed:
  the SDL-drawn Android screens (`ui.c`), buttons and panel scaling, and tap-to-aim.
- **Launcher:** "Ready to play" or "No game data yet", Import disc image (again),
  Play, Quit. `SDL_main` waits for its requests (`src/android/bridge.c`); the game
  starts only on Play. An import shows a progress bar and the current file.
- **Controls** (`Ui.kt`, `src/android/controls.c`): a joystick moves the game's
  cursor by movement (`hle_input_motion`, 700 game px/s at full deflection, quadratic);
  Shoot (left button) and Reload (right button); Pause (Esc) in a stage, Start (Enter)
  in menus; Settings, FPS. In menus Shoot reads Click and Reload and Pause are hidden.
- **Menu or stage:** two of the game's variables, found by snapshotting its memory
  (`tools/mode_probe/`): dword `0x5CED94` is 1 in a stage (paused too), 0 in menus,
  the title and the demo; `0xC64CA0` is 1 only while paused. Checked on two routes
  (PC Mode; Arcade, pause, Exit, Options). They belong to this disc build.
- **run:** emulator: fresh install, launcher, import with progress (2.5 s), back to
  the launcher with Play (no auto-start), Play, Back opens the settings. Phone (the
  maintainer playing): launcher waited for Play; menu showed Click and Start; a stage
  showed Pause, Reload, Shoot; 60 fps. Not run: an import on the phone with this
  build, the joystick knob fix (built after the phone test).

## Touch aiming replaces the joystick (2026-12-12, after the phone test)

The maintainer found the joystick hard to play with. Now: a finger anywhere off the buttons
puts the game's cursor at its place on the 4:3 picture (clamped to its edge) and a drag moves
it along; touching never fires. Shoot (Click in menus) fires; a press that comes while the
cursor is still on its way waits until it is there. Reload is at the bottom left. Placement
uses the corner homing (two frames; the cursor shows at 0,0 for one frame), frames counted by
the frame hook. **run** (emulator): a tap on "PC Mode" moved the hand there without clicking,
Click opened it; a drag onto the arrow under "Rogan" and Click changed the character to G.
Installed on the phone; not yet played there.

Libraries looked at: Swordfish90/RadialGamePad (Lemuroid's pads) is GPL-3.0 and gamepad-only
(sticks, crosses, buttons; no pointer); GamepadMan, VirtualGamePad and GlassPad make a phone a
controller for another device or a system-wide pad. None fits a light-gun pointer. The
cricket07 port's `TouchOverlay.java` is its own View (MIT) with a relative touchpad for menus.
The Compose overlay stays.

## Aiming by the cursor's own place (2026-12-12, after the second phone test)

On the phone a touch moved the hand in menus but not the crosshair in a stage. On the desktop
(Xvfb) a stage takes every movement whole, held at the edge, like the menus, so the method was
sound; the timing was not: the corner push and the move out went one presented frame apart, and
at the phone's 60 Hz both reached one read during a stage (the emulator presents about 30 Hz,
where it worked). Not seen directly on the phone; the fix removes the timing either way.

The cursor's place is in memory: dwords `0x12FDB90`/`0x12FDB94`, x and y in game pixels, 0-639 and
0-479 (found by moving it in known steps and comparing snapshots; they follow the menu hand too).
`controls.c` now sends the difference to the target and waits until the cursor has changed (or
6 frames) before the next correction, so it follows the game's own read rate; no corner, no
flicker. If the cursor does not answer twice, the corner method is used. Shoot waits until the
cursor is on target (or 8 frames). **run** (emulator): taps in menus and a stage reached their
targets in 20-50 ms, and a drag ended where the finger did. Installed on the phone, not yet played.

## Drag aiming (2026-12-12, after the third phone test)

The phone's log showed taps placed the cursor exactly (e.g. touch 594,325, cursor 594,325),
but playing, the jump to the thumb on touch-down was hard to aim with, while the slide's
movement felt right. Now the default (Aiming: Drag): a finger going down stores the cursor's
place (`0x12FDB90`/`0x12FDB94`) and moves nothing; sliding moves it from there by the finger's
movement (a picture's width of finger is the screen's width of cursor), through the same
correction loop; Shoot fires at once. Touch point (the previous behaviour) is the other option,
saved in the app's preferences. **run** (emulator): a tap left the cursor at 320,240; a slide of
+225,+100 screen pixels moved it to 418,284 (+100,+44 expected); the slide back returned it to
319,240. Installed on the phone, not yet played.

## Decisions (2026-12-12: the recommended options)

Local APK builds only (the APK must not be shared: it now carries the game's data), no Play Store; `arm64-v8a`
for devices plus `x86_64` for the emulator; `minSdk 24`; touch position = aim,
tap = fire; small on-screen Settings/Pause/Start/FPS buttons; `Music/`
optional; minimum 2 GB RAM and a recent big core, documented rather than
tuned for 1 GB devices.

Evidence labels: **run** (observed by running), **read** (read in the code or
in pcrecomp's docs), **compile** (cross-compiled for `aarch64-linux-android`
with the installed NDK), **measured** (timed on this machine).

## 0. Bottom line

It is feasible, and the hard part is already portable:

- The lifted code is plain C with a software x87 FPU and no inline assembly or
  x86 intrinsics (**read**). All 29 real generated files compile for
  arm64-v8a at `-O3` in 52 s on 8 cores, 29 MB of objects (**compile**).
- pcrecomp's Win32 runtime (`runtime/win32hle`) is POSIX + SDL2 C. Every
  non-SDL file compiles for arm64, and the five SDL files compile once SDL2's
  and SDL2_ttf's headers are on the include path (**compile**).
- pcrecomp already lists Android (arm64, x86_64) as a supported target and
  ships a build recipe and a Gradle flow for it (**read**,
  `third_party/pcrecomp/docs/PORTS.md`, `ports/recipes/build_android.sh`).
- The installed machine already has the toolchain the recipe asks for: SDK
  with NDK 27.2.12479018, CMake 3.22.1, build-tools, emulator and x86_64
  system images (**run**).

What is genuinely new work is the **Android host**: where the game lives, how
touch aims and fires, the on-screen controls, the APK build, and proving the
frame rate on a phone. The main technical risk is performance on ARM, and the
main non-technical risk is distribution (the APK contains lifted code and
needs the user's own game files).

Rough effort for one developer who knows this tree: **13-21 working days**
(2.5-4 weeks), with a device go/no-go after Stage 1.

## 1. What the codebase gives us

### 1.1 The lift is portable C, not x86 machine code

`src/recomp/gen/` is 30 files, 876,903 lines, 45 MB. Each `sub_XXXXXXXX`
function is C over a global register file (`g_eax` ...), `MEM32` loads and a
software x87 stack (`g_st[8]`, `g_fpu_cw`) in
`runtime/recomp32/recomp_types.h`. There is no `__asm`, no `_mm_*`, no
`x86intrin.h` in generated code; `__rdtsc` has an arm64 fallback there
(**read**).

Measured cross-compile (**compile**):

| Step | Command | Result |
|---|---|---|
| One generated file | `clang --target=aarch64-linux-android24 -O3 -fwrapv -c recomp_0000.c` | 2.1 s, 659 KB object |
| All real files | same, 29 files, `xargs -P8` | 52 s wall, 29 MB objects, 0 errors |

`recomp_part.c` (the part-DLL variant) fails only because it uses
`__declspec(dllexport)`; pcrecomp's `pcrecomp_gen_sources` already excludes
that file from a single-image build (**read**).

### 1.2 The runtime is portable

`runtime/win32hle` is C over POSIX + SDL2. Files that include SDL2:
`screen.c`, `present.c`, `dsound.c`, `gdidc.c`; the rest have no platform
dependency. Compile test for `aarch64-linux-android24` (**compile**):

- `guest_mem`, `host_lite`, `d3d_raster`, `kernel32`, `kernel32_ext`,
  `user32`, `gdi32`, `ddraw`, `d3d`, `module`, `pe_loader`, `storage`,
  `hle_path`, `dinput` — OK
- `screen`, `present`, `dsound`, `gdidc` — OK with SDL2 2.32.10 and
  SDL2_ttf 2.22.0 headers on the include path.

The runtime already has Emscripten and macOS branches, and `recomp_types.h`
has an arm64 branch for `__rdtsc` (**read**). The 4 GB guest address-space
reservation (`guest_mem.c`) is fine on a 64-bit Android process, which has a
512 GB address space; it is not possible on `armeabi-v7a`, so 32-bit ARM is
out.

### 1.3 What still has to change

| Area | Now (Linux) | Android |
|---|---|---|
| Finding the game | `readlink("/proc/self/exe")` then `game/` beside it (`src/linux/main.c`) | `/proc/self/exe` is `app_process`; use an app path (`SDL_AndroidGetExternalStoragePath()` or a JNI path) |
| Game data | `game/` beside the binary, `chdir` + `C:` mapped there | copy the folder into the app's external files dir once, then `chdir` as before |
| Settings | `$XDG_CONFIG_HOME` / `$HOME/.config` (`hostmenu.c`) | `SDL_GetPrefPath()` (internal storage), or the app files dir |
| Overlay/panel font | `popen("fc-match ...")` (`overlay.c`) | no fontconfig; use `/system/fonts/Roboto-Regular.ttf` (and Noto/Droid fallbacks) |
| Keys | F9/F10/F11/Ctrl+G (`hotkeys.c`) | no keyboard; on-screen buttons + Android Back |
| Aim/fire | SDL mouse | touch → virtual light gun (see 1.5) |
| Window | windowed/fullscreen, resize | always fullscreen; hide the panel's Window row |
| Lifecycle | none | SDL pauses audio itself; guest keeps running (frozen by Android when cached) |

Everything else — `host_shims.c`, `gamebios.c`, `eh_host.c`,
`watcom_sections.c`, `music.c`, `hotkeys.c`'s SDL logic, `overlay.c`,
`hostpanel.c`, `nxrender.c` — compiles unchanged for arm64 (**compile**).

### 1.4 Performance evidence

Measured on the desktop build (`-O3` generated code, `THOTD_NATIVE=2`, Xvfb)
(**measured**): 60 game frames/s, the game thread ~31% of one i3-1215U core,
the worker ~10%, and llvmpipe (Xvfb's software GL) about 2.6 cores. On a
phone there is no llvmpipe; the SDL renderer uses the GPU.

`docs/research/performance.md` (**run**) says the game's own rasterizer is
43-53% of the main thread. Native 2x skips it, so native mode is also the
cheap mode. The risk is ARM core speed and the 8-bit-to-RGB conversion each
frame, not the polygon count.

Plan: build with `-DPCRECOMP_GEN_OPT=ON` (the user's desktop build already
does), default Native to 2x on Android, and measure with the existing
`[native]` line in logcat. Fallbacks if a phone misses 60: native 3x/4x to
shift work to the worker threads, then native off with the game's rasterizer,
then accept 30 fps-style pacing.

### 1.5 Input: the game reads a relative DirectInput mouse

The game creates a DirectInput mouse with `DIDF_RELAXIS` (**run**, `HLE_DITRACE=1`:
"16 bytes, 7 objects, flags 2"). pcrecomp turns SDL mouse events into both
Win32 messages and DirectInput deltas; for a relative device it reads
`hle_input_raw`, which accumulates `position - previous position`
(`user32.c:731`). pcrecomp also warps the desktop pointer to the game's cursor
each frame, so absolute desktop motion becomes a correct delta.

Touch plan: do not rely on SDL's touch→mouse synthesis (its relative mode
makes the game a trackpad). Add an Android event filter that sees
`SDL_FINGER*`, maps the finger through the 4:3 picture rectangle to game
pixels, and calls `hle_input_mouse(WM_MOUSEMOVE, gx, gy)`; pcrecomp computes
the delta that lands the game cursor exactly under the finger. A tap sends
`WM_LBUTTONDOWN/UP` at that point, so *touch position = aim, tap = fire*.

This needs the picture rectangle (`g_dst` is static in `screen.c`). Compute
the same 4:3 fit in the Android host, or use the existing
`hle_screen_crop_hook`/`hle_screen_gl_picture` knowledge. Do not modify
pcrecomp.

### 1.6 Data, executable, legal

- `game/` is 526 MB: `art/` 149 MB, `Music/` 362 MB, `thotd.exe` 8.5 MB
  (**run**). Music is optional: a missing track is skipped
  (`cdmusic.c`/`music.c`), so a 164 MB install works.
- The lift must happen on the desktop; Android cannot run `uv`/the lifter.
  The APK therefore embeds `src/recomp/gen` built from the **user's own**
  patched exe, and at runtime needs the same `thotd_nocd.exe` for its PE
  resources (**read**, `src/linux/main.c`).
- Consequence: the APK cannot be built from the public repo alone (no
  generated code) and must never contain game data. It is a local build for
  people who own the game, not a Play Store item. The lift output is
  derivative, as the README's legal section already says.
- A future on-device step could reuse `src/launcher/disc.c` (portable C) and
  a C port of `tools/patch_nocd.py` to accept a `.cue` and patch `thotd.exe`
  on the phone; the lift still stays on the desktop.

### 1.7 Toolchain already installed

`/mnt/data/installed/android-sdk`: NDK 27.2.12479018, CMake 3.22.1,
build-tools 34-37, platforms android-35/36/37, emulator, adb 37.0.3, x86_64
system images (android-36.1). No AVD created yet (**run**). This matches
pcrecomp's `android.Dockerfile` (SDK 34, NDK 27.2, CMake 3.22.1, SDL2
2.32.10), so its recipe can be reused without Docker.

## 2. Target architecture

```
APK (arm64-v8a, optionally x86_64)
├── lib/<abi>/libmain.so      our game + win32hle + src/recomp/gen + SDL2/SDL2_ttf (static)
├── classes.dex               SDLActivity (Java, from SDL2's android-project)
└── res/, manifest            landscape, fullscreen, no permissions

/data/data/<pkg>/files/        settings (SDL_GetPrefPath)
/storage/emulated/0/Android/data/<pkg>/files/game/   user's game files (526 MB or 164 MB)
```

- `minSdk 24`, `targetSdk 35`, NDK r27, `-Wl,-z,max-page-size=16384` for
  16 KB page devices, `arm64-v8a` plus `x86_64` for the emulator.
- SDL2 2.32.10 and SDL2_ttf 2.22.0 (vendored freetype) are built from source
  by the Gradle project, as pcrecomp's recipe does. No system SDL on Android.
- New host code in `src/android/`:
  - `main.c` — boot: game folder discovery, shims, `hle_screen_open`,
    `SDL_main` entry (SDL2's `SDL_main.h` renames `main` on Android),
    touch/back installation.
  - `input.c` — the finger filter, aim/fire mapping, on-screen controls.
  - `paths.c` — data dir, settings dir, font path, first-run check.
- Shared code stays in `src/common/` and the existing SDL host files; the
  Android host compiles `src/linux/{host_shims,gamebios,eh_host,music,
  watcom_sections,overlay,hostpanel,hostmenu,hotkeys,nxrender}.c` (or those
  files move to `src/sdl/` in a later cleanup).
- The top-level `CMakeLists.txt` gets an `if(ANDROID)` branch that builds only
  `thotd_recomp` as a shared library (`libmain.so`) and skips CUI and the
  launcher; the Gradle project adds this directory as a subdirectory, so the
  game has one source list.

## 3. Stages

Each stage ends with something runnable and a check; stop and reassess if a
stage fails its check.

### Stage 0 — decisions (0.5 day)

Settle the questions in section 7 (ABI, data import, touch scheme, music,
distribution). No code.

### Stage 1 — build and boot in the emulator (3-5 days)

1. Add `android/` (Gradle project from SDL2's `android-project` template:
   `app/build.gradle`, `AndroidManifest.xml`, `app/jni/CMakeLists.txt`,
   `app/src/main/java/org/libsdl/app/*` from SDL2, `gradlew`).
2. Add `scripts/build_android.sh` modelled on
   `pcrecomp/ports/recipes/build_android.sh`: stage `$SDL2_SRC` and
   `$SDL2_TTF_SRC` into `android/app/jni/`, write `local.properties`, run
   Gradle, copy the APK to `build-android/`.
3. Add a minimal `src/android/main.c` that uses a temporary fixed path
   (`/sdcard/Android/data/<pkg>/files/game`), maps the exe, opens the window
   and enters the lifted entry.
4. Build `x86_64`, install in an emulator (API 36 x86_64), push a desktop
   `game/` folder with `adb push`, and look for the SEGA logo and menu.

Check: the menu appears in the emulator and `logcat` shows our
`[host]`/`[screen]` lines. **This is the go/no-go.** If the lift or win32hle
fails to link or the window stays black, stop and report before Stage 2.

### Stage 2 — paths, settings, font (1-2 days)

- `src/android/paths.c`: game dir from the app's external files dir; settings
  via `SDL_GetPrefPath`; font list (`Roboto-Regular.ttf`, `NotoSans-Regular`,
  `DroidSans`); a clear "game files not found" message with the expected path.
- `hostmenu.c`: `#ifdef __ANDROID__` settings path; hide the Window row and
  the F11 line; default Native 2x on first run.
- `overlay.c`: in `system_font_path`, try the Android paths before
  `fc-match`, and skip `popen` on Android.
- First run: if the game folder is missing, show a short instructions screen
  (or exit with a logcat line) instead of a black window.

Check: the F9 panel opens by touch, changes Native/Filter, the settings file
is written under the app's files dir and survives a restart, and the panel
text uses the system font.

### Stage 3 — touch input and on-screen controls (2-3 days)

- `src/android/input.c`: `SDL_SetEventFilter` that, while the panel is
  closed, converts `SDL_FINGER*` to `hle_input_mouse` calls (aim + fire) and
  swallows the synthesized mouse events; while the panel is open, passes
  touches to the panel (new `hp_pointer(x, y, down)` in `hostpanel.c`, reusing
  `hp_hit`/`hm_step`), so the panel works by tap.
- Picture-rect mapping: same 4:3 fit as `screen.c` (window size, 640x480,
  letterbox/pillarbox). Disable pcrecomp's confinement/relative mode on
  Android (`hle_screen_confine(0)`, no `SDL_SetWindowMouseRect`).
- On-screen controls drawn by `overlay.c`, hit-tested by `input.c`:
  **Settings** (panel), **Pause** (Esc), **Start** (Return), **FPS** (F10).
  They hide while the panel is open.
- Android Back (`SDL_SCANCODE_AC_BACK`) opens the panel; a second press
  closes it. A long-press or a "Quit" row can exit.
- Verify that the game's menus (mouse-driven), Arcade start, aiming, firing,
  reload and pause all work with touch only.

Check: on the emulator and a real phone, a run from the menu into Arcade with
taps only; the crosshair sits under the finger; tap fires at the crosshair;
Pause/Continue works.

### Stage 4 — performance (2-4 days)

- Default `THOTD_NATIVE=2` from the settings file; build with
  `PCRECOMP_GEN_OPT=ON`; keep `-fwrapv`.
- Measure with the `[native]` line (logcat) on: emulator (x86_64), a
  mid-range arm64 phone, and one low-end device if available.
- If short of 60: try native 3x/4x (moves work to the worker threads), check
  whether the 8-bit→RGB conversion or `SDL_UpdateTexture` dominates
  (`perfetto`/`simpleperf`), and consider a NEON path for the palette
  conversion and the scaler.
- Decide the minimum device spec and document it.

Check: steady 60 game frames/s in gameplay on the reference phone at native
2x, or a documented, deliberate fallback (e.g. 30 fps on low-end).

### Stage 5 — lifecycle, audio and robustness (2-3 days)

- Background/foreground: SDL pauses the audio device itself; confirm music and
  effects resume. The guest keeps running until Android freezes the process;
  if that causes state corruption on resume, add a pause gate in a host hook.
- Audio focus and headphones: SDL handles the focus request; test a phone call
  or another app taking audio.
- Rotation is locked to landscape; test a display with a notch/cutout (the
  4:3 picture is centred, so it is safe, but controls must stay clear).
- Storage: no permissions needed for the app's external files dir; test a
  reinstall (data survives? the folder is removed on uninstall) and document
  the copy step.

Check: background for a minute, return, game and audio continue; the picture
still fills the screen.

### Stage 6 — packaging, import and docs (2-4 days)

- App icon, name, version, immersive mode, `android:screenOrientation=
  "sensorLandscape"`, `configChanges` for the SDL activity.
- Import, in order of effort:
  1. documented `adb push`/MTP into `Android/data/<pkg>/files/game` (MVP);
  2. a Storage Access Framework folder picker (Java) that copies the folder
     into the app dir with a progress bar;
  3. optional: read the `.cue` on device using `src/launcher/disc.c` + a C
     port of `patch_nocd.py`, so the phone can prepare its own data.
- README section ("Android") with the build steps, the data copy, the
  controls, the legal note, and the untested-device list; AGENTS.md gets the
  Android host notes and the Windows/Linux parity table.
- `.gitignore`: `build-android/`, `android/app/jni/SDL*`,
  `android/local.properties`, `android/.gradle/`.

Check: a clean clone + a user's `game/` + `scripts/build_android.sh` produces
an APK that installs and runs on the phone; the README steps work from
scratch.

### Stage 7 — optional / later

- Widescreen (the separate `docs/research/resolution-plan.md` line of work):
  a phone is 16:9-20:9, so a 4:3 picture wastes a third of the screen; the
  widescreen plan's hor+ work would fill it. Not a prerequisite.
- Hardware gamepad support (SDL already delivers it; map to the mouse/keys).
- An in-app "import from .cue" flow (Stage 6.3).
- A `ports/ports.conf` + `ports/targets.tsv` entry so
  `pcrecomp/ports/setup-consoles.sh` builds the APK in Docker like SkiFree.
- Split APKs per ABI if the universal APK is too large.

## 4. Files touched (estimate)

| File | Change |
|---|---|
| `android/` (new) | Gradle project, manifest, Java, `app/jni/CMakeLists.txt`, `gradlew` |
| `scripts/build_android.sh` (new) | stage SDL2/SDL2_ttf, Gradle, copy APK |
| `src/android/main.c`, `input.c`, `paths.c` (new) | the Android host |
| `src/linux/hostpanel.c` | export `hp_pointer(x, y, down)`; hide the Window row |
| `src/linux/hostmenu.c` | `SDL_GetPrefPath` on Android; default Native 2x |
| `src/linux/overlay.c` | Android font paths; draw the on-screen buttons |
| `src/linux/hotkeys.c` | no F-keys on Android; Back and buttons instead |
| `CMakeLists.txt` | `if(ANDROID)` branch: `libmain.so`, skip CUI/launcher |
| `.gitignore`, `README.md`, `AGENTS.md` | build dirs, Android section, host notes |

No changes to `third_party/pcrecomp` or `third_party/CUI` are planned.

## 5. Risks

| Risk | Likelihood | Impact | Mitigation |
|---|---|---|---|
| ARM frame rate below 60 | Medium | High | Native 2x default (skips 43-53% rasterizer work), `-O3` generated code, worker threads for 3x/4x, NEON for palette/scaler, documented minimum device |
| Link/boot failures in the NDK/SDL2 Gradle flow | Medium | High | Stage 1 gate in the emulator; reuse pcrecomp's recipe and versions |
| Touch mapping feels wrong (relative dinput, 4:3 bars) | Medium | Medium | Dedicated finger filter, picture-rect mapping, test tap/drag on a phone; fall back to a visible aim reticle if needed |
| Two SDL audio devices (effects + CD music) misbehave on Android | Low | Medium | Test; if needed, mix music into the effects device (host change, not pcrecomp) |
| Data import is awkward for non-technical users | High | Medium | SAF picker in Stage 6; until then a precise README with adb/MTP |
| 16 KB page devices | Low | Medium | `max-page-size=16384`, test on a 16 KB image |
| Re-lift changes break the port | Medium | Low | The Android build uses the same generated code as desktop; re-lift only when the desktop does |
| Distribution/legal (derived code, no assets) | High | High | Local builds only, no Play Store, no game data in the APK, keep the README's legal section current |
| Background/foreground state corruption | Low | Medium | Test; add a pause gate if needed |

## 6. Testing

- **Emulator**: `arm64`-less x86_64 image (android-36.1), host GPU, then
  SwiftShader for a worst case.
- **Phones**: at least one arm64 device; ideally a low-end one for the
  performance floor and a 16 KB page device (Android 15+).
- **Logs**: `adb logcat | grep -E "\[(host|screen|settings|native|panel)\]"`.
- **Determinism**: `THOTD_REPLAY` and `THOTD_DUMP` work unchanged if the
  script and dump paths are absolute under the app dir; use them for
  before/after renderer comparisons (`tools/frame_diff.py`).
- **Performance**: the `[native]` line (60 s runs), `simpleperf` for a
  per-thread profile.
- **Input**: a scripted tap sequence is not possible without a UI driver;
  test by hand on the emulator ("tap" via the mouse) and on the phone.

## 7. Decisions needed

1. **Distribution**: local APK builds only (recommended), or also a
   download with no game data? The latter still embeds the lifted code.
2. **ABIs**: `arm64-v8a` only for release, `x86_64` for emulator testing?
   (Recommended: yes.)
3. **minSdk**: 24 (recommended) or 26 (AAudio; SDL falls back to OpenSLES on
   24 anyway)?
4. **Touch scheme**: touch position = aim and tap = fire (recommended), or
   drag to aim plus a separate Fire button, or both switchable?
5. **On-screen controls**: Settings/Pause/Start/FPS as small buttons
   (recommended), or gestures only?
6. **Music**: include the 362 MB `Music/` by default (recommended: optional,
   copy it only if wanted)?
7. **1 GB-class devices**: in scope (native 2x may be too slow) or document
   a minimum of 2 GB RAM / a recent big core?

## Appendix A — the compile test

```sh
NDK=$ANDROID_HOME/ndk/27.2.12479018/toolchains/llvm/prebuilt/linux-x86_64/bin
# one lifted file
$NDK/clang --target=aarch64-linux-android24 \
  -Ithird_party/pcrecomp/runtime/recomp32 -Isrc -Isrc/common -Isrc/recomp \
  -Isrc/recomp/gen -O3 -std=gnu17 -w -fwrapv -c src/recomp/gen/recomp_0000.c -o /tmp/r0.o
# all of them (recomp_part.c is the parts variant: excluded by pcrecomp_gen_sources)
ls src/recomp/gen/*.c | grep -v recomp_part | xargs -P8 -I{} $NDK/clang ... -c {} -o /tmp/$(basename {} .c).o
# win32hle needs SDL2 2.32.10 + SDL2_ttf 2.22.0 headers
for f in third_party/pcrecomp/runtime/win32hle/*.c; do
  $NDK/clang --target=aarch64-linux-android24 -I/tmp/SDL2inc \
    -Ithird_party/pcrecomp/runtime/win32hle -Ithird_party/pcrecomp/runtime/recomp32 \
    -O2 -std=gnu17 -w -c "$f" -o /tmp/$(basename "$f" .c).o || echo "FAIL $f"
done
```

Results: 29/29 lifted files OK (52 s, 29 MB objects); 19/19 non-SDL runtime
files OK; 5/5 SDL runtime files OK; all of `src/linux/*.c` OK except
`trace.c`, which only needed `-Isrc/recomp/gen`.

## Appendix B — Gradle/CMake sketch

```
android/
  settings.gradle, build.gradle, gradle.properties, gradlew
  app/build.gradle                 # compileSdk 35, minSdk 24, abiFilters arm64-v8a x86_64
    externalNativeBuild { cmake { path "jni/CMakeLists.txt" } }
  app/src/main/AndroidManifest.xml # landscape, fullscreen, no permissions
  app/src/main/java/org/libsdl/app/SDLActivity.java   # from SDL2's template
  app/jni/CMakeLists.txt           # add_subdirectory(SDL), add_subdirectory(SDL_ttf), add_subdirectory(src)
  app/jni/src/CMakeLists.txt       # add_subdirectory(../../../../../.. thotd) + THOTD_ANDROID=ON
  app/jni/{SDL,SDL_ttf}/           # staged by scripts/build_android.sh (gitignored)
```

The top-level `CMakeLists.txt` would then, under `if(ANDROID)`, define
`thotd_recomp` as `SHARED` with the same source list as the Linux branch, link
`SDL2::SDL2-static` and `SDL2_ttf::SDL2_ttf-static`, and skip the launcher,
CUI and the desktop-only tools.
