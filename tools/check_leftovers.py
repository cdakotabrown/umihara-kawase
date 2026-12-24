#!/usr/bin/env python3
"""Compare the last C routines that neither functest.py (no play reaches them) nor another checker covers with the ROM's own
code (tools/rom_exec.py) on invented situations.

usage: tools/check_leftovers.py [--seeds 300] [test ...]      prints "PASS test: n comparisons"

All of WRAM is compared after every call except the stack ($1D00-$1FFF) and direct page $80-$FF; also results, and every
write to a PPU register, in order. What the other checkers do: text_number4: check_movers.py menu; take_cleared: check_replay.py
ring; the line in play, with loose_hook_tear: fuzz/run.sh.

birth_slots compares nothing: it proves from the ROM that no field makes an enemy throw something whose birth handler is
$CDF0 (see object_be_born in c/objects.c and tools/fuzz/objects/mut_obj.c)."""
import argparse, ctypes, os, random, shutil, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from rom_exec import HERE, ROM, C
import coverage
from check_movers import M7Machine

GLUE = r"""
#include "%s/c/game.h"
u8 wram[0x20000], rom[0x100000]; u32 events[1 << 18]; int event_count;
void hw_write8(u16 r, u8 v) { events[event_count++] = r << 8 | v; }
void hw_write16(u16 r, u16 v) { hw_write8(r, v); hw_write8(r + 1, v >> 8); }
u8 hw_read8(u16 r) { return 0; }
void yield_frame(void) { events[event_count++] = 0x80000000; }
"""
SOURCES = ("placements", "objects", "enemies", "smallbody", "critters", "hud", "line", "terrain", "replay", "kernel")
SKIP = [(0x80, 0x100), (0x1D00, 0x2000)]
class Difference(Exception): pass

def build():
    d = os.path.join(HERE, "build", "check_leftovers", str(os.getpid())); os.makedirs(d, exist_ok=True)
    at, env, objs = lambda f: os.path.join(d, f), dict(os.environ, TMPDIR=d), []
    open(at("glue.c"), "w").write(GLUE % HERE)
    cc = ["gcc", "-fPIC", "-g", "-O1", "-fno-strict-aliasing", "-fwrapv", "-w"]
    for n in ("glue", *SOURCES):
        objs.append(at(n + ".o")); src = at("glue.c") if n == "glue" else os.path.join(HERE, "c", n + ".c")
        subprocess.run(cc + (["-Dyield_frame=kernel_yield_frame"] if n == "kernel" else []) + ["-c", "-o", objs[-1], src], check=True, env=env)
    names = lambda flag: {l.split()[0] for l in subprocess.run(["nm", "-P", flag, *objs], capture_output=True, text=True, check=True).stdout.split("\n") if len(l.split()) > 1}
    missing = names("-u") - names("--defined-only") - {"memset", "memcpy", "memmove", "_GLOBAL_OFFSET_TABLE_"}
    open(at("stubs.c"), "w").write("void abort(void);\n" + "".join("void %s(void) { abort(); }\n" % n for n in sorted(missing) if not n.startswith("__")))
    so = at("lib.so")
    subprocess.run(cc + ["-shared", "-o", so, *objs, at("stubs.c")], check=True, env=env)
    lib = ctypes.CDLL(so); shutil.rmtree(d)
    (ctypes.c_uint8 * 0x100000).in_dll(lib, "rom")[:] = ROM
    return lib

class LoggingMachine(M7Machine):
    """notes PPU and DMA register writes, and frames waited for. $211B/C are the multiplier of sines and distances, not a picture"""
    def __init__(self):
        super().__init__(); self.events, self.apu[3] = [], 0
        self.stubs[0x808178] = lambda m: m.events.append(0x80000000)
    def wr(self, a, v):
        o = a & 0xFFFF
        if a >> 16 & 0x7F < 0x40 and (0x2100 <= o < 0x2140 and o not in (0x211B, 0x211C) or 0x4300 <= o < 0x4400): self.events.append(o << 8 | v)
        else: super().wr(a, v)

class Pair:
    def __init__(self, lib, r):
        self.lib, self.r, self.m, self.n = lib, r, LoggingMachine(), 0
        self.cw = (ctypes.c_uint8 * 0x20000).in_dll(lib, "wram")
        self.count, self.log = ctypes.c_int.in_dll(lib, "event_count"), (ctypes.c_uint32 * (1 << 18)).in_dll(lib, "events")
    def put(self, a, v): self.m.wram[a:a + 2] = bytes((v & 255, v >> 8 & 255))
    def get(self, a): return self.m.wram[a] | self.m.wram[a + 1] << 8
    def noise(self, lo, hi): self.m.wram[lo:hi] = self.r.randbytes(hi - lo)
    def run(self, addr, fn, *args, res=None, result=None, **regs):
        self.cw[:] = before = bytes(self.m.wram); self.m.events.clear(); self.count.value = 0
        self.m.call(addr, **regs)
        f = getattr(self.lib, fn); f.restype = res; got = f(*args); self.n += 1
        rom, ours = bytes(self.m.wram), bytes(self.cw)
        if rom != ours:
            bad = [a for a in range(0x20000) if rom[a] != ours[a] and not any(lo <= a < hi for lo, hi in SKIP)]
            if bad: raise Difference("%06X: %d bytes, " % (addr, len(bad)) + ", ".join("$%05X was %02X game %02X ours %02X" % (a, before[a], rom[a], ours[a]) for a in bad[:6]))
        log = self.log[:self.count.value]
        if log != self.m.events:
            i = next((i for i, (p, q) in enumerate(zip(log, self.m.events)) if p != q), min(len(log), len(self.m.events)))
            raise Difference("%06X: register write %d of %d/%d: game %s ours %s" % (addr, i, len(self.m.events), len(log), *(["%X" % e for e in l[i:i + 3]] for l in (self.m.events, log))))
        if result and result(self.m) != got: raise Difference("%06X%s: result game %s ours %s" % (addr, args, result(self.m), got))
        return got

word = lambda a: ROM[(a >> 16 & 0x7F) << 15 | a & 0x7FFF] | ROM[(a >> 16 & 0x7F) << 15 | a + 1 & 0x7FFF] << 8
record = lambda cls, offset: word(0x810000 | word(0x81D3E9 + 2 * cls) + offset)
NEVER_PLACED = 0xD469                                                   # a bare rtl

# ---- placing objects from map markers: every class of the table, wherever the pool has room
def test_place(p):
    r = p.r; p.noise(0x200, 0x1900); p.put(0x26B, r.randrange(12)); p.put(0x204, r.choice([0x8000, 0x8001]))
    for cls in range(64):
        routine = record(cls, 0x14)
        if not 0xCF66 <= routine <= 0xD179 or routine == NEVER_PLACED: continue
        slot, cell, left = r.randrange(1, 7), r.randrange(0x1000), r.randrange(2)
        if r.randrange(4) == 0: cell = cell & 0xFC0 | r.choice([0, 62, 63])         # the map's edges
        for i in range(12): p.put(0x800 + 42 * i, r.choice([0, 0x8000]) | r.randrange(0x8000))
        p.put(0x800 + 42 * r.randrange(12), r.randrange(0x8000))                       # with a full pool the game hangs
        p.put(0xA00 + 32 * r.randrange(12), r.randrange(0x8000))                       # and writes to a stale address without a free critter
        p.put(0x480 + 2 * slot, cls); p.put(0x490 + 2 * slot, word(0x81D3E9 + 2 * cls))
        p.put(0x80, 0x8000 | left); p.put(0x82, cell); p.put(0x84, slot)
        p.run(0x810000 | routine, "object_place", cls, left, cell, slot, db=0x81)

# ---- lives and pictures
def test_lives_add(p):
    p.noise(0x200, 0x400); p.noise(0x5000, 0x5400)
    for n in range(100):
        p.m.wram[0x25A] = n // 10 << 4 | n % 10
        p.put(0x2F2, 0x280 + 7 * p.r.randrange(17)); p.noise(0x1A04, 0x1A08)
        p.run(0x80E8F4, "lives_add", db=p.r.choice([0x80, 0x81]))

def test_pictures(p):
    r = p.r; p.noise(0x200, 0x600); p.noise(0x5200, 0x5400)
    p.run(0x80EC60, "title_draw", db=0x7E)                                 # as left by $81EC63, the call before it
    p.m.wram[0x25B] = r.randrange(64); p.put(0x90, 0); p.run(0x80E3AB, "backdrop_load_picture", 0, db=0x80)
    p.put(0x90, 0x8000); p.put(0x92, 0x89); p.run(0x80E3AB, "backdrop_load_picture", 0x898000, db=0x80)

# ---- the torn-off hook
class LoosePose(ctypes.Structure): _fields_ = [("x", ctypes.c_int16), ("y", ctypes.c_int16), ("angle", ctypes.c_uint16), ("frame", ctypes.c_uint16)]
def test_loose_hook(p):
    r = p.r; p.noise(0x500, 0x640)
    x, y = r.randrange(-20, 532), r.randrange(-40, 560)                     # the hook, its eye 4 pixels off, the first node of the line
    p.put(0x500, x); p.put(0x502, y); p.put(0x510, x + r.randrange(-4, 5)); p.put(0x512, y + r.randrange(-4, 5))
    far = r.choice([3, 40, 255])                                            # further off the angle comes from beyond its table
    p.put(0x520, x + r.randrange(-far, far + 1)); p.put(0x522, y + r.randrange(-far, far + 1))
    if r.randrange(2): p.run(0x80C6DD, "loose_hook_fling", db=0x80)
    else: p.run(0x80C6FE, "loose_hook_tear", db=0x80)
    for _ in range(120):
        p.put(0x202, r.randrange(0x10000) & ~0x200 | (0x200 if r.randrange(8) == 0 else 0))
        pose = LoosePose()
        shown = p.run(0x80C76A, "loose_hook_update", ctypes.byref(pose), res=ctypes.c_bool, db=0x80)
        gone = p.get(LOOSE_ANGLE) == 0
        if shown == gone: raise Difference("loose_hook_update: shown %d" % shown)
        if gone: break
        game = [p.get(a) for a in (0x88, 0x8A, 0x8C, 0x8E)]; ours = [pose.x & 0xFFFF, pose.y & 0xFFFF, pose.angle, pose.frame]
        if game != ours: raise Difference("loose_hook_update: pose game %s ours %s" % (game, ours))
LOOSE_ANGLE = ROM[0x4767] | ROM[0x4768] << 8                            # the stz at $80C766

# ---- terrain
def test_row_solid(p):
    r = p.r
    p.m.wram[0x4000:0x5400] = bytes(r.choice([0, 0, 0x40, r.randrange(256)]) for _ in range(0x1400))
    for _ in range(200):
        x, y = r.randrange(0x1C0, 0x7E00), r.choice([0x4000 + r.randrange(0x8000), r.randrange(0x10000)])
        p.run(0x818924, "terrain_row_solid", x, y, x=x, y=y, res=ctypes.c_uint8, result=lambda m: m.a)

# ---- the ring of recordings: any chain of takes
def test_ring(p):
    r = p.r; p.noise(0xAFF0, 0xB800); p.noise(0x260, 0x270)
    takes = [2 * i for i in r.sample(range(0x400), r.randrange(1, 12))]
    p.put(0xAFFC, takes[0]); p.put(0xAFFE, takes[-1])
    for older, t in zip([0xFFFF, *takes], takes): p.put(0xB000 + t, older)
    if r.randrange(4) == 0: p.put(0xB000 + r.choice(takes), 0xFFFF)           # a chain that ends early
    while True:
        if p.run(0x82C4A1, "ring_drop_oldest", res=ctypes.c_bool, db=0x82, result=lambda m: bool(m.p & C)): break
    p.noise(0x260, 0x264); p.put(0x262, r.choice([0xFFFF, r.randrange(0x400) * 2]))
    p.run(0x82C51F, "take_cleared", db=0x82)

# ---- which slot's class is born as a child, in every field header. 11 callers of $81CC8A, by the class of the thrower:
CHILD_SLOTS = {3: [-1], 8: [1], 9: [1], 16: [1], 19: [1], 34: [1], 20: [-1], 48: [1], 50: [1, -1], 51: [1], 55: [1, 2], 57: [1], 59: [1]}
def prove_birth_slots():
    calls = [0x810000 | 0x8000 + i for i in range(0x7FFE) if ROM[0x8000 + i:0x8003 + i] in (b"\x20\x8A\xCC", b"\x4C\x8A\xCC")]
    want = [0x81A16A, 0x81A257, 0x81AAAB, 0x81B0FA, 0x81B9D3, 0x81BD35, 0x81BD97, 0x81BEF0, 0x81C2F1, 0x81C3C4, 0x81C7F1]
    if calls != want or b"\x22\x8A\xCC\x81" in ROM: raise Difference("other callers: %s" % ["%06X" % c for c in calls])
    children = 0
    for field in range(64):
        header = 0x810000 | word(0x81F218 + 2 * field)
        classes = [0] + [word(header + 5 + s) & 255 for s in range(1, 7)] + [2]
        for slot in range(1, 7):
            for offset in CHILD_SLOTS.get(classes[slot], ()):
                child = classes[slot + offset]; children += 1
                if not 0xCD0E <= record(child, 0x16) <= 0xCF9C or record(child, 0x16) == 0xCDF0:
                    raise Difference("field %d slot %d: class %d has a child of class %d, born by $%04X" % (field, slot, classes[slot], child, record(child, 0x16)))
    return children

TESTS = {k[5:]: v for k, v in list(globals().items()) if k.startswith("test_")}
def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("names", nargs="*"); ap.add_argument("--seeds", type=coverage.seeds, help="5 = 1 to 5, or 6-10")
    a = ap.parse_args(); lib, failed = build(), 0
    few = {"lives_add": 6, "pictures": 3, "row_solid": 60, "loose_hook": 150}
    for name in a.names or [*TESTS, "birth_slots"]:
        n = 0
        try:
            if name == "birth_slots": print("PASS birth_slots: %d throwers in 64 fields, none depends on $82" % prove_birth_slots()); continue
            for seed in a.seeds or coverage.seeds(few.get(name, 300)):
                p = Pair(lib, random.Random(seed))
                try: TESTS[name](p)
                finally: n += p.n
            print("PASS %s: %d comparisons" % (name, n), flush=True)
        except (Difference, RuntimeError) as e: failed = 1; print("FAIL %s after %d comparisons: %s" % (name, n, e), flush=True)
    sys.exit(failed)
if __name__ == "__main__": main()
