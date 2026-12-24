#!/usr/bin/env python3
"""Is the game the same whatever compiles it?   packaging/compare_builds.py [--frames 4000] [--seeds 4] [--builds gcc,windows]

Builds umihara_headless with gcc, clang, gcc with unsigned `char` (as on ARM), gcc with the address and undefined behaviour
sanitizers, and MinGW (run under Wine); whatever is not installed is named and left out. Each plays the attract mode and random keys, rewinding on
the way: memory, picture and sound must be the same every 250 frames; loads a saved state the last build has written; and turns the
ROM into a pak, that into a folder and that into a pak: the same files. The sanitizers must have nothing to say."""
import argparse, hashlib, os, random, re, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

TOP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.environ["TMPDIR"] = tempfile.tempdir = os.path.join(TOP, "build/scratch/release/tmp")     # /tmp can be memory, and small
os.makedirs(tempfile.tempdir, exist_ok=True)
FLAGS = "-std=gnu11 -w -fno-strict-aliasing -fwrapv "
SANITIZE = "-fsanitize=address,undefined"
BUILDS = {
    "gcc": ("PC_CC=gcc", "PC_CFLAGS=-O2 " + FLAGS),
    "clang": ("PC_CC=clang", "PC_CFLAGS=-O2 " + FLAGS),
    "unsigned-char": ("PC_CC=gcc", "PC_CFLAGS=-O2 -funsigned-char " + FLAGS),
    "sanitizers": ("PC_CC=gcc", "PC_CFLAGS=-O1 -g -fno-omit-frame-pointer %s %s" % (FLAGS, SANITIZE), "PC_LDFLAGS=" + SANITIZE),
    "windows": (),
}


FIELDS = [0x06, 0x24, 0x10, 0x30, 0x08]                # forced where a new game would begin, for other creatures and movers


def keys(seed):
    """Start through the menus, then a girl who mostly runs right, casts and jumps"""
    r, t, out = random.Random(seed), 300, []
    for _ in range(12):
        out += ["%d:start" % t, "%d:" % (t + 4)]
        t += 60
    while len(out) < 1500:
        held = set(r.sample(["b", "y", "y", "up", "down", "left", "right", "right"], r.randrange(4)))
        held = {"start"} if r.random() < .02 else {"select"} if r.random() < .01 else held
        out.append("%d:%s" % (t, "+".join(sorted(held))))
        t += r.randrange(3, 40)
    return ",".join(out)


def build(name):
    folder = "build/compare/" + name
    if name == "windows":
        command = ["make", folder + "/umihara_headless.exe", "PCW=" + folder]
        if not shutil.which("wine"):
            return "no Wine"
    else:
        if not shutil.which(BUILDS[name][0].split("=")[1]):
            return "no " + BUILDS[name][0].split("=")[1]
        command = ["make", folder + "/umihara_headless", "PCB=" + folder, *BUILDS[name]]
    p = subprocess.run(command, cwd=TOP, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    if p.returncode:
        print(p.stdout[-3000:])
        return "does not build"


def program(name):
    exe = "build/compare/%s/umihara_headless" % name
    return ["wine", exe + ".exe"] if name == "windows" else [exe]


def start(name, *arguments):
    """what it printed, without the sanitizers' words, and those"""
    env = dict(os.environ, WINEDEBUG="-all", WINEPREFIX=os.path.join(TOP, "build/wine"),
               ASAN_OPTIONS="detect_leaks=0:detect_stack_use_after_return=0")
    try:
        p = subprocess.run(program(name) + list(arguments), cwd=TOP, env=env, timeout=300, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           text=True, errors="replace")
    except subprocess.TimeoutExpired:
        return "FAILED: still running after 300 s", []
    said = {re.sub(r"0x[0-9a-f]+", "X", l) for l in p.stdout.splitlines() if "runtime error" in l or "AddressSanitizer" in l}
    if p.returncode:
        return "FAILED: exit status %d: %s" % (p.returncode, p.stdout[-300:]), said
    return "\n".join(l.strip() for l in p.stdout.splitlines() if "runtime error" not in l), said


def play(name, seed, frames, rom, temp):
    state = os.path.join(temp, "%s.%d.state" % (name, seed))
    options = ["--frames", str(frames), "--hash", "250", "--rewind-test", "900,60", "--state-save", "1500," + state]
    if seed:
        options += ["--keys", keys(seed)]
    if seed > 1:
        options += ["--poke", "690:25B=%02X" % FIELDS[(seed - 2) % len(FIELDS)]]
    if seed > 2:
        options += ["--width", "432"]
    return start(name, rom, *options)


def go_on(name, maker, frames, rom, temp):
    """load the state another build has written"""
    return start(name, rom, "--state-load", os.path.join(temp, maker + ".1.state"), "--frames", str(frames), "--hash", "250", "--keys", keys(1))


def tree(folder):
    h = hashlib.md5()
    for d, folders, files in os.walk(folder):
        folders.sort()
        for f in sorted(files):
            h.update(os.path.relpath(os.path.join(d, f), folder).replace(os.sep, "/").encode() + open(os.path.join(d, f), "rb").read())
    return h.hexdigest()


def convert(name, rom, temp):
    """ROM -> pak -> folder -> pak"""
    pak, folder, again = (os.path.join(temp, name + x) for x in (".pak", ".export", ".again.pak"))
    said, results = set(), []
    for step, made in (("--import", rom, pak), pak), (("--export", pak, folder), folder), (("--build", folder, again), again):
        text, words = start(name, *step)
        said |= set(words)
        if text.startswith("FAILED") or not os.path.exists(made):
            return "FAILED: %s: %s" % (step[0], text), said
        results.append(tree(made) if os.path.isdir(made) else hashlib.md5(open(made, "rb").read()).hexdigest())
    return " ".join(results), said


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--rom", default="baserom/umihara.sfc")
    ap.add_argument("--frames", type=int, default=4000, help="logic frames per run, 2000 or more")
    ap.add_argument("--seeds", type=int, default=4)
    ap.add_argument("--jobs", type=int, default=3, help="processes at once")
    ap.add_argument("--builds", default=",".join(BUILDS))
    a = ap.parse_args()
    ok, names = True, []
    with ThreadPoolExecutor(a.jobs) as pool:          # each with one compiler at a time
        problems = dict(zip(a.builds.split(","), pool.map(build, a.builds.split(","))))
    for name, problem in problems.items():
        if problem:
            print("%-14s NOT TESTED: %s" % (name, problem))
            ok &= problem.startswith("no ")
        else:
            names.append(name)
    first = names[0]
    with tempfile.TemporaryDirectory() as temp, ThreadPoolExecutor(a.jobs) as pool:
        def compare(what, jobs):
            """jobs: (build, name of the run) -> future; every build must have the first one's result"""
            nonlocal ok
            for name in names:
                bad, said, runs = [], set(), [run for n, run in jobs if n == name]
                for run in runs:
                    got, words = jobs[name, run].result()
                    said |= set(words)
                    if got.startswith("FAILED") or "DIFFERENT" in got:
                        bad.append("%s: %s" % (run, got))
                    elif (first, run) in jobs and got != jobs[first, run].result()[0]:
                        bad.append("%s: not the same as with %s" % (run, first))
                ok &= not bad and not said
                print("%-14s %s: %s" % (name, what, "FAILED" if bad or said else "ok, %d" % len(runs)), flush=True)
                for l in bad + sorted(said)[:40]:
                    print("    " + l)

        compare("played, rewound", {(n, "seed %d" % i): pool.submit(play, n, i, a.frames, a.rom, temp) for i in range(a.seeds + 1) for n in names})
        compare("states of %s and its own" % names[-1], {(n, "state of " + m): pool.submit(go_on, n, m, a.frames, a.rom, temp)
                                                 for n in names for m in {names[-1], n}})
        compare("pak, export, build", {(n, "conversion"): pool.submit(convert, n, a.rom, temp) for n in names})
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
