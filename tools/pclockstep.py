#!/usr/bin/env python3
"""Compare the native build of the readable C (build/pc/umihara_headless) with the real game in Mesen, one logic frame
at a time. How it works, what is not compared and what the results mean: docs/parity.md.

  tools/pclockstep.py [--scenario attract,play,...|all] [--seeds 1-3] [--frames 3600] [--shots every:200]

For every run Mesen writes a log (tools/lua/u_lockstep.lua) of the pads and sound status the game read and of hashes of its
memory; the native build replays it (pc/parity.c) and stops at the first difference. Then both sides dump their
memory at that frame, and the differing bytes are listed with their names and the ROM code that wrote them last."""
import argparse, bisect, glob, hashlib, json, os, re, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor, as_completed

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(HERE, "tools"))
import mesen, rgbpng

LUA = os.path.join(HERE, "tools/lua/u_lockstep.lua")
OUT = os.path.join(HERE, "build/parity")
EVERY = 10                                            # all memory is compared every so many logic frames; low WRAM always
MEMORIES = [("wram", 0x20000), ("vram", 0x10000), ("cgram", 0x200), ("oam", 0x220), ("sram", 0x800)]


def load_names():
    ram, code = [], []
    for fn in glob.glob(os.path.join(HERE, "cfg/ram.d/*.txt")):
        for l in open(fn):
            f = l.split(";")[0].split()
            if len(f) >= 3:
                ram.append((int(f[0], 16) & 0x1FFFF, int(f[1], 16), f[2]))
    for fn in glob.glob(os.path.join(HERE, "cfg/labels.d/*.txt")):
        for l in open(fn):
            f = l.split(";")[0].split()
            if len(f) >= 2 and re.fullmatch(r"[0-9A-Fa-f]{6}", f[0]):
                code.append((int(f[0], 16) | 0x800000, f[1]))
    return sorted(ram), sorted(code)


RAM, CODE = load_names()


def ram_name(a):
    best = [(size, at, name) for at, size, name in RAM if at <= a < at + size]
    if not best:
        return ""
    _, at, name = min(best)
    return name + ("+%X" % (a - at) if a > at else "")


def code_name(pc):
    k = bisect.bisect_right(CODE, (pc | 0x800000, "~")) - 1
    if k < 0 or CODE[k][0] >> 16 != (pc | 0x800000) >> 16:
        return "$%06X" % pc
    return "$%06X %s+%X" % (pc | 0x800000, CODE[k][1], (pc | 0x800000) - CODE[k][0])


def lua_settings(scenario):
    """a scenario of cfg/scenarios.json as Lua globals; "700+4x100:select" in SCRIPT = 100 presses, 4 video frames apart"""
    scenario = {k: v for k, v in scenario.items() if k.isupper()}
    if "KEYS_FILE" in scenario:                       # relative to cfg/keys/
        scenario["KEYS"] = open(os.path.join(HERE, "cfg/keys", scenario.pop("KEYS_FILE"))).read().strip()
    if "SCRIPT" in scenario:
        scenario["SCRIPT"] = re.sub(r"(\d+)\+(\d+)x(\d+):([\w+]+)", lambda m: ",".join(
            "%d:%s" % (int(m[1]) + k * int(m[2]), m[4]) for k in range(int(m[3]))), scenario["SCRIPT"])
    extra = {k: ('"%s"' % v if isinstance(v, str) else v) for k, v in scenario.items()}
    # the prelude pokes RAM when a video frame starts, which may be in the middle of the game's logic; the probe does it
    # at the pad reads, where the native build can do the same
    if "POKES" in extra:
        extra["UPOKES"] = extra.pop("POKES")
        extra["UPOKE_FROM"] = extra.pop("POKE_FROM", 0)
    return extra


def ranges(addrs, gap=1):
    out = []
    for a in addrs:
        if out and a - out[-1][1] <= gap:
            out[-1][1] = a
        else:
            out.append([a, a])
    return out


def excluded(log, n):
    if re.search(r"^M \w+\nY %d " % n, log, re.M):      # in the replay menu more is compared
        log = "X 80 CF\nX D6 D7\nX DC DF\nX E2 FF\n" + log.replace("X 00080 000FF", "x")
    return [tuple(int(v, 16) for v in l.split()[1:3]) for l in log.splitlines() if l.startswith("X ")]


def investigate(a, run, seed, extra, log, path, n):
    """dump both sides at logic frame n and describe the differences"""
    game_out = mesen.run(LUA, seed, a.frames, dict(extra, DUMP_AT=n, FULL_EVERY=1000000))
    game = {}
    for l in game_out.splitlines():
        f = l.split(" ", 3)
        if f[0] == "DUMP":
            game[f[2]] = bytes.fromhex(f[3])
    dump = os.path.join(OUT, run + ".dump")
    if os.path.exists(dump):
        os.unlink(dump)
    native(a, run, path, dict(PARITY_DUMP="%d,%s" % (n, dump)))
    if not os.path.exists(dump) or len(game) != len(MEMORIES):
        return ["    no dump from the %s" % ("game" if len(game) != len(MEMORIES) else "native build")]
    data, ours, at = open(dump, "rb").read(), {}, 0
    for name, size in MEMORIES:
        ours[name] = data[at:at + size]
        at += size
        open(os.path.join(OUT, "%s.%s.game" % (run, name)), "wb").write(game[name])
        open(os.path.join(OUT, "%s.%s.ours" % (run, name)), "wb").write(ours[name])
    skip = excluded(log, n)
    out, wram = [], []
    for name, size in MEMORIES:
        bad = [i for i in range(size) if game[name][i] != ours[name][i]
               and not (name == "wram" and any(lo <= i <= hi for lo, hi in skip))]
        if not bad:
            continue
        rs = ranges(bad)
        out.append("    %s: %d bytes differ in %d places" % (name, len(bad), len(rs)))
        if name == "wram":
            wram = rs[:a.list]
            continue
        for lo, hi in rs[:8]:
            where = "word $%04X" % (lo // 2) if name == "vram" else "$%04X" % lo
            out.append("      %s: game %s, ours %s" % (where, game[name][lo:hi + 1][:12].hex(" "), ours[name][lo:hi + 1][:12].hex(" ")))
    if wram:
        # who wrote them: watch the first bytes of each place during the frame and the ones before
        watch = [x for lo, hi in wram for x in range(lo, min(hi, lo + 1) + 1)]
        w = mesen.run(LUA, seed, a.frames, dict(extra, DUMP_AT=n, FULL_EVERY=1000000, WATCH_FROM=max(1, n - 60),
                                                WATCH='"%s"' % ",".join("%X" % x for x in watch)))
        writers = {}
        for l in w.splitlines():
            f = l.split()
            if f and f[0] == "W":
                writers.setdefault(int(f[2], 16), []).append((int(f[1]), f[3], int(f[4], 16)))
        for lo, hi in wram:
            out.append("      $%05X%s %-22s game %s, ours %s" % (lo, "-%X" % hi if hi > lo else "", ram_name(lo),
                       game["wram"][lo:hi + 1][:12].hex(" "), ours["wram"][lo:hi + 1][:12].hex(" ")))
            last = writers.get(lo) or writers.get(lo + 1)
            if last:
                out.append("          game wrote it: " + "; ".join("%s in frame %d at %s" % (v, k, code_name(pc)) for k, v, pc in last[-3:]))
            else:
                out.append("          the game did not write it in the last 60 frames")
        more = len(ranges([i for i in range(0x20000) if game["wram"][i] != ours["wram"][i]
                           and not any(lo <= i <= hi for lo, hi in skip)])) - len(wram)
        if more > 0:
            out.append("      ... and %d more places (%s/%s.wram.*)" % (more, OUT, run))
    return out


def native(a, run, path, env=None, args=()):
    sram = os.path.join(OUT, run + ".srm")
    open(sram, "wb").write(bytes(0x800))
    p = subprocess.Popen([a.exe, mesen.ROM, "--parity", path, "--sram", sram, *args], text=True, errors="replace",
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=dict(os.environ, **(env or {})))
    try:
        out, errors = p.communicate(timeout=a.timeout)
    except subprocess.TimeoutExpired:
        p.terminate()                                  # it says where it is
        try:
            out, errors = p.communicate(timeout=5)
        except subprocess.TimeoutExpired:
            p.kill()
            out, errors = p.communicate()
    return p.returncode, out, errors


def callers(a, errors):
    """the native build prints its call stack when it falls out of step: offsets into the executable -> C functions"""
    offsets = re.findall(r"\(\+0x([0-9a-f]+)\)", errors)
    rest = "\n".join(l for l in errors.splitlines() if "(+0x" not in l and l.strip())
    out = ["    " + rest[:300]] if rest else []
    if offsets:
        p = subprocess.run(["addr2line", "-f", "-s", "-e", a.exe, *("%x" % (int(o, 16) - 1) for o in offsets)], capture_output=True, text=True)
        l = p.stdout.split("\n")
        calls = ["%s (%s)" % (l[i], l[i + 1].split(" ")[0]) for i in range(0, len(l) - 1, 2)]
        out.append("    called from: " + " < ".join(c for c in calls if not c.startswith(("print_callers", "out_of_step", "??"))))
    return out


def last_video_frame(log):
    return int(re.findall(r"^P .* (\d+)$", log, re.M)[-1])


def compare_shots(run, log, shot_dir, limit):
    """Each of the game's pictures against ours. Two exceptions, for things that the game does later than we do because its logic takes time. Then the
    picture is held against the one from before our next logic frame (.before), so that nothing goes unseen:
    - late: until its next logic frame began, at beam line `late`, the game drew with the old water line etc. Below that, old and new are mixed: not compared
    - off: its next logic frame turned the screen off. Ours is black at once; the game's has to be as before down to some line, and black from there on"""
    good, off, waited, bad, missing = 0, 0, 0, [], 0
    screen_off = re.findall(r"^OFF (\d+) ", log, re.M)
    row = lambda picture, y: picture[y * 768:y * 768 + 768]
    for l in log.splitlines():
        if not l.startswith("SHOT "):
            continue
        _, n, pixels, late = (l + " 0").split()[:4]
        if limit is not None and int(n) >= limit:
            continue
        theirs = bytes.fromhex(pixels)
        ours, before = (open(fn, "rb").read() if os.path.exists(fn) else b"" for fn in (os.path.join(shot_dir, n + ".rgb"), os.path.join(shot_dir, n + ".before")))
        if len(ours) != len(theirs) or len(before) != len(theirs):
            missing += 1
            continue
        if ours == theirs:
            good += 1
            continue
        as_before = next((y for y in range(224) if row(before, y) != row(theirs, y)), 224)       # so many rows are
        if n in screen_off and not any(ours) and not any(theirs[(as_before + 1) * 768:]):
            off += 1
            continue
        if int(late) and as_before + 1 >= int(late):                                            # row 0 is beam line 1
            waited += 1
            continue
        diff = [i for i in range(0, len(ours), 3) if ours[i:i + 3] != theirs[i:i + 3]]
        bad.append((int(n), len(diff), min(diff) // 768, max(diff) // 768))
        red = bytearray(v // 4 for v in theirs)
        for i in diff:
            red[i:i + 3] = b"\xff\0\0"
        rows = b"".join(row(theirs, y) + row(ours, y) + bytes(row(red, y)) for y in range(224))
        rgbpng.write_png(os.path.join(shot_dir, n + "_diff.png"), 768, 224, rows)
    s = "pictures: %d of %d identical" % (good, good + off + waited + len(bad))
    if waited:
        s += ", %d late" % waited
    if off:
        s += ", %d screen off" % off
    if missing:
        s += ", %d not drawn by the native build" % missing
    out = ["    " + s]
    for n, count, top, bottom in bad[:6]:
        out.append("      frame %d: %d pixels, lines %d-%d (game | ours | difference: %s/%d_diff.png)" % (n, count, top, bottom, shot_dir, n))
    return not bad and not missing, out


def one(a, scenarios, sc, seed):
    run = "%s_%d" % (sc, seed)
    extra = lua_settings(scenarios[sc])
    more, shot_dir = {}, os.path.join(OUT, run + "_shots")
    if a.shots:
        every = int(a.shots.split(":")[1])
        more["SHOT_EVERY"] = every
        os.makedirs(shot_dir, exist_ok=True)
        for fn in os.listdir(shot_dir):
            os.unlink(os.path.join(shot_dir, fn))
    video_frames = a.frames or scenarios[sc].get("frames", 6000)
    a = argparse.Namespace(**dict(vars(a), frames=video_frames))
    path = os.path.join(OUT, run + ".log")

    def record(**settings):
        """one run of the game, or the log of an earlier one with the same settings and the same probe"""
        probe = re.sub(r"\s*--.*", "", open(LUA).read())
        for tool in ("random_input.lua",):
            probe += open(os.path.join(os.path.dirname(LUA), tool)).read()
        key = "S " + hashlib.sha1(json.dumps([probe, seed, a.frames, extra, settings, EVERY], sort_keys=True).encode()).hexdigest()
        if a.reuse and os.path.exists(path):
            log = open(path).read()
            if log.startswith(key + "\n"):
                if "SHOT_EVERY" in settings:
                    log += open(path[:-4] + ".shots").read()
                return log, sum(1 for l in log.splitlines() if l.startswith("Y "))
        log = mesen.run(LUA, seed, a.frames, dict(extra, FULL_EVERY=EVERY, **settings), timeout=60 + a.frames // 30)
        log = re.sub(r"(^E \d+$).*", r"\1\n", log, count=1, flags=re.M | re.S)     # Mesen goes on a little after the end
        shots = [l + "\n" for l in log.splitlines() if l.startswith(("SHOT ", "OFF "))]
        if shots:
            open(path[:-4] + ".shots", "w").write("".join(shots))
        complete = "LUAERR" not in log and "\nE " in log
        open(path, "w").write((key + "\n" if complete else "") + "".join(l + "\n" for l in log.splitlines() if l[:2] in ("X ", "K ", "P ", "A ", "N ", "M ", "Y ", "E ")))
        return log, sum(1 for l in log.splitlines() if l.startswith("Y "))

    log, frames = record(**more)
    err = [l for l in log.splitlines() if l.startswith("LUAERR")]
    if err or not frames or "\nE " not in log:
        return False, ["%-10s seed %d: ERROR in Mesen: %s" % (sc, seed, err[0] if err else "stopped after %d logic frames" % frames)]
    args = []
    if a.shots:
        for n in range(every, frames, every):
            args += ["--shot", "%d,%s" % (n, os.path.join(shot_dir, "%d.rgb" % n))]
    code, out, errors = native(a, run, path, dict(PARITY_TRACE="1", **({"PARITY_BEFORE": "%d,%s" % (every, shot_dir)} if a.shots else {})), args[:2 * 250])
    fields = list(dict.fromkeys(re.findall(r"^\d+: field id (\w\w) game flags [89A-F].*stage flags 0000 ", out, re.M)))
    m = re.search(r"^PARITY DIFF (\d+) ", out, re.M)
    if m and int(m[1]) % EVERY == 0:                   # most memory is only looked at every few frames: find the first one
        fine, _ = record(FINE_FROM=max(1, int(m[1]) - EVERY))
        code, out, errors = native(a, run, path)
    verdict = next((l.split() for l in out.splitlines() if l.startswith("PARITY ")), None)
    limit, lines = None, []
    if verdict and verdict[1] == "OK":
        ok = int(verdict[2]) >= frames
        skipped = int(verdict[6])
        lines.append("%-10s seed %d: %s  %d logic frames identical%s" % (sc, seed, "OK  " if ok else "FAIL", int(verdict[2]),
                                                                           (", video memory not comparable in %d of %d checks" % (skipped, skipped + int(verdict[4])) if skipped else "")
                                                                           if ok else " but the log has %d" % frames))
    elif verdict and verdict[1] == "HANG" and int(verdict[2]) == frames + 1 and last_video_frame(log) < a.frames - 30:
        ok = True
        lines.append("%-10s seed %d: OK    %d logic frames identical, then the original hangs, and so does the C" % (sc, seed, frames))
        lines += callers(a, errors)
    elif verdict:
        ok, limit = False, int(verdict[2])
        lines.append("%-10s seed %d: FAIL  %d of %d logic frames identical; then %s" % (sc, seed, limit - 1, frames, " ".join(verdict[1:])))
        lines += callers(a, errors)
        if verdict[1] != "HANG":
            lines += investigate(a, run, seed, extra, log, path, limit)
    else:
        ok = False
        lines.append("%-10s seed %d: FAIL  native build ended with status %s: %s" % (sc, seed, code, (errors or out).strip()[-300:]))
    lines.append("    fields: " + " ".join(fields))
    missing = [v for v in scenarios[sc].get("TOUR", "").split(",") if v and v not in fields]
    if missing and ok:                                 # a test that does not test what it says
        ok = False
        lines.append("    FAIL: the run is too short to reach " + " ".join(missing))
    if a.shots:
        same, more_lines = compare_shots(run, log, shot_dir, limit)
        ok = ok and same
        lines += more_lines
    return ok, lines


def main():
    global OUT
    scenarios = json.load(open(os.path.join(HERE, "cfg/scenarios.json")))
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--scenario", default="attract,random,play,replay", help="names from cfg/scenarios.json, or all")
    ap.add_argument("--seeds", default="1")
    ap.add_argument("--frames", type=int, default=0, help="video frames to run the game for (default: the scenario's own number, or 6000)")
    ap.add_argument("--shots", default="", metavar="every:N", help="compare the picture of every Nth logic frame too")
    ap.add_argument("--list", type=int, default=16, help="differing places in WRAM to describe")
    ap.add_argument("--timeout", type=int, default=60, help="seconds for the native build")
    ap.add_argument("--reuse", action="store_true", help="take the game's log from an earlier run with the same settings, if there is one")
    ap.add_argument("--jobs", type=int, default=3, help="runs at the same time")
    ap.add_argument("--exe", default=os.path.join(HERE, "build/pc/umihara_headless"))
    ap.add_argument("--out", default=OUT, help="folder for logs, dumps and pictures; runs side by side need one each")
    a = ap.parse_args()
    if a.shots and not re.fullmatch(r"every:[1-9]\d*", a.shots):
        ap.error("--shots takes every:N")
    names = list(scenarios) if a.scenario == "all" else a.scenario.split(",")
    for sc in names:
        if sc not in scenarios:
            ap.error("no scenario " + sc)
    OUT = a.out
    os.makedirs(OUT, exist_ok=True)
    mesen.ensure_controller()
    with tempfile.NamedTemporaryFile(prefix="umihara_headless_", dir=OUT, delete=False) as f:         # it may be built again meanwhile
        shutil.copyfileobj(open(a.exe, "rb"), f)
    os.chmod(f.name, 0o755)
    a.exe = f.name
    try:
        sys.exit(0 if compare(a, scenarios, names) else 1)
    finally:
        os.unlink(a.exe)


def compare(a, scenarios, names):
    all_ok = True
    with ThreadPoolExecutor(a.jobs) as ex:                 # mesen.run also waits for one of the machine-wide places
        for f in as_completed([ex.submit(one, a, scenarios, sc, seed) for sc in names for seed in mesen.parse_seeds(a.seeds)]):
            ok, lines = f.result()
            all_ok &= ok
            print("\n".join(lines), flush=True)
    return all_ok


if __name__ == "__main__":
    main()
