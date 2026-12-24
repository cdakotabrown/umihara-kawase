#!/usr/bin/env python3
"""Which of the game's code has been compared with the C, instruction by instruction, and by which check.

usage: tools/coverage.py [--collect [name ...]] [--write] [--gaps]
  --collect  run the checks with recording on (minutes; names: see COLLECT) into build/coverage/
  --write    write docs/coverage.md
  --gaps     list every instruction that no check ran

An instruction counts for a check when the ROM's own copy of it ran inside a comparison that passed:
  play    functest.py: calls captured from the real game; replayed in the interpreter to see what they went through
  frames  pclockstep.py: the scenarios of cfg/scenarios.json, whole program against the real game, every logic frame
  movers, replay, menu, leftovers, playermove, fuzz: C against ROM code in an interpreter, on invented situations

Also a module: `import coverage` in a check that uses rom_exec.Machine records what the machine runs if the environment
variable ROM_COVER names a folder; `with coverage.off():` around calls whose result is not compared."""
import argparse, bisect, contextlib, glob, json, mmap, os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(HERE, "build/coverage")
SIZE = 0x100000
offset = lambda a: (a >> 16 & 0x1F) << 15 | a & 0x7FFF
address = lambda o: (0x9D if o >> 15 == 0x1D else 0x80 | o >> 15) << 16 | 0x8000 | o & 0x7FFF

def seeds(text):
    """what --seeds of the checks takes: "5" = 1 to 5, "6-10" """
    first, _, last = str(text).rpartition("-")
    return range(int(first or 1), int(last) + 1)

# ---- recording
_recording = [True]

@contextlib.contextmanager
def off():
    before, _recording[0] = _recording[0], False
    try: yield
    finally: _recording[0] = before

def _record(folder):
    import rom_exec
    os.makedirs(folder, exist_ok=True)
    f = open(os.path.join(folder, "%s.%d.map" % (os.path.basename(sys.argv[0]).replace(".py", ""), os.getpid())), "wb+")
    f.truncate(SIZE); seen = mmap.mmap(f.fileno(), SIZE)              # shared with processes forked later
    step = rom_exec.Machine.step
    def recorded(self, top):
        if self.pc >= 0x8000 and _recording[0]: seen[(self.pb & 0x1F) << 15 | self.pc & 0x7FFF] = 1
        return step(self, top)
    rom_exec.Machine.step = recorded

if __name__ != "__main__" and os.environ.get("ROM_COVER"): _record(os.environ["ROM_COVER"])

# ---- collecting
py = lambda *args: [sys.executable, os.path.join(HERE, "tools", args[0]), *args[1:]]
MOVERS = [["5", "6", "7", "8", "9", "10", "11", "12"], ["14", "15", "16", "17"], ["24", "25", "28", "29", "30", "31"],
          ["32", "33", "34", "38", "39", "40", "41", "42", "43", "44", "45", "46"], ["47", "48", "49", "50", "51", "52", "53", "54", "55", "56", "57", "58", "59", "0", "menu"], ["35"]]
WALKING = "walk ladder grab ledge hurt init pixels knock stun deadly record close length angle far_angle sine sfx pads word_of number_of".split()
COLLECT = {
    "movers": [py("check_movers.py", *m, "--seeds", "%d-%d" % (k, k + 3)) for m in MOVERS for k in (1, 5, 9, 13)] +
              [py("check_movers.py", *m, "--seeds", "1-2", "--frames", "400") for m in ("5 7 12 34".split(), "14 15 16 17".split(), "28 29 30 31".split(), "24 25".split())],
    "replay": [py("check_replay.py", t, "--seeds", "4") for t in "ring long_take sram camera demos staff_roll fade_and_game_over screens".split()] + [py("check_replay.py", "sound", "--full", "--seeds", "2")],
    "menu": [py("check_menu.py", "--jobs", "4")],
    "leftovers": [py("check_leftovers.py", t) for t in "place lives_add pictures loose_hook row_solid ring".split()],
    "playermove": [py("check_playermove.py", "ledge", "400", str(k)) for k in (1, 2, 3, 4)] + [py("check_playermove.py", ",".join(WALKING), "300", str(k)) for k in (1, 2, 3)],
}

# rare branches: (program with its states, calls, test, seed) that get there
CAPS, ENEMIES = ["build/fuzz/caps"], ["build/fuzz/enemies", "build/cap/objects_snaps.bin"]
DEEP = [(CAPS, "40000", "player_update", s) for s in ("11", "12", "15", "16")] + [(CAPS, "40000", "line_frame", s) for s in ("23",)] + \
       [(CAPS, "40000", "butterfly_update", "12"), (ENEMIES, "100000", "crab_update", "11")]

def collect(names):
    jobs = []
    for name in names or [*COLLECT, "fuzz", "play", "frames"]:
        folder = os.path.join(OUT, name); os.makedirs(folder, exist_ok=True)
        for f in os.listdir(folder): os.unlink(os.path.join(folder, f))
        if name in COLLECT: jobs += [(name, c, dict(ROM_COVER=folder)) for c in COLLECT[name]]
        elif name == "fuzz": jobs += ([(name, ["sh", os.path.join(HERE, "tools/fuzz/run.sh"), n, n, seed, what], dict(EMU_COVER_DIR=folder, EMU_COVER_TAG=seed, JOBS="3"))
                                    for what, n, seeds in (("objects", "20000", "012358"), ("line", "400", "0156"), ("caps", "12000", "0123")) for seed in seeds]
                                    + [(name, ["env", *program, n, "0/1", seed, test], dict(EMU_COVER=os.path.join(folder, test + seed + ".map"))) for program, n, test, seed in DEEP])
        elif name == "play": jobs.append((name, None, dict(folder=folder)))
        elif name == "frames": jobs += [(name, None, dict(folder=folder, scenario=s)) for s in json.load(open(os.path.join(HERE, "cfg/scenarios.json")))]
    def run(job):
        name, command, env = job
        if name == "play": return play(env["folder"])
        if name == "frames": return frames(env["folder"], env["scenario"])
        p = subprocess.run(command, capture_output=True, text=True, env=dict(os.environ, **env), cwd=HERE)
        return "%s %s: %s" % ("ok  " if p.returncode == 0 else "FAIL", " ".join([os.path.basename(command[1]), *command[2:]]), (p.stdout.strip() or p.stderr.strip()).split("\n")[-1][:150])
    with ThreadPoolExecutor(2) as pool:
        for line in pool.map(run, jobs): print(line, flush=True)

def tested():
    """addresses with a functest TEST, by the area's macros (TEST, HANDLER, PLACE, ...)"""
    found = {}
    for fn in glob.glob(os.path.join(HERE, "c/tests/*.c")):
        for m in re.finditer(r"^\s*(?:[A-Z_]+\((?:0x)?([0-9A-F]{6})\b.*?)$", open(fn).read(), re.M):
            for a in re.findall(r"\b(?:0x)?([0-9A-F]{6})\b", m[0]): found[int(a, 16) | 0x800000] = os.path.basename(fn)[:-2]
    return found

def play(folder):
    exe = os.path.join(folder, "replay_caps")
    subprocess.run(["gcc", "-O2", "-w", "-fno-strict-aliasing", "-fwrapv", "-o", exe, "tools/fuzz/replay_caps.c", "tools/fuzz/objects/emu.c"], check=True, cwd=HERE)
    caps = [f for f in sorted(glob.glob(os.path.join(HERE, "build/cap/*.cap"))) if re.fullmatch(r"[0-9A-F]{6}", os.path.basename(f)[:-4])
            and int(os.path.basename(f)[:-4], 16) | 0x800000 in tested()]
    p = subprocess.run([exe, os.path.join(HERE, "baserom/umihara.sfc"), os.path.join(folder, "play.map"), *caps], capture_output=True, text=True)
    return "play: " + p.stdout.strip().split("\n")[-1]

def frames(folder, scenario):
    sys.path.insert(0, os.path.join(HERE, "tools"))
    import pclockstep, mesen
    s = json.load(open(os.path.join(HERE, "cfg/scenarios.json")))[scenario]
    script = os.path.join(folder, scenario + ".lua")                  # the comparison's own script plays (doors, tours, menus); at the end, what ran is printed
    with open(script, "w") as f:
        for part in (os.path.join(HERE, "tools/lua/u_lockstep.lua"), os.path.join(HERE, "tools/fuzz/exec_counts.lua")): f.write(open(part).read() + "\n")
    n = max(3600, s.get("frames", 0))
    text = mesen.run(script, 1, n, dict(pclockstep.lua_settings(s), FULL_EVERY=1000000), timeout=120 + n // 20)
    m = re.search(r"^EXEC (.*)$", text, re.M)
    if not m: return "FAIL frames %s: %s" % (scenario, text[-200:])
    seen = bytearray(SIZE)
    for x in m[1].split(): seen[int(x, 16)] = 1
    open(os.path.join(folder, scenario + ".map"), "wb").write(seen)
    return "frames: " + scenario

# ---- the ROM's code and the C's functions
def rom_code():
    rom, data = open(os.path.join(HERE, "baserom/umihara.sfc"), "rb").read(), json.load(open(os.path.join(HERE, "build/disasm.json")))
    code = {i[0]: i[1] for i in data["insns"]}
    tables = {v[0]: v[1] for v in data["tables"].values()}
    labels = {int(k): v for k, v in data["labels"].items()}
    def after(o):
        op, n = rom[o], code[o]
        word = rom[o + 1] | rom[o + 2] << 8
        bank = o & ~0x7FFF
        if op in (0x60, 0x6B, 0x40, 0xDB): return []
        if op in (0x10, 0x30, 0x50, 0x70, 0x90, 0xB0, 0xD0, 0xF0): return [o + 2, o + 2 + (rom[o + 1] ^ 128) - 128]
        if op == 0x80: return [o + 2 + (rom[o + 1] ^ 128) - 128]
        if op == 0x4C: return [bank | word & 0x7FFF]
        if op == 0x5C: return [offset(word | rom[o + 3] << 16)]
        if op == 0x7C: return tables.get(o, [])
        if op == 0x6C: return []
        return [o + n]
    return code, after, labels

DEFINITION = re.compile(r"^(?!typedef|enum|struct|#|return|else|extern)(?:static |inline |WEAK |const )*[\w]+[\s*]+\**(\w+)\(([^;{]*)\)\s*\{")
ADDRESS = re.compile(r"(?:func_|loc_|tbl_|\$)([89][0-9D][0-9A-F]{4})(?![0-9A-F])")
def c_functions():
    found = []
    for fn in sorted(glob.glob(os.path.join(HERE, "c/*.c"))):
        lines, comment = open(fn).read().split("\n"), ""
        inside = False
        for i, l in enumerate(lines):
            m = DEFINITION.match(l)
            if m:
                trailing = " ".join(re.findall(r"/\*(.*?)(?:\*/|$)", l))
                own = ADDRESS.findall(comment) or ADDRESS.findall(trailing)
                if not own and l.rstrip().endswith("{") and i + 1 < len(lines) and lines[i + 1].strip().startswith("/*"): own = ADDRESS.findall(lines[i + 1])
                found.append((os.path.basename(fn)[:-2], m[1], [int(a, 16) for a in own], i + 1))
            if l.startswith("/*") : comment, inside = l, "*/" not in l
            elif inside: comment, inside = comment + " " + l, "*/" not in l
            elif l.strip(): comment = ""
    return found

CHECKS = ["play", "frames", "fuzz", "movers", "replay", "menu", "leftovers", "playermove"]

def load():
    seen = {}
    for c in CHECKS:
        total = bytearray(SIZE)
        for f in glob.glob(os.path.join(OUT, c, "*.map")):
            total = (int.from_bytes(total, "big") | int.from_bytes(open(f, "rb").read(), "big")).to_bytes(SIZE, "big")
        seen[c] = total
    return seen

# (first, last address, why). Only code that no comparison ran is listed with it; the reasons were found by reading the ROM code
UNREACHABLE = [
    (0x808031, 0x80803C, "start after a reset with intact memory. The program always starts cold: a reset clears its memory"),
    (0x80850F, 0x808514, "the replay menu never answers with bit 14 ($82BAE7 stores the recording's field and flags without it), \"start in this field\" was given up"),
    (0x808872, 0x808876, "the same: bit 14 of the menu's answer"),
    (0x80A821, 0x80A821, "every door of a field is in the table of doors ($80B0A5), so the one she stands in is found"),
    (0x80C0AF, 0x80C0B8, "a corner whose platform the hook does not hold on is refused before the hook is put there; it would have to change its platform in that very frame"),
    (0x80C0BB, 0x80C0C7, "$80C074 has just asked for the same flag (line cut by terrain) and taken it away"),
    (0x80C60C, 0x80C618, "$80C5FA has just asked for the same flag (line cut by terrain) and taken it away"),
    (0x80CEFB, 0x80CEFB, "the row table of shape 0 ($D23F) is all empty"),
    (0x80CF82, 0x80CF82, "the row table of shape 0 ($D23F) is all empty"),
    (0x818F47, 0x818F47, "bits 7 and 6 together: a slope is $90 or $60, and $818EE1 takes bit 7 away where there is a $60 and bit 6 where there is a $90"),
    (0x818F53, 0x818F53, "neither $80 nor $40, shifted by one bit and swapped, has bit 1"),
    (0x818FCB, 0x818FCE, "only from $818F47"),
    (0x819046, 0x819048, "to be free on both sides the body's old place would have to be left of one point and right of another further right"),
    (0x8194D4, 0x8194E0, "`(id & 7) + 3` is never negative"),
    (0x819576, 0x819584, "`(id & 7) + 3` is never negative"),
    (0x819CD6, 0x819CD6, "the timer starts at $200 ($819BDA) and at least 1 has been taken off"),
    (0x819EAA, 0x819EAA, "a pulled creature moves at most 1.5 pixels per frame on each axis ($819DDF), the limit here is 16"),
    (0x81BA9B, 0x81BAA1, "`lda $08` instead of `$A8`: the word at $0008 is always 0, only $80BD31 writes it"),
    (0x81BB06, 0x81BB06, "froglets move as a single point ($819748), which is pushed out of terrain but never crushed"),
    (0x81D395, 0x81D396, "no free place for a creature of the field itself: the original then stops for good ($81CF00)"),
    (0x81D469, 0x81D469, "the draw routine of classes that no field places"),
    (0x81E80F, 0x81E810, "the sprite table is full: the original returns with `rts` from a routine called with `jsl` and crashes. The C stops drawing"),
    (0x81E903, 0x81E904, "the sprite table is full, see $81E80F"),
    (0x81EAFC, 0x81EAFD, "the sprite table is full, see $81E80F"),
    (0x81EB9D, 0x81EB9E, "the sprite table is full, see $81E80F"),
    (0x8089E9, 0x8089F7, "MusicFadeOutSlow: called by nothing"),
    (0x82860C, 0x828637, "a belt to the left has no update routine in its class record; the one to the right always has a positive speed"),
    (0x8289E4, 0x8289E4, "only the shutter uses this block, and it stops 17 pixels above the foot of its shaft"),
    (0x828C76, 0x828C81, "called by nothing"),
    (0x828EE0, 0x828F5A, "pillars drawn with map tiles: needs a value other than $FFFF in the mover's sixth word, which $828E45 always sets"),
    (0x828FEE, 0x829005, "pillars drawn with map tiles, see $828EE0"),
    (0x8296FE, 0x8296FE, "bit 15 of a bridge's third word is set for every bridge that can break ($8292CB)"),
    (0x82A15F, 0x82A161, "a ninth column of class 36, which no field has"),
    (0x82A4B5, 0x82A4EB, "called by nothing"),
    (0x82A553, 0x82A553, "three breakable bridges in one field; with more than one the original hangs (docs/movers.md)"),
    (0x82A70E, 0x82A70E, "a pillar in the floor never gets lower than its shaft ($828E43 with 1 in A)"),
    (0x82AAA2, 0x82AAA5, "only if the battery memory does not keep what is written to it"),
    (0x82AAC0, 0x82AAC0, "more than 252 recordings: 2 KiB hold about a hundred"),
    (0x82B060, 0x82B062, "a box higher than wide: there is none"),
    (0x82C2B7, 0x82C2B9, "only if the battery memory does not keep what is written to it"),
    (0x82C364, 0x82C364, "links of the recordings that lead in a circle; the original would crash (`jsr` to a routine that ends with `rtl`)"),
    (0x82C45A, 0x82C45E, "no recording left to drop: then the ring is empty and there was room"),
    (0x9D81E3, 0x9D81EA, "all 16 samples of a list used: no list in the ROM is full"),
    (0x9D8287, 0x9D87C8, "the data crosses into the next bank here, or a sample list is full: not with the ROM's data, of which every song has been loaded"),
    (0x9D87EC, 0x9D8801, "table numbers from $160 on: there are not so many"),
]
def reason(a):
    return next((why for lo, hi, why in UNREACHABLE if lo <= a <= hi), None)

def hangs(rom, code, o):
    """`bcs *` and the like: the game's checks for mistakes in a field, which stop it"""
    return code[o] == 2 and rom[o] & 0x1F == 0x10 and rom[o + 1] == 0xFE or rom[o] == 0x80 and rom[o + 1] == 0xFE

def analyse():
    code, after, labels = rom_code(); seen = load(); functions = c_functions()
    entries = {offset(a): (fn, name) for fn, name, own, _ in reversed(functions) for a in own if offset(a) in code}
    owner = {}                                                       # instruction -> C function, by following branches from its address
    for start in sorted(entries):
        todo = [start]
        while todo:
            o = todo.pop()
            if o in owner or o not in code or (o != start and o in entries): continue
            owner[o] = start; todo += after(o)
    return code, labels, seen, functions, entries, owner

def name_of(labels, starts, o):
    k = bisect.bisect_right(starts, o) - 1
    return labels[starts[k]] if k >= 0 else "?"

WHAT = {
    "play": "`functest.py`: calls captured from the real game in Mesen, registers and memory at entry and exit",
    "frames": "`pclockstep.py`: the whole program against the real game in Mesen, all memory after every logic frame, scenarios of `cfg/scenarios.json`",
    "fuzz": "`fuzz/run.sh`: invented and changed situations, C against ROM code in a small interpreter",
    "movers": "`check_movers.py`: every class of moving platform, the same way", "replay": "`check_replay.py`: recordings, battery memory, demos, camera, staff roll",
    "menu": "`check_menu.py`: the replay menu, frame by frame", "leftovers": "`check_leftovers.py`: placing of enemies, extra lives, sprites, the torn-off hook",
    "playermove": "`check_playermove.py`: the girl's movement"}

def callers():
    """C function (file, name) -> functions that mention it, by name: enough to see that a helper is used by something that is compared"""
    functions, found = c_functions(), {}
    names = {}
    for fn, name, own, line in functions: names.setdefault(name, []).append(fn)
    text = {fn: open(os.path.join(HERE, "c", fn + ".c")).read().split("\n") for fn in {f[0] for f in functions}}
    for fn in text:
        lines = sorted((l, name) for f, name, _, l in functions if f == fn)
        for i, l in enumerate(text[fn]):
            k = bisect.bisect_right(lines, (i + 1, "\x7f")) - 1
            by = (fn, lines[k][1]) if k >= 0 and not (l.startswith(("static const", "const", "#define"))) else (fn, None)
            code = re.sub(r"/\*.*?\*/|//.*", "", l)
            for w in set(re.findall(r"\b[a-z]\w+\b", code)) & set(names):
                if by[1] == w: continue
                home = fn if fn in names[w] else names[w][0]
                found.setdefault((home, w), set()).add(by)
    return found

def write(code, labels, seen, functions, entries, owner, by, rom):
    used, out = callers(), []
    say = out.append
    n, done = len(code), sum(1 for o in code if by[o])
    parts = {}
    for o, start in owner.items(): parts.setdefault(start, []).append(o)
    starts = sorted(s for s in labels if not labels[s].startswith("loc_"))
    say("# What the C has been compared with\n")
    say("Written by `tools/coverage.py --write` from what `--collect` recorded: do not edit. A ROM instruction counts as compared when the original's own copy of it ran inside a comparison that passed: "
        "**%d of %d instructions, %.1f%%**. For each of the rest there is a reason below, or it is listed as open.\n" % (done, n, 100 * done / n))
    say("| check | what it compares | instructions |\n|---|---|---|")
    for c in CHECKS: say("| %s | %s | %d |" % (c, WHAT[c], sum(1 for o in code if seen[c][o])))
    say("\nThe sound driver is SPC700 code, not in these counts: `check_spc.py` compares every DSP write of `c/spcdriver.c` with the driver in the ROM (docs/sound.md). `check_all.py` runs all of them.\n")
    # which C functions are compared, directly or through a caller
    direct, covered = {}, {}
    for fn, name, own, _ in functions:
        have = [offset(a) for a in own if offset(a) in parts]
        if have: direct[(fn, name)] = have
    for key, have in direct.items():
        if any(by[o] for h in have for o in parts[h]): covered[key] = None
    changed = True
    while changed:
        changed = False
        for fn, name, own, _ in functions:
            key = (fn, name)
            if key in covered or key in direct: continue
            via = next((u for u in sorted(used.get(key, ()), key=str) if u in covered or u[1] is None), None)
            if via: covered[key] = via; changed = True
    say("## C functions\n\n`n/m` = compared instructions of m that belong to it, found by following the branches from its address.\n")
    open_functions = []
    for fn in sorted({f[0] for f in functions}):
        if fn == "spcdriver": continue
        say("### c/%s.c\n\n| function | ROM | compared | by |\n|---|---|---|---|" % fn)
        helpers = []
        for f, name, own, _ in functions:
            if f != fn: continue
            if (f, name) in direct:
                for h in direct[(f, name)]:
                    k = parts[h]; m = sum(1 for o in k if by[o])
                    say("| `%s` | %06X | %d/%d | %s |" % (name, address(h), m, len(k), " ".join(c for c in CHECKS if any(seen[c][o] for o in k)) or "**nothing**"))
                    if not m and all(reason(address(o)) for o in k): out[-1] = out[-1].replace("**nothing**", "cannot be reached, see below")
                    elif not m: open_functions.append("%s.c %s (%06X)" % (f, name, address(h)))
            elif (f, name) in HOST: helpers.append("`%s` (%s)" % (name, HOST[(f, name)]))
            elif (f, name) in covered: helpers.append("`%s`" % name)
            else: open_functions.append("%s.c %s" % (f, name)); helpers.append("**`%s`**" % name)
        if helpers: say("\nParts of the above, without an address of their own: %s." % ", ".join(dict.fromkeys(helpers)))
        say("")
    say("## ROM code that is no C function of its own\n\nJump targets, data mixed with code and code that the C has inside another function.\n\n| ROM | name | compared | by |\n|---|---|---|---|")
    rest = {}
    for o in sorted(code):
        if o not in owner: rest.setdefault(name_of(labels, starts, o), []).append(o)
    for name, k in rest.items():
        m = sum(1 for o in k if by[o])
        say("| %06X | %s | %d/%d | %s |" % (address(k[0]), name, m, len(k), " ".join(c for c in CHECKS if any(seen[c][o] for o in k)) or "see below"))
    say("\n## Not compared, with the reason\n\n| ROM | in | instructions | why |\n|---|---|---|---|")
    missed = [o for o in sorted(code) if not by[o]]
    for lo, hi, why in UNREACHABLE:
        k = [o for o in missed if lo <= address(o) <= hi]
        if k: say("| %06X-%06X | %s | %d | %s |" % (lo, hi, name_of(labels, starts, k[0]), len(k), why))
    k = [o for o in missed if hangs(rom, code, o)]
    if k: say("| %s | | %d | the original stops here for good: its checks for mistakes in a field |" % (", ".join("%06X" % address(o) for o in k), len(k)))
    left = [o for o in missed if not reason(address(o)) and not hangs(rom, code, o)]
    say("\n## Open\n")
    if not left and not open_functions: say("Nothing.")
    if left:
        groups = {}
        for o in left: groups.setdefault((name_of(labels, starts, o), entries[owner[o]] if o in owner else None), []).append(o)
        say("%d instructions were run by no comparison and have no reason yet:\n" % len(left))
        for (name, f), k in groups.items(): say("- %s%s: %s" % (name, " (`%s.c` `%s`)" % f if f else "", " ".join("%06X" % address(o) for o in k)))
    if open_functions: say("\nC functions that nothing compares: %s." % ", ".join(open_functions))
    say("\n## Known differences\n")
    for d in DIFFERENCES: say("- " + d)
    path = os.path.join(HERE, "docs/coverage.md")
    open(path + ".new", "w").write("\n".join(out) + "\n"); os.replace(path + ".new", path)
    print("docs/coverage.md: %d instructions open, %d C functions open: %s" % (len(left), len(open_functions), ", ".join(open_functions[:40])))

# C functions without instructions in these counts: (file, name) -> why
HOST = {
    ("replay", "ring_close_open_take"): "$82C3D6: called by nothing, so not in the disassembly; `check_replay.py ring` compares it",
    ("kernel", "task_resume"): "the program's own switching between tasks",
}
# where the C does something else than the ROM, on purpose or because it cannot matter
DIFFERENCES = [
    "**Scratch and stacks** are not compared: `$80-$FF` and the tasks' stacks, except where the original reads there what an earlier routine left. Those cases are in the C.",
    "**A bucket that is crushed on the hook in the very frame it throws** (field `34` only, where slot 1 is empty): the original takes the thrown thing from slot 1 and jumps into low RAM. "
    "The C makes an object of the empty class, which vanishes as a puff.",
    "**The birth routine `$CDF0`** takes its slot from what is left at `$82`. The C reads the same address, but not every routine before it leaves the same there. No field has a class that is born so "
    "(`check_leftovers.py birth_slots` goes through all of them).",
    "**A full sprite table**: the original crashes (`rts` from a `jsl` routine), the C stops drawing. 128 sprites are never reached in the recorded play.",
    "**`$8C-$8F` when the torn-off hook falls off the map**: in that one frame its picture is made from what earlier routines left there. The C keeps what moving and drawing the girl and the "
    "creatures leaves; not what the movers of bank `$82`, a breakable bridge drawn last and a few creatures (`$81AC4E`, `$81C3A9`, `$81C97D`, `$81E73A`) leave. Seen by no comparison of whole frames.",
    "**A line left without any segment** by terrain that changes while it is cast: the original overwrites all of low memory and is dead, the C has no line (`fuzz/line.c`).",
    "**A hook crushed in the frame it is cast below the map**: its angle depends on what is left at `$86`, which the C does not keep (docs/line.md).",
    "**Fields with mistakes** (too many movers, planks, enemies): the original stops for good at a `bcs *`; the C leaves out what does not fit.",
]

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("names", nargs="*"); ap.add_argument("--collect", action="store_true"); ap.add_argument("--write", action="store_true"); ap.add_argument("--gaps", action="store_true")
    a = ap.parse_args()
    if a.collect: collect(a.names)
    code, labels, seen, functions, entries, owner = analyse()
    rom = open(os.path.join(HERE, "baserom/umihara.sfc"), "rb").read()
    by = {o: [c for c in CHECKS if seen[c][o]] for o in code}
    missed = [o for o in sorted(code) if not by[o]]
    unexplained = [o for o in missed if not reason(address(o)) and not hangs(rom, code, o)]
    print("%d instructions; compared: %d (%.1f%%); of the rest %d are explained, %d are not" % (len(code), len(code) - len(missed), 100 - 100 * len(missed) / len(code), len(missed) - len(unexplained), len(unexplained)))
    if a.write: write(code, labels, seen, functions, entries, owner, by, rom)
    if a.gaps:
        starts, last = sorted(labels), None
        for o in unexplained:
            n = name_of(labels, [s for s in starts if not labels[s].startswith("loc_")], o)
            if n != last: print("\n%s%s:" % (n, " (%s.c %s)" % entries[owner[o]] if o in owner else " (no C function)"), end=" "); last = n
            print("%06X" % address(o), end=" ")
        print()
if __name__ == "__main__": main()
