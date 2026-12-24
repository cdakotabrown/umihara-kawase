#!/usr/bin/env python3
"""Screenshots from headless play -> build/shots/seed<N>_<frame>.png, plus a contact sheet per seed
(build/shots/seed<N>_sheet.png, 3 across).

  tools/shots.py --frames 300,600,900 [--seeds 1] [--set INPUT=0] [--set 'SCRIPT="400:start"']
                 [--set 'POKES="75=1"'] ...

--set passes globals to the Lua prelude (see tools/lua/random_input.lua)."""
import argparse, os, struct, sys, zlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mesen


def read_rgb_png(path):
    """Minimal decoder for Mesen's 8-bit RGB/RGBA screenshots -> (w, h, rows of RGB byte triples)."""
    d = open(path, "rb").read()
    i, idat = 8, b""
    while i < len(d):
        n, = struct.unpack(">I", d[i:i + 4]); t = d[i + 4:i + 8]; c = d[i + 8:i + 8 + n]; i += 12 + n
        if t == b"IHDR":
            w, h, _, ct = struct.unpack(">IIBB", c[:10])
        elif t == b"IDAT":
            idat += c
    bpp = {6: 4, 2: 3}[ct]
    raw, rows, prev, o = zlib.decompress(idat), [], bytearray(w * bpp), 0
    for _ in range(h):
        f = raw[o]; line = bytearray(raw[o + 1:o + 1 + w * bpp]); o += 1 + w * bpp
        for x in range(len(line)):
            a = line[x - bpp] if x >= bpp else 0; b = prev[x]; c = prev[x - bpp] if x >= bpp else 0
            if f == 1: line[x] = (line[x] + a) & 255
            elif f == 2: line[x] = (line[x] + b) & 255
            elif f == 3: line[x] = (line[x] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c; pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(b"".join(bytes(line[x * bpp:x * bpp + 3]) for x in range(w)))
        prev = line
    return w, h, rows


def contact_sheet(paths, out, cols=3):
    ims = [read_rgb_png(p) for p in paths]
    w, h = ims[0][0], ims[0][1]
    nrows = (len(ims) + cols - 1) // cols
    blank = b"\x40" * (3 * w)
    raw = bytearray()
    for y in range(h * nrows):
        raw.append(0)
        for c in range(cols):
            k = (y // h) * cols + c
            raw += ims[k][2][y % h] if k < len(ims) else blank
    ch = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    open(out, "wb").write(b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", w * cols, h * nrows, 8, 2, 0, 0, 0))
                          + ch(b"IDAT", zlib.compress(bytes(raw))) + ch(b"IEND", b""))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seeds", default="1")
    ap.add_argument("--frames", required=True, help="comma-separated frame numbers")
    ap.add_argument("--set", action="append", default=[])
    a = ap.parse_args()
    frames = sorted(int(x) for x in a.frames.split(","))
    extra = dict(kv.split("=", 1) for kv in a.set)
    extra["SHOTS"] = '"%s"' % ",".join(map(str, frames))
    out = os.path.join(mesen.game.DIR, "build/shots")
    os.makedirs(out, exist_ok=True)
    script = os.path.join(mesen.ROOT, "tools/lua/shots.lua")
    for seed, text in mesen.run_many(script, mesen.parse_seeds(a.seeds), frames[-1] + 1, extra):
        paths = []
        for line in text.splitlines():
            if line.startswith("SHOT "):
                _, f, hx = line.split(" ", 2)
                path = os.path.join(out, "seed%d_%s.png" % (seed, f))
                open(path, "wb").write(bytes.fromhex(hx))
                paths.append(path)
        if paths:
            contact_sheet(paths, os.path.join(out, "seed%d_sheet.png" % seed))
            print(os.path.join(out, "seed%d_sheet.png" % seed), "(%d shots)" % len(paths))
        else:
            print("seed %d: no screenshots" % seed, file=sys.stderr)


if __name__ == "__main__":
    main()
