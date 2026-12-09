#!/usr/bin/env python3
"""Extract the CD audio tracks of a .bin / .cue disc image to WAV files.

    python tools/rip_cd_audio.py "<path to HOTD.cue>" --out game/Music

Writes Track02.wav, Track03.wav ... (the disc's own track numbers, as the
1998 PC install names its music: Music\\TrackNN.wav). Each track is copied
whole, from INDEX 01 to the next track's start (or the end of the file for
the last one). Nothing is trimmed or re-encoded: CD audio is 16-bit stereo
44.1 kHz little-endian PCM, the same as a .wav's data.

Read only: the disc image is never modified.
"""
import argparse
import os
import re
import sys
import wave

SECTOR = 2352          # raw CD sector: 2352 bytes of audio/data
FRAMES_PER_SEC = 75    # a cue sheet's MM:SS:FF counts 75 frames a second
CHUNK = 1 << 20        # copy 1 MiB at a time


def parse_cue(cue_path):
    """Return (tracks, files). Each track: number, audio flag, file name, index00, index01 (frames)."""
    tracks = []
    current_file = None
    with open(cue_path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            line = raw.strip()
            m = re.match(r'^FILE\s+(?:"([^"]+)"|(\S+))', line, re.I)
            if m:
                current_file = m.group(1) or m.group(2)
                continue
            m = re.match(r"^TRACK\s+(\d+)\s+(\S+)", line, re.I)
            if m:
                tracks.append({
                    "number": int(m.group(1)),
                    "audio": m.group(2).upper() == "AUDIO",
                    "file": current_file,
                    "index00": None,
                    "index01": None,
                })
                continue
            m = re.match(r"^INDEX\s+(\d+)\s+(\d+):(\d+):(\d+)", line, re.I)
            if m and tracks:
                idx = int(m.group(1))
                frames = (int(m.group(2)) * 60 + int(m.group(3))) * FRAMES_PER_SEC + int(m.group(4))
                if idx == 0:
                    tracks[-1]["index00"] = frames
                elif idx == 1:
                    tracks[-1]["index01"] = frames
    return tracks


def resolve_file(cue_dir, name):
    """The cue's FILE name, matched case-insensitively (cue sheets written on Windows)."""
    name = name.replace("\\", "/")
    path = os.path.join(cue_dir, name)
    if os.path.exists(path):
        return path
    want = name.lower()
    for entry in os.listdir(cue_dir):
        if entry.lower() == want:
            return os.path.join(cue_dir, entry)
    sys.exit(f"error: the cue names {name!r}, which is not in {cue_dir}")


def audio_spans(tracks, bin_size):
    """(track number, start byte, end byte) for each audio track."""
    spans = []
    for i, t in enumerate(tracks):
        if not t["audio"] or t["index01"] is None:
            continue
        start = t["index01"] * SECTOR
        end = bin_size
        if i + 1 < len(tracks) and tracks[i + 1]["file"] == t["file"]:
            nxt = tracks[i + 1]
            boundary = nxt["index00"] if nxt["index00"] is not None else nxt["index01"]
            end = min(bin_size, boundary * SECTOR)
        # whole stereo 16-bit frames only (4 bytes each)
        end = start + (end - start) // 4 * 4
        if end > start:
            spans.append((t["number"], start, end))
    return spans


def write_track(src, start, end, out_path):
    with wave.open(out_path, "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(44100)
        src.seek(start)
        left = end - start
        while left > 0:
            data = src.read(min(CHUNK, left))
            if not data:
                break
            w.writeframes(data)
            left -= len(data)
    return (end - start) / (44100 * 4)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cue", help="the .cue sheet (its FILE line names the .bin)")
    ap.add_argument("--out", default="game/Music", help="output folder (default: game/Music)")
    args = ap.parse_args()

    cue_path = os.path.abspath(args.cue)
    cue_dir = os.path.dirname(cue_path)
    tracks = parse_cue(cue_path)
    if not tracks:
        sys.exit("error: no TRACK lines in the cue sheet")

    # one data file is the usual case; each audio track is cut from its own file
    files = {}
    for t in tracks:
        if t["file"] and t["file"] not in files:
            files[t["file"]] = resolve_file(cue_dir, t["file"])

    os.makedirs(args.out, exist_ok=True)
    written = 0
    for name, path in files.items():
        size = os.path.getsize(path)
        file_tracks = [t for t in tracks if t["file"] == name]
        with open(path, "rb") as src:
            for number, start, end in audio_spans(file_tracks, size):
                out_path = os.path.join(args.out, f"Track{number:02d}.wav")
                seconds = write_track(src, start, end, out_path)
                print(f"Track{number:02d}.wav  {seconds / 60:5.2f} min  {os.path.getsize(out_path) / 2**20:6.1f} MiB")
                written += 1
    print(f"{written} audio track(s) written to {args.out}")


if __name__ == "__main__":
    main()
