# Android: the cursor stops at a random point

Status: cause found and fixed in `src/android/controls.c`; verified on the phone in the title menu
(adb swipes and screenshots). Not yet checked in a stage. See "Resolution" below; the sections after
it are the investigation as it stood before the cause was found.

## Resolution (2026-12-14)

**Cause.** The game keeps two cursors, and both add up the same DirectInput movement:

| | Input sum | Drawn cursor |
|---|---|---|
| Address | `0x12FDB90` / `0x12FDB94` | `0xD5A97C` / `0xD5A980` |
| Updated by | the input code, each read (`0x5782A4`) | the main loop, each frame (`0x420DD5`, `recomp_0002.c:11331-11446`) |
| Adds | `dx`, `dy` | `dx * 0xC64A2C / 0xC64A00`, `dy * 0xC64A30 / 0xC64A04` (1:1 at 640x480) |
| Held to | 0..639 x 0..479 | 0..637 x 0..477 (the view less 3) |
| Starts at | 320,240 | 0,0 (seen: the hand at the top left after a start) |
| Drawn | no | yes: the hand in menus, and the aim |

The controls steered the input sum. Whenever only one of the two was held at an edge, the gap
between them changed, so the hand stopped short of an edge at a random x and y (the "invisible
rectangle"), separately for each axis. A hard push towards the opposite edge held the hand there and
closed the gap again, which is why rapid back-and-forth movement cleared the limit. The earlier note
that `0x12FDB90` "follows the hand" came from snapshots of steps away from the edges, where the two
move together.

**Fix** (`src/android/controls.c`, no submodule changed):
- `cursor()` reads the drawn cursor `0xD5A97C`/`0xD5A980`.
- Targets are held to the drawn cursor's own range (`cursor_max`: the view `0xC64A00`/`0xC64A04` less 3),
  so a target at 639 that the cursor can never reach no longer counts as a miss.
- Moves go through `move_cursor`, which undoes the main loop's screen/view scale (1:1 here).
- pcrecomp's cursor (`hle_input_cursor`) is kept at the drawn cursor, so clicks carry its place.

**Verified on the phone** (title menu, Drag aiming, adb swipes, logcat `[diag]` with both cursors):

| Swipe | Target | Drawn cursor (log) | Hand on screen | Input sum (old, for comparison) |
|---|---|---|---|---|
| diagonal +222,+178 from 5,5 | 228,184 | 228,184 | ~229,187 | 543,419 |
| far past the right edge | 637,184 | 637,184 | at the right edge, y ~187 | 639 (reached when the hand was at 622) |
| far past the bottom edge | 637,477 | 637,477 | at the bottom-right corner | 639,479 |
| back to the top left | 0,41 | 0,50 then 0,41 | at the left edge | |
| +241,+132 from 0,41 | 154,173 | 154,173 | ~155,173 | |

No "did not take" or corner-method lines. The second row shows the old failure in the log: the input
sum hit its edge while the hand was still at 622, which is where the old code stopped.

**Still to do:** check a stage (the crosshair; the main loop's other readers of `0xD5A97C`, e.g.
`0x427884`, suggest it uses the same cursor); then remove the `[diag]` block.

**The desktop has the same mechanism.** On Linux the game's movement comes from the pointer's place,
which stops at the picture's edge (`to_game` clamp, the mouse rectangle), so the hand stops short of
the edge whenever it is offset from the pointer. Windows' DirectInput reports the mouse's movement
past the edge, so the hand always reaches it. A host-side fix without a submodule change is possible:
`hle_input_relative_hook` is public, and forcing it on after `hle_screen_open` would give the game
SDL's relative movement while the mouse is held. Not written or tested.

## Symptom (reported on the phone, realme 8 class device, Android 14)

- The cursor stops before the edge the finger is still moving towards. The stop is at a random
  x and a random y. Imagine a rectangle with width x and height y that the cursor cannot leave.
- The x limit and the y limit are independent. Sometimes the x limit clears while the y limit stays,
  and the other way round.
- It happens in the menus and in a stage.
- The finger keeps moving past the stop.
- Rapid circular movement clears a limit for a while.

## What the code does

- The game reads a non-exclusive DirectInput mouse with `GetDeviceState` (16-byte state). It adds the
  `dx`/`dy` to its own cursor, stored at `0x12FDB90`/`0x12FDB94`, and clamps the result to
  `[0, 639] x [0, 479]` (`src/recomp/gen/recomp_0023.c`, around lines 65459-65601). The bounds come
  from `0xC64A2C`/`0xC64A30`, which the mode sets to 640x480.
- `src/android/controls.c` maps the finger to a target in game pixels (Drag mode: the cursor at
  finger-down plus the finger's movement, scaled to the picture). `aim_step` sends the difference
  between the target and the stored cursor through `hle_input_motion`, which adds the difference to the
  raw movement (`user32.c`, `hle_input_motion`). It waits until the stored cursor changes, or sends
  again after 6 presented frames, and uses a corner push after two misses.
- The hand on the screen is drawn by the game from a source that is not yet known. See "Open question".

## Evidence (logcat, `[diag]` and `[controls]` lines, build with diagnostic)

Diagnostic line: cursor (stored), target, pending correction, miss count, homing flag, raw delta,
game bounds, game flag. Logged every 30 frames while the stored cursor is off its target.

| Observation | Value |
|---|---|
| Misses (corrections the game did not take) | 0 in every sample, across about 90 drags |
| Game bounds | 640,480 in every sample |
| Game flag (`0x12FDBD0`) | 1 in every sample |
| Stored cursor vs target while dragging | within 2-10 game px |
| Drags ending at the right edge (x=639) | yes, several; the stored cursor reached 639 |
| Drags ending at the bottom edge (y=479) | yes |

The stored cursor follows the target. No sample shows a stored cursor held short of its target with
the correction unanswered.

Screenshots, taken with `adb exec-out screencap` (game pixel positions read from the picture,
640x480 mapped onto the 1200x900 picture area of the screenshot):

| Time | Stored cursor (logcat) | Hand on screen (approx.) |
|---|---|---|
| 14:46:46 (after the reported stop) | 639,479 | 197,123 |
| 14:47:19 (adb swipe, finger 700->1000 px) | 639,423, then 639,479 | 229,187 |
| 14:48:44 (after the sync change, below) | 452,240 | 160,30, unchanged after 4 s |

The hand on the screen is not at the stored cursor in any of the three samples. In the last sample the
hand was still after four seconds, while the stored cursor had stopped at 452,240.

## Found and changed

1. **Two cursors with different starting points.** The host cursor (`g_cursor_x/y` in pcrecomp's
   `user32.c`) starts at 0,0. The game's cursor starts at 320,240. Both receive the same raw
   movement, but each clamps to 0..639 on its own, so they drift apart. The host cursor is the one
   that the window messages carry (`WM_MOUSEMOVE`) and that the button clicks use.
   **Change:** `src/android/controls.c`, `aim_step`, now calls `hle_input_cursor(x, y)` with the
   stored cursor on every pass. `hle_input_cursor` does not change the raw movement. This is correct
   on its own, and it also makes clicks land where the game's cursor is.
   **It did not fix the drawn hand.**
2. **Temporary diagnostic.** The `[diag]` block in `controls.c` (`aim_step`) must be removed before
   the next release. It is rate-limited (400 lines at most).

## Open question: what draws the hand

- The only code that reads `0x12FDB90` or `0x12FDB94` in the generated game code is the cursor
  update in `recomp_0023.c`. No hand-drawing code reads those addresses directly.
- So the hand is drawn from a different variable, or from the messages the game receives. Neither is
  traced yet.
- Earlier notes (`docs/research/android-port-plan.md`, section "Aiming by the cursor's own place")
  said the stored cursor follows the menu hand. That was checked on Xvfb on the desktop. It does not
  hold on the phone in the samples above, and the difference is not explained yet.

## Hypotheses still open

1. The hand is drawn from the window messages (`WM_MOUSEMOVE` lParam), and the message position
   differs from the stored cursor for a reason not yet found. The sync change does not reach it.
2. The hand is drawn from a second cursor variable that the stored-cursor check does not see.
3. The displayed frame is not the frame the game draws the hand into (a presentation problem on the
   phone). The screenshots were stable for four seconds, so a simple lag is unlikely, but it has not
   been ruled out.
4. The stop the user sees is a per-axis limit in the drawn hand, not in the stored cursor. This
   would match the random-rectangle description, if the drawn hand's source is clamped differently.

## Next steps

1. Find the menu hand's draw position. Search the generated code for the routine that draws the
   hand sprite, and for the code that reads the mouse message position (`lParam`) in the menu
   window procedure.
2. Repeat the same swipe on the Linux build under Xvfb, and compare the hand with the stored cursor.
   This tells us whether the mismatch is in the lift (the generated code) or in the Android host.
3. Remove the `[diag]` block once the cause is known.
4. Re-test the Drag aiming on the phone after the fix. Record the logcat and a screenshot each time.

## Files and state

- Changed: `src/android/controls.c` (the `hle_input_cursor` sync; the `[diag]` block).
- Changed: `android/app/src/main/java/org/thotdrecomp/Ui.kt` (Settings is a Compose dialog).
- New: `scripts/build_android.py` (Python port of `build_android.sh`; the `.sh` file is still there).
- Untracked, delete when done: `build-android-run.log`, `kt-check.log`, `phone-*.png` in the repo root.
- Build: `build-android/thotd.apk` (42 MB, arm64-v8a and x86_64, no game data).
- Submodules: not changed. pcrecomp is at `f7aa4db`, the same commit as `origin/main`.

## Not run or not verified

- The Windows build of the cursor path (not checked).
- The Linux cursor fix in WSL under Xvfb (the user tested under WSLg and reports it working; the
  cause of that improvement is not confirmed).
- The Settings dialog on the phone (built, not yet checked on the device).
