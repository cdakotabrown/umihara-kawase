#!/usr/bin/env python3
"""Captures for the areas objects, enemies and smallbody on FORCED stages (0-based numbers), into build/cap/ where
tools/functest.py finds them: most enemies live on stages the scripted scenarios never reach.
usage: python3 c/tests/objects_capture.py 0 8+hook 61+trigger ...     (one emulator run each; adds to what is
there. +hook: now and then declare an object hooked or dizzy, +trigger: start the boss, +long, +still: no input)"""
import os, struct, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__)); D = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(D, "tools"))
import mesen
from concurrent.futures import ThreadPoolExecutor
CAP, LIMIT = os.path.join(D, "build/cap"), 24
import re
addrs = [a for f in ("objects", "enemies", "smallbody")
         for a in re.findall(r"^(?:TEST|HANDLER)\(0x(\w+)", open(os.path.join(HERE, f + ".c")).read(), re.M)]
def job(spec):
    stage, *flags = spec.split("+")
    return spec, mesen.run(os.path.join(HERE, "objects_capture.lua"), 1, 7000 if "long" in flags else 2600, dict(
        STAGE=int(stage), ENTRIES='"%s"' % ",".join(addrs), SAMPLES=3, GAP=90, HOOK=int("hook" in flags),
        TRIGGER=int("trigger" in flags), SCRIPT='"700:start,760:start,820:start"', START_EVERY=0, INPUT=0 if "still" in flags else 1))
new = {}
with ThreadPoolExecutor(3) as ex:
    for spec, text in ex.map(job, sys.argv[1:]):
        n = 0
        for l in text.splitlines():
            if l.startswith("LUAERR"): print(spec, l)
            if not l.startswith("S "): continue
            f = l.split(); n += 1
            rec = b"".join(struct.pack("<5H2B", *(int(x, 16) for x in p[:7])) + bytes.fromhex(p[7]) for p in (f[2:10], f[10:18]))
            new.setdefault(f[1], []).append(rec)
        print(spec, "samples", n)
for a, recs in new.items():
    path = os.path.join(CAP, a + ".cap")
    old = open(path, "rb").read() if os.path.exists(path) else b""
    room = LIMIT - len(old) // len(recs[0])
    open(path, "wb").write(old + b"".join(recs[:max(room, 0)]))
for a in addrs:                                         # not reached: NODATA, as functest.py leaves it itself
    open(os.path.join(CAP, a + ".cap"), "ab").close()
