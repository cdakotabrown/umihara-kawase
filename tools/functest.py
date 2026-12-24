#!/usr/bin/env python3
"""Check readable C routines against the real game: tools/functest.py <area> [test name] [options]

Builds <game>/c/tests/<area>.c + <game>/c/<area>.c (+ --deps a,b or every other c/*.c with --all), captures each
tested routine's registers and all of WRAM at entry and exit in Mesen (cached in build/cap/), runs the C on the
captured input and compares. NODATA = the scenarios never called it (or it never returns within a frame).
Area "all" runs every area, linked together."""
import argparse, glob, json, os, struct, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mesen
D = mesen.game.DIR
CAP = os.path.join(D, "build/cap")
LUA = os.path.join(mesen.ROOT, "tools/lua/fn_capture.lua")

def capture(addr, a):
    path = os.path.join(CAP, "%06X.cap" % addr)
    if os.path.exists(path) and not a.recapture:
        return
    sc = json.load(open(os.path.join(D, "cfg/scenarios.json")))
    buf, stats = bytearray(), []
    def job(j):
        name, seed = j
        extra = {k: '"%s"' % v if isinstance(v, str) else v for k, v in sc[name].items()}
        extra.update(ENTRY=addr, NMI=int(a.nmi, 16), SAMPLES=a.samples, GAP=a.gap)
        return name, seed, mesen.run(LUA, seed, a.frames, extra)
    jobs = [(n, s) for n in a.scenario.split(",") for s in mesen.parse_seeds(a.seeds)]
    with ThreadPoolExecutor(len(jobs)) as ex:
        for name, seed, text in ex.map(job, jobs):
            pend = None
            for line in text.splitlines():
                f = line.split()
                if line.startswith(("IN ", "OUT ")):
                    v = [int(x, 16) for x in f[3:10]]
                    rec = struct.pack("<5H2B", *v) + bytes.fromhex(f[10])
                    if f[0] == "IN": pend = rec
                    else: buf += pend + rec
                elif f and f[0] == "STAT":
                    stats.append("%s/%d: calls %s, kept %s, dropped %s" % (name, seed, *f[1:4]))
    tmp = "%s.%d" % (path, os.getpid())
    open(tmp, "wb").write(buf); os.replace(tmp, path)
    print("captured %06X  %s" % (addr, "; ".join(stats)))

def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("area"); p.add_argument("name", nargs="?")
    p.add_argument("--deps", default="", help="other c/<x>.c files to link")
    p.add_argument("--all", action="store_true", help="link every c/*.c")
    p.add_argument("--scenario", default="attract,play"); p.add_argument("--seeds", default="1")
    p.add_argument("--frames", type=int, default=9000); p.add_argument("--samples", type=int, default=12)
    p.add_argument("--gap", type=int, default=97); p.add_argument("--nmi", default="8081AC")
    p.add_argument("--recapture", action="store_true"); p.add_argument("--jobs", type=int, default=4)
    a = p.parse_args()
    os.makedirs(CAP, exist_ok=True)
    c = lambda n: os.path.join(D, "c", n + ".c")
    if a.area == "all":
        srcs = glob.glob(c("*")) + [t for t in glob.glob(c("tests/*")) if not t.endswith("harness.c")]
    else:
        srcs = [c("tests/" + a.area)] + (glob.glob(c("*")) if a.all else [c(n) for n in [a.area] + [x for x in a.deps.split(",") if x]])
    exe = os.path.join(D, "build", "functest_%s_%d" % (a.area, os.getpid()))      # own file: runs may overlap
    subprocess.run(["gcc", "-g", "-O1", "-Wall", "-Wno-unused", "-fno-strict-aliasing", "-fwrapv", "-no-pie", "-o", exe, c("tests/harness"), *srcs,
                    "-Wl,--unresolved-symbols=ignore-all"], check=True)
    todo = [l.split() for l in subprocess.run([exe, "list"], capture_output=True, text=True).stdout.splitlines()]
    with ThreadPoolExecutor(a.jobs) as ex:
        list(ex.map(lambda t: capture(int(t[0], 16), a), [t for t in todo if a.name in (None, t[1])]))
    code = subprocess.run([exe, "run", os.path.join(D, mesen.game.ROM), CAP] + ([a.name] if a.name else [])).returncode
    os.unlink(exe)
    sys.exit(code)

if __name__ == "__main__":
    main()
