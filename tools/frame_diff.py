#!/usr/bin/env python3
"""Compare two folders of reference frames written by THOTD_DUMP (src/linux/framedump.c).

    python3 -I tools/frame_diff.py A B            # identical? per frame
    python3 -I tools/frame_diff.py A B --down2    # B is 2x: take the top-left pixel of each 2x2 block

Each file is "THOTD-IDX w h pitch bpp n\\n" then h rows of w bytes (colour indices). Files are paired
by name. Prints one line per mismatching frame and a summary. Exit status 0 when every paired frame
matches (within --tolerance mismatching pixels, default 0 for identical runs).
"""
import argparse
import os
import sys


def read_frame(path):
    with open(path, "rb") as f:
        header = f.readline().split()
        if not header or header[0] != b"THOTD-IDX":
            raise ValueError(f"{path}: not a THOTD-IDX frame")
        w, h, pitch = int(header[1]), int(header[2]), int(header[3])
        data = f.read()
    rows = [data[y * pitch:y * pitch + w] for y in range(h)]
    return w, h, rows


def downsample2(w, h, rows):
    """Top-left pixel of each 2x2 block: a 2x frame reduced to the game's own size."""
    nw, nh = w // 2, h // 2
    return nw, nh, [bytes(rows[2 * y][2 * x] for x in range(nw)) for y in range(nh)]


def mismatches(a, b):
    """Count pixels that differ between two frames of the same size."""
    n = 0
    for ra, rb in zip(a, b):
        n += sum(1 for x, y in zip(ra, rb) if x != y)
    return n


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--down2", action="store_true", help="B is a 2x build: reduce it before comparing")
    ap.add_argument("--tolerance", type=int, default=0, help="allowed mismatching pixels per frame")
    args = ap.parse_args()

    names = sorted(set(os.listdir(args.a)) & set(os.listdir(args.b)))
    if not names:
        sys.exit("no frame names in common")
    bad = 0
    total_px = total_diff = 0
    for name in names:
        wa, ha, ra = read_frame(os.path.join(args.a, name))
        wb, hb, rb = read_frame(os.path.join(args.b, name))
        if args.down2:
            wb, hb, rb = downsample2(wb, hb, rb)
        if (wa, ha) != (wb, hb):
            print(f"{name}: size {wa}x{ha} vs {wb}x{hb}")
            bad += 1
            continue
        d = mismatches(ra, rb)
        total_px += wa * ha
        total_diff += d
        if d > args.tolerance:
            bad += 1
            print(f"{name}: {d} pixels differ ({100.0 * d / (wa * ha):.3f}%)")
    print(f"frames {len(names)}, not matching {bad}, pixels differing {total_diff} of {total_px}")
    sys.exit(0 if bad == 0 else 1)


if __name__ == "__main__":
    main()
