#!/usr/bin/env python3
"""Tests of umihara.pak and of the export folder (pc/assets*.c, docs/assets.md).

  tools/check_assets.py [static] [code] [alone] [runs] [folder] [damage] [coverage]     (no argument: all, in this order)
    [--part i/n]     only every n-th test of alone, runs, folder and damage, i from 1 on: parts can run side by side, after --build-only
    [--build-only]   build what the named parts need, make the pak, and stop          [--no-build]  it has been done
    [--quick]        fewer and shorter tests
    [--jobs 3]  [--damage 400]  number of damaged paks, and half as many damaged folders    [--seed 1]

static   cfg/assets.txt and pc/assets_table.h are up to date; every ROM address written in c/*.c is in the catalogue
code     no range that build/disasm.json knows as code is in the pak but the far bytes, whose number is asserted
alone    what a player does, in an empty folder that has only the program: gives it a ROM with a copier's header, takes the ROM away, and plays.
         The repository with every ROM in it is hidden from the program then (a mount namespace, where the system allows it). Compared with
         runs from the ROM: fields, all songs, the three recordings, the ending; and the program with the window, started twice
runs     the game from the pak and from the ROM, same input: same hashes of memory, picture and sound at every 10th logic frame. The pak with
         the build that sees every read of rom[] (tools/assets_watch.c), which stops at a read outside the catalogue, at an angle that
         the pak does not have, or when the game hangs. Runs: tours of all stages; every stage with the girl put into the corners, so that
         everything aims from far away; doors to the endings and the staff roll; menus; the demonstrations; all songs, with all effects
folder   export and build give the identical pak; edited files show up in the game where they should, wrong ones get a sentence
damage   damaged paks, export folders and ROMs, with -fsanitize=address,undefined: refused with a sentence, or playable without a fault
coverage (after all of folder and runs) the reads held against the catalogue: what was never read is listed

Everything goes to build/assets_bin/check. The pictures and paks there come from the ROM: never commit them."""
import argparse, glob, hashlib, json, os, random, re, shutil, struct, subprocess, sys, threading, zlib
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(HERE)
ROM, BIN, OUT = "baserom/umihara.sfc", "build/assets_bin", "build/assets_bin/check"
WATCH, GUIDE, SAN, PLAIN = BIN + "/watch/umihara_headless", BIN + "/guide/umihara_headless", BIN + "/san/umihara_headless", BIN + "/umihara_headless"
PAK = OUT + "/umihara.pak"
FAR = {"maths/far_angles": 4784, "maths/far_secants": 127, "player/far_sprawl1": 4, "player/far_sprawl2": 77, "line/far_shape_rows": 64,
       "terrain/far_shape_rows": 64}                      # the only bytes of the program in the pak; one exception each, docs/assets.md
NO_ROM = {"pc/video.c": "video.o", "pc/native_sound.c": "native_sound.o", "c/spcdriver.c": "c_spcdriver.o"}
failures = []
SEES = "wram vram cgram oam picture sound sram".split()    # what a HASH line of umihara_headless compares


def check(good, what):
    print(("ok    " if good else "FAIL  ") + what, flush=True)
    if not good: failures.append(what)
    return good


def run(args, env=None, timeout=300):
    try:
        p = subprocess.run(args, capture_output=True, text=True, errors="replace", timeout=timeout, env=dict(os.environ, **(env or {})))
        return p.returncode, p.stdout, p.stderr
    except subprocess.TimeoutExpired:
        return "timeout", "", ""


def pool(jobs, work, items):
    with ThreadPoolExecutor(jobs) as ex: return list(ex.map(work, items))


def part(a, items):
    return items[a.part[0] - 1::a.part[1]]


def build(jobs, what=("static", "code", "alone", "runs", "folder", "damage")):
    """only what the parts need; all but static need the ordinary program, for the import"""
    if set(what) <= {"static", "coverage"}: return
    base = ["make", "-j%d" % jobs]
    watch = "-std=gnu11 -O1 -g -w -fno-strict-aliasing -fwrapv -fsanitize=kernel-address --param asan-instrumentation-with-call-threshold=0 " \
            "--param asan-globals=0 --param asan-stack=0 --param asan-instrument-writes=0 -fno-builtin"
    os.makedirs(BIN + "/watch", exist_ok=True)
    hooks = BIN + "/watch/hooks.o"
    parts_of_hooks = ["tools/assets_watch.c"] + glob.glob("c/*.h") + glob.glob("pc/*.h")
    if not os.path.exists(hooks) or max(map(os.path.getmtime, parts_of_hooks)) > os.path.getmtime(hooks):
        subprocess.run(["gcc", "-O1", "-w", "-fno-builtin", "-DUMIHARA_PROGRAM", "-c", "-o", hooks, "tools/assets_watch.c"], check=True)
    for f in (WATCH, GUIDE):
        if os.path.exists(f) and os.path.getmtime(hooks) > os.path.getmtime(f): os.remove(f)
    player = "-rdynamic %s -Wl,--wrap=frontend_checkpoint,--wrap=frontend_pad,--wrap=replay_menu_screen,--wrap=sound_command" % hooks
    fast = "-std=gnu11 -O2 -w -fno-strict-aliasing -fwrapv"
    san = "-std=gnu11 -O1 -g -w -fno-strict-aliasing -fwrapv -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=all"
    for folder, flags, link in ((BIN, None, None),
                                (BIN + "/watch", watch, player + ",--wrap=memcpy,--wrap=memmove,--wrap=memcmp"),
                                (BIN + "/guide", fast, player),        # the same test player, fast
                                (BIN + "/san", san, "-fsanitize=address,undefined")):
        if folder in (BIN + "/watch", BIN + "/guide") and not {"alone", "runs", "folder"} & set(what) or folder == BIN + "/san" and not {"folder", "damage"} & set(what): continue
        more = ["PC_CFLAGS=" + flags, "PC_LDFLAGS=" + link] if flags else []
        if flags == watch:                               # without the checks: most of the time goes there, and no word of rom[] is in them (do_static)
            subprocess.run(base + [folder + "/" + o for o in NO_ROM.values()] + ["PCB=" + folder, "PC_CFLAGS=" + fast], capture_output=True)
        p = subprocess.run(base + [folder + "/umihara_headless", "PCB=" + folder] + more, capture_output=True, text=True)
        if p.returncode: sys.exit(p.stdout[-2000:] + p.stderr[-3000:])
    if "alone" in what:
        p = subprocess.run(base + [BIN + "/umihara", "PCB=" + BIN], capture_output=True, text=True)
        if p.returncode: sys.exit(p.stdout[-2000:] + p.stderr[-3000:])


# ---------------------------------------------------------------- catalogue

offset = lambda a: (a >> 16 & 0x1F) << 15 | a & 0x7FFF
address = lambda o: (o >> 15 | 0x80) << 16 | 0x8000 | o & 0x7FFF


def catalogue():
    out = []
    for l in open("cfg/assets.txt"):
        f = l.split(" ; ")[0].split()
        if len(f) >= 4 and l[0] != "#": out.append((offset(int(f[0], 16)), int(f[1]), f[2], f[3], " ".join(f[4:])))
    return out


def do_static(a):
    code, out, err = run([sys.executable, "tools/find_assets.py", "--check"])
    check(code == 0, out.strip() or err.strip())
    held = {o + i for o, n, kind, *_ in catalogue() if kind != "far" for i in range(n)}
    missing = []
    for path in sorted(glob.glob("c/*.[ch]")):
        text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group().count("\n"), open(path).read(), flags=re.S)
        for i, line in enumerate(text.split("\n"), 1):
            if "host_long_work" in line: continue         # names the code whose time is meant
            for m in re.findall(r"0x([89][0-9A-Fa-f]{5})\b", line):
                v = int(m, 16)
                if 0x800000 <= v < 0xA00000 and v & 0x7FFF and v & 0x8000 and offset(v) not in held: missing.append("%s:%d $%s" % (path, i, m.upper()))
    uses = [f for f in NO_ROM if re.search(r"\b(roms?(8|16|24)?|mem(8|16))\b\s*[\[(+]", open(f).read())]
    check(not uses, "the files that the test build does not watch do not read rom[] " + " ".join(uses))
    known = [m for m in missing if m.endswith("$82A7DC") is False]
    check(not known, "every ROM address in c/*.c is in the catalogue" + "".join("\n        " + m for m in known))


# ---------------------------------------------------------------- runs

ALL_STAGES = [i for i in range(64) if i not in (0x11, 0x13, 0x15) and not 0x17 <= i <= 0x1B and not 0x1D <= i <= 0x23]


def scenarios(quick):
    """name, environment, frames"""
    guide = lambda name, g, frames: (name, {"ASSET_GUIDE": g}, frames)
    tours = [ALL_STAGES[i:i + 7] for i in range(0, len(ALL_STAGES), 7)]
    tour = lambda i, seed, frames: guide("tour%d_%d" % (i, seed), "tour:%d:%s" % (seed, ",".join("%X" % s for s in tours[i])), frames)
    if quick:
        return [tour(0, 1, 3000), tour(5, 1, 3000), guide("far24_1", "far:1:24", 2500), guide("far3D_1", "far:1:3D", 2500), guide("monkey1", "monkey:1", 4000),
                guide("demos", "idle", 5000)] + [guide("song%02d" % n, "song:1:%X" % n, 1200) for n in (1, 5, 9)]
    out = [guide("demos", "idle", 45000)] + [guide("monkey%d" % seed, "monkey:%d" % seed, 20000) for seed in range(1, 9)]
    out += [guide("doors%02X" % s, "doors:1:%X" % s, 9000) for s in (0x00, 0x08, 0x26, 0x2F, 0x30, 0x34, 0x3B, 0x3C, 0x3D)]
    out += [tour(i, seed, 7000) for seed in range(1, 4) for i in range(len(tours))]
    out += [guide("far%02X_%d" % (s, seed), "far:%d:%X" % (seed, s), 5000) for seed in range(1, 4) for s in ALL_STAGES]
    out += [guide("song%02d" % n, "song:1:%X" % n, 4000) for n in range(1, 11)]
    return out


def do_runs(a):
    folder = OUT + "/runs"
    os.makedirs(folder, exist_ok=True)

    def work(s):
        name, env, frames = s
        result = []
        reads = "%s/%s_pak.reads" % (folder, name)
        if os.path.exists(reads): os.remove(reads)
        for program, file in ((GUIDE, ROM), (WATCH, PAK)):
            result.append(run([program, file, "--hash", "10", "--frames", str(frames)], dict(env, ASSET_STRICT="1", ASSET_READS=reads), 600))
        (c1, o1, e1), (c2, o2, e2) = result
        l1, l2 = o1.splitlines(), o2.splitlines()
        if c1 or c2: return name, "stopped: rom %s pak %s: %s" % (c1, c2, (e1 or e2).strip().split("\n")[0][:200]), 0, None
        for x, y in zip(l1, l2):
            if x != y: return name, "first difference: " + x[:60] + " | " + y[:60], 0, None
        hashes = [l for l in l1 if l.startswith("HASH")]
        good = len(l1) == len(l2) and len(hashes) > frames // 12
        return name, None if good else "too few pictures", len(hashes), [l.split()[7] for l in hashes]
    results = pool(a.jobs, work, part(a, scenarios(a.quick)))
    bad = [r for r in results if r[1]]
    check(not bad, "%d scenarios from the pak = from the ROM, strict, %d compared frames" % (len(results), sum(r[2] for r in results)) +
          "".join("\n        %s: %s" % r[:2] for r in bad))
    songs = [str(r[3]) for r in results if r[0].startswith("song") and not r[1]]
    if songs: check(len(set(songs)) == len(songs), "the %d songs among them sound different from each other" % len(songs))
    if a.part[0] == 1:                                    # the ordinary build, too
        keys = ["--keys", "400:start,404:,460:start,464:,520:start,524:,900:right,960:right+b,1000:left+y,1100:"]
        h = [run([PLAIN, f, "--frames", "3000", "--hash", "10"] + keys)[1] for f in (ROM, PAK)]
        check(h[0] == h[1] and h[0].count("HASH") > 100, "ordinary build: %d compared frames" % h[0].count("HASH"))


def do_coverage(a):
    names = [s[0] for s in scenarios(a.quick)]
    files = [f for f in (OUT + "/runs/%s_pak.reads" % n for n in names) if os.path.exists(f)]
    check(len(files) == len(names), "coverage: %d of %d scenarios have been run" % (len(files), len(names)))
    if not a.quick: files += glob.glob(OUT + "/runs/zoo_*.reads")          # from `folder`: creatures and movers that no stage has
    seen = bytearray(1 << 20)
    for f in files:
        d = open(f, "rb").read()
        seen = bytearray((int.from_bytes(seen, "little") | int.from_bytes(d, "little")).to_bytes(1 << 20, "little"))
    total = never = 0
    names = []
    for o, n, kind, name, _ in catalogue():
        if kind in ("far", "blank"): continue
        k = sum(1 for i in range(o, o + n) if not seen[i])
        total += n; never += k
        if k == n: names.append(name)
    print("      read in these %d runs: %d of %d catalogued bytes; entries never read: %s" % (len(files), total - never, total, ", ".join(names) or "none"))


# ---------------------------------------------------------------- alone

def do_alone(a):
    away = os.path.abspath("%s/alone%d_%d" % ((OUT,) + a.part))
    shutil.rmtree(away, ignore_errors=True); os.makedirs(away)
    try:
        for f, name in ((WATCH, "umihara_headless"), (BIN + "/umihara", "umihara")): shutil.copy(f, os.path.join(away, name))
        rom = away + "/my game.smc"
        open(rom, "wb").write(bytes(512) + open(ROM, "rb").read())
        # the folder appears as /mnt, and an empty file system lies over the repository; only for the program started so
        enter = 'mount --bind "$1" /mnt && mount -t tmpfs none "$0" && cd /mnt && shift && '
        hide = lambda command, args: ["unshare", "-rm", "sh", "-c", enter + command, HERE, away] + args
        hidden = subprocess.run(hide('test -z "$(ls -A "$0")" -a -f umihara', []), capture_output=True).returncode == 0
        def play(args, env, timeout=300):
            env = dict({"PATH": os.environ["PATH"], "HOME": ("/mnt" if hidden else away) + "/home"}, **env)
            p = subprocess.run(hide('exec "$@"', args) if hidden else args, capture_output=True, text=True, errors="replace", timeout=timeout, env=env, cwd=away)
            return p.returncode, p.stdout, p.stderr
        os.mkdir(away + "/home")
        window = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "SDL_RENDER_DRIVER": "software", "UMI_LOG": "1", "UMI_FAST": "1", "UMI_NEW": "1",
                  "UMI_ACTIONS": "400:key=Return,460:key=Return,1000:key+Right,1200:key-Right,1500:memory,1510:quit"}
        code, first, err = play(["./umihara", "my game.smc"], window)
        built = play(["./umihara_headless", "--build", "assets", "all.pak"], {})[0] if code == 0 else 1
        check(code == 0 and "Ready. The ROM is not needed" in first and built == 0 and open(away + "/all.pak", "rb").read() == open(PAK, "rb").read(),
              "in an empty folder the program writes assets/ from a ROM with a copier's header, and that is the whole pak " + (err or first)[-300:] * (code != 0))
        os.remove(rom)
        check(hidden, "the repository, with every ROM in it, is hidden from the program" if hidden else "the system does not let me hide the repository from the program")
        code, second, err = play(["./umihara"], window)
        memory = lambda t: re.findall(r"memory: (\w+), frame (\d+)", t)
        check(code == 0 and memory(first) == memory(second) != [] and "Ready" not in second, "with the ROM gone it starts and plays the same: memory %s at frame %s" % (memory(second) or [("?", "?")])[0])
        code, out, err = play(["./umihara_headless", "my game.smc"], {})
        check(code != 0, "the ROM really is gone")
        guide = lambda *g: g
        todo = [guide("tour:7:0,1,5,A,1C,2F,3E", 4000), guide("doors:1:2F", 9000), guide("idle", 19000)] + [guide("song:1:%X" % n, 1500) for n in range(1, 11)]
        if a.quick: todo = [guide("tour:7:A,3E", 2500), guide("song:1:2", 1200), guide("song:1:7", 1200)]
        def work(t):
            args = ["--hash", "10", "--frames", str(t[1])]
            code, out, err = play(["./umihara_headless", "assets"] + args, {"ASSET_GUIDE": t[0], "ASSET_STRICT": "1"})
            code2, out2, _ = run([GUIDE, ROM] + args, {"ASSET_GUIDE": t[0]})
            n = out.count("HASH")
            return code == code2 == 0 and out == out2 and n > t[1] // 12, "alone, %s: %d frames as from the ROM %s" % (t[0], n, err[:200])
        for good, what in pool(a.jobs, work, part(a, todo)): check(good, what)
    finally:
        shutil.rmtree(away, ignore_errors=True)


# ---------------------------------------------------------------- folder

def png_edit(path, change):
    """change(rows of palette numbers); own reader, as our PNGs have filter 0 and one IDAT"""
    d = open(path, "rb").read()
    at, chunks = 8, []
    while at < len(d):
        n = struct.unpack_from(">I", d, at)[0]
        chunks.append((d[at + 4:at + 8], d[at + 8:at + 8 + n])); at += n + 12
    w, h = struct.unpack_from(">II", dict(chunks)[b"IHDR"])
    raw = zlib.decompress(dict(chunks)[b"IDAT"])
    rows = [bytearray(raw[y * (w + 1) + 1:(y + 1) * (w + 1)]) for y in range(h)]
    chunks = change(rows, chunks) or chunks
    out = d[:8]
    for t, b in chunks:
        if t == b"IDAT": b = zlib.compress(b"".join(b"\0" + bytes(r) for r in rows))
        out += struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    open(path, "wb").write(out)


mine = threading.local()


def own_folder(a, change=False):
    """An exported folder for this thread alone, always put back after a change. Its name tells the part, for calls side by side."""
    if not hasattr(mine, "folder"):
        mine.folder = "%s/%s%d_%d_%d" % (OUT, "folder", a.part[0], a.part[1], threading.get_ident() % 1000003)
        shutil.rmtree(mine.folder, ignore_errors=True)
        code, _, err = run([PLAIN, "--export", PAK, mine.folder])
        if code: sys.exit("export: " + err)
        own_folders.append(mine.folder)
    return mine.folder
own_folders = []


def drop_folders():
    while own_folders:
        f = own_folders.pop()
        shutil.rmtree(f, ignore_errors=True)
        for name in (f + ".pak", f + "2.pak"):
            if os.path.exists(name): os.remove(name)
        shutil.rmtree(f + "2", ignore_errors=True)


def hashes(pak, guide, frames):
    code, out, err = run([GUIDE if pak == PAK else WATCH, pak, "--frames", str(frames), "--hash", "20"], {"ASSET_GUIDE": guide, "ASSET_STRICT": "1"})
    return code, [l.split()[2:] for l in out.splitlines() if l.startswith("HASH")], err


def round_trip(a):
    folder = own_folder(a)
    code, _, err = run([PLAIN, "--build", folder, folder + ".pak"])
    same = code == 0 and open(PAK, "rb").read() == open(folder + ".pak", "rb").read()
    return [(same, "export and build give the identical pak (%d files) %s" % (sum(len(f) for *_, f in os.walk(folder)), err))]


def copier_header(a):
    folder = own_folder(a)
    rom = folder + ".sfc"
    open(rom, "wb").write(bytes(512) + open(ROM, "rb").read())
    code = run([PLAIN, "--import", rom, folder + ".pak"])[0]
    os.remove(rom)
    return [(code == 0 and open(PAK, "rb").read() == open(folder + ".pak", "rb").read(), "import with a copier's header gives the same pak")]


def edited(name, change, guide="tour:1:0", frames=1500, shows=(), same=()):
    """Change a file (or several: { name: change }), build, play: these parts of the machine must differ from the game as it was, and
    those must not."""
    changes = change if isinstance(change, dict) else {name: change}
    def job(a):
        folder = own_folder(a)
        pak, out = folder + ".pak", []
        keep = {os.path.join(folder, f): open(os.path.join(folder, f), "rb").read() for f in changes}
        try:
            for f, c in changes.items(): c(os.path.join(folder, f))
            code, _, err = run([SAN, "--build", folder, pak])
            if code: return [(False, "edited %s: %s" % (name, err.strip()))]
            c1, h1, e1 = hashes(PAK, guide, frames)
            c2, h2, e2 = hashes(pak, guide, frames)
            differ = {SEES[k] for x, y in zip(h1, h2) for k in range(7) if x[k] != y[k]}
            out.append((c1 == c2 == 0 and set(shows) <= differ and not differ & set(same), "edited %s: the game with it runs, and these differ: %s%s" %
                        (name, " ".join(k for k in SEES if k in differ) or "none", (e1 or e2)[:300])))
            code, _, err = run([PLAIN, "--export", pak, folder + "2"])
            code2, _, err2 = run([PLAIN, "--build", folder + "2", folder + "2.pak"])
            out.append((code == code2 == 0 and open(folder + "2.pak", "rb").read() == open(pak, "rb").read(), "        its export builds the same again " + err + err2))
            return out
        finally:
            for f, data in keep.items(): open(f, "wb").write(data)
    return job


def refused(name, change, expect=""):
    def job(a):
        folder = own_folder(a)
        path = os.path.join(folder, name)
        keep = open(path, "rb").read()
        try:
            change(path)
            code, _, err = run([SAN, "--build", folder, folder + ".pak"])
            return [(code == 1 and err.strip() and "ERROR" not in err and "runtime error" not in err and expect in err, "refused: %s: %s" % (name, err.strip()[:300]))]
        finally:
            open(path, "wb").write(keep)
    return job


def zoo(kind, stage, classes):
    """every creature and mover there is, put into a stage in place of its own, also those that the game never uses: strict runs.
    A stage with many movers (0F has 122) will not do: that many bridges or falling floors overrun the memory the game has for them."""
    def job(a):
        folder = own_folder(a)
        path, bad, refusals = "%s/stages/%s.tmj" % (folder, stage), [], []
        keep = open(path, "rb").read()
        seen, reads = 0, folder + ".reads"
        try:
            for c in classes:
                d = json.loads(keep)
                first = True
                for q in d["properties"]:
                    if q["name"].startswith(("creature", "mover")) and q["value"]:
                        mine_too = q["name"].startswith(kind) and (first or kind == "mover")         # each creature slot needs tiles of its own
                        if mine_too: first = False
                        q["value"] = c if mine_too else 0
                    if q["name"].startswith("limit") and q["value"]: q["value"] = 20
                json.dump(d, open(path, "w"))
                code, _, err = run([PLAIN, "--build", folder, folder + ".pak"])
                if code: refusals.append("%d (%s)" % (c, err.strip())); continue
                code, out, err = run([WATCH, folder + ".pak", "--frames", "3000"], {"ASSET_GUIDE": "far:1:" + stage, "ASSET_STRICT": "1", "ASSET_READS": reads})
                if os.path.exists(reads): seen |= int.from_bytes(open(reads, "rb").read(), "little"); os.remove(reads)
                if code or "logic frames" not in out: bad.append("%d: %s %s" % (c, code, err.strip().split("\n")[0][:200]))
            os.makedirs(OUT + "/runs", exist_ok=True)
            open("%s/runs/zoo_%s%02d.reads" % (OUT, kind, classes[0]), "wb").write(seen.to_bytes(1 << 20, "little"))
            return [(not bad and not refusals, "%s classes %d-%d in stage %s: %d played %s" % (kind, classes[0], classes[-1], stage, len(classes) - len(bad) - len(refusals), "; ".join(bad + refusals)))]
        finally:
            open(path, "wb").write(keep)
    return job


def saved_as_rgb(a):
    folder = own_folder(a)
    def as_rgb(rows, chunks):                            # what a painting program without palettes would save
        palette = dict(chunks)[b"PLTE"]
        for r in rows: r[:] = b"".join(palette[3 * v:3 * v + 3] for v in r)
        head = bytearray(dict(chunks)[b"IHDR"]); head[9] = 2
        return [(t, bytes(head) if t == b"IHDR" else b) for t, b in chunks if t not in (b"PLTE", b"tRNS")]
    path = folder + "/graphics/backdrop0_3.png"
    keep = open(path, "rb").read()
    png_edit(path, as_rgb)
    code, _, err = run([SAN, "--build", folder, folder + ".pak"])
    open(path, "wb").write(keep)
    return [(code == 0, "a picture saved without a palette is accepted " + err)]


def folder_jobs(quick):
    def js(f):
        def change(path):
            d = json.load(open(path)); f(d); json.dump(d, open(path, "w"))
        return change
    text = lambda f: lambda path: open(path, "w").write(f(open(path).read()))
    noise = random.Random(1)

    def scribble(rows, chunks):
        for r in rows:
            for x in range(len(r)): r[x] = r[x] & 0xF0 | noise.randrange(16)
    paint = lambda p: png_edit(p, scribble)
    paint_some = lambda p: png_edit(p, lambda rows, chunks: scribble(rows[:128], chunks))         # noise cannot be packed: not too much of it
    green = lambda key: js(lambda d: (d[key][0] if key == "palettes" else d[key]).__setitem__(5, "#00ff00"))

    def grow(d):                                         # noise in the scenery, too much to pack into the old place
        layer = {l["name"]: l for l in d["layers"]}
        tiles = [g for g in layer["back"]["data"] if g]
        for i in range(64 * 6, 64 * 58):
            if not layer["back"]["data"][i] and not layer["front"]["data"][i]: layer["back"]["data"][i] = noise.choice(tiles)

    def louder(path):
        d = bytearray(open(path, "rb").read())
        for i in range(44, 44 + 936 // 9 * 16 * 2, 2): struct.pack_into("<h", d, i, struct.unpack_from("<h", d, i)[0] // 2)
        open(path, "wb").write(d)

    def layer(name, f): return js(lambda d: [f(l["data"]) for l in d["layers"] if l["name"] == name])
    def set_property(name, value): return js(lambda d: [p.update(value=value) for p in d["properties"] if p["name"] == name])
    def wrong_wav(p): open(p, "wb").write(b"RIFF" + bytes(100))
    def cut(p): open(p, "r+b").truncate(300)
    def missing(p): os.remove(p)
    def larger(p):                                    # the same picture with as many empty rows again
        def change(rows, chunks):
            head = dict(chunks)[b"IHDR"]
            rows.extend([bytearray(len(rows[0])) for _ in range(len(rows))])
            return [(t, head[:4] + struct.pack(">I", len(rows)) + head[8:] if t == b"IHDR" else b) for t, b in chunks]
        png_edit(p, change)
    game = ("wram", "vram", "cgram", "oam", "sram", "picture")
    few = [round_trip, copier_header,
           edited("graphics/girl.png", paint, shows=("vram", "picture"), same=("wram", "oam", "cgram", "sound", "sram")),
           edited("stages/00.tmj", js(grow), shows=("wram", "vram", "picture")),
           edited("sound/sample08.wav", louder, "song:1:1", 1000, shows=("sound",), same=game),
           refused("stages/00.tmj", layer("terrain", lambda t: t.__setitem__(slice(4096), [0] * 4096)), "place where the girl starts"),
           refused("fixed.json", js(lambda d: d["maths/far_angles"][9].__setitem__(1, d["maths/far_angles"][9][1] ^ 1)), "cannot be edited"),
           refused("graphics/girl.png", cut), refused("graphics/girl.png", larger, "keep their size"), refused("themes/theme0.png", larger, "keep their size"),
           refused("sprites/goldfish.png", larger, "keep their size"), refused("sound/sample08.wav", wrong_wav)]
    if quick: return few
    return few + [
        saved_as_rgb,
        edited("themes/theme0.png", paint_some, "tour:1:0,1,2", 2500, shows=("vram", "picture")),            # noise: does not fit its old place
        edited("sprites/goldfish.png", paint, "tour:1:0,1", 2500, shows=("vram", "picture"), same=("sound",)),
        edited("stages/03.tmj", set_property("creature1", 4), "far:1:3", shows=("wram", "vram", "cgram")),
        edited("objects.json", js(lambda d: d["objects/goldfish"].update(half_h=20, weight=30, hook_dx=30)), "far:1:0", 2500, shows=("wram",)),
        edited("palettes.json and sprites/*.json", dict([("palettes.json", green("palettes/girl"))] + [("sprites/%s.json" % s, green("palettes")) for s in ("minnow", "butterfly_red", "butterfly_blue")]),
               shows=("cgram", "picture"), same=("vram", "oam", "sound", "sram")),
        refused("palettes.json", green("palettes/girl"), "change those together"),
        edited("texts.json", js(lambda d: d["screens/title"].__setitem__(2, d["screens/title"][1])), "idle", 600, shows=("vram", "picture"), same=("sound",)),
        edited("replays.json", js(lambda d: d["replays/demo3"].__setitem__(slice(1, 4), [["left", 100], ["b", 9], ["left", 100]])), "idle", 2600, shows=("wram", "picture")),
        edited("sound/samples.json", js(lambda d: d["sample08"].update(pitch=[1, 0])), "song:1:1", 1000, shows=("sound",), same=game),
        edited("sound/song01.json", js(lambda d: d["samples"].__setitem__(0, 3) or d["samples"].__setitem__(4, 2)), "song:1:1", 1000, shows=("sound",)),
        refused("stages/00.tmj", set_property("creature1", 99)),
        refused("stages/00.tmj", layer("back", lambda t: t.pop())),
        refused("stages/00.tmj", text(lambda t: t[:len(t) // 2])),
        refused("fixed.json", js(lambda d: d["line/hook_circle"].__setitem__(3, 7)), "cannot be edited"),
        refused("objects.json", js(lambda d: d["objects/goldfish"].update(update="$9B9E")), "cannot be edited"),
        refused("palettes.json", js(lambda d: d["palettes/girl"].pop())),
        refused("sprites/goldfish.json", js(lambda d: d["frames"].pop()), "frames"),
        refused("graphics/rod.png", missing, "rod.png")] + [
        zoo(kind, stage, range(max(k, kind == "creature"), k + 16)) for kind, stage in (("creature", "2F"), ("mover", "0E")) for k in range(0, 64, 16)]


def do_folder(a):
    for results in pool(a.jobs, lambda job: job(a), part(a, folder_jobs(a.quick))):
        for good, what in results: check(good, what)
    drop_folders()


# ---------------------------------------------------------------- damage

def seal(b): return bytes(b) + hashlib.sha1(bytes(b)).digest()


def do_damage(a):
    pak = open(PAK, "rb").read()
    body = pak[:-20]
    folder = OUT + "/damaged%d_%d" % a.part
    shutil.rmtree(folder, ignore_errors=True); os.makedirs(folder)
    nr, na, size = struct.unpack_from("<3I", body, 12)
    data = len(body) - size
    ranges = [struct.unpack_from("<2I", body, 28 + 8 * i) for i in range(nr)]
    place, at = [], data                                 # ROM offset -> file offset
    for start, n in ranges: place.append((start, n, at)); at += n
    in_file = lambda o: next((f + o - s for s, n, f in place if s <= o < s + n), None)
    edit = [(o, n, kind, name) for o, n, kind, name, p in catalogue()
            if kind in ("map", "tileset", "sheet", "field", "sound", "gfx", "palette", "record", "replay", "cells", "menutext", "staffroll", "themes")]

    def damaged(i):
        r = random.Random(a.seed * 100000 + i)
        b, kind = bytearray(body), i % 8
        if kind == 0: b = bytearray(pak); b[r.randrange(len(b))] ^= 1 << r.randrange(8); return bytes(b), "one bit", 0
        if kind == 1: return pak[:r.randrange(len(pak))], "cut off", 0
        if kind == 2:                                    # head and ranges, with a right checksum
            for _ in range(r.randrange(1, 4)): struct.pack_into("<I", b, r.randrange(8, data - 4) if r.random() < .5 else 8 + 4 * r.randrange(5 + 2 * nr), r.choice([0, 1, 0xFFFFFFFF, 0x7FFFFFFF, 0x100000, r.getrandbits(32), r.getrandbits(20)]))
            return seal(b), "head", 0
        if kind == 3: return seal(b[:r.randrange(28, len(b))]), "cut off, sealed", 0
        # what is behind a right checksum: only image_check stands between it and the game
        o, n, what, name = r.choice([e for e in edit if e[2] == r.choice(["map", "field", "field", "sheet", "sheet", "sound", "record", "replay", "themes"])] or edit)
        for _ in range(r.choice([1, 1, 2, 5])):
            k = in_file(o + (r.randrange(min(n, 64)) if what in ("sheet", "sound") and r.random() < .3 else r.randrange(n)))
            b[k] = r.choice([0, 0xFF, b[k] ^ 1 << r.randrange(8), r.randrange(256)])
        return seal(b), name, r.choice(ALL_STAGES) if what != "field" and what != "map" else int(name[-2:], 16)

    def play(path, stage):
        return run([SAN, path, "--frames", "1500", "--poke", "350:25B=%02X" % stage,
                    "--keys", "400:start,404:,460:start,464:,520:start,524:,700:right,760:right+b,800:left+y,900:right+y,1000:left+b,1200:right"], timeout=240)
    fault = lambda err: (re.findall("(?:ERROR|runtime error).*|SUMMARY.*", err) or [""])[0]

    def work(i):
        b, what, stage = damaged(i)
        path = "%s/%d.pak" % (folder, i)
        open(path, "wb").write(b)
        code, out, err = play(path, stage)
        if code == 0 and "logic frames" in out or code == 2 and not fault(err) and not out and err.strip():        # 2 = could not start
            os.remove(path)
            return what, "plays" if code == 0 else "refused", None
        return what, "bad", "%s (%s, stage %02X): %s %s" % (path, what, stage, code, fault(err) or err[-200:])
    results = pool(a.jobs, work, part(a, range(a.damage)))
    count = lambda s: sum(r[1] == s for r in results)
    faults = lambda: "".join("\n        " + r[2] for r in results if r[2])
    check(not faults(), "%d damaged paks under the sanitizers: %d refused, %d played, %d faults" % (len(results), count("refused"), count("plays"), count("bad")) + faults())

    # one file of an export folder: bytes of any file, numbers of JSON files, PNGs and WAVs with a right checksum but wrong sizes
    def edit_wildly(r, path):                            # as a player might, without a thought: mostly accepted, and then the game must live with it
        if path.endswith(".png"):
            def scribble(rows, chunks):
                for _ in range(r.choice([1, 20, 400])):
                    row = r.choice(rows); x = r.randrange(len(row)); row[x] = row[x] & 0xF0 | r.randrange(16)
            png_edit(path, scribble)
        elif path.endswith(".wav"):
            b = bytearray(open(path, "rb").read())
            for _ in range(200): b[r.randrange(44, 44 + (len(b) - 44) // 2)] = r.randrange(256)
            open(path, "wb").write(b)
        else:
            d = json.load(open(path))
            if path.endswith(".tmj"):
                for l in d["layers"][:3]:
                    for _ in range(r.choice([0, 5, 200])): l["data"][r.randrange(4096)] = r.choice(l["data"])
                for q in d["properties"]:
                    if q["type"] == "int" and r.random() < .1: q["value"] = r.randrange(64)
            else:
                places = []                              # every number, wherever it is
                def walk(v):
                    for k, x in v.items() if isinstance(v, dict) else enumerate(v):
                        if isinstance(x, (dict, list)): walk(x)
                        elif isinstance(x, int) and not isinstance(x, bool): places.append((v, k))
                walk(d)
                for _ in range(r.choice([1, 3, 10])):
                    if places: v, k = r.choice(places); v[k] = r.choice([v[k] + 1, max(v[k] - 1, 0), v[k] * 2, r.randrange(256)])
            json.dump(d, open(path, "w"))

    def spoil(r, path):
        if r.random() < .5: edit_wildly(r, path); return
        b = bytearray(open(path, "rb").read())
        kind = r.randrange(5)
        if kind == 0: del b[r.randrange(len(b)):]
        elif kind == 1:
            for _ in range(r.choice([1, 3, 30])): b[r.randrange(len(b))] = r.randrange(256)
        elif kind == 2: k = r.randrange(len(b)); del b[k:k + r.choice([1, 10, 1000])]
        elif path.endswith(".png"):
            k = r.choice([16, 20, 24])
            struct.pack_into(">I", b, k, r.choice([0, 1, 7, 8, 0x7FFFFFFF, 0xFFFFFFFF, r.getrandbits(32), r.getrandbits(10)]))
            struct.pack_into(">I", b, 29, zlib.crc32(b[12:29]))
        elif path.endswith(".wav"): struct.pack_into("<I", b, r.randrange(4, 44), r.choice([0, 1, 0xFFFFFFFF, 0x7FFFFFFF, r.getrandbits(32)]))
        else:
            numbers = list(re.finditer(rb"-?\b\d+\b", b))
            for _ in range(r.choice([1, 1, 4])):
                m = r.choice(numbers)
                new = r.choice([b"-1", b"0", b"1", b"255", b"256", b"65535", b"65536", b"4294967295", b"99999999999999999999", b"1e308", b"null", b'"x"', b"[]", b"%d" % r.randrange(64), b"%d" % r.randrange(300)])
                if b[m.start():m.end()] == m.group(): b[m.start():m.end()] = new
        open(path, "wb").write(b)

    def folder_work(i):
        r = random.Random(a.seed * 200000 + i)
        own = own_folder(a)
        files = sorted(os.path.join(d, f) for d, _, fs in os.walk(own) for f in fs)
        place = r.choice(["stages", "stages", "sprites", "sound", "sound", "graphics", "themes", ""])
        name = r.choice([f for f in files if f.startswith(os.path.join(own, place)) and (place or os.path.dirname(f) == own)
                         and not f.endswith("_frames.png") and not re.search(r"stages/.*\.png", f)])
        keep, pak = open(name, "rb").read(), "%s/f%d.pak" % (folder, i)
        what = "folder %d, %s" % (i, name[len(own) + 1:])
        try:
            spoil(r, name)
            code, _, err = run([SAN, "--build", own, pak], timeout=240)
            if code == 1 and err.strip() and not fault(err): return what, "refused", None
            if code: return what, "bad", "%s: build %s %s" % (what, code, fault(err) or err[-200:])
            stage = int(name[-6:-4], 16) if place == "stages" and name.endswith(".tmj") else r.choice(ALL_STAGES)
            code, out, err = play(pak, stage)
            if code == 0 and "logic frames" in out: os.remove(pak); return what, "plays", None
            return what, "bad", "%s: %s, stage %02X: %s %s" % (what, pak, stage, code, fault(err) or err[-200:])
        finally:
            open(name, "wb").write(keep)
    results = pool(a.jobs, folder_work, part(a, range(a.damage // 2)))
    drop_folders()
    check(not faults(), "%d damaged folders under the sanitizers: %d refused, %d built and played, %d faults" % (len(results), count("refused"), count("plays"), count("bad")) + faults())

    wrong = [(b"", "an empty file"), (random.Random(a.seed).randbytes(1 << 20), "noise"), (open(ROM, "rb").read()[:-1], "a short ROM"),
             (b"PK\3\4" + bytes(500000), "a ZIP archive"), (pak, "a pak")]
    for data_, what in part(a, wrong):
        open(folder + "/wrong", "wb").write(data_)
        code, _, err = run([SAN, "--import", folder + "/wrong", folder + "/out"])
        check(code == 1 and err.strip() and "ERROR" not in err and not os.path.exists(folder + "/out"), "import of %s: %s" % (what, err.strip()[:160]))


def do_code(a):
    pak = open(PAK, "rb").read()
    nr = struct.unpack_from("<I", pak, 12)[0]
    ranges = [struct.unpack_from("<2I", pak, 28 + 8 * i) for i in range(nr)]
    have = bytearray(1 << 20)
    for s, n in ranges: have[s:s + n] = b"\1" * n
    code = set()
    d = json.load(open("build/disasm.json"))
    for i in d["insns"]:
        o, n = (int(i[0]), int(i[1])) if isinstance(i, list) else (int(i["o"]), int(i["n"]))
        code.update(range(o, o + n))
    program = set(range(offset(0x9D880C), offset(0x9D994D))) | set(range(offset(0x9D99CC), offset(0x9D9DEC)))         # the sound CPU's
    both = [o for o in range(1 << 20) if have[o] and (o in code or o in program)]
    check(len(code) > 50000 and not both, "no code in the pak's ranges (%d bytes of code known, %d of the sound CPU's)" % (len(code), len(program)) + (" but $%06X..." % address(both[0]) if both else ""))
    far = {name: n for _, n, kind, name, _ in catalogue() if kind == "far"}
    check(far == FAR and struct.unpack_from("<I", pak, 16)[0] == FAR["maths/far_angles"] and
          len(pak) == 28 + 8 * nr + 3 * FAR["maths/far_angles"] + sum(FAR.values()) - FAR["maths/far_angles"] + sum(n for _, n in ranges) + 20,
          "bytes that the game reads from its program as data: " + ", ".join("%s %d" % f for f in far.items()))


def main():
    parts = {"static": do_static, "code": do_code, "alone": do_alone, "runs": do_runs, "folder": do_folder, "damage": do_damage, "coverage": do_coverage}
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", nargs="*", default=[])
    ap.add_argument("--part", default="1/1")
    ap.add_argument("--build-only", action="store_true")
    ap.add_argument("--no-build", action="store_true")
    ap.add_argument("--quick", action="store_true")
    ap.add_argument("--jobs", type=int, default=3)
    ap.add_argument("--damage", type=int, default=0)
    ap.add_argument("--seed", type=int, default=1)
    a = ap.parse_args()
    a.what = a.what or list(parts)
    for w in a.what:
        if w not in parts: ap.error("unknown part: " + w)
    try:
        a.part = tuple(int(x) for x in a.part.split("/"))
        assert len(a.part) == 2 and 1 <= a.part[0] <= a.part[1]
    except (ValueError, AssertionError): ap.error("--part i/n")
    a.damage = a.damage or (24 if a.quick else 400)
    os.makedirs(OUT, exist_ok=True)
    if not a.no_build:
        build(a.jobs, a.what)
        if set(a.what) - {"static", "coverage"}:
            new = "%s.%d" % (PAK, os.getpid())
            code, _, err = run([PLAIN, "--import", ROM, new])
            if not check(code == 0, "import: %d bytes %s" % (os.path.getsize(new) if code == 0 else 0, err)): sys.exit(1)
            os.replace(new, PAK)
    if not a.build_only:
        for name, f in parts.items():
            if name in a.what: f(a)
    print("%d failed" % len(failures) if failures else "all passed")
    sys.exit(bool(failures))


if __name__ == "__main__":
    main()
