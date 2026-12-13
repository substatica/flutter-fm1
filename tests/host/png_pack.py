# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 flutter contributors
"""The host simulator's screenshots made small for the repository (tests/run_host_tests.sh screens): each PNG's image
data, which the simulator stores uncompressed, deflated again at zlib's best, each row filtered by whichever of PNG's
filters (none, Sub, Up, Average, Paeth) leaves its bytes smallest. The pixels are unchanged.

  python3 tests/host/png_pack.py FILE.png ..."""
import struct
import sys
import zlib


def chunks(data):
    at = 8
    while at < len(data):
        n, kind = struct.unpack(">I4s", data[at:at + 8])
        yield kind, data[at + 8:at + 8 + n]
        at += 12 + n


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else b if pb <= pc else c


def unfilter(raw, w, h, bpp):
    stride, rows, prev, at = w * bpp, [], bytearray(w * bpp), 0
    for _ in range(h):
        f, row = raw[at], bytearray(raw[at + 1:at + 1 + stride])
        at += 1 + stride
        for i in range(stride):
            a = row[i - bpp] if i >= bpp else 0
            b, c = prev[i], prev[i - bpp] if i >= bpp else 0
            row[i] = (row[i] + (0, a, b, (a + b) >> 1, paeth(a, b, c))[f]) & 255
        rows.append(row)
        prev = row
    return rows


def refilter(rows, bpp):
    out, prev = bytearray(), bytearray(len(rows[0]))
    for row in rows:
        best = None
        for f in range(5):
            line = bytearray([f])
            for i in range(len(row)):
                a = row[i - bpp] if i >= bpp else 0
                b, c = prev[i], prev[i - bpp] if i >= bpp else 0
                line.append((row[i] - (0, a, b, (a + b) >> 1, paeth(a, b, c))[f]) & 255)
            score = sum(v if v < 128 else 256 - v for v in line[1:])
            if best is None or score < best[0]:
                best = (score, line)
        out += best[1]
        prev = row
    return bytes(out)


def chunk(kind, body):
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)


def pack(path):
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise SystemExit(f"{path}: not a PNG")
    parts = list(chunks(data))
    head = dict(parts)[b"IHDR"]
    w, h, depth, colour, _, _, interlace = struct.unpack(">IIBBBBB", head)
    if depth != 8 or colour not in (2, 6) or interlace:
        raise SystemExit(f"{path}: only 8-bit RGB or RGBA, not interlaced")
    bpp = 3 if colour == 2 else 4
    rows = unfilter(zlib.decompress(b"".join(b for k, b in parts if k == b"IDAT")), w, h, bpp)
    body = zlib.compress(refilter(rows, bpp), 9)
    out = data[:8] + chunk(b"IHDR", head) + chunk(b"IDAT", body) + chunk(b"IEND", b"")
    if len(out) < len(data):
        open(path, "wb").write(out)
    return len(data), min(len(out), len(data))


if __name__ == "__main__":
    for p in sys.argv[1:]:
        a, b = pack(p)
        print(f"{p}: {a} -> {b} bytes")
