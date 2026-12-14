#!/usr/bin/env python3
"""Builds the game APK: build/android/thotd.apk. The same script runs on Windows and Linux.

    python scripts/build_android.py [--game DIR] [--sdk DIR] [--java DIR] [abis]

  abis         comma list, default arm64-v8a,x86_64 (phones are arm64-v8a)
  --game DIR   the game folder to pack (default: game/). It must hold thotd.exe and the game's
               files; all of them go into the APK (about 900 MB), except the disc's installer
               files, which the game never opens. On the first start the app unpacks them into its
               own storage (src/android/bundle.c); the phone needs nothing else.
  --sdk DIR    the Android SDK (default: $ANDROID_HOME, else $ANDROID_SDK_ROOT)
  --java DIR   a JDK 17+ for Gradle (default: $JAVA_HOME, else Gradle's own choice)

Needs: the SDK with NDK 27.2.12479018, CMake 3.22.1, platform 35 and build-tools
(sdkmanager installs them), a JDK 17+, and the lift in src/recomp/gen/ (made on the desktop:
the launcher's Recompile, or scripts/lifter/run_lift.py). SDL2_SRC and SDL2_TTF_SRC may point at SDL2 2.32.x
and SDL2_ttf 2.22.x source trees; when unset, the release tarballs are downloaded once into
build/android/deps/ and checked against the hashes below.

The APK holds the lifted code made from your copy of the game and, by default, the game's
data. It is for your own devices: do not publish or share it.
"""
import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "build" / "android"
NDK = "27.2.12479018"
CMAKE = "3.22.1"
PLATFORM = "android-35"
# The installed files the game never opens (the disc's installer and redistributables).
EXCLUDE = re.compile(
    r"^(install|redist)/|^(_inst32i\.ex_|_isdel\.exe|_setup\.dll|setup\.exe|setup\.ini|"
    r"isdbgn\.dll|dsetup(16|32)?\.dll|autorun\.inf)$"
)
DEPS = [
    ("SDL2_SRC", "https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz",
     "5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165", "SDL2-2.32.10"),
    ("SDL2_TTF_SRC", "https://github.com/libsdl-org/SDL_ttf/releases/download/release-2.22.0/SDL2_ttf-2.22.0.tar.gz",
     "d48cbd1ce475b9e178206bf3b72d56b66d84d44f64ac05803328396234d67723", "SDL2_ttf-2.22.0"),
]


def die(msg, code=1):
    print(msg, file=sys.stderr)
    sys.exit(code)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def fetch(url, sha, name):
    """Unpack the source tree into build/android/deps once; return its folder."""
    deps = OUT / "deps"
    folder = deps / name
    if folder.is_dir():
        return folder
    deps.mkdir(parents=True, exist_ok=True)
    tgz = deps / f"{name}.tar.gz"
    if not tgz.exists():
        print(f"downloading {url}")
        with urllib.request.urlopen(url, timeout=120) as r, open(tgz, "wb") as f:
            shutil.copyfileobj(r, f)
    if sha256_file(tgz) != sha:
        tgz.unlink()
        die(f"bad checksum: {tgz}")
    with tarfile.open(tgz) as t:
        try:
            t.extractall(deps, filter="data")       # Python 3.12+ and the backports
        except TypeError:
            t.extractall(deps)
    return folder


def game_data(game, music):
    """build/android/assets: game/ (hard links where the filesystem allows) and game.list."""
    if not (game / "thotd.exe").is_file():
        die(f"{game / 'thotd.exe'} not found")
    assets = OUT / "assets"
    if assets.exists():
        shutil.rmtree(assets)
    files = sorted(
        p.relative_to(game).as_posix() for p in game.rglob("*") if p.is_file()
    )
    files = [f for f in files if not EXCLUDE.search(f) and (music or not f.startswith("Music/"))]
    body_lines = []
    for f in files:
        src = game / f
        dst = assets / "game" / f
        dst.parent.mkdir(parents=True, exist_ok=True)
        try:
            os.link(src, dst)
        except OSError:
            shutil.copy2(src, dst)
        body_lines.append(f"{src.stat().st_size} {f}")
    # the stamp: the listing, the sizes and the times, so changed data unpacks again
    h = hashlib.sha256()
    h.update("\n".join(body_lines).encode() + b"\n")
    for f in files:
        h.update(f"{int((game / f).stat().st_mtime)} {f}\n".encode())
    stamp = h.hexdigest()[:32]
    (assets / "game.list").write_text(
        f"stamp {stamp}\n" + "\n".join(body_lines) + "\n", encoding="utf-8")
    size = sum((game / f).stat().st_size for f in files) / (1 << 20)
    print(f"game data: {size:.0f} MB from {game}"
          + ("" if music else ", without Music/") + f" (stamp {stamp})")
    return assets


def check_sdk(sdk):
    need = {
        f"ndk/{NDK}": "ndk;" + NDK,
        f"cmake/{CMAKE}": "cmake;" + CMAKE,
        f"platforms/{PLATFORM}": "platforms;" + PLATFORM,
    }
    missing = [pkg for path, pkg in need.items() if not (sdk / path).exists()]
    if missing:
        die("the SDK at " + str(sdk) + " lacks: " + ", ".join(missing)
            + "\ninstall them with: sdkmanager \"" + "\" \"".join(missing) + "\"")


def write_local_properties(sdk):
    # local.properties is read as Java properties: escape ':' and '\' in the path
    value = str(sdk).replace("\\", "/").replace(":", "\\:")
    (ROOT / "android" / "local.properties").write_text(f"sdk.dir={value}\n", encoding="utf-8")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("abis", nargs="?", default="arm64-v8a,x86_64")
    ap.add_argument("--game", default=str(ROOT / "game"))
    ap.add_argument("--sdk", default=os.environ.get("ANDROID_HOME") or os.environ.get("ANDROID_SDK_ROOT"))
    ap.add_argument("--java", default=os.environ.get("JAVA_HOME"))
    ap.add_argument("--no-gen-opt", action="store_true",
                    help="build the lifted code unoptimised (PCRECOMP_GEN_OPT=OFF): quicker, but too slow to play")
    args = ap.parse_args()

    if not args.sdk:
        die("set --sdk (or ANDROID_HOME) to the Android SDK")
    sdk = Path(args.sdk).resolve()
    check_sdk(sdk)
    if not any((ROOT / "src" / "recomp" / "gen").glob("recomp_*.c")):
        die("src/recomp/gen/ is empty: lift the game on the desktop first (see README)")
    OUT.mkdir(exist_ok=True)

    env = dict(os.environ, ANDROID_HOME=str(sdk), ANDROID_SDK_ROOT=str(sdk))
    if args.java:
        env["JAVA_HOME"] = str(Path(args.java).resolve())
    for var, url, sha, name in DEPS:
        if not os.environ.get(var):
            env[var] = str(fetch(url, sha, name))
        else:
            env[var] = os.environ[var]

    gradle_args = [f"-Pabis={args.abis}", f"-PgenOpt={'OFF' if args.no_gen_opt else 'ON'}"]
    assets = game_data(Path(args.game).resolve(), music=True)     # always: the APK carries the game
    gradle_args.append(f"-PgameAssets={assets}")

    write_local_properties(sdk)
    android = ROOT / "android"
    if os.name == "nt":
        cmd = ["cmd", "/c", str(android / "gradlew.bat")]
    else:
        cmd = ["./gradlew"]
    cmd += ["--no-daemon", "assembleRelease", *gradle_args]
    print("running:", " ".join(cmd))
    r = subprocess.run(cmd, cwd=android, env=env)
    if r.returncode != 0:
        die(f"gradle failed with exit code {r.returncode}", r.returncode)

    apk = android / "app" / "build" / "outputs" / "apk" / "release" / "app-release.apk"
    shutil.copy2(apk, OUT / "thotd.apk")
    size = (OUT / "thotd.apk").stat().st_size / (1 << 20)
    print(f"built {OUT / 'thotd.apk'} ({args.abis}, {size:.0f} MB, with the game data)")


if __name__ == "__main__":
    main()
