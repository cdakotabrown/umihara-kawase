#!/usr/bin/env python3
"""Runs every check of the C and of the program side by side and says in a line each, as it ends, how it went.

usage: tools/check_all.py [--long] [--exe build/pc/umihara_headless] [--jobs 6] [--limit seconds] [--out folder] [--list] [word ...]
  --long   the full amount: more seeds, calls and frames, every scenario, in many independent parts
  --exe    the headless program to compare with the real game; the window program is expected beside it
  --jobs   processes at a time (normally as many as there are idle processors, from 3 to 6; 2 if less than 3000 MB of memory are free)
  --limit  a check that takes longer is stopped, with everything it started, and has failed (normally 300; --long: 1200)
  --out    for output and scratch files, normally build/check_all: calls that run side by side need one each
  word     only the checks with one of these words in their name

Exit status 0 = all passed, 1 = a check failed, 2 = something is missing. The output of each: <out>/<name>.txt. What each compares:
its own --help, and docs/coverage.md. A tools/check_*.py this file does not know is run too, with --exe and --long if it takes them."""
import argparse, atexit, glob, json, os, re, shutil, signal, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
def places():
    """as many as there are idle processors, from 3 to 6; 2 if memory is short"""
    free = int(re.search(r"MemAvailable:\s+(\d+)", open("/proc/meminfo").read())[1]) // 1024
    return 2 if free < 3000 else max(3, min(6, int(os.cpu_count() - os.getloadavg()[0])))
ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("words", nargs="*"); ap.add_argument("--long", action="store_true"); ap.add_argument("--list", action="store_true")
ap.add_argument("--exe", default=os.path.join(HERE, "build/pc/umihara_headless")); ap.add_argument("--jobs", type=int, default=places())
ap.add_argument("--limit", type=int); ap.add_argument("--out", default=os.path.join(HERE, "build/check_all"))
args = ap.parse_args()
OUT = os.path.abspath(args.out)
LIMIT = args.limit or (1200 if args.long else 300)
EXE, WINDOW = os.path.abspath(args.exe), os.path.join(os.path.dirname(os.path.abspath(args.exe)), "umihara")
pick = lambda quick, thorough: thorough if args.long else quick

# Tests of functest.py for routines that no captured play reaches: compared on invented situations instead (docs/coverage.md)
NOT_PLAYED = """81D0FA 81D0CE 81D068 81CFC3 80EC60 80E3AB 80E8F4 81C8B0 81C4A7 81C490 81C457 81BA80 81BA50 81BA34 81B661 81B627 81B614 81B42F
 81B421 81B018 81AFC7 81ADDD 81AC2B 81AB73 81A9FD 81A43F 809241 82B275 8090A2 809089 80C6DD 80C6FE 80C76A 818924 82C51F 82C4A1""".split()

def functest_verdict(status, text):
    lines = re.findall(r"^(PASS|FAIL|NODATA) (\w+) (\w+): (\d+)/(\d+)", text, re.M)
    new = [n for v, a, n, *_ in lines if v == "NODATA" and a not in NOT_PLAYED]
    failed = [n for v, a, n, *_ in lines if v == "FAIL"]
    ok = bool(lines) and not failed and not new and status in (0, 1)
    return ok, "%d routines, %d captured calls%s%s" % (sum(l[0] == "PASS" for l in lines), sum(int(l[3]) for l in lines),
        "; differ: " + " ".join(failed) if failed else "", "; no captures: " + " ".join(new) if new else "")

def summary(status, text):
    """the numbers a check printed, added up"""
    total = lambda pattern: sum(int(n) for n in re.findall(pattern, text, re.M))
    parts = [(total(r"(\d+) comparisons"), "comparisons"), (total(r"(\d+) calls the same"), "calls"), (total(r"(\d+) frames the same"), "frames"),
             (total(r"(\d+) frames compared"), "frames"), (total(r"(\d+) logic frames identical"), "logic frames"), (total(r"(\d+) of \d+ identical"), "pictures"),
             (total(r"^PASS [0-9A-F]{6} \w+: (\d+)/"), "calls"), (total(r"(\d+) compared frames"), "frames"), (total(r"(\d+) DSP writes"), "DSP writes"),
             (total(r"^(\d+) pictures at 256"), "pictures"), (total(r"(\d+) of \d+ (?:runs the same|plays leave|notes set up)"), "runs or notes"), (total(r"(\d+) damaged paks"), "damaged files"), (total(r"^(\d+) of \d+ passed"), "tests")]
    said = ", ".join("%d %s" % p for p in parts if p[0])
    last = [l for l in text.strip().split("\n") if l.strip()]
    return status == 0, said or (last[-1].strip()[:110] if last else "said nothing")

class Job:
    """width: processes it keeps busy; after: names of jobs that must have passed first"""
    def __init__(self, name, command, width=1, verdict=summary, env=None, after=()):
        self.name, self.command, self.width, self.verdict, self.env, self.after = name, command, width, verdict, env or {}, after

def spread(items, parts): return [items[i::parts] for i in range(parts)]

def jobs():
    py = lambda script, *a: [sys.executable, os.path.join(HERE, script), *map(str, a)]
    found = [Job("functest", py("tools/functest.py", "all"), verdict=functest_verdict)]

    # invented states, in C: calls per routine; frames of the line; calls per routine from the captures
    fuzz = lambda what, seed, *n: Job("fuzz: %s, seed %d" % (what, seed), ["sh", os.path.join(HERE, "tools/fuzz/run.sh"), str(n[0]), str(n[-2:][0]), str(seed), what, str(n[-1])], width=3, env=dict(JOBS="3"))
    if not args.long: found.append(fuzz("all", 0, 1000, 60, 300))
    else: found += [fuzz(what, s, n) for what, n, seeds in (("objects", 20000, 4), ("line", 1500, 4), ("caps", 12000, 8)) for s in range(seeds)]

    # ROM code in rom_exec.py. (name, script, tests, seeds in quick, seeds in long, parts in long)
    M, R, L = "tools/check_movers.py", "tools/check_replay.py", "tools/check_leftovers.py"
    for name, script, tests, quick, thorough, parts in (
            ("movers: conveyors, lifts", M, "0 5 6 7 8 9 10 11 12 32 33 34 38 39", 1, 12, 4), ("movers: pillars, waves", M, "14 15 16 17 40 41 42 43 44 45", 1, 12, 4),
            ("movers: bridges, floors", M, "24 25 28 29 30 31", 1, 12, 4), ("movers: more lifts", M, "46 47 48 49 50 51 52 53 54 55 56 57 58 59", 1, 12, 4),
            ("movers: paths", M, "35", 1, 20, 2), ("movers: boxes, texts", M, "menu", 2, 20, 1),
            ("replay: ring, sram", R, "ring sram", 1, 20, 2), ("replay: long take", R, "long_take", 1, 3, 3), ("replay: camera", R, "camera", 1, 20, 2), ("replay: demos", R, "demos", 1, 3, 3),
            ("replay: staff roll, fades", R, "staff_roll fade_and_game_over", 1, 6, 2), ("replay: sound, screens", R, "sound screens", 1, 10, 2),
            ("leftovers: place", L, "place", 25, 1000, 4), ("leftovers: hook, ring, births", L, "loose_hook ring birth_slots", 8, 500, 4), ("leftovers: rows", L, "row_solid", 4, 100, 2),
            ("leftovers: lives, pictures", L, "lives_add pictures", 1, 8, 2)):
        if not args.long: found.append(Job(name, py(script, *tests.split(), "--seeds", quick)))
        else: found += [Job("%s, %d-%d" % (name, a, b), py(script, *tests.split(), "--seeds", "%d-%d" % (a, b)))
                        for a, b in ((k * thorough // parts + 1, (k + 1) * thorough // parts) for k in range(parts))]
    if args.long: found.append(Job("replay: every song", py(R, "sound", "--full", "--seeds", 2)))
    W = "tools/check_playermove.py"
    for name, kinds in (("walk, ladder, grab", "walk,ladder,grab"), ("ledge", "ledge"), ("hurt, stun, init", "hurt,init,pixels,knock,stun,deadly"),
                        ("maths, recording", "record,close,length,angle,far_angle,sine,sfx,pads,word_of,number_of")):
        if not args.long: found.append(Job("playermove: " + name, py(W, kinds, 50)))
        else: found += [Job("playermove: %s, seed %d" % (name, s), py(W, kinds, 400, s)) for s in range(1, 5)]
    if not args.long: found.append(Job("menu", py("tools/check_menu.py", "--jobs", 2, "--sessions", 4), width=2))
    else: found += [Job("menu: " + k, py("tools/check_menu.py", k, "--jobs", 3, "--sessions", 80 if k in ("title", "pause") else 160), width=3) for k in ("title", "pause", "replay", "broken")]

    # the whole program against the real game
    frames = lambda name, scenario, *more: Job("frames: " + name, py("tools/pclockstep.py", "--exe", EXE, "--scenario", scenario, "--out", os.path.join(OUT, "frames", re.sub(r"\W+", "_", name)), *more))
    scenarios = json.load(open(os.path.join(HERE, "cfg/scenarios.json")))
    if args.long: found += [frames("%s, seed %d" % (s, seed), s, "--seeds", "%d-%d" % (seed, seed), "--frames", max(7200, v.get("frames", 0)), "--shots", "every:200") for s, v in scenarios.items() for seed in (1, 2)]
    else: found += [frames(s, s, "--frames", 2000, "--shots", "every:300") for s in ("play", "replay", "attract")]

    # save states and rewind: each a folder of its own
    states = lambda name, chosen, *more: Job("state: " + name, py("tools/check_state.py", *chosen, "--exe", EXE, "--jobs", 2, "--out", os.path.join(OUT, "state", re.sub(r"\W+", "_", name)), *more), width=2)
    if not args.long: found += [states(" ".join(c), c, "--moments", 6, "--go-on", 100) for c in (["play2", "field3B", "pausemenu"], ["menus3", "replay"], ["gameover", "cleared", "pad2"])]
    else:
        every = "play1 play2 play3 play4 field06 field08 field10 field24 field30 field3B field3C field3D field3E field0A field14 field2C field39 pausemenu menus1 menus2 menus3 menus4 menus5 menus6 replay replay2 gameover cleared pad2".split()
        found += [states(" ".join(c), c, "--moments", 40) for c in spread(every, 10) + [["attract"], ["ending"]]]

    # the teammates' checks. A job named "build" makes what the others of its kind share
    spc = lambda names, seeds: Job("sound driver: " + names, py("tools/check_spc.py", *names.split(), "--seeds", seeds), width=3)
    found += [spc("songs effects", 24), spc("controls mixed random", 4)] if not args.long else [spc("songs effects controls", 24), spc("mixed", 24), spc("random", 24)]
    found += [Job("mixer: " + n, py("tools/check_mixer.py", n, "--seconds", pick(4, 20))) for n in ("mixer", "song", "state", "answers")]

    A, V, F = ("tools/check_%s.py" % n for n in ("assets", "video", "frontend"))
    less = [] if args.long else ["--quick"]
    build = "assets: build"
    found.append(Job(build, py(A, "--build-only", "static", "code", "alone", "runs", "folder", "damage", *less, "--jobs", 3), width=3))
    assets = lambda name, *more, after=(build,): Job("assets: " + name, py(A, *more, "--no-build", *less, "--jobs", 1), after=after)
    found.append(assets("static, code", "static", "code"))
    for part, parts in (("runs", pick(1, 24)), ("folder", pick(1, 6)), ("damage", pick(1, 6)), ("alone", pick(1, 4))):
        found += [assets("%s %d/%d" % (part, i, parts), part, "--part", "%d/%d" % (i, parts)) for i in range(1, parts + 1)]
    if args.long: found.append(assets("what no run read", "coverage", after=tuple(j.name for j in found if j.name.startswith(("assets: runs", "assets: folder")))))

    found.append(Job("early picture", py("tools/check_early.py", "--exe", EXE, "--jobs", 3), width=3))
    video = lambda name, *more: Job("video: " + name, py(V, "--no-build", "--jobs", 1, *more), after=("video: build",))
    found.append(Job("video: build", py(V, "--build-only", "--jobs", 3), width=3))
    if not args.long:
        found += [video("every 2nd field, %d/2" % i, "--only", "fields", "--frames", 400, "--part", "%d/4" % (2 * i)) for i in (1, 2)]
        found += [video("scenes", "--only", "scenes", "--scene", "menu,idle,pause,gameover", "--frames", 2000), video("ending", "--only", "scenes", "--scene", "ending", "--fields", 38, "--frames", 3000),
                  video("widths", "--only", "logic", "--frames", 600, "--part", "1/3")]
    else: found += [video("%s %d/%d" % (what, i, parts), "--only", what, "--seeds", "1-2", "--part", "%d/%d" % (i, parts)) for what, parts in (("fields", 16), ("scenes", 4), ("logic", 4)) for i in range(1, parts + 1)]
    if os.path.exists(WINDOW):
        # time and displays measure how even the pictures and the sound come: they get the machine to themselves, as far as this program can give it
        every = subprocess.run(py(F, "--groups"), capture_output=True, text=True).stdout.split()
        for g in pick([g for g in every if g in ("start", "play", "editor")], every):
            alone = g in ("time", "displays")
            found.append(Job("window: " + g, py(F, "--program", WINDOW, "--out", os.path.join(OUT, "window"), "--group", g, "--jobs", 2), width=args.jobs if alone else 2))

    known = {"check_%s.py" % n for n in "all menu movers replay leftovers playermove state spc mixer assets video frontend".split()}
    for path in sorted(glob.glob(os.path.join(HERE, "tools/check_*.py"))):
        script = os.path.basename(path)
        if script in known: continue
        source, more = open(path).read(), []
        if '"--exe"' in source: more += ["--exe", EXE]
        if '"--long"' in source and args.long: more += ["--long"]
        if '"--jobs"' in source: more += ["--jobs", "3"]
        found.append(Job(script[6:-3], py("tools/" + script, *more), width=3 if "Pool" in source else 1))
    return [j for j in found if not args.words or any(w in j.name for w in args.words)]

running, stopping = set(), []

def stop_everything(*_):
    stopping.append(1)
    for p in list(running): kill(p)
    shutil.rmtree(TEMP, True)
    os._exit(130)

def kill(p):
    """the process and all it started: each job is a process group of its own"""
    try: os.killpg(p.pid, signal.SIGKILL)
    except ProcessLookupError: pass

def output_of(job): return os.path.join(OUT, re.sub(r"\W+", "_", job.name).strip("_") + ".txt")

def run(job):
    """-> passed, what to say, seconds, seconds of processor time, output"""
    started, path, late = time.time(), output_of(job), []
    with open(path, "wb") as f:
        p = subprocess.Popen(job.command, stdin=subprocess.DEVNULL, stdout=f, stderr=subprocess.STDOUT, cwd=HERE, env=dict(os.environ, TMPDIR=TEMP, **job.env), start_new_session=True)
    running.add(p)
    timer = threading.Timer(LIMIT, lambda: (late.append(1), kill(p))); timer.start()
    _, status, used = os.wait4(p.pid, 0)
    timer.cancel(); running.discard(p); kill(p)                       # nothing it started may stay behind
    code = p.returncode = os.waitstatus_to_exitcode(status)
    text = open(path, "rb").read().decode(errors="replace")
    ok, said = job.verdict(code, text)
    if late: ok, said = False, "stopped after %d s; until then: %s" % (LIMIT, said)
    elif not ok and not re.search(r"differ|FAIL", said): said += " (status %d)" % code
    return ok, said, time.time() - started, used.ru_utime + used.ru_stime, text

TEMP = os.path.join(OUT, "tmp", str(os.getpid()))
def make_temp():
    """the checks' temporary files go here: /tmp may be memory"""
    os.makedirs(TEMP); atexit.register(shutil.rmtree, TEMP, True)

def main():
    todo = jobs()
    if args.list:
        for j in todo: print("%-34s %s" % (j.name, " ".join(os.path.relpath(c, HERE) if c.startswith("/") else c for c in j.command[1:])))
        return 0
    for f, why in ((os.path.join(HERE, "baserom/umihara.sfc"), "the game's ROM"), (EXE, "the program: make pc")):
        if not os.path.exists(f): print("missing: %s (%s)" % (f, why)); return 2
    if not todo: print("no check has such a name; see --list"); return 2
    make_temp()
    signal.signal(signal.SIGINT, stop_everything); signal.signal(signal.SIGTERM, stop_everything)
    times_file = os.path.join(OUT, "times%s.json" % ("_long" if args.long else ""))
    try: times = json.load(open(times_file))
    except (OSError, ValueError): times = {}
    cost = lambda j: times.get(j.name, [30, 30])[0] if isinstance(times.get(j.name, [30, 30]), list) else 30
    todo.sort(key=lambda j: (-any(j.name in k.after for k in todo), -cost(j)))     # builds first, then the longest, as measured last time
    names = {j.name for j in todo}
    changed, free, results, began, total = threading.Condition(), [args.jobs], {}, time.time(), len(todo)
    def work(job):
        try: ok, said, seconds, cpu, text = run(job)
        except Exception as e: ok, said, seconds, cpu, text = False, "could not be run: %s" % e, 0, 0, ""
        with changed:
            free[0] += min(job.width, args.jobs); results[job.name] = ok; times[job.name] = [round(seconds, 1), round(cpu, 1)]
            print("%s %3d/%d %-34s %4.0f s  %s" % ("PASS" if ok else "FAIL", len(results), total, job.name, seconds, said), flush=True)
            if not ok:
                lines = [l for l in text.split("\n") if re.search(r"FAIL|differ|DIFF|rror|STOPPED|HANG", l)] or text.strip().split("\n")[-8:]
                print("".join("       | %s\n" % l[:200] for l in lines[:8]) + "       (all of it: %s)" % os.path.relpath(output_of(job)), flush=True)
            changed.notify_all()
    threads = []
    with changed:
        while todo:
            ready = [j for j in todo if all(n in results or n not in names for n in j.after)]
            for j in [j for j in ready if any(results.get(n) is False for n in j.after)]:
                todo.remove(j); ready.remove(j); results[j.name] = False
                print("FAIL %3d/%d %-34s %4d s  not run: %s failed" % (len(results), total, j.name, 0, ", ".join(j.after)), flush=True)
            # the first that fits; a wide one that has waited its turn is not overtaken for ever
            job = next((j for j in ready if min(j.width, args.jobs) <= free[0]), None)
            if job is None:
                if todo: changed.wait()
                continue
            todo.remove(job); free[0] -= min(job.width, args.jobs)
            t = threading.Thread(target=work, args=(job,), daemon=True); t.start(); threads.append(t)
    for t in threads:
        while t.is_alive(): t.join(1)
    json.dump(times, open(times_file, "w"), indent=0)
    failed = sorted(n for n, ok in results.items() if not ok)
    print("%s: %d checks, %d failed%s, %d s" % ("FAILED" if failed else "ALL PASSED", len(results), len(failed), " (" + ", ".join(failed) + ")" if failed else "", time.time() - began))
    return 1 if failed else 0

if __name__ == "__main__": sys.exit(main())
