#!/usr/bin/env python3
"""Compare the whole replay menu in C (c/replaymenu.c with c/replay.c and c/kernel.c, nothing stubbed) with the ROM's own code
(tools/rom_exec.py): from entering it to leaving it, with random keys, invented battery RAM and invented recordings.

usage: tools/check_menu.py [--sessions 80] [--frames 900] [--seed N] [title | pause | replay | broken ...]
       prints "PASS name: ..." or the first difference of each kind; --seed runs that one session only

Compared at every frame: low WRAM and $7E2000-$7E5FFF (screens, palettes, upload queue, sprites, menu state), battery RAM, and
all writes to hardware registers so far, in order. At the end: all of WRAM. Not compared: the stack ($1D00-$1FFF), the
scratch at $80-$AB and $C0-$DF, and $EE-$F5 (blink counters and the string for one key, laid out differently in the C).
Also reports which instructions of the menu ($82AB17-$82BD8F) no session executed."""
import argparse, ctypes, multiprocessing, os, random, re, shutil, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from rom_exec import HERE, ROM, Machine, C
import coverage

GLUE = r"""
#include "%s/c/game.h"
u8 wram[0x20000], rom[0x100000], sram[0x800]; void (*on_yield)(void);
u32 hw_log[1 << 16]; int hw_count; u8 apu3, sram_broken;
void hw_write8(u16 r, u8 v) { hw_log[hw_count++ & 0xFFFF] = r << 8 | v; }
void hw_write16(u16 r, u16 v) { hw_write8(r, v); hw_write8(r + 1, v >> 8); }
u8 hw_read8(u16 r) { return r == 0x2143 ? apu3 : 0; }
void host_switch_task(void) { on_yield(); }
bool real_sram_open(void);
bool sram_open(void) { return sram_broken ? false : real_sram_open(); }
"""
def build():
    d = os.path.join(HERE, "build", "check_menu", str(os.getpid())); os.makedirs(d, exist_ok=True)     # own folder: runs may overlap
    at, env, objs = lambda f: os.path.join(d, f), dict(os.environ, TMPDIR=d), []
    open(at("glue.c"), "w").write(GLUE.replace("%s", HERE))
    cc = ["gcc", "-fPIC", "-g", "-O1", "-fno-strict-aliasing", "-fwrapv", "-w"]
    for n in ("glue", "replaymenu", "replay", "kernel"):
        objs.append(at(n + ".o")); src = at("glue.c") if n == "glue" else os.path.join(HERE, "c", n + ".c")
        subprocess.run(cc + (["-Dsram_open=real_sram_open"] if n == "replay" else []) + ["-c", "-o", objs[-1], src], check=True, env=env)
    names = lambda flag: {l.split()[0] for l in subprocess.run(["nm", "-P", flag, *objs], capture_output=True, text=True, check=True).stdout.split("\n") if len(l.split()) > 1}
    missing = names("-u") - names("--defined-only") - {"memset", "memcpy", "memmove", "memcmp", "_GLOBAL_OFFSET_TABLE_"}
    open(at("stubs.c"), "w").write("void abort(void);\n" + "".join("void %s(void) { abort(); }\n" % n for n in sorted(missing) if not n.startswith("__")))
    so = at("menu%d.so" % os.getpid())
    subprocess.run(cc + ["-shared", "-o", so, *objs, at("stubs.c")], check=True, env=env)       # other areas: never called here
    lib = ctypes.CDLL(so); shutil.rmtree(d)
    (ctypes.c_uint8 * 0x100000).in_dll(lib, "rom")[:] = ROM
    return lib

class MenuMachine(Machine):
    def __init__(self): super().__init__(); self.apu[3] = 0; self.log, self.seen = [], set()
    def wr(self, a, v):
        o = a & 0xFFFF
        if a >> 16 & 0x7F < 0x40 and 0x2100 <= o < 0x4400: self.log.append(o << 8 | v)
        super().wr(a, v)
    typing = False                                                    # on the page for names
    def step(self, top):
        pc = self.pb << 16 | self.pc; self.seen.add(pc)
        if pc in (0x82B8F3, 0x82BA0D): self.typing = pc == 0x82B8F3
        return super().step(top)
    def put(self, a, v): self.wram[a:a + 2] = bytes((v & 255, v >> 8 & 255))
    def get(self, a): return self.wram[a] | self.wram[a + 1] << 8

# ---- situations
def make_ring(m, r, recording):
    """Attempts recorded by the ROM's own recorder, whose routines tools/check_replay.py compares with the C"""
    def attempt(changes, ends=True):
        m.wram[0x25B] = r.randrange(64); m.put(0x204, 0x8000 | r.randrange(2)); m.put(0x202, 0)
        m.call(0x82C5BC, db=0x82)
        for i in range(changes): m.put(0x240, (i & 1) << 8 | r.randrange(0x10000) & 0xFEFF); m.call(0x808B34, db=0x80)
        if ends: m.call(0x808BE7, db=0x80); m.call(r.choice([0x82C51F, 0x82C53D]), db=0x82)
    m.call(0x82C3BD, db=0x82)
    kind = r.choice(["empty", "few", "many", "full", "full", "long"])
    if kind != "empty":
        for _ in range({"few": r.randrange(1, 4), "many": r.randrange(5, 12), "full": 9, "long": 1}[kind]):
            if r.randrange(3) == 0: m.put(0x262, 0); m.call(0x82C57A, db=0x82)
            attempt({"few": r.randrange(1, 60), "many": r.randrange(1, 30), "full": r.randrange(80, 200), "long": r.randrange(500, 900)}[kind])
    if recording == "overflow": attempt(1100, False)
    elif recording: attempt(r.randrange(0, 80), False)
    return kind

def make_sram(m, r):
    kind = r.choice(["empty", "few", "few", "many", "many", "tight", "tight", "tight", "full", "bad sum", "bad chain", "writing", "garbage", "new"])
    s = m.sram
    word = lambda a, v: s.__setitem__(slice(a, a + 2), bytes((v & 255, v >> 8 & 255)))
    if kind == "garbage": s[:] = bytes(r.randrange(256) for _ in range(0x800)); return kind
    if kind == "new": return kind
    s[:8] = ROM[0x14308:0x14310]
    count = {"empty": 0, "few": r.randrange(1, 4), "many": r.randrange(6, 14)}.get(kind, r.randrange(1, 9))
    end, link = 12, 10
    for i in range(count):
        size = r.randrange(9, 60) * 2
        if i == count - 1 and kind in ("tight", "full"):              # leaves no room, or room for a short recording
            size = 0x800 - end - (r.randrange(24, 90) & ~1 if kind == "tight" else r.randrange(0, 24, 2))
        word(link, end); word(end, 0); word(end + 2, size)
        for k in range(8): s[end + 4 + k] = r.randrange(128) if r.randrange(3) else 0
        word(end + 12, r.randrange(64) | r.choice([0, 0x2000, 0x4000, 0x6000]) | r.choice([0, 0x1000]))
        for k in range(14, size, 2): word(end + k, r.randrange(0x10000))
        link, end = end, end + size
    if kind == "bad chain" and count: word(link, 0x7F0 if r.randrange(2) else 0xFFF0)
    word(8, -sum(s[i] | s[i + 1] << 8 for i in range(0, 0x800, 2)))
    if kind == "bad sum": s[r.randrange(0x800)] ^= 1 << r.randrange(8)
    if kind == "writing": s[7] = 0x77; s[r.randrange(12, 0x800)] ^= 1
    return kind

DOWN, UP, LEFT, RIGHT, A, B, START, SELECT = 0x400, 0x800, 0x200, 0x100, 0x80, 0x8000, 0x1000, 0x2000
class Keys:
    """Presses and pauses of random length. On the first page they mostly avoid what leaves the menu; when
    typing a name every other one heads for the END key. After `frames` frames only B, which gets out of everything."""
    def __init__(self, r, frames):
        self.r, self.frames, self.n, self.left, self.now = r, frames, 0, 5, 0
        self.weights = [r.choice([20, 40]), r.choice([8, 25]), 9, 9, r.choice([25, 45]), r.choice([1, 6]), 8, 1, 3]
    def next(self, m):
        r = self.r; self.n += 1
        if self.n > self.frames: return B if self.n & 1 else 0
        if not self.left:
            if self.now: self.now, self.left = 0, r.choice([1, 1, 2, 12])
            else:
                self.now = r.choices([DOWN, UP, LEFT, RIGHT, A, B, START, SELECT, r.randrange(0x10000)], self.weights)[0]
                if m.typing and r.randrange(2): self.now = UP if m.get(0xD2) else A if m.get(0xD0) == 13 else r.choice([LEFT, RIGHT])
                elif m.get(0xDC) and not m.get(0xD0) and self.now & (A | B | SELECT) and r.randrange(12): self.now = DOWN
                self.left = r.choice([30, 60]) if self.now & 0xF00 and r.randrange(8) == 0 else r.randrange(1, 4)
        self.left -= 1
        return self.now | 1

# ---- one visit to the menu
ENTRY = {"title": (0x82AB1E, "replay_menu_screen"), "pause": (0x82AB25, "replay_save_menu"), "replay": (0x82AB17, "replay_menu_in_replay")}
SKIP = [(0x80, 0xAC), (0xC0, 0xE0), (0xEE, 0xF6), (0x1D00, 0x2000)]
PARTS = [(0, 0x80), (0xAC, 0xC0), (0xE0, 0xEE), (0xF6, 0x1D00), (0x2000, 0x6000)]
EVENTS = {0x82BB03: "no room", 0x82BB51: "cut short", 0x82BB60: "name typed for", 0x82C651: "saved", 0x82BCD0: "renamed", 0x82BD62: "deleted",
          0x82BAC6: "replay chosen", 0x82B668: "stopped", 0x82B801: "sizes/fields", 0x82AD69: "overflow note", 0x82C220: "formatted"}
lib = None
def session(job):
    kind, seed, frames = job
    r, m = random.Random("%s %d" % (kind, seed)), MenuMachine()
    entry = kind if kind != "broken" else r.choice(list(ENTRY))
    recording = entry == "pause" and r.choice([True, True, True, "overflow"])
    with coverage.off(): ring, battery = make_ring(m, r, recording), make_sram(m, r)
    for a, b in ((0x5200, 0x5800), (0x1BE0, 0x1D00), (0xC0, 0x100), (0x80, 0xAC), (0x270, 0x27A), (0x220, 0x23C)):
        for i in range(a, b): m.wram[i] = r.randrange(256)
    m.put(0x204, {"title": 0, "pause": 0x8000, "replay": 0x8100}[entry] | r.randrange(2))
    if entry != "pause": m.put(0x262, r.randrange(0x10000))
    m.put(0x2F2, 0x280); m.put(0x280, 0); m.put(0x1A04, r.randrange(32)); m.wram[0x201] = r.randrange(256); m.put(0x240, r.choice([1, 1, SELECT, A]))
    m.apu[3] = r.randrange(2); m.log.clear(); m.seen.clear()
    cw, cs = (ctypes.c_uint8 * 0x20000).in_dll(lib, "wram"), (ctypes.c_uint8 * 0x800).in_dll(lib, "sram")
    cw[:], cs[:] = bytes(m.wram), bytes(m.sram)
    ctypes.c_uint8.in_dll(lib, "apu3").value = m.apu[3]
    ctypes.c_uint8.in_dll(lib, "sram_broken").value = kind == "broken"
    log, count = (ctypes.c_uint32 * 0x10000).in_dll(lib, "hw_log"), ctypes.c_int.in_dll(lib, "hw_count"); count.value = 0
    if kind == "broken": m.stubs[0x82C1E5] = lambda mm: setattr(mm, "p", mm.p | C)
    states, inputs, keys, bad, at = [], [], Keys(r, frames), [], [0]
    state = lambda w: b"".join(bytes(w[a:b]) for a, b in PARTS)
    def between_frames(w, pad, sound_taken):                          # what the kernel and the NMI would do
        w[0x240:0x242] = bytes((pad & 255, pad >> 8)); w[0x2F2:0x2F4] = b"\x80\x02"; w[0x280:0x282] = b"\0\0"; w[0x239] |= 0x80
        if sound_taken: w[0x1A07] &= 0x7F
    def rom_yield(mm):
        states.append((state(mm.wram), bytes(mm.sram), len(mm.log)))
        inputs.append((keys.next(mm), r.randrange(4) > 0)); between_frames(mm.wram, *inputs[-1])
        if len(states) > frames + 2000: raise RuntimeError("the game does not leave the menu")
    m.stubs[0x808178] = rom_yield
    m.call(ENTRY[entry][0], db=0x80, limit=100000000)
    where = "%s --seed %d (ring: %s, battery RAM: %s)" % (kind, seed, ring, battery)
    def compare(i, game, ours):
        if bad: return
        if game[0] != ours[0]:
            k = next(k for k in range(len(game[0])) if game[0][k] != ours[0][k]); a = k
            for lo, hi in PARTS:
                if a < hi - lo: a += lo; break
                a -= hi - lo
            bad.append("frame %d of %d: $%04X game %02X ours %02X" % (i, len(states), a, game[0][k], ours[0][k]))
        elif game[1] != ours[1]:
            k = next(k for k in range(0x800) if game[1][k] != ours[1][k]); bad.append("frame %d: battery RAM $%03X game %02X ours %02X" % (i, k, game[1][k], ours[1][k]))
        elif game[2] != ours[2] or m.log[:game[2]] != list(log[:ours[2]]): bad.append("frame %d: register writes: game %s ours %s" % (i, ["%06X" % v for v in m.log[:game[2]]], ["%06X" % v for v in log[:ours[2]]]))
    def c_yield():
        i = at[0]; at[0] += 1
        if i < len(states): compare(i, states[i], (state(cw), bytes(cs), count.value)); between_frames(cw, *inputs[i])
        else: between_frames(cw, B if i & 1 else 0, True)
        if i > len(states) + 3000: print("FAIL %s: %s: ours does not leave the menu" % (where, bad), flush=True); os._exit(3)
    cb = ctypes.CFUNCTYPE(None)(c_yield); ctypes.c_void_p.in_dll(lib, "on_yield").value = ctypes.cast(cb, ctypes.c_void_p).value
    getattr(lib, ENTRY[entry][1])()
    if not bad and at[0] != len(states): bad.append("frames: game %d ours %d" % (len(states), at[0]))
    compare(len(states), (state(m.wram), bytes(m.sram), len(m.log)), (state(cw), bytes(cs), count.value))
    if not bad:
        rest = [a for a in range(0x6000, 0x20000) if cw[a] != m.wram[a]]
        if rest: bad.append("at the end: $%05X game %02X ours %02X" % (rest[0], m.wram[rest[0]], cw[rest[0]]))
    return kind, where, len(states) + 1, bad, {a for a in m.seen if 0x82AB17 <= a < 0x82C800}, ring, battery

def menu_instructions():
    """addresses of the menu's instructions, from the disassembly"""
    found = {}
    for line in open(os.path.join(HERE, "src/bank02.s")):
        l = re.match(r"\s+([a-z]{3}\s.*?)\s*; (82[0-9A-F]{4})", line)
        if l and 0x82AB17 <= int(l[2], 16) < 0x82BD90: found[int(l[2], 16)] = l[1].strip()
    return found

# Seven instructions are for boxes no message has: $82AF57, $82AF59 for an odd number of columns, $82B058-$82B062 for one higher than wide
OTHER_BOXES = {0x82AF57, 0x82AF59, 0x82B058, 0x82B05B, 0x82B05E, 0x82B060, 0x82B062}
def prove_boxes():
    """every box is a message's: BoxOpen and BoxClose are called from MessageBox alone, with the size in the message's header; look at them all"""
    bank = ROM[0x10000:0x18000]; w = lambda a: bank[a - 0x8000] | bank[a - 0x7FFF] << 8
    calls = lambda target: [0x8000 + i for i in range(0x7FFE) if bank[i] in (0x20, 0x4C) and w(0x8001 + i) == target]
    if calls(0xAF07) != [0xB332] or calls(0xB03E) != [0xB3A0]: return "BoxOpen or BoxClose has other callers"
    sizes = []
    for at in sum((calls(entry) for entry in (0xB2FB, 0xB303, 0xB30B)), []):
        y = next((k for k in range(at - 3, at - 12, -1) if bank[k - 0x8000] == 0xA0 and w(k + 1) >= 0xBD90), None)      # ldy #message
        if y is None: return "no message found for the call at $82%04X" % at
        size = w(w(y + 1) + 2); rows, columns = size & 255, size >> 8; sizes.append((columns, rows))
        if columns & 1: return "message $%04X has %d columns" % (w(y + 1), columns)
        while rows and columns:                                       # closing takes 2 off the width, then off the height if that is more now
            if columns & 0xFE < rows & 0xFE: return "message $%04X becomes higher than wide" % w(y + 1)
            columns -= min(columns, 2)
            if columns & 0xFE < rows & 0xFE: rows -= min(rows, 2)
    print("%d messages, all with an even number of columns and never higher than wide: %s cannot run (check_movers.py menu compares them)" % (len(sizes), ", ".join("%06X" % a for a in sorted(OTHER_BOXES))))

def main():
    global lib
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("kinds", nargs="*"); ap.add_argument("--sessions", type=int, default=80, help="of each kind (replay, broken: a quarter)")
    ap.add_argument("--frames", type=int, default=900); ap.add_argument("--seed", type=int); ap.add_argument("--jobs", type=int, default=min(8, os.cpu_count()))
    a = ap.parse_args(); lib = build(); failed, kinds = 0, a.kinds or [*ENTRY, "broken"]
    jobs = [(k, s, a.frames) for k in kinds for s in ([a.seed] if a.seed is not None else range(1, 1 + (a.sessions if k in ("title", "pause") else max(a.sessions // 4, 1))))]
    seen, results = set(), {k: [] for k in kinds}
    with multiprocessing.get_context("fork").Pool(a.jobs) as pool:
        for res in pool.imap_unordered(session, jobs): results[res[0]].append(res); seen |= res[4]
    for k, rs in results.items():
        wrong = sorted((x for x in rs if x[3]), key=lambda x: x[2]); failed |= bool(wrong)
        print("%s %s: %d visits, %d differ; %d frames compared; %s" % ("FAIL" if wrong else "PASS", k, len(rs), len(wrong), sum(x[2] for x in rs),
              ", ".join("%s in %d" % (n, sum(e in x[4] for x in rs)) for e, n in EVENTS.items() if any(e in x[4] for x in rs))))
        for x in wrong[:3]: print("  %s: %s" % (x[1], x[3][0]))
    wrong = prove_boxes()
    if wrong: failed = 1; print("FAIL boxes: " + wrong)
    code = menu_instructions(); missed = sorted(set(code) - seen - OTHER_BOXES)
    print("menu instructions executed: %d of %d%s" % (len(code) - len(missed), len(code), "; not: " + ", ".join("%06X %s" % (i, code[i]) for i in missed[:40]) if missed else ""))
    sys.exit(failed)
if __name__ == "__main__": main()
