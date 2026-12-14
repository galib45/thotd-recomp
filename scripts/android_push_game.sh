#!/usr/bin/env bash
# Copies the game folder to a device or emulator for the Android build:
#
#   scripts/android_push_game.sh [game folder] [--music]     (default: game/, without Music/)
#
# The files go to Android/data/org.thotdrecomp/files/game/. Install the APK and start it once
# first, so Android creates the app's folder. Music/ (about 360 MB) is skipped unless --music
# is given; without it the game runs silently between effects.
#
# Folders that adb push creates belong to the shell user with mode 0770, and the app's user
# cannot enter them (seen on an Android 16 emulator: "thotd.exe not found" with the file
# there). The chmod below opens them to the app.
set -euo pipefail

SRC=game
MUSIC=0
for a in "$@"; do
    case "$a" in
        --music) MUSIC=1 ;;
        *) SRC=$a ;;
    esac
done
ADB=${ADB:-adb}
DST=/sdcard/Android/data/org.thotdrecomp/files/game

[ -f "$SRC/thotd.exe" ] || { echo "$SRC/thotd.exe not found" >&2; exit 1; }
$ADB shell mkdir -p "$DST"
for f in "$SRC"/* "$SRC"/.[!.]*; do
    [ -e "$f" ] || continue
    [ "$(basename "$f")" = Music ] && [ "$MUSIC" = 0 ] && continue
    $ADB push "$f" "$DST/"
done
$ADB shell chmod -R a+rwX "$DST"
echo "pushed $SRC to $DST"
