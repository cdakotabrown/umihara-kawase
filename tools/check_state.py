#!/usr/bin/env python3
"""Save states and rewind of the PC build against an uninterrupted run (docs/state.md).

  tools/check_state.py [--exe build/state/umihara_headless] [--moments 40] [--jobs 6] [scenario...]
  tools/check_state.py --slice 2/5                      the second of five parts of about equal length (each needs its own --out)
  tools/check_state.py --damage 300 --seed 1 --exe <build with -fsanitize=address,undefined>
  tools/check_state.py --load-with 'wine build/x/umihara_headless.exe'      states of one build loaded by another

Every scenario is played once, saving states at many moments. Then each state is loaded by a new process, which goes on with the same
input; after every logic frame all memory, the picture and the sound must be what they were in the uninterrupted run. The rewind check
plays the scenario going back 100 frames again and again. Then, once per run: a player's recordings survive rewinding, a frame that never
ends is got out of, and other files and versions are refused with the right sentence. Nothing of this is compared with the real game: tools/pclockstep.py does."""
import argparse, collections, os, random, shlex, struct, subprocess, sys, time, zlib
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROM = os.path.join(HERE, "baserom/umihara.sfc")
START = "300:start,305:,400:a,405:,490:a,495:"         # START, past the demonstration, past "FIELD n"; the game runs from about 500 on
FIELDS = ["wram", "vram", "cgram", "oam", "picture", "sound", "sram"]


def tap(at, *names, gap=16, hold=4):
    out = []
    for n in names:
        out += ["%d:%s" % (at, n), "%d:" % (at + hold)]
        at += gap
    return ",".join(out)


def play(seed, frames, at=540, pause=0.01):
    """somebody who runs, jumps, casts the line and swings, and sometimes pauses"""
    r, out = random.Random(seed), []
    while at < frames:
        way = r.choice(["left", "right", "right"])
        if r.random() < pause:
            keys = [("start", 4), ("", r.randrange(5, 60)), ("start", 4), ("", 10)]
        else:
            keys = r.choice([[(way, r.randrange(10, 60))], [(way + "+b", 12), (way, 10)], [("a", r.randrange(20, 120)), ("", 5)],
                             [("a+up", 40), ("a+up+" + way, 40), ("a+down", 30)], [(way + "+a", 60), (way + "+a+up", 40)],
                             [("down", 20)], [("b", 6), ("a+up", 50)], [("", r.randrange(5, 30))]])
        for k, n in keys:
            if at < frames: out.append("%d:%s" % (at, k))
            at += n
    return ",".join(out)


def ending_field():
    rom = open(ROM, "rb").read()
    at = lambda a: (a >> 16 & 0x7F) << 15 | a & 0x7FFF
    word = lambda a: rom[at(a)] | rom[at(a) + 1] << 8
    return [i for i in range(64) if rom[at(0x810000 | word(0x81F218 + 2 * i)) + 0x21] == 0xFF][0]


MENU = tap(900, "start", "select", gap=40) + "," + tap(1020, "down", "a", "down", "a", gap=50) + "," + \
    tap(1240, "a", "right", "a", "down", "a", "up", "left", "left", "a", gap=30) + "," + tap(1560, "a", "a", "b", "b", gap=70)
MENU += "," + tap(1880, "start") + "," + tap(1940, "right", "a", hold=30, gap=60)       # and play on


def scenarios():
    s = collections.OrderedDict()
    s["attract"] = ("", 6000, [])
    for i in range(1, 5):
        s["play%d" % i] = (START + "," + play(i, 4000, pause=0.03 * i), 4000, [])
    for f in ("06", "08", "10", "24", "30", "3B", "3C", "3D", "3E", "0A", "14", "2C", "39"):
        s["field" + f] = (START + "," + play(int(f, 16), 2600), 2600, ["--poke", "390:25B=" + f])
    s["pausemenu"] = (START + "," + play(2, 880, pause=0) + "," + MENU, 2600, [])
    for i in range(1, 7):                                                   # wander through the menus, from the pause and the title
        r = random.Random(i)
        keys = tap(900, "start", "select", gap=40) if i % 2 else ""
        first = START + "," + play(i, 890, pause=0) + "," + keys if i % 2 else tap(300, "down", "start", gap=40)
        names = [r.choice(["a"] * 5 + ["down", "down", "right", "up", "left", "b", "start", "select"]) for _ in range(150)]
        s["menus%d" % i] = (first + "," + tap(1000 if i % 2 else 560, *names, gap=20), 3800, ["SRAM"] if i > 2 else [])
    s["replay"] = (tap(300, "down", "start", gap=40) + "," + tap(480, "down", "a", "down", "down", "a", "a", gap=60) + "," +
                   tap(1060, "start", "select", "down", "a", "start", gap=60), 2600, ["SRAM"])
    s["replay2"] = (tap(300, "down", "start", gap=40) + "," + tap(480, "down", "a", "down", "down", "a", "a", gap=60), 2000, ["SRAM"])
    s["gameover"] = (START, 2400, ["--poke", "390:25A=00,900+1:203=80"])
    s["cleared"] = (START + "," + play(9, 3000), 3000, ["--poke", "900+1:203=C0,1700+1:203=C0,2400+1:203=80"])
    s["ending"] = (START, 9600, ["--poke", "390:25B=%02X,900+1:203=C0,900:43B=00" % ending_field()])
    s["pad2"] = (START + "," + play(3, 1500), 1500, ["--pad2", "700:left,900:right,1000:"])
    return s


def run(exe, args, timeout=300):
    p = subprocess.run(shlex.split(exe) + args, capture_output=True, timeout=timeout)
    return p.returncode, p.stdout.decode(errors="replace").replace("\r", ""), p.stderr.decode(errors="replace").replace("\r", "")


def hashes(text):
    return {int(l.split()[1]): l.split()[2:] for l in text.splitlines() if l.startswith("HASH")}


def unpack(d, against, at):
    size, packed = struct.unpack_from("<II", d, at)
    out, p, i = bytearray(against or size), at + 8, 0
    def number():
        nonlocal p
        v = s = 0
        while True:
            c = d[p]; p += 1
            v |= (c & 127) << s; s += 7
            if c < 128: return v
    while p < at + 8 + packed:
        i += number()
        n = number()
        out[i:i + n] = bytes(a ^ b for a, b in zip(out[i:i + n], d[p:p + n]))
        p += n; i += n
    return out, p


def kind(path, moment):
    """what was going on, from the state's work RAM"""
    ram, _ = unpack(open(path, "rb").read(), None, 20)
    w = lambda a: ram[a] | ram[a + 1] << 8
    flags, game, out = w(0x202), w(0x204), []
    where = moment.split(" after ")[-1]
    if where == "power on": return ["logo or start"]
    if where == "title" and moment == "title": return ["title"]
    if where == "ending" and moment == "ending": return ["ending: field fades" if w(0x272) else "ending: staff roll"]
    if "after" in moment: return ["between: after " + where]
    out.append(where)
    out.append("demo" if game & 0x200 else "replay playing" if game & 0x100 else "game")
    if w(0x608) & 0x8000: out.append("line hooked" if w(0x608) & 0x4000 else "line out")
    if (w(0xBB2) - w(0x212)) & 0xFFFF < 0xDF: out.append("water in view")
    if w(0x43C): out.append("dying")
    if ram[0x25B] in (0x08, 0x3B, 0x3C, 0x3D, 0x3E): out.append("boss field")
    return out


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("scenario", nargs="*")
    p.add_argument("--exe", default=os.path.join(HERE, "build/state/umihara_headless"))
    p.add_argument("--load-with", help="another build that loads the states")
    p.add_argument("--rom", default=ROM); p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--width", help="of the picture, for all runs")
    p.add_argument("--moments", type=int, default=40); p.add_argument("--go-on", type=int, default=400, help="frames to compare after loading")
    p.add_argument("--damage", type=int, default=0, help="instead: load so many damaged files per state")
    p.add_argument("--seed", type=int, default=1, help="of the damage"); p.add_argument("--slice", help="K/N: only part K of N of the scenarios")
    p.add_argument("--out", default=os.path.join(HERE, "build/check_state")); p.add_argument("--no-rewind", action="store_true")
    a = p.parse_args()
    os.makedirs(a.out, exist_ok=True)
    todo = scenarios()
    if a.width: todo = {n: (k, f, e + ["--width", a.width]) for n, (k, f, e) in todo.items()}
    names = a.scenario or list(todo)
    if a.slice:                                                            # the longest scenarios first, each to the part with the least so far
        k, n = map(int, a.slice.split("/"))
        parts = [[] for _ in range(n)]
        for name in sorted(names, key=lambda x: -todo[x][1]): min(parts, key=lambda q: sum(todo[x][1] for x in q)).append(name)
        names = parts[k - 1]
    loader = a.load_with or a.exe

    # a battery RAM with recordings in it, for the scenarios that play them
    sram = os.path.join(a.out, "recordings.srm")
    if os.path.exists(sram): os.unlink(sram)
    run(a.exe, [a.rom, "--keys", START + "," + play(2, 880, pause=0) + "," + MENU, "--frames", "2600", "--sram", sram, "--quiet"])
    recorded = open(sram, "rb").read()
    print("recordings in battery RAM: %s" % ("yes" if any(recorded[12:64]) else "NONE, the replay scenarios are worth little"))

    def base(name):
        keys, frames, extra = todo[name]
        srm = os.path.join(a.out, name + ".srm")
        open(srm, "wb").write(recorded if "SRAM" in extra else bytes(0x800))
        args = [a.rom, "--keys", keys, "--quiet"] + [x for x in extra if x != "SRAM"]
        r = random.Random(name)
        at = sorted(r.sample(range(2, frames - 20), a.moments))
        saves = []
        for n in at: saves += ["--state-save", "%d,%s" % (n, os.path.join(a.out, "%s-%d.sta" % (name, n)))]
        code, out, err = run(a.exe, args + ["--frames", str(frames), "--hash", "1", "--time", "--sram", srm] + saves)
        saved = {int(l.split()[1]): l.split(", ", 1)[1] for l in out.splitlines() if l.startswith("SAVED")}
        times = [float(l.split()[2]) for l in out.splitlines() if l.startswith("SAVED")]
        if code: print("%s: the plain run failed: %s" % (name, err.strip()[-300:]))
        for l in out.splitlines():
            if l.startswith("NOT SAVED"): print(name, l)
        return name, args, frames, hashes(out), saved, times

    def load(job):
        name, args, frames, want, n, moment, other = job
        path = os.path.join(a.out, "%s-%d.sta" % (name, n))
        srm = path + (".other.srm" if other else ".srm")
        before = bytes(0x800) if other else unpack(open(path, "rb").read(), None, 20)[0][0x20000:0x20800]
        open(srm, "wb").write(before)
        code, out, err = run(loader, args + ["--state-load", path, "--sram", srm, "--frames", str(min(frames, n + a.go_on)), "--hash", "1", "--time"])
        os.unlink(srm)
        have = hashes(out)
        t = [float(l.split()[2]) for l in out.splitlines() if l.startswith("LOADED")]
        if code or not t: return job, "FAILED: " + (err.strip()[-300:] or "status %d" % code), 0, 0, False
        if not have: return job, "nothing was compared", t[0], 0, False
        replaced = "BATTERY RAM REPLACED" in out
        if other and not replaced:                                          # the present recordings stay; menus may list others from here on
            first = min(have)
            bad = [FIELDS[i] for i in range(6) if have[first][i] != want[first][i]]
            if bad or have[first][6] == want[first][6]: return job, "with other recordings: wrong at frame %d: %s" % (first, " ".join(bad)), t[0], 0, False
            return job, "", t[0], 1, False
        for k in sorted(have):
            if k not in want: return job, "frame %d is not in the plain run" % k, t[0], 0, replaced
            bad = [FIELDS[i] for i in range(7) if have[k][i] != want[k][i]]
            if bad: return job, "DIFFERENT at frame %d (+%d): %s" % (k, k - n, " ".join(bad)), t[0], 0, replaced
        return job, "", t[0], len(have), replaced

    def rewind(name):
        keys, frames, extra = todo[name]
        srm = os.path.join(a.out, name + ".rewind.srm")
        open(srm, "wb").write(recorded if "SRAM" in extra else bytes(0x800))
        args = [a.rom, "--keys", keys, "--quiet", "--sram", srm] + [x for x in extra if x != "SRAM"]
        code, out, err = run(a.exe, args + ["--frames", str(frames), "--rewind-test", "173,100", "--time"])
        return name, code, "; ".join(out.splitlines()) + err.strip()[-300:]

    with ThreadPoolExecutor(a.jobs) as ex:
        bases = list(ex.map(base, names))
        if a.damage: sys.exit(damage(a, ex, bases))
        jobs = [(n, args, fr, want, at, m, other) for n, args, fr, want, saved, _ in bases for at, m in saved.items()
                for other in ([False, True] if "SRAM" in todo[n][2] else [False])]
        results = list(ex.map(load, jobs))
        others = [r for r in results if r[0][6]]
        print("loaded with other recordings in battery RAM: %d, of which %d brought back their own; %d bad" % (len(others),
              sum(r[4] for r in others), sum(bool(r[1]) for r in others)))
        kinds, bad, frames = collections.Counter(), 0, 0
        for job, problem, t, count, _ in results:
            frames += count
            ks = kind(os.path.join(a.out, "%s-%d.sta" % (job[0], job[4])), job[5])
            for k in ks if not job[6] else []: kinds[k, not problem] += 1
            if problem:
                bad += 1
                print("%s, frame %d (%s; %s): %s" % (job[0], job[4], job[5], ", ".join(ks), problem))
        sizes = [os.path.getsize(os.path.join(a.out, "%s-%d.sta" % (j[0], j[4]))) for j in jobs]
        print("states: %d loaded in a new process, %d bad; %d frames compared" % (len(results), bad, frames))
        for k in sorted({k for k, _ in kinds}): print("  %-32s %4d good, %d bad" % (k, kinds[k, True], kinds[k, False]))
        if sizes:
            print("sizes %d-%d KB; saving at most %.1f ms, loading at most %.1f ms, on average %.1f ms" % (min(sizes) // 1000, max(sizes) // 1000,
                  max(t for b in bases for t in b[5]), max(r[2] for r in results), sum(r[2] for r in results) / len(results)))
        if not a.no_rewind:
            for name, code, text in ex.map(rewind, names):
                bad += code != 0
                print("%-10s %s" % (name, text))
        for what, good, said in others_checks(a, loader, recorded, bases):
            bad += not good
            print("%s %s: %s" % ("PASS" if good else "FAIL", what, said))
    sys.exit(bad != 0)


def recordings(d):
    """how many the battery RAM holds: a chain of offsets from byte 10 on"""
    at, n = 10, 0
    while n < 99 and at + 1 < len(d) and d[at] | d[at + 1] << 8: at, n = d[at] | d[at + 1] << 8, n + 1
    return n


def others_checks(a, loader, recorded, bases):
    # the script of "pausemenu" saves a recording at about frame 1310
    keys, srm = scenarios()["pausemenu"][0], os.path.join(a.out, "keeps.srm")
    for at, back, inside in ((1329, 700, False), (2300, 300, False), (2300, 700, False), (1329, 60, True), (2300, 1100, True)):
        if os.path.exists(srm): os.unlink(srm)
        code, out, err = run(a.exe, [a.rom, "--keys", keys, "--quiet", "--frames", "2600", "--sram", srm, "--rewind-at", "%d,%d,0" % (at, back)])
        n, told = recordings(open(srm, "rb").read()), "BATTERY RAM REPLACED" in out
        yield "from %d back by %d" % (at, back), not code and (told if inside else n == 1 and not told), \
            "into the replay menu: its own battery RAM came back, and the front end was told" if inside and told else "%d recording(s) left%s" % (n, ", replaced" if told else "")
    play1 = scenarios()["play1"][0]
    for more, sign in ((["--rewind"], "taken back"), ([], "start over")):
        code, out, err = run(a.exe, [a.rom, "--keys", play1, "--frames", "2500", "--stuck-at", "2000"] + more)
        yield "a frame that does not end%s" % (", with rewind" if more else ""), not code and sign in out and "ran 2501" in out, \
            next((l for l in out.splitlines() if "STUCK" in l), "nothing happened" + err[-200:])
    name, args, _, _, saved, _ = bases[0]
    good = open(os.path.join(a.out, "%s-%d.sta" % (name, min(saved))), "rb").read()
    path = os.path.join(a.out, "refused.sta")
    older = good[:8] + struct.pack("<I", 0) + good[12:]                    # version 0 never existed; when the number is raised, 1 is the older one
    version = struct.unpack_from("<I", good, 8)[0]
    if version > 1: older = good[:8] + struct.pack("<I", version - 1) + good[12:]
    for what, d, sentence in (("a newer version's state", good[:8] + struct.pack("<I", version + 1) + good[12:], "newer version"),
                              ("an older version's state", older, "older version" if version > 1 else "damaged"), ("an empty file", b"", "not a saved state"),
                              ("another file", recorded, "not a saved state"), ("half a state", good[:len(good) // 2], "damaged")):
        open(path, "wb").write(d)
        code, out, err = run(loader, args + ["--state-load", path, "--frames", "50"])
        yield what, code == 2 and sentence in err, err.strip()


def damage(a, ex, bases):
    """Damaged files must be refused, or play on without a memory error if the damage has a right checksum."""
    r, jobs = random.Random(a.seed), []
    for name, args, _, _, saved, _ in bases:
        for n in saved:
            good = open(os.path.join(a.out, "%s-%d.sta" % (name, n)), "rb").read()
            for i in range(a.damage):
                d, how = bytearray(good), r.choice(["cut", "flip", "crc", "crc", "tail", "head"])
                if how == "cut": d = d[:r.randrange(len(d))]
                elif how == "flip": d[r.randrange(len(d))] ^= 1 << r.randrange(8)
                elif how == "head": d[r.randrange(20)] = r.randrange(256)
                else:                                                      # crc: anywhere; tail: in the moment, or near the end of the image
                    for _ in range(r.choice([1, 3, 30])):
                        d[r.randrange(max(20, len(d) - 400) if how == "tail" else 20, len(d))] = r.randrange(256)
                    if r.random() < 0.2: d = d[:-r.randrange(1, 60)]
                    d[12:20] = struct.pack("<II", zlib.crc32(d[20:]), len(d) - 20)
                jobs.append((name, n, i, how, bytes(d), args))

    def one(job):
        name, n, i, how, d, args = job
        path = os.path.join(a.out, "damaged-%s-%d-%d.sta" % (name, n, i))
        open(path, "wb").write(d)
        try: code, out, err = run(a.exe, args + ["--state-load", path, "--frames", str(n + 60)], 60)
        except subprocess.TimeoutExpired: return how, "HANGS", path
        os.unlink(path)
        if "ERROR: AddressSanitizer" in err or "runtime error" in err or code not in (0, 2, 3):          # 3: a frame did not end and was given up
            open(path, "wb").write(d)
            return how, "MEMORY ERROR " + next((l for l in err.splitlines() if "ERROR" in l or "runtime error" in l), str(code)), path
        return how, err.strip() if code == 2 else "loaded, got stuck and out again" if code else "loaded", None
    count, bad = collections.Counter(), 0
    for how, what, path in ex.map(one, jobs):
        count[how, what if not path else "BAD"] += 1
        if path: bad += 1; print(what, path)
    for (how, what), n in sorted(count.items()): print("  %-5s %5d  %s" % (how, n, what))
    return bad != 0


if __name__ == "__main__":
    main()
