#!/usr/bin/env python3
"""Makes the logo files from assets/logo.svg (or a PNG): the Android app icons, the loading-screen
logo, and the launcher's logo.

    uv run --with resvg-py python scripts/resize_logo.py          (from an SVG: recommended)
    python scripts/resize_logo.py --source assets/logo.png         (from a PNG)

Writes, under the Android resource folder (default android/app/src/main/res):
    mipmap-mdpi/ic_launcher.png     48x48
    mipmap-hdpi/ic_launcher.png     72x72
    mipmap-xhdpi/ic_launcher.png    96x96
    mipmap-xxhdpi/ic_launcher.png  144x144
    mipmap-xxxhdpi/ic_launcher.png 192x192
    drawable-nodpi/logo.png        256x256
and the launcher's logo (default assets/launcher-logo.png), 512x512.
From an SVG it also writes the adaptive icon's foreground (Android 8 and later),
mipmap-*/ic_launcher_foreground.png, 108dp, with the ring's edge on the launcher's mask; the
background layer and mipmap-anydpi-v26/ic_launcher.xml are fixed files in the resource folder.

From an SVG every size is drawn from the vector itself, so the edges are sharp at each size.
The SVG is drawn with --viewbox ("x y w h" in the SVG's own units; default "40 40 420 420", which
crops the 512-unit artwork to its ring and crosshair with a small margin, so the mark fills the
icon). Pass --viewbox "0 0 512 512" for the whole canvas.

From a PNG, sizes are made by averaging the source (premultiplied by alpha). The PNG must be
non-interlaced 8-bit RGB or RGBA; the PNG path needs no packages and runs on any platform.
"""
import argparse
import re
import struct
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

ICONS = [
    ("mipmap-mdpi", "ic_launcher.png", 48),
    ("mipmap-hdpi", "ic_launcher.png", 72),
    ("mipmap-xhdpi", "ic_launcher.png", 96),
    ("mipmap-xxhdpi", "ic_launcher.png", 144),
    ("mipmap-xxxhdpi", "ic_launcher.png", 192),
    ("drawable-nodpi", "logo.png", 256),
]
LAUNCHER_SIZE = 512      # the launcher draws the logo at 48 points; the bigger source is downscaled less by CUI

# The adaptive icon's foreground (Android 8 and later, mipmap-anydpi-v26/ic_launcher.xml): 108dp
# square, of which the launcher shows the middle 72dp through its mask (a circle, a squircle...).
FOREGROUNDS = [
    ("mipmap-mdpi", 108),
    ("mipmap-hdpi", 162),
    ("mipmap-xhdpi", 216),
    ("mipmap-xxhdpi", 324),
    ("mipmap-xxxhdpi", 432),
]
# The ring's outer edge (centre 250,252, radius 163 + 16/2 = 171) on the mask's edge: the ring's
# 342 units are 72dp, so the 108dp layer is 513 units, centred on the ring. The crosshair's outer
# ends fall outside the mask and are cut off there, on the red background layer.
FOREGROUND_VIEWBOX = "-6.5 -4.5 513 513"

# The app icon, the same artwork as the launcher's logo. assets/app.ico (PNG entries, Windows Vista
# and later) is the Windows executables' icon, embedded by assets/app.rc. The Linux game window's
# icon is a 64 px RGBA array in src/common/app_icon.h (generated, never edited). The 256 px PNG is
# for the .desktop entry (assets/linux/thotd-recomp.desktop).
ICO_SIZES = [16, 24, 32, 48, 64, 128, 256]
ICO_OUT = ROOT / "assets" / "app.ico"
APP_ICON_SIZE = 64
APP_ICON_HEADER = ROOT / "src" / "common" / "app_icon.h"
LINUX_ICON_OUT = ROOT / "assets" / "linux" / "thotd-recomp.png"
LINUX_ICON_SIZE = 256


def read_png(path):
    return parse_png(Path(path).read_bytes(), path)


def parse_png(data, path):
    """Returns (width, height, channels, rows) with rows as bytearrays of 8-bit samples."""
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        sys.exit(f"{path} is not a PNG")
    pos, idat, w = 8, [], 0
    h = channels = interlace = bit_depth = colour = 0
    while pos < len(data):
        n, = struct.unpack(">I", data[pos:pos + 4])
        tag = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + n]
        pos += 12 + n
        if tag == b"IHDR":
            w, h, bit_depth, colour, _, _, interlace = struct.unpack(">IIBBBBB", body)
        elif tag == b"IDAT":
            idat.append(body)
    if bit_depth != 8 or interlace != 0 or colour not in (2, 6):
        sys.exit(f"{path}: need a non-interlaced 8-bit RGB or RGBA PNG (this one is colour type {colour}, "
                 f"depth {bit_depth}, interlace {interlace}); export it again from your editor")
    channels = 4 if colour == 6 else 3
    raw = zlib.decompress(b"".join(idat))
    stride = w * channels
    rows = []
    prev = bytearray(stride)
    p = 0
    for _ in range(h):
        f = raw[p]
        line = bytearray(raw[p + 1:p + 1 + stride])
        p += 1 + stride
        for x in range(stride):
            a = line[x - channels] if x >= channels else 0
            b = prev[x]
            c = prev[x - channels] if x >= channels else 0
            if f == 1:
                line[x] = (line[x] + a) & 255
            elif f == 2:
                line[x] = (line[x] + b) & 255
            elif f == 3:
                line[x] = (line[x] + ((a + b) >> 1)) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pred = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[x] = (line[x] + pred) & 255
            elif f != 0:
                sys.exit(f"{path}: unknown PNG filter {f}")
        rows.append(line)
        prev = line
    return w, h, channels, rows


def to_rgba(w, h, channels, rows):
    """A flat RGBA bytearray of w*h*4."""
    out = bytearray(w * h * 4)
    for y, line in enumerate(rows):
        base = y * w * 4
        for x in range(w):
            s = x * channels
            d = base + x * 4
            out[d] = line[s]
            out[d + 1] = line[s + 1]
            out[d + 2] = line[s + 2]
            out[d + 3] = line[s + 3] if channels == 4 else 255
    return out


def resize(src, sw, sh, dw, dh):
    """Area-averaged resize of RGBA pixels, premultiplied by alpha."""
    out = bytearray(dw * dh * 4)
    sx_scale = sw / dw
    sy_scale = sh / dh
    for dy in range(dh):
        y0 = dy * sy_scale
        y1 = (dy + 1) * sy_scale
        for dx in range(dw):
            x0 = dx * sx_scale
            x1 = (dx + 1) * sx_scale
            r = g = b = a = wsum = 0.0
            for sy in range(int(y0), min(sh, int(y1) + 1)):
                wy = min(sy + 1, y1) - max(sy, y0)
                if wy <= 0:
                    continue
                row = sy * sw * 4
                for sx in range(int(x0), min(sw, int(x1) + 1)):
                    wx = min(sx + 1, x1) - max(sx, x0)
                    if wx <= 0:
                        continue
                    wgt = wx * wy
                    i = row + sx * 4
                    alpha = src[i + 3] / 255.0
                    r += src[i] * alpha * wgt
                    g += src[i + 1] * alpha * wgt
                    b += src[i + 2] * alpha * wgt
                    a += alpha * wgt
                    wsum += wgt
            o = (dy * dw + dx) * 4
            if a > 0:
                out[o] = min(255, round(r / a))
                out[o + 1] = min(255, round(g / a))
                out[o + 2] = min(255, round(b / a))
                out[o + 3] = min(255, round(255 * a / wsum))
    return out


def write_png(path, w, h, rgba):
    raw = bytearray()
    stride = w * 4
    for y in range(h):
        raw.append(0)
        raw.extend(rgba[y * stride:(y + 1) * stride])

    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)

    data = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def write_ico(path, entries):
    """entries: [(size, png bytes)]. An ICO with PNG-compressed images (Windows Vista and later)."""
    offset = 6 + 16 * len(entries)
    directory, body = b"", b""
    for size, png in entries:
        w = 0 if size >= 256 else size      # 0 means 256 in the ICO directory
        directory += struct.pack("<BBBBHHII", w, w, 0, 0, 1, 32, len(png), offset)
        offset += len(png)
        body += png
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(struct.pack("<HHH", 0, 1, len(entries)) + directory + body)


def write_icon_header(path, size, rgba):
    """The icon as a C array of RGBA bytes (SDL_PIXELFORMAT_RGBA32 in memory)."""
    lines = [
        "/* Generated by scripts/resize_logo.py from assets/logo.svg: the app icon as RGBA bytes, for",
        " * the Linux game window (src/linux/overlay.c). Do not edit by hand. */",
        "#ifndef THOTD_APP_ICON_H",
        "#define THOTD_APP_ICON_H",
        "",
        f"#define APP_ICON_SIZE {size}",
        "static const unsigned char APP_ICON_RGBA[APP_ICON_SIZE * APP_ICON_SIZE * 4] = {",
    ]
    for i in range(0, len(rgba), 24):
        lines.append("    " + ",".join(str(b) for b in rgba[i:i + 24]) + ",")
    lines += ["};", "", "#endif", ""]
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(lines), encoding="utf-8")


def svg_renderer(svg_path, viewbox, background=None):
    """A function size -> PNG bytes, drawing the SVG at that size from its vector."""
    try:
        import resvg_py
    except ImportError:
        sys.exit("an SVG needs the resvg-py package. Run the script with uv, which fetches it for the run:\n"
                 "    uv run --with resvg-py python scripts/resize_logo.py")
    text = Path(svg_path).read_text(encoding="utf-8")
    if viewbox:
        vals = viewbox.split()
        if len(vals) != 4:
            sys.exit('--viewbox needs four numbers: "x y w h"')
        text, n = re.subn(r'viewBox="[^"]*"', f'viewBox="{" ".join(vals)}"', text, count=1)
        if n == 0:
            sys.exit(f"{svg_path} has no viewBox to change")
    def render(size):
        return bytes(resvg_py.svg_to_bytes(svg_string=text, width=size, height=size, background=background))
    return render


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--source", default=str(ROOT / "assets" / "logo.svg"))
    ap.add_argument("--res", default=str(ROOT / "android" / "app" / "src" / "main" / "res"))
    ap.add_argument("--launcher", default=str(ROOT / "assets" / "launcher-logo.png"),
                    help="where the launcher's logo goes (192x192 PNG)")
    ap.add_argument("--viewbox", default="40 40 420 420", help='the part of the SVG to draw: "x y w h"')
    ap.add_argument("--foreground-viewbox", default=FOREGROUND_VIEWBOX,
                    help='the part of the SVG drawn on the adaptive icon\'s 108dp foreground: "x y w h"')
    args = ap.parse_args()

    src_path = Path(args.source)
    res = Path(args.res)
    if src_path.suffix.lower() == ".svg":
        render = svg_renderer(src_path, args.viewbox)
        for folder, name, size in ICONS:
            out = res / folder / name
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_bytes(render(size))
            print(f"wrote {out} ({size}x{size})")
        fg = svg_renderer(src_path, args.foreground_viewbox)
        for folder, size in FOREGROUNDS:
            out = res / folder / "ic_launcher_foreground.png"
            out.write_bytes(fg(size))
            print(f"wrote {out} ({size}x{size})")
        launcher = Path(args.launcher)
        launcher.parent.mkdir(parents=True, exist_ok=True)
        launcher.write_bytes(render(LAUNCHER_SIZE))
        print(f"wrote {launcher} ({LAUNCHER_SIZE}x{LAUNCHER_SIZE})")

        write_ico(ICO_OUT, [(s, render(s)) for s in ICO_SIZES])
        print(f"wrote {ICO_OUT} ({', '.join(str(s) for s in ICO_SIZES)} px)")
        LINUX_ICON_OUT.parent.mkdir(parents=True, exist_ok=True)
        LINUX_ICON_OUT.write_bytes(render(LINUX_ICON_SIZE))
        print(f"wrote {LINUX_ICON_OUT} ({LINUX_ICON_SIZE}x{LINUX_ICON_SIZE})")
        w, h, channels, rows = parse_png(render(APP_ICON_SIZE), "the app icon")
        write_icon_header(APP_ICON_HEADER, APP_ICON_SIZE, to_rgba(w, h, channels, rows))
        print(f"wrote {APP_ICON_HEADER} ({APP_ICON_SIZE}x{APP_ICON_SIZE} RGBA)")
        return

    w, h, channels, rows = read_png(src_path)
    if w != h:
        print(f"warning: {src_path} is {w}x{h}, not square: the icons will be stretched", file=sys.stderr)
    src = to_rgba(w, h, channels, rows)
    for folder, name, size in ICONS:
        out = res / folder / name
        write_png(out, size, size, resize(src, w, h, size, size))
        print(f"wrote {out} ({size}x{size})")
    launcher = Path(args.launcher)
    write_png(launcher, LAUNCHER_SIZE, LAUNCHER_SIZE, resize(src, w, h, LAUNCHER_SIZE, LAUNCHER_SIZE))
    print(f"wrote {launcher} ({LAUNCHER_SIZE}x{LAUNCHER_SIZE})")


if __name__ == "__main__":
    main()
