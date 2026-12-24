#!/usr/bin/env python3
"""Compare c/replay.c, c/sound.c and the recorder and sound requests of c/kernel.c with the ROM's own code on invented situations, for what functest.py cannot
capture (battery RAM, the staff roll, cleared fields, song loading). The ROM side runs in tools/rom_exec.py.

usage: tools/check_replay.py [--seeds 20] [name ...]      prints "PASS name: n comparisons" or the first difference

All of WRAM is compared after every call except the stacks ($1D00-$1FFF, which are the interpreter's too), the
direct-page scratch $0080-$009F and the sound driver's temporaries $190C-$191F; also battery RAM, results, and
every byte written to the sound ports, in order."""
import argparse, ctypes, os, random, shutil, subprocess, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from rom_exec import HERE, ROM, Machine, C, V
import coverage

GLUE = r'''
#include "%(here)s/c/game.h"
u8 wram[0x20000], rom[0x100000], sram[0x800];
u8 ports[4]; u8 port_log[1 << 20][2]; int port_count;
void hw_write8(u16 r, u8 v) { if (r >= 0x2140 && r < 0x2144) { ports[r & 3] = v; port_log[port_count][0] = r & 3; port_log[port_count++][1] = v; } }
void hw_write16(u16 r, u16 v) { hw_write8(r, v); hw_write8(r + 1, v >> 8); }
u8 hw_read8(u16 r) { return r >= 0x2140 && r < 0x2144 ? ports[r & 3] : 0; }
u16 random_next(void);
u16 random2_next(void) {                 /* same steps as random_next, on $023E */
    u16 keep = RAM16(0x023C); RAM16(0x023C) = RAM16(0x023E); u16 v = random_next();
    RAM16(0x023E) = RAM16(0x023C); RAM16(0x023C) = keep; return v; }

/* c/kernel.c plays recordings through mem8/mem16, which know no battery RAM */
static u8 mem8_or_sram(u32 a) { return a >> 16 == 0x70 ? sram[a & 0x7FF] : mem8(a); }
static u16 mem16_or_sram(u32 a) { return mem8_or_sram(a) | mem8_or_sram(a + 1) << 8; }
#define mem8 mem8_or_sram
#define mem16 mem16_or_sram
#include "%(here)s/c/kernel.c"
void sfx_send(void) { sound_flush(); }
'''
def build():
    d = os.path.join(HERE, "build", "check_replay", str(os.getpid())); os.makedirs(d, exist_ok=True)   # own folder: runs may overlap
    at = lambda f: os.path.join(d, f)
    open(at("glue.c"), "w").write(GLUE % {"here": HERE})
    env, so, objs = dict(os.environ, TMPDIR=d), at("%d.so" % os.getpid()), []
    for src in (at("glue.c"), *(os.path.join(HERE, "c", f) for f in ("replay.c", "sound.c", "terrain.c"))):
        objs.append(at(os.path.basename(src)[:-2] + ".o"))
        subprocess.run(["gcc", "-c", "-fPIC", "-g", "-O1", "-fno-strict-aliasing", "-fwrapv", "-w", "-o", objs[-1], src], check=True, env=env)
    names = lambda flag: set(subprocess.run(["nm", "-P", flag, *objs], capture_output=True, text=True, check=True).stdout.split("\n"))
    defined = {l.split()[0] for l in names("--defined-only") if len(l.split()) > 1}
    missing = {l.split()[0] for l in names("-u") if len(l.split()) > 1} - defined - {"memset", "memcpy", "memmove", "_GLOBAL_OFFSET_TABLE_"}
    open(at("stubs.c"), "w").write("void abort(void);\n" + "".join("void %s(void) { abort(); }\n" % n for n in sorted(missing) if not n.startswith("__")))
    subprocess.run(["gcc", "-shared", "-fPIC", "-w", "-o", so, *objs, at("stubs.c")], check=True, env=env)   # other areas: never called here
    lib = ctypes.CDLL(so); shutil.rmtree(d)
    return lib

# ---- whole screens: these wait for frames and call half the game, so everything else is replaced on both sides by
# stubs that note their name, and the notes, all register writes and all of WRAM have to be the same
CALLS = {0x8280C5: "movers_update", 0x80972F: "player_update", 0x819AA0: "object_pool_update", 0x81DA2E: "critters_update",
    0x80BEA2: "line_frame", 0x809036: "sprites_begin", 0x80A4E1: "player_draw", 0x81E72A: "objects_draw", 0x81E770: "critters_draw",
    0x828132: "movers_draw", 0x80B604: "line_draw", 0x809048: "sprites_end", 0x808A11: "screen_on", 0x80E65C: "water_line_set",
    0x808BC0: "pads_find_presses", 0x808A27: "screen_off_after_frame", 0x8083EC: "vram_queue_flush", 0x80B25B: "camera_update",
    0x8090AF: "player_init", 0x80B5ED: "line_draw_enable", 0x80C829: "line_init", 0x80BE73: "line_reset", 0x819A88: "object_pool_clear",
    0x81D998: "critters_reset", 0x80B1EB: "map_draw_screen", 0x80E97B: "countdown_init", 0x80E9FF: "hud_draw_time",
    0x808A81: "palette_upload", 0x808B34: "input_step", 0x808968: "sound_effect", 0x8087F6: "video_reset", 0x808907: "music_start_song",
    0x808A99: "vram_queue_reset", 0x808A42: "oam_clear", 0x808A63: "oam_upload", 0x80E3AB: "backdrop_load_picture",
    0x809022: "sprites_hide_all", 0x80ED8B: "vram_strings", 0x80E501: "hdma_init", 0x808178: "yield_frame"}
NEAR = 0x808A04                                 # calls the bank $80 routine at Y + 1
SCREEN_GLUE = r"""
#include "%(here)s/c/game.h"
u8 wram[0x20000], rom[0x100000], sram[0x800];
u32 events[1 << 20]; int event_count; u16 pads[2048]; int frames;
void hw_write8(u16 r, u8 v) { events[event_count++] = r << 8 | v; }
void hw_write16(u16 r, u16 v) { hw_write8(r, v); hw_write8(r + 1, v >> 8); }
u8 hw_read8(u16 r) { return 0; }
u16 random2_next(void) { return 0; }
void vram_queue_add(u32 src, u16 vram, u16 size) {
    u16 q = RAM16(0x02F2);
    if (q == 0x02F0) return;
    RAM16(q) = size; RAM16(q + 2) = vram; RAM16(q + 4) = src; RAM8(q + 6) = src >> 16; RAM16(q + 7) = 0; RAM16(0x02F2) = q + 7;
}
static void note(u32 address) {
    events[event_count++] = 0x80000000 | address;
    if (address == 0x808178) RAM16(0x0240) = RAM16(0x0244) = pads[frames++ & 2047];
}
"""
def build_screens():
    d = os.path.join(HERE, "build", "check_replay"); so = os.path.join(d, "s%d.so" % os.getpid())
    os.makedirs(d, exist_ok=True)
    src = os.path.join(d, "screens%d.c" % os.getpid())
    open(src, "w").write(SCREEN_GLUE % {"here": HERE} + "".join("void %s(void) { note(0x%X); }\n" % (n, a) for a, n in CALLS.items()))
    subprocess.run(["gcc", "-shared", "-fPIC", "-g", "-O1", "-fno-strict-aliasing", "-fwrapv", "-w", "-o", so, src,
                    *(os.path.join(HERE, "c", f) for f in ("replay.c", "sound.c"))], check=True, env=dict(os.environ, TMPDIR=d))
    lib = ctypes.CDLL(so); os.unlink(so); os.unlink(src)
    return lib

class ScreenMachine(Machine):
    def __init__(self, pads):
        super().__init__(); self.events, self.pads, self.frames = [], pads, 0
        for a in CALLS: self.stubs[a] = lambda m, a=a: m.note(a)
        self.stubs[NEAR] = lambda m: m.fill_row() if m.y == 0xB3D5 else m.note(0x800000 | m.y + 1)
    def fill_row(self):                         # $80B3D6 is part of what is compared: run it, on a stack of its own
        stack, sub = self.wram[0x1D00:0x2000], Machine()
        sub.wram = self.wram; sub.call(0x80B3D6)
        self.wram[0x1D00:0x2000] = stack
    def note(self, a):
        if a not in CALLS: raise RuntimeError("no stub for %06X" % a)
        self.events.append(0x80000000 | a)
        if a == 0x808178:
            v = self.pads[self.frames & 2047]; self.frames += 1
            self.wram[0x240:0x242] = self.wram[0x244:0x246] = bytes((v & 255, v >> 8))
    def wr(self, a, v):
        o = a & 0xFFFF
        if a >> 16 & 0x7F < 0x40 and 0x2100 <= o < 0x4400: self.events.append(o << 8 | v)
        else: super().wr(a, v)

def screen(lib, seen, rng, addr, fn, pads, setup):
    m = ScreenMachine(pads)
    m.wram[0x2F2:0x2F4] = b"\x80\x02"
    for i in range(0x200): m.wram[0x5200 + i] = rng.randrange(256)
    setup(m.wram)
    cw = (ctypes.c_uint8 * 0x20000).in_dll(lib, "wram"); cw[:] = bytes(m.wram)
    (ctypes.c_uint8 * 0x100000).in_dll(lib, "rom")[:] = ROM
    (ctypes.c_uint16 * 2048).in_dll(lib, "pads")[:] = pads
    count = ctypes.c_int.in_dll(lib, "event_count"); count.value = 0
    ctypes.c_int.in_dll(lib, "frames").value = 0
    m.call(addr, db=0x80, d=0)
    getattr(lib, fn)()
    ours = list((ctypes.c_uint32 * (1 << 20)).in_dll(lib, "events")[:count.value])
    if ours != m.events:
        i = next((i for i, (p, q) in enumerate(zip(ours, m.events)) if p != q), min(len(ours), len(m.events)))
        raise Difference("%s: event %d of %d/%d: game %s ours %s" % (fn, i, len(m.events), len(ours), *([("%X" % e) for e in l[max(i - 1, 0):i + 3]] for l in (m.events, ours))))
    bad = [a for a in range(0x20000) if cw[a] != m.wram[a] and not any(lo <= a < hi for lo, hi in SKIP)]
    if bad: raise Difference("%s: %d bytes, " % (fn, len(bad)) + ", ".join("$%05X game %02X ours %02X" % (a, m.wram[a], cw[a]) for a in bad[:6]))
    seen[0] += len(ours)

def check_screens(seeds):
    lib, seen, runs = build_screens(), [0], 0
    for seed in seeds:
        r = random.Random(seed)
        def put(w, a, v): w[a:a + 2] = bytes((v & 255, v >> 8 & 255))
        def camera(w):
            for a, top in ((0x404, 0x6000), (0x406, 0xA000), (0x214, 0x4000), (0x216, 0x4800)): put(w, a, r.randrange(top) & 0xFFC0)
            put(w, 0x210, r.randrange(256)); put(w, 0x212, r.randrange(288)); put(w, 0x204, r.choice([0x8000, 0x8000, 0x8300]))
            w[0x25B] = r.choice([0, 1, 2, 3, 4, 5, 39, 6, 63]); w[0x201] = r.randrange(256)
        for addr, fn in ((0x82C838, "field_intro"), (0x82CAA4, "tutorial_show"), (0x82DC3A, "game_over_screen"), (0x82D9BD, "logo_screen")):
            press = r.choice([None, 0, r.randrange(100), r.randrange(700)])       # frame of a button press
            pads = [r.randrange(0x10000) & ~0x9080 | (0x80 << r.choice([0, 5, 8]) if press is not None and i >= press else 0) for i in range(2048)]
            screen(lib, seen, r, addr, fn, pads, camera); runs += 1
    return runs, seen[0]

class TakeC(ctypes.Structure): _fields_ = [("at", ctypes.c_uint16), ("length", ctypes.c_uint16), ("what", ctypes.c_uint16)]
class Difference(Exception): pass
SKIP = [(0x80, 0xA0), (0x190C, 0x1920), (0x1D00, 0x2000)]

class Pair:
    """The ROM's machine and the C's memory, kept side by side."""
    def __init__(self, lib, rng):
        self.lib, self.rng, self.m, self.n = lib, rng, Machine(), 0
        self.cw, self.cs = (ctypes.c_uint8 * 0x20000).in_dll(lib, "wram"), (ctypes.c_uint8 * 0x800).in_dll(lib, "sram")
        (ctypes.c_uint8 * 0x100000).in_dll(lib, "rom")[:] = ROM
        self.log = ((ctypes.c_uint8 * 2) * (1 << 20)).in_dll(lib, "port_log")
        self.count, self.ports = ctypes.c_int.in_dll(lib, "port_count"), (ctypes.c_uint8 * 4).in_dll(lib, "ports")
        self.ports[:] = self.m.apu
        self.sync()
    def sync(self): self.cw[:] = bytes(self.m.wram); self.cs[:] = bytes(self.m.sram)
    def w16(self, a, v): self.m.wram[a:a + 2] = bytes((v & 255, v >> 8 & 255)); self.cw[a:a + 2] = [v & 255, v >> 8 & 255]
    def w8(self, a, v): self.m.wram[a] = self.cw[a] = v
    def s16(self, a, v): self.m.sram[a:a + 2] = bytes((v & 255, v >> 8 & 255)); self.cs[a:a + 2] = [v & 255, v >> 8 & 255]
    def r16(self, a): return self.m.wram[a] | self.m.wram[a + 1] << 8
    def poke_ports(self, v): self.m.apu[:] = v; self.ports[:] = v
    def run(self, addr, fn, *args, res=ctypes.c_uint16, result=None, **regs):
        m = self.m; m.apu_log.clear(); self.count.value = 0
        regs.setdefault("db", 0x80 if addr >> 16 == 0x80 else 0x82)
        m.call(addr, **regs)
        f = getattr(self.lib, fn); f.restype = res
        got = f(*args); self.n += 1
        mine = bytes(self.cw)
        if mine != bytes(m.wram):
            bad = [a for a in range(0x20000) if mine[a] != m.wram[a] and not any(lo <= a < hi for lo, hi in SKIP)]
            if bad: raise Difference("%s: %d bytes, " % (fn, len(bad)) + ", ".join("$%05X game %02X ours %02X" % (a, m.wram[a], mine[a]) for a in bad[:6]))
        if bytes(self.cs) != bytes(m.sram):
            bad = [a for a in range(0x800) if self.cs[a] != m.sram[a]]
            raise Difference("%s: SRAM " % fn + ", ".join("$%03X game %02X ours %02X" % (a, m.sram[a], self.cs[a]) for a in bad[:6]))
        ours = [tuple(self.log[i]) for i in range(self.count.value)]
        if ours != m.apu_log:
            i = next((i for i, (p, q) in enumerate(zip(ours, m.apu_log)) if p != q), min(len(ours), len(m.apu_log)))
            raise Difference("%s: port write %d of %d/%d: game %s ours %s" % (fn, i, len(m.apu_log), len(ours), m.apu_log[i:i + 4], ours[i:i + 4]))
        if result and result(m) != got: raise Difference("%s: result game %s ours %s" % (fn, result(m), got))
        return got

carry = lambda m: m.p & C
no_carry = lambda m: 1 - (m.p & C)
D16 = lambda m, a: m.wram[a] | m.wram[a + 1] << 8

def play_take(p, frames, run_max):
    """One attempt: header, random buttons, end."""
    r = p.rng
    p.w8(0x25B, r.randrange(64)); p.w16(0x204, 0x8000 | r.randrange(2)); p.w16(0x202, 0)
    p.run(0x82C5BC, "take_begin_recording", res=None)
    while frames > 0:
        pad = r.randrange(0x10000)
        for _ in range(r.randrange(1, run_max)):
            p.w16(0x240, pad); p.w16(0x242, r.randrange(0x10000)); frames -= 1
            p.run(0x808B34, "input_step", res=None)
    p.run(0x808BE7, "recording_close", res=None)
    if r.randrange(2): p.run(0x82C51F, "take_cleared", res=None)
    else: p.run(0x82C53D, "take_missed", res=None)

def find_in_ring(p, k):
    t = TakeC(); ok = p.run(0x82C366, "take_find", k, ctypes.byref(t), res=ctypes.c_bool, a=k, result=lambda m: bool(no_carry(m)))
    if t.what != D16(p.m, 0x84) or ok and (t.at, t.length) != (D16(p.m, 0x80), D16(p.m, 0x82)): raise Difference("take_find: %04X %04X %04X" % (t.at, t.length, t.what))
    return t if ok else None

def test_ring(p):
    r = p.rng
    p.run(0x82C3BD, "ring_reset", res=None)
    for _ in range(r.choice([3, 12])):
        if r.randrange(3) == 0: p.w16(0x262, 0); p.run(0x82C57A, "take_mark_new_game", res=None)
        play_take(p, r.choice([5, 60, 300]), r.choice([2, 3, 40]))
        p.run(0x82C155, "ring_is_valid", res=ctypes.c_bool, result=lambda m: bool(no_carry(m)))
        p.run(0x82C334, "take_count", res=None)
        for k in range(min(p.r16(0x274) + 2, 6)): find_in_ring(p, k)
    keep = bytes(p.m.wram)                      # interrupted in the middle of a take, as by the reset button
    p.run(0x82C5BC, "take_begin_recording", res=None)
    for i in range(r.randrange(4)): p.w16(0x240, r.randrange(0x10000)); p.run(0x808B34, "input_step", res=None)
    valid = lambda: p.run(0x82C155, "ring_is_valid", res=ctypes.c_bool, result=lambda m: bool(no_carry(m)))
    valid()
    middle = bytes(p.m.wram); link = p.r16(0xAFFC) + 2 & 0x7FF               # the link to a newer take, with RECORDING in bit 15
    for v in (0xFFFF, p.r16(0xB000 + link) ^ 1, 0x8800 | r.randrange(0x400) * 2, 0x8000 | p.r16(0xAFFE), p.r16(0xB000 + link) & 0x7FFF):
        p.w16(0xB000 + link, v); valid()
    p.m.wram[:] = middle; p.sync()
    p.run(0x82C3D6, "ring_close_open_take", res=None)
    p.m.wram[:] = keep; p.sync()
    for _ in range(5):                          # damage
        p.w16(0xB000 + r.choice([p.r16(0xAFFC), r.randrange(0, 0x800, 2)]), r.randrange(0x10000))
        valid()

def test_long_take(p):
    """An attempt too long for the ring"""
    p.run(0x82C3BD, "ring_reset", res=None)
    for _ in range(2): play_take(p, 700, 2)
    play_take(p, 1300, 2)
    p.run(0x82C334, "take_count", res=None)

def find_in_sram(p, k):
    t = TakeC(); ok = p.run(0x82C73E, "sram_find", k, ctypes.byref(t), res=ctypes.c_bool, a=k, result=lambda m: bool(no_carry(m)))
    if ok and (t.at, t.length, t.what) != tuple(D16(p.m, a) for a in (0x80, 0x82, 0x84)): raise Difference("sram_find")
    return t if ok else None

def test_sram(p):
    r = p.rng
    opened = lambda: p.run(0x82C1E5, "sram_open", res=ctypes.c_bool, result=lambda m: bool(no_carry(m)))
    count = lambda: p.run(0x82C310, "sram_count", res=None)
    if r.randrange(2): p.m.sram[:] = bytes(r.randrange(256) for _ in range(0x800)); p.sync()
    opened(); count()
    p.run(0x82C3BD, "ring_reset", res=None)
    for _ in range(4): play_take(p, r.choice([30, 200]), r.choice([2, 5, 40]))
    p.run(0x82C5BC, "take_begin_recording", res=None)                          # one still going, saved from the pause menu
    for _ in range(20): p.w16(0x240, r.randrange(0x10000)); p.run(0x808B34, "input_step", res=None)
    for _ in range(25):
        what = r.randrange(8)
        if what < 5:
            t = find_in_ring(p, r.randrange(5))
            if not t: continue
            for i in range(8): p.w8(0x5700 + i, r.randrange(128))
            start, length = t.at + 4 & 0x7FF, t.length - 4 + 1 & 0xFFFE
            save = lambda x: p.run(0x82C5FE, "sram_save", x, length, res=ctypes.c_int, x=x, y=length,
                                   result=lambda m: 0 if m.p & C else 2 if m.p & V else 1)
            save(0xFFFF); save(start)
        elif what == 5 and r.randrange(3) == 0:                                  # a size that cannot be: the recordings behind it stay where they are
            newest = find_in_sram(p, 0)
            if not newest: continue
            whole = bytes(p.m.sram); p.s16(newest.at + 2, r.choice([0, 0x8001, 0xFFF0]))
            p.run(0x82C6DB, "sram_delete", 1, res=ctypes.c_bool, a=1, result=lambda m: bool(no_carry(m)))
            p.m.sram[:] = whole; p.sync()
        elif what == 5: p.run(0x82C6DB, "sram_delete", *[k := r.randrange(4)], res=ctypes.c_bool, a=k, result=lambda m: bool(no_carry(m)))
        else:
            how = r.randrange(6)
            if how == 0: p.s16(r.randrange(0, 0x800, 2), r.randrange(0x10000))   # damage
            if how == 1: p.run(0x82C2BA, "sram_unlock", res=None)                # power cut while writing
            opened()
        count()
        for k in range(3): find_in_sram(p, k)
        p.w16(0x23E, r.randrange(0x10000))
        p.run(0x82AA9A, "attract_pick", result=lambda m: m.a)
        p.w16(0x202, 0); p.w16(0x204, 0x8300)                                    # play some of it
        for _ in range(r.choice([3, 40])): p.run(0x808B34, "input_step", res=None)
        count()

def test_camera(p):
    r = p.rng
    for a, top in ((0x404, 0x6000), (0x406, 0xA000), (0x214, 0x4000), (0x216, 0x4800)): p.w16(a, r.randrange(top))
    if r.randrange(2): p.w16(0x214, p.r16(0x214) & 0xFFC0); p.w16(0x216, p.r16(0x216) & 0xFFC0)
    p.w8(0x25B, r.randrange(64)); p.w16(0x2F2, 0x280)
    p.run(0x82C7E3, "field_title_show", res=None); p.run(0x82C7D1, "field_title_hide", res=None)
    p.w16(0x2F2, 0x2F0); p.run(0x82C7D1, "field_title_hide", res=None)
    p.run(0x82C83D, "camera_pan_begin", res=None, until=0x82C891)
    for _ in range(520):
        p.run(0x82C9E5, "camera_pan_step", res=None)
        if r.randrange(20) == 0: p.run(0x82CA7E, "camera_to_scroll", res=None)

def test_demos(p):
    for i in range(7):
        p.m.wram[0x2000:0x6000] = bytes(0x4000); p.sync()
        demo = ROM[0x14D97 + 4 * i] | ROM[0x14D98 + 4 * i] << 8
        p.w16(0x494, p.rng.randrange(0x10000)); p.w8(0x804, 0)
        p.m.wram[0x1EF0:0x1EF2] = bytes(2)
        m = p.m; m.a = 0
        p.run(0x82CB38, "demo_build_map", demo, res=ctypes.c_uint16, x=demo, until=0x82CC35)
        for _ in range(400): p.run(0x82CD66, "demo_pad", res=None)

def test_staff_roll(p):
    r = p.rng
    for i in range(0x200): p.w8(0x5200 + i, r.randrange(256) & (0x7F if i & 1 else 255))
    p.run(0x82CFE0, "staff_roll_begin", res=None)
    top = r.randrange(0, 0xD78, 40) if p.short else 0
    p.w16(0x270, top)
    for _ in range(130 if p.short else 7000):
        p.w16(0x2F2, 0x280); p.w16(0x27C, r.choice([0, 0x100])); p.w16(0x27E, 0x200)
        p.run(0x82D02B, "staff_roll_frame", res=None)

def test_fade_and_game_over(p):
    r = p.rng
    for i in range(0x200): p.w8(0x5200 + i, r.randrange(256))
    for i in range(16): p.run(0x82CF98, "palette_fade_row", i, res=None, a=i, db=0x82)
    p.w16(0x250, 0)
    for _ in range(60): p.w16(0x2F2, 0x280); p.run(0x82DDAD, "game_over_background", res=None)
    for slot in range(0, 0xC0, 2): p.run(0x82D490, "glyph_slot_tile", slot, y=slot, result=lambda m: m.a)

def test_sound(p):
    r = p.rng
    p.run(0x9D8008, "sound_init", res=None)
    p.run(0x8088E5, "music_silence", res=None)
    songs = [r.randrange(1, 11) for _ in range(3)] if p.short else r.sample(range(1, 11), 10) + [r.randrange(1, 11) for _ in range(4)]     # every song there is
    for s in songs:
        p.poke_ports([0, 0, 0, 0])
        p.run(0x808907, "music_start_song", s, res=None, a=s)
        if r.randrange(3) == 0:                 # a new song without the effects first: keeps and moves samples
            s2 = r.randrange(1, 11)
            p.w16(0x1900, 2); p.w16(0x1902, s2); p.run(0x9D80DA, "sound_command", res=None)
        for _ in range(12):
            p.poke_ports([0, 0, 0, r.randrange(4)])
            for _ in range(r.randrange(4)):
                k = r.choice([r.randrange(0x1C), 8, 0x1B]); p.run(0x808968, "sound_effect", k, res=None, a=k)
            p.poke_ports([0, 0, 0, 0])
            p.run(0x808140, "sfx_send", res=None, until=0x808165)
        k = r.randrange(1, 11)
        p.w16(0x1900, 4); p.w16(0x1902, k); p.run(0x9D80DA, "sound_command", res=None)

TESTS = {k[5:]: v for k, v in list(globals().items()) if k.startswith("test_")}
def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("names", nargs="*"); ap.add_argument("--seeds", type=coverage.seeds, default="6", help="6 = 1 to 6, or 7-12")
    ap.add_argument("--full", action="store_true", help="the whole staff roll and more songs (minutes)")
    a = ap.parse_args()
    lib, failed = build(), 0
    for name in a.names or [*TESTS, "screens"]:
        if name == "screens":
            try: print("PASS screens: %d screens, %d calls and register writes, %d seeds" % (*check_screens(a.seeds), len(a.seeds)))
            except (Difference, RuntimeError) as e: failed += 1; print("FAIL screens:", e)
            continue
        total, error = 0, None
        for seed in a.seeds:
            p = Pair(lib, random.Random(seed)); p.short = not a.full
            try: TESTS[name](p)
            except (Difference, RuntimeError) as e: error = "seed %d, after %d good: %s" % (seed, p.n, e); break
            finally: total += p.n
        failed += bool(error)
        print("FAIL %s: %s" % (name, error) if error else "PASS %s: %d comparisons, %d seeds" % (name, total, len(a.seeds)), flush=True)
    sys.exit(bool(failed))

if __name__ == "__main__":
    main()
