#!/usr/bin/env python3
"""Compare c/movers.c and c/replaymenu.c with the ROM's own code (tools/rom_exec.py) on invented situations: every mover
class, including those no field uses, with the girl and the line in random places on it; and the menu routines that
wait for frames, with random keys.

usage: tools/check_movers.py [--seeds 5] [--frames 40] [class number | menu ...]      prints "PASS name: n comparisons"

All of WRAM is compared after every call, except the stack ($1D00-$1FFF) and the scratch at $80-$AB and $C0-$DF. In the menu it
is compared at every frame."""
import argparse, ctypes, os, random, shutil, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from rom_exec import HERE, ROM, Machine
import coverage

GLUE = r"""
#include "%s/c/game.h"
u8 wram[0x20000], rom[0x100000]; void (*on_yield)(void);
void hw_write8(u16 r, u8 v) {} void hw_write16(u16 r, u16 v) {} u8 hw_read8(u16 r) { return 0; }
void yield_frame(void) { on_yield(); }
void command_replay(void) {} void command_save(void) {} void command_rename(void) {} void command_delete(void) {}
void abort(void);
static void put_piece(u16 piece, bool from_end, s16 x, s16 y) {
    const u16 *p = &RAM16(0x8000 + piece);
    u16 sx = x + p[0], sy = y + p[1];
    if (RAM16(0x027C) >= RAM16(0x027E) || (sy >= 0xE0 && sy < 0xFFE0) || (sx >= 0x100 && sx < 0xFFE0)) return;
    u16 at = from_end ? RAM16(0x027E) -= 4 : (RAM16(0x027C) += 4) - 4;
    RAM8(0x1BE0 + at) = sx; RAM8(0x1BE1 + at) = sy; RAM16(0x1BE2 + at) = p[2] | 0x2000;
    int shift = at / 4 % 4 * 2;
    RAM8(0x1DE0 + at / 16) = (RAM8(0x1DE0 + at / 16) & ~(3 << shift)) | ((sx >> 15) | (p[2] & 0x2000 ? 2 : 0)) << shift;
}
void draw_pieces(u16 pieces, u16 count, s16 x, s16 y) {
    for (int n = count & 0x7FFF; n; n--, pieces += 6) put_piece(pieces, count & 0x8000, x, y);
}
void draw_piece(u16 piece, u16 count, s16 x, s16 y) { put_piece(piece, count & 0x8000, x, y); }
"""
SKIP = [(0x80, 0xAC), (0xC0, 0xE0), (0x1D00, 0x2000)]
class Difference(Exception): pass

def build():
    d = os.path.join(HERE, "build", "check_movers", str(os.getpid())); os.makedirs(d, exist_ok=True)
    at, env, objs = lambda f: os.path.join(d, f), dict(os.environ, TMPDIR=d), []
    open(at("glue.c"), "w").write(GLUE.replace("%s", HERE))
    cc = ["gcc", "-fPIC", "-g", "-O1", "-fno-strict-aliasing", "-fwrapv", "-w"]
    for n in ("glue", "movers", "pathmovers", "replaymenu", "terrain", "kernel"):
        objs.append(at(n + ".o")); src = at("glue.c") if n == "glue" else os.path.join(HERE, "c", n + ".c")
        subprocess.run(cc + (["-Dyield_frame=kernel_yield_frame"] if n == "kernel" else []) + ["-c", "-o", objs[-1], src], check=True, env=env)
    names = lambda flag: {l.split()[0] for l in subprocess.run(["nm", "-P", flag, *objs], capture_output=True, text=True, check=True).stdout.split("\n") if len(l.split()) > 1}
    missing = names("-u") - names("--defined-only") - {"memset", "memcpy", "memmove", "_GLOBAL_OFFSET_TABLE_"}
    open(at("stubs.c"), "w").write("void abort(void);\n" + "".join("void %s(void) { abort(); }\n" % n for n in sorted(missing) if not n.startswith("__")))
    so = at("%d.so" % os.getpid())
    subprocess.run(cc + ["-shared", "-o", so, *objs, at("stubs.c")], check=True, env=env)
    lib = ctypes.CDLL(so); shutil.rmtree(d)
    (ctypes.c_uint8 * 0x100000).in_dll(lib, "rom")[:] = ROM
    return lib

class M7Machine(Machine):
    """with the PPU's signed 16 x 8 multiplier"""
    m7 = (0, 0)
    def wr(self, a, v):
        o = a & 0xFFFF
        if a >> 16 & 0x7F < 0x40 and o == 0x211B: self.m7 = (self.m7[1], v)
        super().wr(a, v)
        if a >> 16 & 0x7F < 0x40 and o in (0x211B, 0x211C):
            n = self.m7[0] | self.m7[1] << 8; n -= (n & 0x8000) << 1
            f = self.hw.get(0x211C, 0); f -= (f & 0x80) << 1
            self.product = n * f & 0xFFFFFF
    product = 0
    def rd(self, a):
        o = a & 0xFFFF
        if a >> 16 & 0x7F < 0x40 and 0x2134 <= o < 0x2137: return self.product >> 8 * (o - 0x2134) & 255
        return super().rd(a)

def differences(rom_ram, c_ram):
    return [a for a in range(0x20000) if rom_ram[a] != c_ram[a] and not any(lo <= a < hi for lo, hi in SKIP)] if rom_ram != c_ram else []

class Pair:
    def __init__(self, lib):
        self.lib, self.m, self.n = lib, M7Machine(), 0
        self.cw = (ctypes.c_uint8 * 0x20000).in_dll(lib, "wram")
    def put(self, a, v): self.m.wram[a:a + 2] = bytes((v & 255, v >> 8 & 255))
    def get(self, a): return self.m.wram[a] | self.m.wram[a + 1] << 8
    def run(self, addr, fn, *args, **regs):
        self.cw[:] = bytes(self.m.wram)
        before = bytes(self.m.wram)
        self.m.call(addr, db=0x82, **regs); getattr(self.lib, fn)(*args); self.n += 1
        bad = differences(bytes(self.m.wram), bytes(self.cw))
        if bad: raise Difference("%s: %d bytes, " % (fn, len(bad)) + ", ".join("$%05X was %02X game %02X ours %02X" % (a, before[a], self.m.wram[a], self.cw[a]) for a in bad[:6]))

# ---- movers
ROWS = {16, 17, 24, 25, 28, 29, 30, 31}
def situation(p, r, cls, slot):
    """a map with markers of one class; returns the cells near which things happen"""
    m = p.m; m.wram[:] = bytes(0x20000)
    p.put(0x660 + slot * 2, cls)
    for s in range(1, 8):                                         # the loader gives every slot a descriptor
        c = cls if s == slot else 0
        p.put(0x670 + s * 2, ROM[0x1275B + c * 2] | ROM[0x1275C + c * 2] << 8)
    for i in range(0x4100, 0x5100): m.wram[i] = 0
    spots, h, marker = [], r.randrange(8, 20), slot
    for k in range(1 if cls in (25, 40) else r.randrange(1, 3 if cls in ROWS else 4)):        # one exit only: a second one hangs the game. One breakable bridge, as in field $24: loose planks need more room than the pool gave, and overwrite the next bridge
        col, row = 4 + k * 20 + r.randrange(3) * 2, r.randrange(4, 60 - h)
        cell = row * 64 + col
        if cls in ROWS:
            n = r.randrange(6, 13 if cls > 23 else 16)      # more planks would not fit into the pool: the game hangs
            for i in range(n): m.wram[0x4100 + cell + i] = marker
            for i in range(n): p.put(0x2000 + (cell + i) * 2, r.randrange(0x10000))
        elif cls not in PLAIN:
            for i in range(h): m.wram[0x4100 + cell + i * 64] = marker
            if cls not in COUNTERWEIGHTS and r.randrange(2):
                side = r.randrange(1, h - 1) if cls != 12 else h - 1
                m.wram[0x4100 + cell + side * 64 + 1] = marker
            if cls == 12 and r.randrange(2): m.wram[0x4100 + cell + (h - 1) * 64 - 1] = marker
        spots.append(cell)
    for s in range(8):                                            # sprite frame lists: 32 frames of 0-3 pieces
        frames = 0x9000 + s * 0x100
        p.put(0x8010 + s * 2, frames - 0x8000)                   # pointers are offsets from $7E8000
        for f in range(32): p.put(frames + f * 8, 0x2000 + r.randrange(0x200) * 6); p.put(frames + f * 8 + 2, r.randrange(4) | r.choice([0, 0x8000]))
    for i in range(0x200): p.put(0xA000 + i * 6, r.randrange(-32, 32)); p.put(0xA002 + i * 6, r.randrange(-32, 32)); p.put(0xA004 + i * 6, r.randrange(0x10000))
    for i in range(16): p.put(0x52E2 + i * 2, r.randrange(0x8000))
    p.put(0x2F2, 0x280)
    return spots, h
PLAIN = {0, 5, 6, 7, 34, 41, 42, 43}
COUNTERWEIGHTS = {10, 11, 32, 33, 40, 52, 53, 56, 57}               # no second marker: the game would take it for another shaft

def place_people(p, r, spots, h, slot, cls):
    cell = r.choice(spots); x, y = (cell & 63) * 8, (cell >> 6) * 8
    span = 16 if cls in ROWS else 4
    g = r.randrange(4)
    p.put(0x400, r.choice([0x8000, 0x8002, 0x8002, 0x8802, 0x9000]) | r.choice([slot, slot, slot + 1 & 7, 0]) << 8)
    px, py = x + r.randrange(-8, span * 8 + 8), y - r.randrange(12, 18) if cls in ROWS else y + r.randrange(-16, h * 8 + 8)
    if cls == 12 and r.randrange(4): px, py = x + r.choice([-8, 24]), y + (h - 1) * 8 - r.randrange(8)
    px, py = max(px, 0), max(py, 0)
    p.put(0x404, px * 64); p.put(0x406, py * 64 + 0x4000); p.put(0x40C, px); p.put(0x40E, py); p.put(0x402, 0)
    p.put(0x40A, r.randrange(-300, 300)); p.put(0x430, r.choice([0, 0, r.randrange(400)]))
    n = r.randrange(1, 5)
    p.put(0x600, n * 16); p.put(0x608, r.choice([0, 0xC000, 0xC000, 0xC001, 0xA000]))
    p.put(0x602, r.randrange(20, 200)); p.put(0x604, 0x8000 | max(p.get(0x602) - r.randrange(-4, 50), 0))
    if not p.get(0x60C) & 0x8000 or r.randrange(4) == 0: p.put(0x60C, 0)
    for i in range(n + 2):
        a = 0x500 + i * 16; nx, ny = max(x + r.randrange(0, span * 8), 0), max(y + r.randrange(-4, 12), 0)
        owner = r.choice([slot, slot, 0, slot + 1 & 7]) << 8
        for o, v in ((0, nx), (2, ny), (8, owner | (0x8000 if i else 0) | r.choice([0, 0x80]) | r.randrange(256) & (~0x80 if i else 0xFF)), (12, nx + r.randrange(-1, 2) & 0xFFFF), (14, ny + r.randrange(-1, 2) & 0xFFFF)): p.put(a + o, v)
    for i in range(12):                                           # objects: some stand on the thing
        a = 0x800 + i * 0x2A
        p.put(a, r.choice([0, 0x8002, 0x8000])); p.put(a + 12, x + r.randrange(-4, span * 8 + 4) & 0xFFFF); p.put(a + 14, y - r.randrange(30) & 0xFFFF)
        p.put(a + 0x1A, 0x8000 + r.randrange(0x7000))
    p.put(0x210, r.randrange(256)); p.put(0x212, r.randrange(288))

def hook_on_bridge(p, r, slot):
    """the hook in a plank and the line taut, or flying past the loose planks of a broken bridge"""
    bridges = [a for a in (p.get(0x708 + (slot - 1) * 32 + i * 2) for i in range(12)) if a]
    if not bridges: return
    b = r.choice(bridges); cell, planks, contact = p.get(b), p.m.wram[b + 2], p.get(b + 4)
    k = r.randrange(planks); x, y = (cell & 63) * 8 + k * 16 + r.randrange(16), (cell >> 6 & 63) * 8 + r.randrange(-20, 24)
    rest = r.randrange(20, 120); p.put(0x602, rest + r.randrange(-4, 60)); p.put(0x604, 0x8000 | rest)
    p.put(0x508, slot << 8 | r.randrange(64) * 4)
    if contact & 0x8000 and not contact & 0xFF:                       # broken
        at = b + 6 + k * 8
        if r.randrange(2): p.put(0x608, 0xC000); p.put(0x60C, 0x8000 | at); return
        p.put(0x608, 0xA000); p.put(0x60C, 0); x, y = (p.get(at) >> 3) + r.randrange(-2, 18), (p.get(at + 2) >> 3) + r.randrange(-2, 18)
    else: p.put(0x608, 0xC000); p.put(0x60C, 0)
    p.put(0x500, max(x, 0)); p.put(0x502, max(y, 0))

def mover(p, r, cls, frames):
    slot = r.randrange(1, 7)
    spots, h = situation(p, r, cls, slot)
    p.run(0x828037, "movers_init")
    if cls not in PLAIN:
        for cell in range(0x1000):
            if p.m.wram[0x4100 + cell] == slot: p.run(0x828593, "movers_register", slot, cell, x=p.get(0x670 + slot * 2), y=cell)
    p.run(0x828097, "movers_place")
    for f in range(frames):
        p.put(0x250, f)
        if f % 8 == 0 or r.randrange(6) == 0: place_people(p, r, spots, h, slot, cls)
        p.put(0x2F2, 0x280)
        if cls in (24, 25) and r.randrange(5) == 0: hook_on_bridge(p, r, slot)
        if cls == 40: p.put(0x202, 2 if f == frames - 2 else 0)
        if cls == 40 and f == frames - 2: p.put(0x4C2, 0)                # the map had no door 0
        p.run(0x8280C5, "movers_update")
        p.put(0x1A06, r.choice([0, 0, 0, 0x8001]))
        with coverage.off(): p.m.call(0x809036, db=0x80)
        p.run(0x828132, "movers_draw")

# ---- classes 35 and 36: columns that grow along a path (docs/movers.md)
def path_map(p, r, slot):
    """floor and ceiling, one or two sources (2 x 2 markers) and from each a path of corner markers that may branch"""
    m = p.m; m.wram[:] = bytes(0x20000)
    for s in range(1, 8): c = {slot: 35, slot + 1: 36}.get(s, 0); p.put(0x660 + s * 2, c); p.put(0x670 + s * 2, word(0x82A75B + c * 2))
    at = lambda x, y: 0x4100 + y * 64 + x
    for x in range(64):
        for y in (0, 1, 62, 63): m.wram[at(x, y)] = 0x40
    for _ in range(r.randrange(5)):                                    # blocks in the way
        x, y = r.randrange(50), r.randrange(6, 58)
        for i in range(r.randrange(2, 12)): m.wram[at(x + i, y)] = 0x40 | r.randrange(8)
    for _ in range(r.randrange(1, 3)):
        x, y = r.randrange(4, 58), r.randrange(8, 54)
        for i in (0, 1): m.wram[at(x + i, y)] = m.wram[at(x + i, y + 1)] = slot
        ends = [(x, y)]
        for _ in range(r.randrange(1, 12)):
            x, y = r.choice(ends[-3:]); d = r.randrange(4); n = r.randrange(3, 16) if r.randrange(3) else 8      # equal distances make branches
            x, y = x + (0, n, 0, -n)[d], y + (-n, 0, n, 0)[d]
            if not (2 < x < 61 and 3 < y < 59) or m.wram[at(x, y)] or m.wram[at(x, y + 1)]: continue
            m.wram[at(x, y)] = slot; ends.append((x, y))
            if len(ends) == 2 or r.randrange(5): m.wram[at(x, y + 1)] = r.choice([1, 2, 1, 2, 1, 2, 3])
    for i in range(16): p.put(0x5800 + i * 2, r.randrange(0x10000))
    p.put(0x2F2, 0x280); p.put(0x210, r.randrange(256)); p.put(0x212, r.randrange(288))

HANGS = [0]
def paths(p, r, frames):
    slot = r.randrange(1, 7); path_map(p, r, slot)
    try:
        p.run(0x828037, "movers_init")
        for cell in range(0x1000):
            if p.m.wram[0x4100 + cell] == slot: p.run(0x828593, "movers_register", slot, cell, x=p.get(0x670 + slot * 2), y=cell, limit=600000)
        p.run(0x828097, "movers_place")
        for f in range(frames): p.put(0x2F2, 0x280); p.run(0x8280C5, "movers_update", limit=20000)
    except RuntimeError: HANGS[0] += 1                                 # the original hangs on this map (its checks for mistakes in it)

# ---- menu
word = lambda a: ROM[(a >> 16 & 0x7F) << 15 | a & 0x7FFF] | ROM[(a >> 16 & 0x7F) << 15 | a + 1 & 0x7FFF] << 8
def menu(lib, r):
    """each routine from start to end, comparing WRAM at every frame"""
    def go(addr, call, **regs):
        m, frames, count = M7Machine(), [], [0]
        for i in range(0x5400, 0x5600): m.wram[i] = r.randrange(256)
        put = lambda a, v: m.wram.__setitem__(slice(a, a + 2), bytes((v & 255, v >> 8 & 255)))
        put(0x80, 0x3000); put(0x2F2, 0x280); put(0x278, r.randrange(1, 31)); put(0x560A, r.choice([0x8005, 4]))
        for i in range(8): put(0xE0 + i * 2, r.randrange(3000))
        rows, n = r.randrange(2, 6), r.randrange(1, 9)
        for a, v in zip(range(0xD0, 0xDE, 2), (0, 0, n, 0, 0x42, rows, r.choice([0, 0xFFFF]))): put(a, v)
        for a, v in regs.pop("ram", {}).items(): put(a, v)
        cw = (ctypes.c_uint8 * 0x20000).in_dll(lib, "wram"); cw[:] = bytes(m.wram)
        pads = []; held = 0
        for i in range(4000):
            if r.randrange(4) == 0: held = r.choice([0, 0, 0x400, 0x400, 0x800, 0x80 if i > 40 else 0, 0x8000 if i > 60 else 0])
            pads.append(held)
        menu_skip = lambda w: bytes(w[0x200:0x1D00]) + bytes(w[0x2000:0x6000])
        def rom_yield(mm):
            frames.append(menu_skip(mm.wram)); put(0x240, pads[len(frames)]); put(0x2F2, 0x280)
        m.stubs[0x808178] = rom_yield
        for c in (0x82BA76, 0x82BB1D, 0x82BC35, 0x82BD12): m.stubs[c] = lambda mm: None      # the commands
        def c_yield():
            i = count[0]; count[0] += 1
            now = menu_skip(cw)
            if i < len(frames) and now != frames[i] and not bad:
                k = next(k for k in range(len(now)) if now[k] != frames[i][k])
                a = k + 0x200 if k < 0x1B00 else k - 0x1B00 + 0x2000
                bad.append("frame %d of %d: $%05X game %02X ours %02X" % (i, len(frames), a, frames[i][k], now[k]))
            v = pads[count[0]]; cw[0x240:0x242] = [v & 255, v >> 8]; cw[0x2F2:0x2F4] = [0x80, 2]
            if count[0] > 3990: os._exit(3)
        bad = []
        cb = ctypes.CFUNCTYPE(None)(c_yield); ctypes.c_void_p.in_dll(lib, "on_yield").value = ctypes.cast(cb, ctypes.c_void_p).value
        m.call(addr, db=0x82, **regs)
        call()
        if bad or count[0] != len(frames): raise Difference("%06X: %s (frames: game %d ours %d)" % (addr, bad, len(frames), count[0]))
        if menu_skip(cw) != menu_skip(m.wram): raise Difference("%06X: differs at the end" % addr)
        return len(frames) + 1
    class Box(ctypes.Structure): _fields_ = [("rows", ctypes.c_uint8), ("columns", ctypes.c_uint8)]
    lib.box_open.argtypes = lib.box_close.argtypes = [ctypes.c_uint16, Box, ctypes.c_uint16]
    ROW = ctypes.CFUNCTYPE(None, ctypes.c_uint16, ctypes.c_uint16)
    n = 0
    rows, cols = r.randrange(3, 9), r.randrange(3, 17)
    at = r.randrange(0, 9 - rows) * 32 + r.randrange(0, 17 - cols) * 2
    regs = dict(a=at, x=rows | cols << 8, y=r.choice([0, 0x400, 0x1000]))
    n += go(0x82AF07, lambda: lib.box_open(at, Box(rows, cols), regs["y"]), **regs)
    n += go(0x82B03E, lambda: lib.box_close(at, Box(rows, cols), regs["y"]), **regs)
    n += go(0x82B113, lib.menu_scroll_in)
    n += go(0x82B167, lib.menu_scroll_out)
    n += go(0x82AD8F, lib.menu_frame)
    texts = [0xBD90, 0xBD9A, 0xBDA4, 0xBDAC, 0xBDC3, 0xBDCE, 0xBDDD, 0xBE37] + [word(0x82B580 + 2 * i) for i in range(5)] + [word(0x82B8AA + 2 * i) for i in range(8)]
    for t in texts:
        x = r.randrange(0x40) * 2; n += go(0x82B1A2, lambda: lib.text_print(x, t), x=x, y=t)
    v, x = r.choice([r.randrange(12), r.randrange(100), r.randrange(10000)]), r.randrange(0x40) * 2
    n += go(0x82B275, lambda: lib.text_number4(x, v), a=v, x=x)
    n += go(0x82B2C0, lambda: lib.text_number2(x, v & 255), a=v, x=x)
    lib.message_box.argtypes = [ctypes.c_uint16, ctypes.c_uint16, ctypes.c_void_p]
    clear = ctypes.cast(lib.menu_clear_next, ctypes.c_void_p)
    for entry, keys in ((0x82B303, 0xA080), (0x82B30B, 0xA081), (0x82B2FB, 0xB001)):
        n += go(entry, lambda: lib.message_box(0xBF93, keys, clear), y=0xBF93, ram={0x90: 0xAEF6})
    row = ROW(lambda index, at: lib.text_print(at, word(0x82B580 + 2 * (index % 5))) and None)
    n += go(0x82B3F8, lambda: lib.list_choose(row), ram={0x94: 0xB566, 0x560A: 0x8005, 0xD4: 5, 0xD0: 0, 0xD2: 0})
    n += go(0x82B53D, lib.main_page_draw, ram={0x5600: 0})
    n += go(0x82B5A7, lib.main_page_run, ram={0x5600: 0, 0x560C: 0})
    return n

def main():
    ap = argparse.ArgumentParser(); ap.add_argument("what", nargs="*"); ap.add_argument("--seeds", type=coverage.seeds, default="5", help="5 = 1 to 5, or 6-10"); ap.add_argument("--frames", type=int, default=40)
    a = ap.parse_args(); lib = build(); failed = 0
    used = sorted(set(range(60)) - {13, 18, 19, 20, 21, 22, 23, 26, 27, 37, 1, 2, 3, 4, 36})      # 36 is tested with 35
    for what in a.what or [str(c) for c in used] + ["menu"]:
        n = 0
        try:
            for seed in a.seeds:
                r = random.Random(seed * 1000 + (int(what) if what != "menu" else 99))
                if what == "menu": n += menu(lib, r)
                elif what == "35":
                    for k in range(6):
                        p = Pair(lib)
                        try: paths(p, random.Random(seed * 1000 + k), 60 * k + a.frames)
                        finally: n += p.n
                else:
                    p = Pair(lib)
                    try: mover(p, r, int(what), a.frames)
                    finally: n += p.n
            if what == "35": print("PASS classes 35+36: %d comparisons, %d maps, %d of them hang the original" % (n, 6 * len(a.seeds), HANGS[0]), flush=True); continue
            print("PASS %s: %d comparisons" % (what if what == "menu" else "class " + what, n), flush=True)
        except Difference as e: failed = 1; print("FAIL %s after %d comparisons (seed %d): %s" % (what, n, seed, e), flush=True)
    sys.exit(failed)
if __name__ == "__main__": main()
