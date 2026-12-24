#!/usr/bin/env python3
"""Print recorded play as button timelines: the attract mode's three recordings, the technique demonstrations
shown before some fields, or the replays in a battery RAM file (.srm).

usage: tools/replay_dump.py [--srm FILE] [--runs] [-o build/replays.txt]

Without --runs each button gets a row, one character per 4 frames. With it, one line per run of equal buttons.
The output is derived from the ROM: keep it under build/, never commit it. Format: docs/replay.md."""
import argparse, os

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROM = open(os.path.join(HERE, "baserom/umihara.sfc"), "rb").read()
BUTTONS = [(0x80, "B"), (0x40, "A"), (0x20, "X"), (0x10, "L"), (8, "up"), (4, "down"), (2, "left"), (1, "right")]
END = 0x00FF                                    # the word: no buttons are 0xFF with a count of 0
CELL, WIDTH = 4, 100

rom = lambda a: (a >> 16 & 0x7F) << 15 | a & 0x7FFF
le16 = lambda b, o: b[o] | b[o + 1] << 8

def field_number(field):
    """the number shown on screen: byte 4 of the field's header"""
    return ROM[rom(0x810000 | le16(ROM, rom(0x81F218) + 2 * field)) + 4]

def runs(data, at, limit=None):
    """[(buttons, frames)] from just after the first, skipped word. A count of 0 holds for 65536 frames: the end."""
    out, total = [], 0
    while at + 1 < len(data):
        word = le16(data, at); at += 2
        if word == END: return out, "end mark"
        if word >> 8 == 0: return out, "last buttons held on (no end mark)"
        n = word >> 8
        if limit is not None and total + n >= limit: return out + [(word & 255, limit - total)], "clock"
        out.append((word & 255, n)); total += n
    return out, "end of data"

def names(b, mask=0xFF): return "+".join(n for bit, n in BUTTONS if b & bit & mask) or "-"

def show(out, title, data, at, limit=None, as_runs=False, mask=0xDF):
    rs, why = runs(data, at, limit)
    frames = [b & mask for b, n in rs for _ in range(n)]
    out("%s: %d runs, %d frames (%.1f s), ends by %s" % (title, len(rs), len(frames), len(frames) / 60.0988, why))
    if as_runs:
        t = 0
        for b, n in rs: out("  %5d %4d  %s" % (t, n, names(b, mask))); t += n
    else:
        for start in range(0, len(frames), CELL * WIDTH):
            part = frames[start:start + CELL * WIDTH]
            out("  frame %d" % start)
            for bit, name in BUTTONS:
                row = "".join("#" if any(f & bit for f in part[i:i + CELL]) else "." for i in range(0, len(part), CELL))
                if "#" in row: out("  %5s %s" % (name, row))
    out("")

def attract(out, a):
    for i in range(3):
        t = rom(0x82AA8E) + 4 * i
        ptr, field = le16(ROM, t) | ROM[t + 2] << 16, ROM[t + 3]
        bank_end = (rom(ptr) | 0x7FFF) + 1
        show(out, "attract %d: $%06X, field index %d (FIELD %d)" % (i, ptr, field, field_number(field)), ROM[:bank_end], rom(ptr) + 2, as_runs=a.runs)

def demonstrations(out, a):
    t = rom(0x82CD95)
    while not ROM[t + 1] & 0x80:
        field, d = le16(ROM, t), rom(0x820000 | le16(ROM, t + 2)); t += 4
        while not ROM[d + 1] & 0x80: d += 3      # the map's spans
        length = 0x10000 - le16(ROM, d + 6)
        show(out, "demonstration before field index %d (FIELD %d)" % (field, field_number(field)), ROM, d + 8, length, a.runs, 0xFF)

def tile_text(name):
    """names are tile numbers: letters are ASCII, digits $60-$69, kana shown as numbers"""
    return "".join(chr(c) if 0x41 <= c <= 0x5A else chr(c - 0x30) if 0x60 <= c <= 0x69 else " " if not c else "<%02X>" % c for c in name)

def battery(out, a):
    s = open(a.srm, "rb").read()[:0x800]
    out("state %s, sum %04X (0000 = good)" % ({0x30: "clean", 0x77: "interrupted while writing"}.get(s[7], "%02X?" % s[7]), sum(le16(s, i) for i in range(0, 0x800, 2)) & 0xFFFF))
    at, seen = le16(s, 10), set()
    while at and at < 0x7F0 and at not in seen:
        seen.add(at)
        size, what = le16(s, at + 2), le16(s, at + 12)
        how = "unfinished" if what & 0x2000 else "cleared" if what & 0x4000 else "missed"
        show(out, "$%03X '%s' field index %d (FIELD %d), %s%s, %d bytes" % (at, tile_text(s[at + 4:at + 12]), what & 255, field_number(what & 63), how,
             ", 1-up already taken" if what & 0x1000 else "", size), s[:at + size], at + 16, as_runs=a.runs)
        at = le16(s, at)

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--srm"); ap.add_argument("--runs", action="store_true")
    ap.add_argument("-o", default=os.path.join(HERE, "build/replays.txt"))
    a = ap.parse_args()
    lines = []
    if a.srm: battery(lines.append, a)
    else: attract(lines.append, a); demonstrations(lines.append, a)
    open(a.o, "w").write("\n".join(lines) + "\n")
    print("\n".join(lines))

if __name__ == "__main__":
    main()
