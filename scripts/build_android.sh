#!/usr/bin/env bash
# Builds the game APK: build-android/thotd.apk.
#
#   scripts/build_android.sh [--with-data [--no-music] [--game DIR]] [abis]
#
#   abis         comma list, default arm64-v8a,x86_64 (phones are arm64-v8a)
#   --with-data  pack the game data into the APK (about 430 MB); it is unpacked into the
#                app's private storage on the first start (src/android/bundle.c)
#   --game DIR   the game folder to pack (default: game/)
#   --no-music   with --with-data: leave out Music/ (about 360 MB of CD tracks)
#
# By default the APK holds no game data (about 20 MB per ABI): on the first start the app
# asks for the player's .cue and .bin and copies the game from them, as the desktop launcher
# does (src/android/import.c). The disc's installer files are never packed.
#
# Needs: ANDROID_HOME (SDK with NDK 27.2.12479018, CMake 3.22.1, platform 35), a JDK 17+,
# and the lift in src/recomp/gen/ (made on the desktop: the launcher's Recompile, or
# run_lift.py). SDL2_SRC and SDL2_TTF_SRC may point at SDL2 2.32.x and SDL2_ttf 2.22.x source
# trees; when unset, the release tarballs are downloaded once into build-android/deps/ and
# checked against the hashes below.
#
# The APK holds the lifted code made from your copy of the game and, by default, the game's
# data. It is for your own devices: do not publish or share it.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/build-android"
ABIS="arm64-v8a,x86_64"
GAME="$ROOT/game"
DATA=0
MUSIC=1
while [ $# -gt 0 ]; do
    case "$1" in
        --with-data) DATA=1 ;;
        --no-data) DATA=0 ;;
        --no-music) MUSIC=0 ;;
        --game) GAME=$(cd "$2" && pwd); shift ;;
        -*) echo "unknown option $1" >&2; exit 2 ;;
        *) ABIS=$1 ;;
    esac
    shift
done

: "${ANDROID_HOME:?set ANDROID_HOME to the Android SDK}"
if ! ls "$ROOT"/src/recomp/gen/recomp_*.c >/dev/null 2>&1; then
    echo "src/recomp/gen/ is empty: lift the game on the desktop first (see README)" >&2
    exit 1
fi

fetch() {   # fetch <url> <sha256> <folder name>: unpack into build-android/deps once
    local url=$1 sum=$2 name=$3 tgz="$OUT/deps/$3.tar.gz"
    if [ ! -d "$OUT/deps/$name" ]; then
        mkdir -p "$OUT/deps"
        [ -f "$tgz" ] || curl -fL --retry 3 -o "$tgz" "$url"
        echo "$sum  $tgz" | sha256sum -c - >/dev/null || { echo "bad checksum: $tgz" >&2; rm -f "$tgz"; exit 1; }
        tar -xzf "$tgz" -C "$OUT/deps"
    fi
    echo "$OUT/deps/$name"
}

if [ -z "${SDL2_SRC:-}" ]; then
    SDL2_SRC=$(fetch https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz \
        5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165 SDL2-2.32.10)
fi
if [ -z "${SDL2_TTF_SRC:-}" ]; then
    SDL2_TTF_SRC=$(fetch https://github.com/libsdl-org/SDL_ttf/releases/download/release-2.22.0/SDL2_ttf-2.22.0.tar.gz \
        d48cbd1ce475b9e178206bf3b72d56b66d84d44f64ac05803328396234d67723 SDL2_ttf-2.22.0)
fi
export SDL2_SRC SDL2_TTF_SRC

# The game data: build-android/assets/{game/, game.list}. Hard links where the filesystem
# allows (no second copy of ~500 MB), a copy otherwise.
ASSETS="$OUT/assets"
rm -rf "$ASSETS"
GRADLE_DATA=()
if [ "$DATA" = 1 ]; then
    [ -f "$GAME/thotd.exe" ] || { echo "$GAME/thotd.exe not found" >&2; exit 1; }
    mkdir -p "$ASSETS/game"
    # left out: the disc's installer (the game never opens these)
    EXCLUDE='^(install|redist)/|^(_inst32i\.ex_|_isdel\.exe|_setup\.dll|setup\.exe|setup\.ini|isdbgn\.dll|dsetup(16|32)?\.dll|autorun\.inf)$'
    [ "$MUSIC" = 1 ] || EXCLUDE="$EXCLUDE|^Music/"
    (cd "$GAME" && find . -type f | sed 's|^\./||' | LC_ALL=C sort | grep -Ev "$EXCLUDE") > "$OUT/game.files"
    while IFS= read -r f; do
        mkdir -p "$ASSETS/game/$(dirname "$f")"
        ln "$GAME/$f" "$ASSETS/game/$f" 2>/dev/null || cp "$GAME/$f" "$ASSETS/game/$f"
    done < "$OUT/game.files"
    (cd "$GAME" && while IFS= read -r f; do printf '%s %s\n' "$(stat -c %s "$f")" "$f"; done < "$OUT/game.files") > "$OUT/game.body"
    # the stamp: the listing and the contents' sizes and times, so changed data unpacks again
    STAMP=$( (cat "$OUT/game.body"; cd "$GAME" && xargs -d '\n' stat -c '%Y %n' < "$OUT/game.files") | sha256sum | cut -c1-32)
    { echo "stamp $STAMP"; cat "$OUT/game.body"; } > "$ASSETS/game.list"
    rm -f "$OUT/game.files" "$OUT/game.body"
    echo "game data: $(du -sh "$ASSETS/game" | cut -f1) from $GAME$([ "$MUSIC" = 1 ] || echo ', without Music/') (stamp $STAMP)"
    GRADLE_DATA=(-PgameAssets="$ASSETS")
fi

echo "sdk.dir=$ANDROID_HOME" > "$ROOT/android/local.properties"
mkdir -p "$OUT"
(cd "$ROOT/android" && ./gradlew --no-daemon assembleRelease -Pabis="$ABIS" "${GRADLE_DATA[@]}")
cp "$ROOT/android/app/build/outputs/apk/release/app-release.apk" "$OUT/thotd.apk"
echo "built $OUT/thotd.apk ($ABIS, $(du -h "$OUT/thotd.apk" | cut -f1)$([ "$DATA" = 1 ] && echo ', with the game data' || echo ', no game data: the app imports the .cue/.bin'))"
