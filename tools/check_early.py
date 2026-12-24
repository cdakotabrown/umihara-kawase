#!/usr/bin/env python3
"""The Enhanced picture (pc/host.c, draw_early) against the console's: in a field it must be the same picture, one frame earlier,
and the game must not notice.
  tools/check_early.py [--exe build/pc/umihara_headless] [--jobs 4]"""
import argparse, os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("--exe", default=os.path.join(HERE, "build/pc/umihara_headless"))
ap.add_argument("--jobs", type=int, default=4)
args = ap.parse_args()
ROM = os.path.join(HERE, "baserom/umihara.sfc")


def play(steps, seed):
    """buttons that walk, jump, cast and pause, always the same for a seed"""
    keys, at, n = ["300:start", "306:"], 700, seed * 7919 + 1
    while at < steps:
        n = (n * 1103515245 + 12345) & 0x7FFFFFFF
        what = ["right", "right+b", "left", "y+right", "y+up", "y+up+right", "y+down", "y", "left+b", "", "up", "down", "start"][(n >> 12) % 13]
        long = 4 if what == "start" else 5 + (n >> 20) % 50
        keys += ["%d:%s" % (at, what), "%d:" % (at + long)]
        at += long + 1
    return ",".join(keys)


# name, frames, options
RUNS = [("play %d" % s, 5000, ["--keys", play(5000, s)]) for s in range(1, 5)] + \
       [("wide %d" % s, 4000, ["--keys", play(4000, s), "--width", "398", "--stretch"]) for s in (5, 6)] + \
       [("demo", 6000, [])]


def run(options, frames):
    p = subprocess.run([args.exe, ROM, "--frames", str(frames), "--hash", "1", "--pictures"] + options, capture_output=True, text=True, timeout=300)
    if p.returncode: sys.exit("status %d: %s" % (p.returncode, p.stderr[-500:]))
    pictures = re.findall(r"^PICTURE (\d+) (.+) (\w{16})$", p.stdout, re.M)
    game = [(h[:5], h[6:]) for h in (l.split()[1:] for l in p.stdout.split("\n") if l.startswith("HASH"))]         # all but the picture
    return pictures, game


def check(job):
    name, frames, options = job
    (usual, game), (early, game2), (steady, game3) = (run(options + more, frames) for more in ([], ["--early"], ["--early", "--steady"]))
    n = same = 0
    bad = []
    for i in range(len(usual) - 1):
        if usual[i][1] in ("stage", "pause", "ending"):
            n += 1
            if usual[i + 1][1] == "-": continue           # the field is over: the console switches the screen off instead
            if early[i][2] != usual[i + 1][2]: bad.append(int(usual[i][0]))
        elif early[i][2] != usual[i][2]: bad.append(int(usual[i][0]))
    ok = not bad and n > frames // 10 and game == game2 == game3 and len(game) > frames - 20
    moved = sum(a[2] != b[2] for a, b in zip(early, steady))
    ok = ok and moved > n // 4
    return ok, "%-8s %d pictures one frame earlier, %d wrong%s; memory and sound %s; steady water changes %d" % (
        name, n, len(bad), " (first at %s)" % bad[:5] if bad else "", "the same" if game == game2 == game3 else "DIFFERENT", moved)


with ThreadPoolExecutor(args.jobs) as pool: results = list(pool.map(check, RUNS))
for ok, text in results: print("ok    " if ok else "FAILED", text)
print("all passed" if all(ok for ok, _ in results) else "FAILED")
sys.exit(not all(ok for ok, _ in results))
