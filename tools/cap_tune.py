#!/usr/bin/env python3
"""Find the game rasterizer's conventions from one capture (tools/cap_render.py's file format).

    python3 -I tools/cap_tune.py <frame_cap.bin> [--writer 3] [--limit 120]

A scanline rasterizer with switchable conventions (y rounding, sample offset, span end rule,
texel sample offset and rounding) is scored against the exact pixels the game wrote for each
polygon: coverage (IoU) first, then colour on the covered pixels.
"""
import argparse
import itertools
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cap_render import parse, fields, W, H  # noqa: E402


def spans(verts, yround, yoff, xrule):
    """(py, x0, x1) spans: pixels x0..x1-1 on row py, convex polygon."""
    pts = [((round(y) if yround else y), x) for x, y, *_ in verts]
    ys = [p[0] for p in pts]
    out = []
    lo = int(math.floor(min(ys))) - 1
    hi = int(math.ceil(max(ys))) + 1
    n = len(pts)
    for py in range(max(lo, 0), min(hi, H)):
        sy = py + yoff
        xs = []
        for k in range(n):
            (ya, xa), (yb, xb) = pts[k], pts[(k + 1) % n]
            if ya == yb:
                continue
            if (ya <= sy < yb) or (yb <= sy < ya):
                xs.append(xa + (sy - ya) * (xb - xa) / (yb - ya))
        if len(xs) < 2:
            continue
        xl, xr = min(xs), max(xs)
        f = math.ceil if xrule == "ceil" else (lambda v: int(round(v)))
        x0, x1 = max(f(xl), 0), min(f(xr), W)
        if x1 > x0:
            out.append((py, x0, x1))
    return out


def plane(verts, idx):
    """Attribute idx as a plane a*x + b*y + c through the first three vertices (screen space)."""
    (x0, y0), (x1, y1), (x2, y2) = [(v[0], v[1]) for v in verts[:3]]
    v0, v1, v2 = verts[0][idx], verts[1][idx], verts[2][idx]
    det = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)
    if abs(det) < 1e-12:
        return None
    a = ((v1 - v0) * (y2 - y0) - (v2 - v0) * (y1 - y0)) / det
    b = ((x1 - x0) * (v2 - v0) - (x2 - x0) * (v1 - v0)) / det
    return a, b, v0 - a * x0 - b * y0


def texels(verts, sp, persp, toff, trnd, page):
    if persp:
        vv = [(x, y, 1.0 / q if q else 0.0, a, b) for x, y, q, a, b in verts]
        P = plane(vv, 2), plane(vv, 3), plane(vv, 4)
    else:
        P = None, plane(verts, 3), plane(verts, 4)
    if P[1] is None or P[2] is None or (persp and P[0] is None):
        return {}
    out = {}
    r = (lambda v: int(math.floor(v + 0.5))) if trnd else (lambda v: int(math.floor(v)))
    for py, x0, x1 in sp:
        for px in range(x0, x1):
            cx, cy = px + toff, py + toff
            a = P[1][0] * cx + P[1][1] * cy + P[1][2]
            b = P[2][0] * cx + P[2][1] * cy + P[2][2]
            if persp:
                z = P[0][0] * cx + P[0][1] * cy + P[0][2]
                if not z:
                    continue
                a, b = a / z, b / z
            out[(px, py)] = page[(r(b) & 255) * 256 + (r(a) & 255)] if page else 0
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cap")
    ap.add_argument("--writer", type=int, default=3)
    ap.add_argument("--limit", type=int, default=120)
    args = ap.parse_args()
    prims, pages, _, _ = parse(args.cap)
    sel = [(fields(r), c) for w, r, c in prims if w == args.writer][: args.limit]
    persp = args.writer in (3, 4)
    print(f"writer {args.writer}: {len(sel)} polygons, {'perspective' if persp else 'affine'}")
    best = None
    for yround, yoff, xrule in itertools.product((False, True), (0.0, 0.5), ("ceil", "round")):
        i = u = 0
        for f, ch in sel:
            game = {(o % W, o // W) for o in ch}
            ours = {(x, py) for py, x0, x1 in spans(f["verts"], yround, yoff, xrule) for x in range(x0, x1)}
            i += len(ours & game)
            u += len(ours | game)
        iou = i / max(u, 1)
        print(f"  coverage yround={yround!s:5} yoff={yoff} x={xrule:5}: IoU {iou:.4f}")
        if best is None or iou > best[0]:
            best = (iou, yround, yoff, xrule)
    _, yround, yoff, xrule = best
    print("best coverage:", best)
    for toff, trnd in itertools.product((0.0, 0.5), (False, True)):
        m = n = 0
        for f, ch in sel:
            sp = spans(f["verts"], yround, yoff, xrule)
            ours = texels(f["verts"], sp, persp, toff, trnd, pages.get(f["page"]))
            for (x, y), v in ours.items():
                g = ch.get(y * W + x)
                if g is None:
                    continue
                n += 1
                m += g == v
        print(f"  texel offset={toff} round={trnd!s:5}: colour {m / max(n, 1):.4f} ({n} px)")


if __name__ == "__main__":
    main()
