#!/usr/bin/env python3
"""Estimate the USB cost of mirroring one frame of an FM-1 screen band.

  python3 research/mirror_cost.py [--band Y0 Y1] SCREEN.png ...

Each PNG must be a 240x240 FM-1 screen capture. A few synthetic visualisations (scope, spectrum, noise) are
always included. Prints the bytes one frame costs on the wire (USB-MIDI event packets, so a 4/3 overhead on the
SysEx bytes) for:

  fm1-base     charlesvestal/fm1-base device/mirror.c: RGB565 runs with a 64-colour cache, frames of <= 256 code
               bytes / 32 rows, sealed in the update framing (pack7 + checksum). Re-implemented from the source.
  fm1b-2x2     the same codec on the band averaged 2x2 to 120 px wide (a possible device-side extension).
  BS v1       Big Screen v1 = FM-1 Mirror, pfkellogg (as in zvenson/dinghy firmware/src/screen_mirror): 4-byte runs, <= 70-byte
               row messages.
  BS v2       Big Screen v2, konsumer/foma bigscreen/bigscreen.h: changed 16x16 tiles, colour cache, <= 128-byte messages.
  brief-332    the original brief's proposal: 2x2 average, RGB332, byte RLE, 7-bit groups.

Worst case for a visualisation: every row of the band is assumed changed and redrawn full width, so fm1-base's
segment-hash skipping (only changed 30-pixel segments are sent) is not credited. Real traffic is lower.
"""
import argparse
import math

import numpy as np
from PIL import Image, ImageDraw

MR_CAP, MR_MROWS = 256, 32


def mr_hash(c):
    return ((c * 40503) >> 10) & 63


def rgb565(img):
    a = np.asarray(img.convert("RGB"), dtype=np.uint32)
    return ((a[..., 0] >> 3) << 11) | ((a[..., 1] >> 2) << 5) | (a[..., 2] >> 3)


def runs(row, cap):
    i = 0
    while i < len(row):
        n = 1
        while i + n < len(row) and row[i + n] == row[i] and n < cap:
            n += 1
        yield row[i], n
        i += n


def fm1b_row(row, st):                              # mr_code_row: bytes of code for one row
    out = 0
    for v, n in runs(row, 1 << 30):
        if v != st["cur"]:
            k = mr_hash(v)
            if st["cache"][k] == v:
                out += 1
                n -= 1
            else:
                m = min(n, 64)
                out += 3
                st["cache"][k] = v
                n -= m
            st["cur"] = v
        out += math.ceil(n / 128)
    return out


def fm1b_cost(px):                                  # mirror_blit's frame split, then mr_seal
    total, r, h = 0, 0, px.shape[0]
    rows = [px[i].tolist() for i in range(h)]
    while r < h:
        st = {"cur": 0, "cache": [0] * 64}
        code = n = 0
        while r < h and n < MR_MROWS:
            c = fm1b_row(rows[r], st)
            if n and code + c > MR_CAP:
                break
            code += c
            n += 1
            r += 1
        total += 2 + math.ceil((7 + 5 + code) * 8 / 7)
    return total * 4 / 3


def fm1mirror_cost(px):
    total = 0
    for r in range(px.shape[0]):
        k = sum(1 for _ in runs(px[r].tolist(), 127))
        total += 4 * k + 10 * math.ceil(k / 15)
    return total * 4 / 3


def bs_hash(c):
    return ((c >> 11) * 3 + ((c >> 5) & 63) * 5 + (c & 31) * 7) & 63


def bs2_run(run):
    n = 0
    while run > 32:
        run -= min(run, 2080)
        n += 2
    return n + (1 if run else 0)


def bs2_cost(screen, y0, y1, msg=128, tile=16):
    """konsumer/foma bigscreen.h version 2: the 16x16 tiles that touch rows y0..y1 (all assumed changed), in
    rectangles of up to (msg - 16) // 3 // 16 tiles of one tile row, each split into messages of <= msg bytes
    (13-byte header + F7); each message starts with an empty cache, the last colour black."""
    h, w = screen.shape
    per = max(1, (msg - 16) // 3 // tile)
    total = 0
    for ty in range(y0 // tile * tile, y1, tile):
        for tx in range(0, w, per * tile):
            rows = [screen[y, tx:tx + per * tile].tolist() for y in range(ty, min(ty + tile, h))]
            r = 0
            while r < len(rows):
                k, prev, run, cache, n = 13, 0, 0, [0] * 64, 0
                while r + n < len(rows):
                    k0, run0, prev0, cache0 = k, run, prev, cache[:]
                    for c in rows[r + n]:
                        if c == prev:
                            run += 1
                            continue
                        k += bs2_run(run)
                        run = 0
                        i = bs_hash(c)
                        if cache[i] == c:
                            k += 1
                        else:
                            cache[i] = c
                            k += 3
                        prev = c
                    if n and k + 2 * (run // 2080 + 1) + 1 > msg:
                        k, run, prev, cache = k0, run0, prev0, cache0
                        break
                    n += 1
                total += k + bs2_run(run) + 1
                r += n
    return total * 4 / 3


def down2(px):                                      # 2x2 average (RGB888), even height
    r = ((px >> 11) & 31) * 255 // 31
    g = ((px >> 5) & 63) * 255 // 63
    b = (px & 31) * 255 // 31
    a = np.stack([r, g, b], -1)[: px.shape[0] // 2 * 2].astype(np.uint32)
    return (a[0::2, 0::2] + a[1::2, 0::2] + a[0::2, 1::2] + a[1::2, 1::2]) // 4


def to565(a):
    return ((a[..., 0] >> 3) << 11) | ((a[..., 1] >> 2) << 5) | (a[..., 2] >> 3)


def brief_cost(a):
    p = ((a[..., 0] >> 5) << 5 | (a[..., 1] >> 5) << 2 | (a[..., 2] >> 6)).astype(int)
    total, per = 0, max(1, 480 // p.shape[1])
    for c0 in range(0, p.shape[0], per):
        flat = p[c0:c0 + per].ravel().tolist()
        out = lit = i = 0
        while i < len(flat):
            n = 1
            while i + n < len(flat) and flat[i + n] == flat[i] and n < 129:
                n += 1
            if n >= 2:
                out += (1 + lit if lit else 0) + 2
                lit = 0
                i += n
            else:
                lit += 1
                i += 1
                if lit == 128:
                    out += 1 + lit
                    lit = 0
        out += 1 + lit if lit else 0
        total += 2 + math.ceil((10 + min(out, len(flat))) * 8 / 7)
    return total * 4 / 3


def synthetic():
    out = {}
    pts = [(x, 137 + 50 * math.sin(x / 15) * math.cos(x / 41)) for x in range(240)]
    im = Image.new("RGB", (240, 240))
    ImageDraw.Draw(im).line(pts, fill=(0, 255, 160), width=2)
    out["synthetic: scope, 2 px line"] = im
    big = Image.new("RGB", (960, 960))
    ImageDraw.Draw(big).line([(x * 4, y * 4) for x, y in pts], fill=(0, 255, 160), width=8)
    out["synthetic: scope, anti-aliased"] = big.resize((240, 240), Image.LANCZOS)
    im = Image.new("RGB", (240, 240))
    d = ImageDraw.Draw(im)
    for b in range(24):
        h = 1 + int(109 * abs(math.sin(b * 0.7)))
        d.rectangle([b * 10 + 1, 198 - h, b * 10 + 8, 197], fill=(255, 80 + b * 7, 40))
    out["synthetic: spectrum, 24 flat bars"] = im
    out["synthetic: noise (absolute worst)"] = Image.fromarray(
        np.random.default_rng(1).integers(0, 256, (240, 240, 3), np.uint8))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--band", nargs=2, type=int, default=[76, 198], metavar=("Y0", "Y1"),
                    help="rows to mirror (default 76 198: Felucca's graph panel)")
    ap.add_argument("png", nargs="*")
    a = ap.parse_args()
    y0, y1 = a.band
    shots = synthetic()
    for p in a.png:
        im = Image.open(p)
        if im.size == (240, 240):
            shots[p] = im
    print(f"band rows {y0}..{y1 - 1}; bytes per frame on the wire")
    print(f"{'source':48s} {'fm1-base':>9s} {'fm1b-2x2':>9s} {'BS v1':>9s} {'BS v2':>9s} {'brief-332':>9s}")
    for name, im in shots.items():
        full = rgb565(im)
        px = full[y0:y1]
        d = down2(px)
        print(f"{name[-48:]:48s} {fm1b_cost(px):9.0f} {fm1b_cost(to565(d)):9.0f} "
              f"{fm1mirror_cost(px):9.0f} {bs2_cost(full, y0, y1):9.0f} {brief_cost(d):9.0f}")


if __name__ == "__main__":
    main()
