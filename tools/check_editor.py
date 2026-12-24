#!/usr/bin/env python3
"""The stage editor without its window (docs/editor.md).
work   random changes to the game's stages: after each, one start, no thing lost, undo and redo exact, and what is written reads back the same
play   the stages that come of it, played in the real engine: none may stop it
same   every stage of the game, written by the editor and read again, plays exactly as before: picture, sound, memory
usage: tools/check_editor.py [work] [play] [same] [--exe build/pc/umihara_headless] [--long] [--jobs 4]"""
import argparse, glob, os, re, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("what", nargs="*"); ap.add_argument("--exe", default=os.path.join(HERE, "build/pc/umihara_headless"))
ap.add_argument("--long", action="store_true"); ap.add_argument("--jobs", type=int, default=4)
args = ap.parse_args()
WHAT = args.what or ["work", "play", "same"]
EXE, ROM = os.path.abspath(args.exe), os.path.join(HERE, "baserom/umihara.sfc")
os.makedirs(os.path.join(HERE, "build/check_editor"), exist_ok=True)
OUT = tempfile.mkdtemp(dir=os.path.join(HERE, "build/check_editor"))
KEYS = "60:right,200:right+b,215:right,300:left,420:y,440:,600:left+b,620:left,900:right"
# stage 05 names a palette twice and is written with one of them: other numbers in the video memory for the same picture
NUMBERS_DIFFER = {"05"}


def call(*command, timeout=250):
    p = subprocess.run([str(c) for c in command], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
    return p.returncode, p.stdout.decode(errors="replace")


def work(seed):
    status, text = call(OUT + "/editor_test", OUT + "/assets", seed, 160, OUT)
    return [] if status == 0 else ["work, seed %d: %s" % (seed, text.strip()[:600])]


def play(path):
    status, text = call(EXE, OUT + "/assets", "--field", "23:" + path, "--frames", 1500, "--keys", KEYS, "--quiet")
    return [] if status == 0 else ["play %s: status %d, %s" % (os.path.basename(path), status, text[:300])]


def same(name):
    runs = [call(EXE, OUT + "/assets", "--field", field, "--frames", 900, "--keys", KEYS, "--hash", 10)[1]
            for field in (name, "%s:=%s/%s.tmj" % (name, OUT, name))]
    a, b = ([l.split() for l in r.splitlines() if l.startswith("HASH")] for r in runs)
    if name in NUMBERS_DIFFER: a, b = ([l[-2:] for l in r] for r in (a, b))     # the picture and the battery
    return [] if len(a) > 80 and a == b else ["same %s: %d and %d hashes, differ" % (name, len(a), len(b))]


def main():
    for command in ([EXE, "--import", ROM, OUT + "/pak"], [EXE, "--export", OUT + "/pak", OUT + "/assets"]):
        status, text = call(*command)
        if status: sys.exit("%s failed: %s" % (command[1], text))
    bad, said = [], []
    with ThreadPoolExecutor(args.jobs) as pool:
        if "same" in WHAT:
            stages = sorted(os.path.basename(p)[:2] for p in glob.glob(OUT + "/assets/stages/*.tmj"))
            bad += sum(pool.map(same, stages), [])
            said.append("%d of %d stages the same after rewriting" % (len(stages) - len(bad), len(stages)))
        if "work" in WHAT or "play" in WHAT:
            engine = [p for p in glob.glob(HERE + "/pc/*.c") + glob.glob(HERE + "/pc/*/*.c") + glob.glob(HERE + "/c/*.c")
                      if not re.search(r"/pc/(ui\w*|window|menu|settings|headless)\.c$|/font/|/snes/|/lakesnes/(?!statehandler)", p)]
            objects = [OUT + "/%d.o" % i for i in range(len(engine) + 1)]
            flags = ["-O1", "-w", "-std=gnu11", "-fwrapv", "-fno-strict-aliasing", "-DUMIHARA_PROGRAM", *("-I%s/pc%s" % (HERE, d) for d in ("", "/snes", "/lakesnes"))]
            built = list(pool.map(lambda j: call("gcc", *flags, "-c", "-o", j[1], j[0]), zip(engine + [HERE + "/tools/editor_test.c"], objects)))
            built.append(call("gcc", "-o", OUT + "/editor_test", *objects, "-lm"))
            if any(s for s, _ in built): sys.exit("cannot build the test: " + "".join(t for _, t in built)[:900])
            seeds = range(1, 101 if args.long else 25)
            bad += sum(pool.map(work, seeds), [])
            said.append("%d changes" % (160 * len(seeds)))
            if "play" in WHAT:
                paths = sorted(p for p in glob.glob(OUT + "/*.tmj") if "_" in os.path.basename(p))[: None if args.long else 60]
                if not paths: bad.append("play: no stages were written")
                bad += sum(pool.map(play, paths), [])
                said.append("%d stages of random work played" % len(paths))
    print("\n".join(["WRONG " + b for b in bad] + [", ".join(said)]))
    if not bad: shutil.rmtree(OUT)
    return bool(bad)


if __name__ == "__main__": sys.exit(main())
