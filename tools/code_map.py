#!/usr/bin/env python3
"""Which bytes of the ROM are code and which are data, as seen in recorded runs: cfg/code_map.txt <-> build/umihara.cdl.

  tools/code_map.py unpack      cfg/code_map.txt -> build/umihara.cdl, which tools/disasm.py reads (make disasm does this)
  tools/code_map.py pack        the other way, after tools/cdl.py has added what new runs saw

A line is "<offset in the ROM> <flags> <flags>*<times> ...", all hexadecimal, for a stretch of bytes; untouched stretches are left out.
Flags: 01 code, 02 data, 04 jump target, 08 subroutine, 10 X is 8 bits, 20 M is 8 bits. No byte of the ROM itself is in it."""
import os, re, sys
import game

MAP, CDL = os.path.join(game.DIR, "cfg/code_map.txt"), os.path.join(game.DIR, game.CDL)
SIZE, GAP, PER_LINE = 0x100000, 8, 24


def pack(cdl):
    lines, at = [], 0
    while at < len(cdl):
        if not cdl[at]: at += 1; continue
        start, runs = at, []
        while at < len(cdl) and len(runs) < PER_LINE and any(cdl[at:at + GAP]):
            end = at
            while end < len(cdl) and cdl[end] == cdl[at]: end += 1
            runs.append("%02X" % cdl[at] + ("*%X" % (end - at) if end - at > 1 else "")); at = end
        lines.append("%05X %s\n" % (start, " ".join(runs)))
    return "".join(lines)


def unpack(text):
    cdl = bytearray(SIZE)
    for line in text.splitlines():
        if not line.strip() or line[0] == "#": continue
        at, *runs = line.split(); at = int(at, 16)
        for run in runs:
            flags, _, times = run.partition("*")
            n = int(times or "1", 16); cdl[at:at + n] = bytes([int(flags, 16)]) * n; at += n
    if len(cdl) != SIZE: sys.exit("cfg/code_map.txt goes beyond the ROM")
    return bytes(cdl)


if __name__ == "__main__":
    if sys.argv[1:] == ["pack"]:
        cdl = open(CDL, "rb").read(); text = pack(cdl); assert unpack(text) == cdl
        open(MAP, "w").write("# Code and data in the ROM: tools/code_map.py\n" + text)
    elif sys.argv[1:] == ["unpack"]:
        os.makedirs(os.path.dirname(CDL), exist_ok=True); open(CDL, "wb").write(unpack(open(MAP).read()))
    else: sys.exit(__doc__)
