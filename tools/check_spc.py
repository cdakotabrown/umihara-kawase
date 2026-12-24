#!/usr/bin/env python3
"""Compare c/spcdriver.c with the sound CPU's original program, which runs in LakeSnes's SPC700 core.

usage: tools/check_spc.py [name ...] [--seeds 24] [--coverage]     prints "PASS name: ..." or the first difference

The main CPU's side is c/sound.c for the real songs and effects, and a stand-in that uploads random sequences for the
commands they do not use. Every period of timer 0 the original runs one pass of its main loop and the C runs
spc_run(). Then these must be the same: every DSP register write, in order; the ports' answers; all 64 KiB of sound
RAM except its scratch (SCRATCH below), its stack ($0190-$01DF) and the jump it modifies ($087F). --coverage lists
the original's instructions that no test ran."""
import argparse, ctypes, multiprocessing, os, random, shutil, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import spc_dis

HERE = spc_dis.HERE
LAKE = os.path.join(HERE, "pc/lakesnes")
# loop counters and temporaries that the C has as locals: $02-$04 channel, $0B header, $0F-$10 layer, command byte,
# $15-$1C voices taken, $21-$28 pitch, sign, indexes, $44-$4E masks, pointers, key on/off; $F0-$FF hardware
SCRATCH = [(0x02, 0x05), (0x0B, 0x0D), (0x0F, 0x11), (0x15, 0x1D), (0x21, 0x29), (0x44, 0x4F), (0xF0, 0x100), (0x190, 0x1E0), (0x87F, 0x881)]

GLUE = r'''
#include "%(here)s/c/sound.h"
#include "%(here)s/c/spcdriver.h"
#include "%(lake)s/apu.c"                      /* only for its copy of the boot ROM */
Dsp *dsp_init(Apu *a) { return 0; } void dsp_free(Dsp *d) {} void dsp_reset(Dsp *d) {} void dsp_cycle(Dsp *d) {}
u8 dsp_read(Dsp *d, u8 r) { return 0; } void dsp_write(Dsp *d, u8 r, u8 v) {} void dsp_handleState(Dsp *d, StateHandler *s) {}

u8 wram[0x20000], rom[0x100000];
enum { LOG = 1 << 16, LOOP = 0x07AA };
typedef struct { u8 ram[0x10000], out[4], dsp[128]; u16 log[LOG]; int logged; u8 timer[2]; u8 period[2]; int starts; } Side;
Side game, ours;
u8 in[4];
static u8 dsp_address, control_reg, boot_visible = 1;
u8 executed[0x10000];
char failure[400];
int ticks, dsp_writes, phase; u32 rng;
static Spc *spc;

static void log_dsp(Side *s, u8 r, u8 v) { if (r < 0x80) s->dsp[r] = v; if (s->logged < LOG) s->log[s->logged++] = r << 8 | v; }
static u8 timer_take(Side *s, int i) { u8 v = s->timer[i]; s->timer[i] = 0; return v; }

u32 used;                                         /* cycles of the original */
static u8 orig_read(void *m, u16 a) {
    used++;
    if (a == 0xF2) return dsp_address;
    if (a == 0xF3) return game.dsp[dsp_address & 0x7F];
    if (a >= 0xF4 && a < 0xF8) return in[a - 0xF4];
    if (a == 0xFD || a == 0xFE) return timer_take(&game, a - 0xFD);
    return boot_visible && a >= 0xFFC0 ? bootRom[a - 0xFFC0] : game.ram[a];
}
static void orig_write(void *m, u16 a, u8 v) {
    used++;
    if (a == 0xF1) {
        for (int i = 0; i < 2; i++) if (v & 1 << i && !(control_reg & 1 << i)) game.timer[i] = 0;
        if ((v & 3) == 3) game.starts++;
        control_reg = v; boot_visible = v >> 7;
    }
    else if (a == 0xF2) dsp_address = v;
    else if (a == 0xF3) log_dsp(&game, dsp_address, v);
    else if (a >= 0xF4 && a < 0xF8) game.out[a - 0xF4] = v;
    else if (a == 0xFA || a == 0xFB) game.period[a - 0xFA] = v;
    if (a < 0xF0 || a >= 0x100) game.ram[a] = v;
}
static void orig_idle(void *m, bool waiting) { used++; }
static void orig_step(void) { if (!spc->resetWanted) executed[spc->pc] = 1; spc_runOpcode(spc); }

void spc_dsp_write(u8 r, u8 v) { log_dsp(&ours, r, v); }
u8 spc_dsp_read(u8 r) { return ours.dsp[r]; }
u8 spc_port_in(int i) { return in[i]; }
void spc_port_out(int i, u8 v) { ours.out[i] = v; }
void spc_timers_start(u8 a, u8 b) { ours.period[0] = a; ours.period[1] = b; ours.timer[0] = ours.timer[1] = 0; ours.starts++; }
u8 spc_timer_read(int i) { return timer_take(&ours, i); }

static void fail(const char *what, int a, int b, int c) {
    if (!failure[0]) snprintf(failure, sizeof failure, "tick %%d: %%s %%04X: game %%X ours %%X", ticks, what, a, b, c);
}
static const u16 skip[][2] = { %(skip)s };
static void compare(void) {
    int n = game.logged < ours.logged ? game.logged : ours.logged;
    if (memcmp(game.log, ours.log, n * 2) || game.logged != ours.logged) {
        int i = 0; while (i < n && game.log[i] == ours.log[i]) i++;
        fail("DSP write number", i, i < game.logged ? game.log[i] : -1, i < ours.logged ? ours.log[i] : -1);
    }
    if (n == LOG) fail("log full", 0, 0, 0);
    dsp_writes += n; game.logged = ours.logged = 0;
    for (int i = 0; i < 4; i++) if (game.out[i] != ours.out[i]) fail("port", i, game.out[i], ours.out[i]);
    if (memcmp(game.period, ours.period, 2) || game.starts != ours.starts) fail("timers", 0, game.period[0], ours.period[0]);
    int from = 0;
    for (int k = 0; k <= sizeof skip / sizeof *skip; k++) {
        int to = k < sizeof skip / sizeof *skip ? skip[k][0] : 0x10000;
        if (memcmp(&game.ram[from], &ours.ram[from], to - from))
            for (int a = from; a < to; a++) if (game.ram[a] != ours.ram[a]) { fail("sound RAM", a, game.ram[a], ours.ram[a]); break; }
        if (k < sizeof skip / sizeof *skip) from = skip[k][1];
    }
}
static void to_loop(int limit) { do orig_step(); while (spc->pc != LOOP && --limit); }

/* ---- the main CPU's side: both sound CPUs hear every write, and it waits for both */
static bool started;
void apu_wait(u8 port, u8 v) {
    for (long i = 0; game.out[port] != v; i++) { orig_step(); if (i > 3000000) { fail("no answer from the game's on port", port, game.out[port], v); return; } }
    for (int i = 0; ours.out[port] != v; i++) { spc_run(); if (i > 10) { fail("no answer from ours on port", port, game.out[port], ours.out[port]); return; } }
}
void hw_write8(u16 r, u8 v) {
    in[r & 3] = v;
    if (r != 0x2140) return;
    spc_poll_ports();
    if (started && !v) { to_loop(3000); to_loop(3000); }   /* a command taken back: the pass that answered ends, the next one sees it */
}
void hw_write16(u16 r, u16 v) { hw_write8(r, v); hw_write8(r + 1, v >> 8); }
u8 hw_read8(u16 r) { return ours.out[r & 3]; }

enum { KINDS = 40, PASSES = 1 << 18 };
u32 passes[PASSES][KINDS + 2]; int pass_count; bool timing;   /* what each pass did, what it took, what ours says */
int run_ticks(int n) {                            /* returns false after a difference */
    for (; n-- && !failure[0]; ticks++) {
        rng = rng * 1664525 + 1013904223;
        u8 late = rng >> 24 < 4 ? rng >> 16 & 15 : 1; /* sometimes the program was busy for longer */
        phase += late;
        game.timer[0] = ours.timer[0] = late;
        game.timer[1] = ours.timer[1] = phase >> 3; phase &= 7;
        used = 0;
        to_loop(2000000);
        if (spc->pc != LOOP) { fail("the game's program hangs at", spc->pc, 0, 0); break; }
        u32 before = spc_cycles;
        if (timing && pass_count < PASSES) {
            spc_work_log = passes[pass_count];
            passes[pass_count][KINDS] = used;
        }
        spc_run();
        if (spc_work_log) { passes[pass_count++][KINDS + 1] = spc_cycles - before; spc_work_log = 0; }
        compare();
    }
    return !failure[0];
}
void begin(u32 seed) {
    rng = seed;
    spc = spc_init(0, orig_read, orig_write, orig_idle); spc_reset(spc, true);
    spc_exact = true;
    spc_power_on(ours.ram);
    sound_init();
    started = true; to_loop(2000000); to_loop(3000);  /* start, then once past the ports */
    compare();
}
int send_command(u8 command, u8 param) {
    RAM8(0x1900) = command; RAM8(0x1902) = param;
    sound_command();
    if (game.out[0] || spc_busy()) fail("not ready after command", command, game.out[0], spc_busy());
    compare();
    return !failure[0];
}

/* What load() in c/sound.c does, with anything */
static u8 token;
static void packet(void) { hw_write8(0x2140, token); apu_wait(0, token); token++; }
static void block(const u8 *p, int n, int step) {
    for (; n > 0; n -= step, p += step) {
        for (int i = 0; i < step; i++) in[step == 3 ? 1 + i : 2 + i] = p[i];
        packet(); if (!token && step != 2) token = 1;
    }
}
int upload(u8 command, const u8 *seq, int n, const u16 *moves, int n_moves, const u8 *samples, int n_samples,
           const u8 *directory, int n_directory, const u8 *instruments, int n_instruments) {
    in[1] = 0; token = command; block(seq, n, 1);
    token = 0; in[1] = 0;
    for (int i = 0; i < n_moves; i++) { in[2] = moves[i]; in[3] = moves[i] >> 8; packet(); }
    if (n_samples) { in[1] = 0x22; in[2] = 0; in[3] = 0x48; packet(); block(samples, n_samples, 3); }
    else { in[1] = 0xFF; packet(); }
    if (n_samples) token = 0;
    block(directory, n_directory, 2);
    token = 0; block(instruments, n_instruments, 3);
    packet();
    for (int i = 0; i < 4; i++) hw_write8(0x2140 + i, 0);
    compare();
    return !failure[0];
}
'''

def build():
    d = os.path.join(HERE, "build", "check_spc", str(os.getpid())); os.makedirs(d, exist_ok=True)     # own folder: runs may overlap
    src, so = os.path.join(d, "glue.c"), os.path.join(d, "check.so")
    open(src, "w").write(GLUE % {"here": HERE, "lake": LAKE, "skip": ", ".join("{ %d, %d }" % s for s in SCRATCH)})
    subprocess.run(["gcc", "-shared", "-fPIC", "-O2", "-fno-strict-aliasing", "-fwrapv", "-w", "-I", LAKE, "-o", so, src,
                    os.path.join(HERE, "c/spcdriver.c"), os.path.join(HERE, "c/sound.c"), os.path.join(LAKE, "spc.c"),
                    os.path.join(LAKE, "statehandler.c")], check=True, env=dict(os.environ, TMPDIR=d))
    return d, so

class Difference(Exception): pass

class Sound:
    """Both sound CPUs, switched on and with the program loaded."""
    def __init__(self, so):
        self.lib = ctypes.CDLL(so)
        (ctypes.c_uint8 * 0x100000).in_dll(self.lib, "rom")[:] = open(os.path.join(HERE, "baserom/umihara.sfc"), "rb").read()
        self.ram = (ctypes.c_uint8 * 0x10000).in_dll(self.lib, "game")
    def drum_kit(self, kit):                        # the real one has no echo, and samples that only the real songs bring
        for side in "game", "ours":
            ram = (ctypes.c_uint8 * 0x10000).in_dll(self.lib, side); ram[0x1D20:0x1D20 + len(kit)] = kit
    def begin(self, seed): self.lib.begin(seed); self.ticks(3)
    def value(self, name): return ctypes.c_int.in_dll(self.lib, name).value
    def good(self, ok):
        if not ok: raise Difference((ctypes.c_char * 400).in_dll(self.lib, "failure").value.decode())
    def ticks(self, n): self.good(self.lib.run_ticks(n))
    def command(self, c, p): self.good(self.lib.send_command(c, p))
    def effects(self): self.command(3, 1)
    def song(self, n): self.command(2, n)
    def effect(self, n): self.command(1, n)
    def control(self, n): self.command(4, n)
    def busy(self): return self.ram[0x0D] or self.ram[0x0E]
    def upload(self, command, seq, moves, samples, directory, instruments):
        self.good(self.lib.upload(command, seq, len(seq), (ctypes.c_uint16 * len(moves))(*moves), len(moves), samples, len(samples),
                                  directory, len(directory), instruments, len(instruments)))

# ---- the tests: each a list of jobs, a job is a function of (Sound, random)
SECOND = 500
def job_song(n):
    def run(s, r):                                  # all of it and into the loop
        s.effects(); s.song(n); s.ticks(115 * SECOND if n < 9 else 5 * SECOND)
    return run
def job_effect(n):
    def run(s, r):
        s.effects(); s.effect(n)
        for _ in range(40):
            s.ticks(SECOND // 2)
            if not s.busy(): break
        s.effect(n); s.ticks(r.randrange(200)); s.effect(n); s.ticks(SECOND)              # cut off by itself
    return run
def job_control(n):
    def run(s, r):
        s.effects(); s.song(r.choice([1, 2, 4, 5, 6, 7, 8])); s.ticks(r.randrange(100, 3 * SECOND))
        s.control(n); s.ticks(r.randrange(1, 6 * SECOND))
        for _ in range(12):                         # any order, also before the last one is through
            s.control(r.randrange(1, 11)); s.ticks(r.choice([1, 20, 300, 2 * SECOND]))
            if r.randrange(3) == 0: s.effect(r.randrange(1, 27))
        s.control(3); s.ticks(6 * SECOND)
    return run
def job_mixed(s, r):
    """A game: songs with effects over them, paused, and song changes with the samples of the last one still there"""
    s.effects()
    for i in range(8):
        if i == 0 or r.randrange(2): s.control(r.choice([1, 2])); s.ticks(r.choice([10, 3 * SECOND])); s.effects()
        s.song(r.randrange(1, 11))
        for _ in range(12):
            s.ticks(r.choice([1, 15, 100, 400]))
            s.effect(r.randrange(1, 27))
            if r.randrange(5) == 0: s.control(4); s.ticks(r.choice([5, 300])); s.effect(0x18); s.ticks(100); s.control(5)

NOTE_MAX = 0x47
def random_track(r, w, origin, loops=True, ids=range(1, 11), kit=range(11), layer="song"):
    """Bytes for one track at `origin`, with every kind of command. `w` holds addresses of subroutines."""
    b8 = lambda: r.randrange(256)
    out = bytearray()
    phrases = False
    def note():
        length = r.choice([1, 2, 3, r.randrange(1, 40), r.randrange(1, 40), 0 if r.randrange(20) == 0 else 5])
        kind = r.randrange(12)
        if phrases and kind < 9: out.append(r.randrange(4)); return
        if kind < 8 and not phrases: out.append(r.randrange(NOTE_MAX) if r.randrange(10) else r.randrange(0x50))
        elif kind < 10: out.append(0x70 + r.randrange(32))
        elif kind == 10: out.append(0xFB)
        else: out.append(0xFD)
        out.extend((length, b8()))
    def setting():
        k = r.choice([0x90, 0xB0, 0xB1, 0xC1, 0xC2, 0xC4, 0xC5, 0xC6, 0xC8, 0xC8, 0xCA, 0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7,
                      0xE8, 0xE8, 0xE9, 0xEA, 0xEC, 0xEC, 0xED, 0xF6, 0xF7, 0xF9, 0xFA, 0xFC, 0x53, 0x69, 0xA5, 0xBC, 0xC0, 0xD8, 0xC9, 0xCC, 0xCD, 0xCE, 0xEE])
        some = lambda: r.choice([0, 1, 2, 5, r.randrange(1, 60), b8()])
        out.append({0x90: k + r.randrange(16), 0xB1: k + r.randrange(7)}.get(k, k))
        out.extend({0xB0: [b8(), b8()], 0xB1: [b8()], 0xC4: [r.randrange(1, 8), b8(), b8(), b8(), r.randrange(4)],
            0xC8: [r.choice([0, 0, 3]), some(), b8() if r.randrange(4) == 0 else r.randrange(NOTE_MAX)],
            0xE0: [r.randrange(21) | r.choice([0, 0, 64, 128, 192]) if r.randrange(8) else b8()], 0xE1: [b8()],
            0xE2: [some(), r.randrange(21)], 0xE3: [some(), b8()], 0xE4: [r.choice(ids)], 0xE5: [some(), b8()], 0xE6: [b8()],
            0xE7: r.choice([[r.randrange(0x7D), b8()], [0x7D, r.randrange(1, 8)]]), 0xE8: [r.choice([0, 1, 4]), b8(), r.choice([b8(), 0xF0 + r.randrange(16)])],
            0xEA: [some()], 0xEC: [r.choice([0, 1, 4]), b8(), r.choice([b8(), 255])], 0xF6: [r.choice([b8(), 200])] if r.randrange(6) else [0],
            0xF7: [some(), r.choice([b8(), 180, 0])], 0xF9: [some(), r.randrange(20, 200)], 0xFA: [r.randrange(20, 256)],
            0xFC: [r.choice([0, 1, 12, 244, b8()])]}.get(k, []))
    word = lambda a: out.extend((a & 255, a >> 8))
    here = lambda: origin + len(out)
    for part in range(r.randrange(4, 12)):
        if part == 2:                                                                             # loop point
            if phrases: out.append(0xEB); phrases = False
            out.append(0xF0)
        for _ in range(r.randrange(6)): setting()
        kind = r.randrange(8)
        if kind == 0:                                                                             # counted loop
            out.extend((0x60, r.randrange(1, 4))); top = here()
            note(); note(); setting(); out.append(0x62); out.append(0x52); word(top)
        elif kind == 1:                                                                           # up to 0, the other way round
            out.extend((0x60, r.randrange(253, 256))); top = here()
            note(); out.append(0x61); out.append(0x51); word(here() + 5); out.append(0x50); word(top)
        elif kind == 2: out.append(0xF1); note(); setting(); out.append(0xF2); note(); setting(); out.append(0xF3)
        elif kind == 3 and w and not phrases: out.append(0xF4); word(r.choice(w))
        elif kind == 4 and layer != "sub": phrases = not phrases; out.append(0xFE if phrases else 0xEB)
        for _ in range(r.randrange(1, 5)): note()
    if layer == "sub":
        if phrases: out.append(0xEB)
        out.append(0xF5)
    elif loops and r.randrange(3): out.append(0xEB); out.append(0xFF)
    else: out.append(0xF8)
    return bytes(out)

def random_sequence(r, effects):
    """-> what goes through the ports: phrase table address, then the data for $2000 or $3100"""
    base, count = (0x3100, 12) if effects else (0x2000, 1)
    size = 64 if effects else 0                                                                   # effect table
    data = bytearray(size + count * 25 + 8)                                                       # headers, phrase table
    phrase_table = base + size + count * 25
    word = lambda at, v: data.__setitem__(slice(at, at + 2), bytes((v & 255, v >> 8)))
    for i in range(4):
        word(phrase_table - base + 2 * i, base + len(data))
        for _ in range(r.randrange(1, 5)):
            if r.randrange(3) == 0: data.extend((0xE1, r.randrange(256)))
            data.extend((r.randrange(11), r.randrange(1, 12), r.randrange(256)) if r.randrange(4) else (0xFD, 4, 0))
        data.append(0xFF)
    subs = []
    for _ in range(3):
        a = base + len(data); data.extend(random_track(r, [], a, layer="sub")); subs.append(a)
    for i in range(count):
        head = size + 25 * i
        if effects: word(2 * i, base + head)
        data[head] = r.randrange(20, 256)
        for c in range(8):
            data[head + 1 + c] = c >= 5 and r.randrange(2) if effects else r.randrange(4) > 0
            if data[head + 1 + c]:
                word(head + 9 + 2 * c, base + len(data)); data.extend(random_track(r, subs, base + len(data)))
    assert base + len(data) < (0x4800 if effects else 0x3100), len(data)
    return bytes((phrase_table & 255, phrase_table >> 8)) + bytes(data)

def job_random(s, r):
    """Made-up songs and effects, for all the commands and the samples' moves"""
    some = lambda n: bytes(r.randrange(256) for _ in range(n))
    s.drum_kit(b"".join(bytes((r.randrange(1, 11), r.randrange(21), r.randrange(2), r.randrange(NOTE_MAX))) for _ in range(11)))
    voices = lambda ids: b"".join(bytes((i,)) + some(3) + bytes((r.choice([1, 2, 4, r.randrange(256)]), r.randrange(256))) for i in ids)
    for _ in range(4):
        n = r.randrange(1, 40)
        s.upload(3, random_sequence(r, True), [], some(3 * n), some(4 * 10), voices(range(1, 11)))
        moves = []
        for _ in range(r.randrange(3)):
            to = r.randrange(0x4800, 0x7000); moves += [to + r.randrange(1, 0x800), to, r.randrange(1, 0x900)]
        n = r.choice([1, 30, 300]) if moves else r.choice([0, 1, 30, 300])
        s.upload(2, random_sequence(r, False), moves, some(3 * n), some(4 * r.randrange(1, 16)), voices(r.sample(range(11, 40), r.randrange(1, 16))))
        for _ in range(14):
            s.ticks(r.choice([1, 30, 400, 1200]))
            k = r.randrange(5)
            if k < 3: s.effect(r.randrange(1, 13))
            elif k == 3: s.control(r.randrange(1, 11))

TESTS = {"songs": lambda n: [job_song(i) for i in range(1, 11)], "effects": lambda n: [job_effect(i) for i in range(1, 27)],
         "controls": lambda n: [job_control(i % 10 + 1) for i in range(max(10, n))], "mixed": lambda n: [job_mixed] * n,
         "random": lambda n: [job_random] * (4 * n)}

def work(args):
    so, name, seeds, i, timing = args
    s, error = Sound(so), None
    ctypes.c_bool.in_dll(s.lib, "timing").value = timing
    try: s.begin(i + 1); TESTS[name](seeds)[i](s, random.Random("%s %d" % (name, i)))
    except Difference as e: error = "job %d: %s" % (i, e)
    passes = []
    if timing:
        import numpy as np
        n = s.value("pass_count")
        passes = np.ctypeslib.as_array((ctypes.c_uint32 * (n * 42)).in_dll(s.lib, "passes")).reshape(n, 42).copy()
    return name, error, s.value("ticks"), s.value("dsp_writes"), bytes((ctypes.c_uint8 * 0x10000).in_dll(s.lib, "executed")), passes

def report_time(passes):
    """How well the driver's own account of the original's time (took() in c/spcdriver.c) fits, and the best numbers"""
    import numpy as np, re
    kinds = re.search(r"enum Work \{(.*?)WORK_KINDS", open(os.path.join(HERE, "c/spcdriver.c")).read(), re.S).group(1)
    kinds = re.findall(r"\w+(?=,)", kinds)
    x, real, ours = passes[:, :len(kinds)].astype(float), passes[:, 40].astype(float), passes[:, 41].astype(float)
    fixed = {"PASS": 130, "SEND_REGISTER": 39, "SEND_LOOP": 96, "LAYER_RESET": 2700, "TRACKS_START": 1890}      # counted or measured one by one: they come with every pass, or never in one
    best = np.array([float(fixed.get(k, 0)) for k in kinds])
    free = [i for i, k in enumerate(kinds) if k not in fixed]
    best[free] = np.linalg.lstsq(x[:, free], real - x @ best, rcond=None)[0]
    for name, guess in ("now", ours), ("best fit", x @ np.round(best)):
        e = guess - real
        print("time of %d passes, %s: off by %.0f cycles on average, 99 %% within %.0f, at most %.0f; sum off by %.3f %%; passes take %.0f on average, up to %.0f"
              % (len(real), name, abs(e).mean(), np.percentile(abs(e), 99), abs(e).max(), 100 * e.sum() / real.sum(), real.mean(), real.max()))
    print("best: " + ", ".join("%d" % round(b) for b in best))
    print("best: " + ", ".join("%s %.1f" % p for p in zip(kinds, best)))

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("names", nargs="*"); ap.add_argument("--seeds", type=int, default=24)
    ap.add_argument("--coverage", action="store_true")
    ap.add_argument("--time", action="store_true", help="fit the times in c/spcdriver.c")
    a = ap.parse_args()
    for n in a.names: n in TESTS or ap.error("tests: " + " ".join(TESTS))
    d, so = build()
    failed, seen, passes = 0, bytearray(0x10000), []
    try:
        with multiprocessing.Pool(6, maxtasksperchild=1) as pool:                                    # the .so keeps state: a process a job
            for name in a.names or TESTS:
                results = pool.map(work, [(so, name, a.seeds, i, a.time) for i in range(len(TESTS[name](a.seeds)))], chunksize=1)
                errors = [r[1] for r in results if r[1]]; failed += len(errors)
                if a.time: passes += [r[5][::1 + len(r[5]) // 20000] for r in results if len(r[5])]
                for r in results: seen = bytearray(x | y for x, y in zip(seen, r[4]))
                print("%s %s: %d of %d runs the same, %d ticks of the timer, %d DSP writes" % ("FAIL" if errors else "PASS", name,
                      len(results) - len(errors), len(results), sum(r[2] for r in results), sum(r[3] for r in results)), flush=True)
                for e in errors[:4]: print("  ", e)
    finally: shutil.rmtree(d)
    p = spc_dis.Program(); missed = [x for x in sorted(p.size) if not seen[x]]
    print("original program: %d of %d instructions ran" % (len(p.size) - len(missed), len(p.size)))
    if passes:
        import numpy as np
        report_time(np.concatenate(passes))
    if a.coverage: print("\n".join("  %04X  %s" % (x, p.decode(x)[1]) for x in missed))
    sys.exit(bool(failed))

if __name__ == "__main__":
    main()
