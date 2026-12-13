#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 flutter contributors
"""Make the built-in loops of a developer's build (docs/DESIGN.md §9): excerpts of your own WAV files, as IMA ADPCM
pages the firmware decodes as the decks reach them, on the rack while no stick is in. The output is a C header of your
audio: it stays out of git (local/ is git-ignored), and the firmware is built without it (the tapes come from a
stick's library) unless it is there as local/dev_loops.h.

    python tools/make_loops.py [--seconds S | --total T] [--out local/dev_loops.h] FILE.wav[@START] ...

One loop per FILE, at most sixteen: the rack, the tapes the four decks take (decks 1 to 4 start on the first four).
--total T splits T seconds evenly among them (S each); the firmware holds about 64 s of loops in all (DESIGN.md §5).
A file no longer than S plays whole, as a loop already (a break);
a longer one gives an excerpt of S seconds where its sound is steadiest (FILE@START: from START seconds instead),
with its loop point crossfaded in. Every loop: mono, 22,050 Hz (the 7 1/2 ips tape speed), its loudness evened.
Needs numpy and scipy. PCM WAVs only (16-bit or 24-bit); MP3-in-WAV is refused.

A WAV's own loop points (the first loop of its smpl chunk, as samplers and loop editors write them) go with it: a
longer file's excerpt starts just before the loop (unless FILE@START), its own crossfade ahead of the loop so the
loop is the file's sound as it was, and the FM-1 starts the tape on that loop when its WAV LOOPS setting is on (the
default). Points outside the excerpt are dropped, and said so.

Each page is 2048 samples, as the engine's: a 4-byte header (the decoder's state at the page's start: predictor,
int16, and step index) and 1024 bytes of 4-bit codes, the low nibble first. Every page decodes on its own.
"""
import argparse
import os
import struct
import sys

import numpy as np
from scipy.signal import resample_poly

RATE = 22050
PAGE = 2048
PAGE_BYTES = 4 + PAGE // 2
XFADE = 0.4                              # seconds: the loop point's crossfade, baked in
RMS_DB = -16.0                           # each loop's loudness
PEAK = 0.95

STEPS = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
         107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
         876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
         5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385,
         24623, 27086, 29794, 32767]
INDEX = [-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8]


def read_wav(path):
    """(rate, float mono -1..1, its own loop or None) of a PCM WAV: the loop is the smpl chunk's first, its first
    sample frame and the frame after its last, at the file's rate"""
    with open(path, "rb") as f:
        b = f.read()
    if b[:4] != b"RIFF" or b[8:12] != b"WAVE":
        raise SystemExit(f"make_loops: {path}: not a WAV")
    i, fmt, data, loop = 12, None, None, None
    while i + 8 <= len(b):
        cid, n = b[i:i + 4], struct.unpack_from("<I", b, i + 4)[0]
        if cid == b"fmt ":
            fmt = struct.unpack_from("<HHIIHH", b, i + 8)
        elif cid == b"data":
            data = b[i + 8:i + 8 + n]
        elif cid == b"smpl" and n >= 36 + 24 and i + 8 + 60 <= len(b) and struct.unpack_from("<I", b, i + 36)[0]:
            first, last = struct.unpack_from("<II", b, i + 8 + 36 + 8)     # (after its cue id and type; the last
            if last >= first:                                              # frame is in the loop)
                loop = (first, last + 1)
        i += 8 + n + (n & 1)
    if not fmt or data is None:
        raise SystemExit(f"make_loops: {path}: no fmt or data chunk")
    tag, ch, rate, _, _, bits = fmt
    if tag not in (1, 0xFFFE) or bits not in (16, 24):
        raise SystemExit(f"make_loops: {path}: format {tag:#x}, {bits}-bit: PCM 16 or 24-bit only")
    if bits == 16:
        x = np.frombuffer(data[:len(data) // (2 * ch) * 2 * ch], "<i2").astype(np.float32) / 32768.0
    else:
        raw = np.frombuffer(data[:len(data) // (3 * ch) * 3 * ch], np.uint8).reshape(-1, 3).astype(np.int32)
        v = raw[:, 0] | raw[:, 1] << 8 | raw[:, 2] << 16
        x = (np.where(v >= 1 << 23, v - (1 << 24), v)).astype(np.float32) / 8388608.0
    return rate, x.reshape(-1, ch).mean(axis=1), loop


def to_rate(rate, x):
    if rate == RATE:
        return x
    g = np.gcd(rate, RATE)
    return resample_poly(x, RATE // g, rate // g).astype(np.float32)


def steadiest(x, n):
    """the start of the n samples whose loudness varies least, with no gap, away from the ends"""
    hop = RATE // 20                                    # 50 ms frames
    f = x[:len(x) // hop * hop].reshape(-1, hop)
    db = 10.0 * np.log10(np.mean(f * f, axis=1) + 1e-10)
    w = n // hop
    lo, hi = int(len(db) * 0.1), int(len(db) * 0.9) - w
    if hi <= lo:
        lo, hi = 0, max(1, len(db) - w)
    floor = np.percentile(db, 40)
    best, best_s = lo, 1e9
    for s in range(lo, hi, 5):                          # every 0.25 s
        seg = db[s:s + w]
        score = np.std(seg) + (8.0 if np.mean(seg) < floor else 0.0) + max(0.0, np.median(seg) - 12.0 - seg.min())
        if score < best_s:
            best, best_s = s, score
    return best * hop


def loop_of(x, start, n):
    """n samples from start, the next XFADE crossfaded over its beginning: seamless round the loop point"""
    k = int(XFADE * RATE)
    a = x[start:start + n + k].copy()
    if len(a) < n + k:
        return x[start:start + n].copy()
    t = np.arange(k, dtype=np.float32) / k
    a[:k] = a[:k] * np.sin(0.5 * np.pi * t) + a[n:n + k] * np.cos(0.5 * np.pi * t)
    return a[:n]


def level(a):
    rms = np.sqrt(np.mean(a * a)) + 1e-9
    a = a * (10.0 ** (RMS_DB / 20.0) / rms)
    peak = np.max(np.abs(a))
    return a * (PEAK / peak) if peak > PEAK else a


def adpcm(s):
    """IMA ADPCM pages of int16 samples s (padded to whole pages): bytes. The encoder starts warm: it runs over the
    loop's last 1024 samples first (what plays before sample 0, round the loop), so the loop point decodes as the rest
    does, not from the smallest step"""
    out = bytearray()
    pages = (len(s) + PAGE - 1) // PAGE
    s = list(s)
    pred, idx = encode(s[-1024:], s[-1024] if len(s) >= 1024 else 0, 0, [])
    s += [0] * (pages * PAGE - len(s))
    for p in range(pages):
        out += struct.pack("<hBB", pred, idx, 0)
        nib = []
        pred, idx = encode(s[p * PAGE:(p + 1) * PAGE], pred, idx, nib)
        out += bytes(nib[i] | nib[i + 1] << 4 for i in range(0, PAGE, 2))
    return bytes(out)


def encode(s, pred, idx, nib):
    """samples s from state (pred, idx): their codes appended to nib, the state after them"""
    for v in s:
        step = STEPS[idx]
        d = v - pred
        code = 8 if d < 0 else 0
        d = abs(d)
        diff = step >> 3
        if d >= step:
            code |= 4
            d -= step
            diff += step
        if d >= step >> 1:
            code |= 2
            d -= step >> 1
            diff += step >> 1
        if d >= step >> 2:
            code |= 1
            diff += step >> 2
        pred = max(-32768, min(32767, pred - diff if code & 8 else pred + diff))
        idx = max(0, min(88, idx + INDEX[code]))
        nib.append(code)
    return pred, idx


def label(path):
    stem = os.path.splitext(os.path.basename(path))[0]
    return stem.split(" - ")[0].strip()[:31].rstrip()


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("files", nargs="+")
    ap.add_argument("--seconds", type=float, default=8.0)
    ap.add_argument("--total", type=float, help="seconds of loops in all, split evenly (instead of --seconds)")
    ap.add_argument("--out", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "local", "dev_loops.h"))
    a = ap.parse_args()
    if len(a.files) > 16:
        raise SystemExit("make_loops: sixteen loops at most (the rack)")
    if a.total:
        a.seconds = a.total / len(a.files)
    loops, blob = [], bytearray()
    for spec in a.files:
        path, _, at = spec.partition("@")
        rate, x, wl = read_wav(path)
        x = to_rate(rate, x)
        if wl:                                          # (the WAV's loop at RATE)
            wl = tuple((v * RATE + rate // 2) // rate for v in wl)
        n = int(a.seconds * RATE)
        if len(x) <= n + int(XFADE * RATE):
            y, start = x, 0
        else:
            start = (int(float(at) * RATE) if at else max(0, wl[0] - int(XFADE * RATE)) if wl
                     else steadiest(x, n + int(XFADE * RATE)))
            start = min(start, len(x) - n - int(XFADE * RATE))
            y = loop_of(x, start, n)
        s = np.clip(np.round(level(y) * 32767.0), -32768, 32767).astype(np.int16)
        data = adpcm(s.tolist())
        lp, note = (0, 0), ""
        if wl:                                          # (the excerpt's sample i is the file's start + i)
            ls, le = max(0, wl[0] - start), min(len(s), wl[1] - start)
            if le - ls >= RATE // 20:                   # (the FM-1's shortest loop)
                lp, note = (ls, le), f", its WAV loop {ls / RATE:.2f} to {le / RATE:.2f} s"
            else:
                note = ", its WAV loop outside the excerpt: dropped"
        loops.append((label(path), os.path.basename(path), len(s), len(blob), start / RATE, lp))
        blob += data
        print(f"deck {len(loops)}: {label(path)!r} from {os.path.basename(path)}, {start / RATE:.2f} s in, "
              f"{len(s) / RATE:.2f} s, {len(data) // 1024} KiB{note}")
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    with open(a.out, "w", encoding="ascii", newline="\n") as f:
        f.write("/* Made by tools/make_loops.py from the user's own audio: not in git (local/). */\n")
        f.write(f"#define FL_LOOP_RATE {RATE}u\n#define FL_NLOOPS {len(loops)}u\n")
        f.write("static const fl_loop_t FL_LOOPS[] = {\n")
        for name, src, n, off, at, _ in loops:
            name_c = name.encode("ascii", "replace").decode().replace("\\", "").replace('"', "")
            src_c = src.encode("ascii", "replace").decode().replace("\\", "").replace('"', "")
            f.write(f'    {{"{name_c}", "{src_c}", {n}u, {off}u, {int(at * 1000)}u}},\n')
        f.write("};\n/* each WAV's own loop (its smpl chunk's first): its first sample and the one after its last, "
                "samples of the loop; 0 0: none */\n#define FL_WAV_LOOPS 1\n"
                "static const uint32_t FL_WAV_LOOP[][2] = {\n")
        for *_, (ls, le) in loops:
            f.write(f"    {{{ls}u, {le}u}},\n")
        f.write("};\nstatic const uint8_t FL_DATA[] = {\n")
        for i in range(0, len(blob), 32):
            f.write("    " + ",".join(str(v) for v in blob[i:i + 32]) + ",\n")
        f.write("};\n")
    print(f"{a.out}: {len(loops)} loops, {len(blob) // 1024} KiB")


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    main()
