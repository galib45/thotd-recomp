#!/usr/bin/env python3
"""Offline renderer for one captured frame (src/linux/capture.c, THOTD_CAPDIR + SIGUSR1).

    python3 -I tools/cap_render.py <frame_cap.bin> [--out DIR] [--scale N] [--info]

Reads every writer call (its record and the exact pixels it changed), the texture pages, the
palette and the game's final frame. For the 3D writers it rasterizes each polygon itself and
compares, polygon by polygon, against the pixels the game wrote (coverage and colour). With
--scale N it also renders the 3D at N x and composites the game's 2D over it (overlay mask), and
writes PNGs. Standard library only.
"""
import argparse
import math
import os
import struct
import zlib

WRITERS = ["sub_0058830D", "sub_005894EC", "sub_00589E40", "sub_0058AB88", "sub_0058B5AC"]
THREE_D = {0, 3, 4}          # Gate 0: sub-pixel vertices (native-2x-review.md section 8)
W, H = 640, 480


def parse(path):
    data = open(path, "rb").read()
    assert data[:9] == b"THOTDCAP1", "not a capture file"
    i = 9
    prims, pages, palette, final = [], {}, None, None
    while i < len(data):
        tag = data[i:i + 1]
        i += 1
        if tag == b"P":
            wid = data[i]
            rec = data[i + 1:i + 1 + 0x100]
            i += 1 + 0x100
            (n,) = struct.unpack_from("<I", data, i)
            i += 4
            changed = {}
            for _ in range(n):
                off, val = struct.unpack_from("<IB", data, i)
                i += 5
                changed[off] = val
            prims.append((wid, rec, changed))
        elif tag == b"T":
            (page,) = struct.unpack_from("<I", data, i)
            pages[page] = data[i + 4:i + 4 + 65536]
            i += 4 + 65536
        elif tag == b"L":
            palette = [data[i + 4 * k:i + 4 * k + 3] for k in range(256)]   # PALETTEENTRY: r, g, b, flags
            i += 1024
        elif tag == b"F":
            final = data[i:i + W * H]
            i += W * H
        else:
            raise ValueError(f"bad tag {tag!r} at {i - 1}")
    return prims, pages, palette, final


def fields(rec):
    u32 = lambda o: struct.unpack_from("<I", rec, o)[0]
    f32 = lambda o: struct.unpack_from("<f", rec, o)[0]
    n = u32(0x18)
    verts = [(f32(0x2C + 4 * k), f32(0x4C + 4 * k), f32(0x6C + 4 * k), f32(0x8C + 4 * k), f32(0xAC + 4 * k))
             for k in range(n)]
    return {"n": n, "page": u32(0x14), "flags10": u32(0x10), "w08": u32(0x08), "w0C": u32(0x0C),
            "b07": rec[7], "verts": verts}


def write_png(path, w, h, rgb_rows):
    raw = b"".join(b"\x00" + bytes(r) for r in rgb_rows)
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b"")
    open(path, "wb").write(png)


def to_rgb(idx_rows, palette):
    return [b"".join(palette[v] for v in row) for row in idx_rows]


def info(prims):
    from collections import Counter
    print("primitives per writer:", Counter(WRITERS[p[0]] for p in prims))
    for wid in sorted({p[0] for p in prims}):
        sample = [p for p in prims if p[0] == wid][:2]
        for _, rec, changed in sample:
            f = fields(rec)
            print(f"{WRITERS[wid]} n={f['n']} page={f['page']} b07={f['b07']} +08={f['w08']:08X} +0C={f['w0C']:08X} "
                  f"+10={f['flags10']:08X} changed={len(changed)}")
            for v in f["verts"]:
                print("   x %8.3f y %8.3f q %10.6f a %10.4f b %10.4f" % v)


# ---- rasterizer ----------------------------------------------------------------------------

def edge_fn(ax, ay, bx, by, px, py):
    return (bx - ax) * (py - ay) - (by - ay) * (px - ax)


def raster(verts, scale, mode, page, flat=0, key=False):
    """Yield (px, py, value) for a convex polygon at `scale`; pixel centres at +0.5.

    mode: 'affine' (u=a, v=b), 'persp' (a,b are u*q, v*q; u=a/q), 'persp_mul' (u=(a*q)/q)."""
    pts = [(x * scale, y * scale, q, a, b) for x, y, q, a, b in verts]
    out = []
    for t in range(1, len(pts) - 1):            # triangle fan
        tri = (pts[0], pts[t], pts[t + 1])
        (x0, y0, *A0), (x1, y1, *A1), (x2, y2, *A2) = tri
        area = edge_fn(x0, y0, x1, y1, x2, y2)
        if abs(area) < 1e-9:
            continue
        minx = max(0, int(math.floor(min(x0, x1, x2))))
        maxx = min(int(W * scale) - 1, int(math.ceil(max(x0, x1, x2))))
        miny = max(0, int(math.floor(min(y0, y1, y2))))
        maxy = min(int(H * scale) - 1, int(math.ceil(max(y0, y1, y2))))
        for py in range(miny, maxy + 1):
            cy = py + 0.5
            for px in range(minx, maxx + 1):
                cx = px + 0.5
                w0 = edge_fn(x1, y1, x2, y2, cx, cy) / area
                w1 = edge_fn(x2, y2, x0, y0, cx, cy) / area
                w2 = 1.0 - w0 - w1
                if w0 < 0 or w1 < 0 or w2 < 0:
                    continue
                q = w0 * A0[0] + w1 * A1[0] + w2 * A2[0]
                a = w0 * A0[1] + w1 * A1[1] + w2 * A2[1]
                b = w0 * A0[2] + w1 * A1[2] + w2 * A2[2]
                if mode.startswith("affine"):
                    u, v = a, b
                elif mode.startswith("persp_z"):           # a = u/z, b = v/z, q = z: interpolate 1/z
                    r = w0 / A0[0] + w1 / A1[0] + w2 / A2[0] if A0[0] and A1[0] and A2[0] else 0
                    u, v = (a / r, b / r) if r else (a, b)
                else:                                       # a = u*q style, q interpolated
                    u, v = (a / q, b / q) if q else (a, b)
                if mode.endswith("_swap"):
                    u, v = v, u
                if mode == "flat":
                    val = flat
                else:
                    val = page[(int(v) & 255) * 256 + (int(u) & 255)] if page is not None else 255
                    if key and val == 0:                    # mode bit 0x400: texel 0 is transparent
                        continue
                out.append((px, py, val))
    return out


def compare(prims, pages, modes):
    """Per polygon at 1x: coverage agreement with the game's changed pixels, and colour match, per writer."""
    for wid in sorted({p[0] for p in prims}):
        for m in modes:
            i_tot = u_tot = c_tot = 0
            for w2, rec, changed in prims:
                if w2 != wid:
                    continue
                f = fields(rec)
                page = pages.get(f["page"])
                game = {(o % W, o // W): v for o, v in changed.items()}
                ours = {(x, y): v for x, y, v in raster(f["verts"], 1, m, page, f["b07"])}
                inter = set(ours) & set(game)
                i_tot += len(inter)
                u_tot += len(set(ours) | set(game))
                c_tot += sum(1 for k in inter if ours[k] == game[k])
            print(f"{WRITERS[wid]} {m:14s} coverage IoU {i_tot / max(u_tot, 1):.4f}   colour match "
                  f"{c_tot / max(i_tot, 1):.4f}  ({i_tot} px)")


# mode bits at +0x08: 0x62 flat, 0xA2 affine, 0x4A2 affine+key, 0x8A2 perspective, 0xCA2 perspective+key
MODE = {0: "flat", 1: "affine", 2: "affine", 3: "persp_z", 4: "persp_z"}   # best fit per writer (--compare)


def render(prims, pages, palette, final, scale, mode, outdir):
    """3D at N x, everything else from the game's 1x frame (the overlay mask).

    Mask from ground truth: a 1x pixel is "3D" when its final value equals the last value a writer
    wrote there. The HUD, text and anything drawn after the 3D by other code fail that test and keep
    the game's own pixel (scaled), as do pixels no writer touched."""
    S = scale
    big = bytearray(W * S * H * S)
    cov = bytearray(W * S * H * S)
    last = {}
    for wid, rec, changed in prims:
        f = fields(rec)
        page = pages.get(f["page"])
        for x, y, v in raster(f["verts"], S, MODE.get(wid, mode), page, f["b07"], bool(f["w08"] & 0x400)):
            big[y * W * S + x] = v
            cov[y * W * S + x] = 1
        last.update(changed)
    is3d = bytearray(W * H)
    for o, v in last.items():
        if final[o] == v:
            is3d[o] = 1
    rows = []
    used = 0
    for Y in range(H * S):
        y = Y // S
        row = bytearray(W * S)
        for X in range(W * S):
            o = y * W + X // S
            if is3d[o] and cov[Y * W * S + X]:
                row[X] = big[Y * W * S + X]
                used += 1
            else:
                row[X] = final[o]
        rows.append(row)
    print(f"native pixels {used} of {W * S * H * S} ({100.0 * used / (W * S * H * S):.1f}%)")
    write_png(os.path.join(outdir, f"native_{S}x.png"), W * S, H * S, to_rgb(rows, palette))
    game_rows = [bytes(final[(Y // S) * W + (X // S)] for X in range(W * S)) for Y in range(H * S)]
    write_png(os.path.join(outdir, f"game_scaled_{S}x.png"), W * S, H * S, to_rgb(game_rows, palette))
    print("wrote", os.path.join(outdir, f"native_{S}x.png"), "and", f"game_scaled_{S}x.png")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cap")
    ap.add_argument("--out", default=".")
    ap.add_argument("--scale", type=int, default=0)
    ap.add_argument("--mode", default="persp")
    ap.add_argument("--info", action="store_true")
    ap.add_argument("--compare", action="store_true")
    args = ap.parse_args()
    prims, pages, palette, final = parse(args.cap)
    print(f"{len(prims)} primitives, {len(pages)} texture pages, palette {'yes' if palette else 'no'}")
    if args.info:
        info(prims)
    if args.compare:
        compare(prims, pages, ["flat", "affine", "persp_z"])
    if args.scale:
        os.makedirs(args.out, exist_ok=True)
        render(prims, pages, palette, final, args.scale, args.mode, args.out)


if __name__ == "__main__":
    main()
