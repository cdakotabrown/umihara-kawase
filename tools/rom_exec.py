#!/usr/bin/env python3
"""A small 65816 interpreter that runs single ROM routines on made-up memory, to check C ports of routines
tools/functest.py cannot capture: those that use SRAM, those our play-throughs never reach, and those that
talk to the sound CPU for several frames. Used by tools/check_replay.py. No timing, no interrupts, no PPU.

    m = Machine(); m.wram[0x260] = 1; m.call(0x82C310, a=0, x=0, y=0, d=0, db=0x80, p=0)

Memory: WRAM and its mirrors, 2 KiB of SRAM at $700000, ROM, the multiply/divide registers, and the sound ports:
writes to $2140-$2143 are appended to m.apu_log and read back at once (a sound CPU that acknowledges everything)."""
import os, sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(HERE, "tools"))
from disasm import OPS

ROM = open(os.path.join(HERE, "baserom/umihara.sfc"), "rb").read()
C, Z, I, D, X, M, V, N = 1, 2, 4, 8, 16, 32, 64, 128

class Machine:
    def __init__(self):
        self.wram, self.sram = bytearray(0x20000), bytearray(0x800)
        self.apu, self.apu_log, self.hw, self.calls = [0xAA, 0xBB, 0, 0], [], {}, []
        self.stubs = {}                                  # address -> function(machine), in place of a jsl/jsr target

    # ---- memory
    def rd(self, a):
        b, o = a >> 16 & 255, a & 0xFFFF
        if b in (0x7E, 0x7F): return self.wram[a & 0x1FFFF]
        if b == 0x70: return self.sram[o & 0x7FF]
        if o >= 0x8000: return ROM[(b & 0x7F) << 15 | o & 0x7FFF]
        if o < 0x2000: return self.wram[o]
        if 0x2140 <= o < 0x2144: return self.apu[o & 3]
        if 0x4214 <= o < 0x4218: return self.hw.get(o, 0)
        return 0
    def wr(self, a, v):
        b, o = a >> 16 & 255, a & 0xFFFF
        if b in (0x7E, 0x7F): self.wram[a & 0x1FFFF] = v
        elif b == 0x70: self.sram[o & 0x7FF] = v
        elif o < 0x2000: self.wram[o] = v
        elif 0x2140 <= o < 0x2144: self.apu[o & 3] = v; self.apu_log.append((o & 3, v))
        elif o < 0x8000:
            self.hw[o] = v
            if o == 0x4203: p = self.hw.get(0x4202, 0xFF) * v; self.hw[0x4216], self.hw[0x4217] = p & 255, p >> 8
            if o == 0x4206:
                n = self.hw.get(0x4204, 0) | self.hw.get(0x4205, 0) << 8
                q, r = divmod(n, v) if v else (0xFFFF, n)
                self.hw[0x4214], self.hw[0x4215], self.hw[0x4216], self.hw[0x4217] = q & 255, q >> 8, r & 255, r >> 8
    def rdn(self, a, n): return sum(self.rd(a + i) << 8 * i for i in range(n))
    def wrn(self, a, v, n):
        for i in range(n): self.wr(a + i, v >> 8 * i & 255)
    def push(self, v, n=1):
        for i in reversed(range(n)): self.wram[self.s] = v >> 8 * i & 255; self.s -= 1
    def pull(self, n=1):
        v = 0
        for i in range(n): self.s += 1; v |= self.wram[self.s] << 8 * i
        return v

    # ---- running
    def call(self, addr, a=0, x=0, y=0, d=0, db=None, p=0, until=None, limit=5000000):
        """Run until the routine returns (or reaches `until`). Registers are left in self.a, self.x, ..."""
        self.a, self.x, self.y, self.d, self.p = a, x, y, d, p
        self.pb, self.pc, self.s = addr >> 16, addr & 0xFFFF, 0x1EF0
        self.db = self.pb if db is None else db
        top = self.s
        self.push(0xFFFFFF, 3)
        for _ in range(limit):
            here = self.pb << 16 | self.pc
            if here == until: return self
            if here in self.stubs:
                self.calls.append((here, self.a, self.x, self.y)); self.stubs[here](self)
                back = self.kinds.pop(); self.pc = self.pull(2) + 1 & 0xFFFF
                if back == "jsl": self.pb = self.pull()
                continue
            if self.step(top): return self
        raise RuntimeError("no return from %06X, now at %06X" % (addr, here))
    kinds = ()
    def nz(self, v, w): self.p = self.p & ~(N | Z) | (0 if v else Z) | (N if v >> 8 * w - 1 & 1 else 0)
    def step(self, top):
        pc = self.pb << 16 | self.pc
        name, mode = OPS[self.rd(pc)]
        wm, wx = 1 if self.p & M else 2, 1 if self.p & X else 2
        n = {"imp": 0, "acc": 0, "immM": wm, "immX": wx, "abs": 2, "absx": 2, "absy": 2, "absi": 2, "absix": 2, "absil": 2,
             "long": 3, "longx": 3, "rel16": 2, "mv": 2}.get(mode, 1)
        v = self.rdn(pc + 1, n)
        self.pc = self.pc + 1 + n & 0xFFFF
        db = self.db << 16
        dp = lambda o: self.d + o & 0xFFFF
        ea = None
        if mode in ("dp", "dpx", "dpy"): ea = dp(v + {"dp": 0, "dpx": self.x, "dpy": self.y}[mode])
        elif mode == "dpi": ea = db | self.rdn(dp(v), 2)
        elif mode == "dpix": ea = db | self.rdn(dp(v + self.x), 2)
        elif mode == "dpiy": ea = (db | self.rdn(dp(v), 2)) + self.y
        elif mode == "dpil": ea = self.rdn(dp(v), 3)
        elif mode == "dpily": ea = self.rdn(dp(v), 3) + self.y
        elif mode == "sr": ea = self.s + v & 0xFFFF
        elif mode == "sriy": ea = (db | self.rdn(self.s + v & 0xFFFF, 2)) + self.y
        elif mode == "abs": ea = db | v
        elif mode == "absx": ea = (db | v) + self.x
        elif mode == "absy": ea = (db | v) + self.y
        elif mode == "long": ea = v
        elif mode == "longx": ea = v + self.x
        ma, mx = (1 << 8 * wm) - 1, (1 << 8 * wx) - 1
        imm = mode in ("immM", "immX", "imm8")
        w = wx if name in ("ldx", "ldy", "stx", "sty", "cpx", "cpy") else wm
        get = lambda: v if imm else self.rdn(ea, w)
        def seta(r): self.a = self.a & ~ma | r & ma; self.nz(r & ma, wm)
        def carry(c): self.p = self.p & ~C | (C if c else 0)
        a = self.a & ma
        if name == "lda": seta(get())
        elif name == "sta": self.wrn(ea, a, wm)
        elif name == "stz": self.wrn(ea, 0, wm)
        elif name in ("ldx", "ldy"): r = get(); setattr(self, name[2], r); self.nz(r, wx)
        elif name in ("stx", "sty"): self.wrn(ea, getattr(self, name[2]) & mx, wx)
        elif name == "and": seta(a & get())
        elif name == "ora": seta(a | get())
        elif name == "eor": seta(a ^ get())
        elif name in ("adc", "sbc"):
            b, c = get(), self.p & C
            if name == "sbc": b ^= ma
            if self.p & D:
                r, c2 = 0, c
                for i in range(2 * wm):
                    s = (a >> 4 * i & 15) + (b >> 4 * i & 15) + c2
                    if name == "adc": c2 = s > 9; s = s - 10 if c2 else s
                    else: c2 = s > 15; s = s & 15 if c2 else s - 6 & 15
                    r |= s << 4 * i
                carry(c2)
            else:
                r = a + b + c; carry(r > ma)
                self.p = self.p & ~V | (V if ~(a ^ b) & (a ^ r) & (ma + 1 >> 1) else 0)
            seta(r)
        elif name in ("cmp", "cpx", "cpy"):
            r = (a if name == "cmp" else getattr(self, name[2]) & mx) - get()
            carry(r >= 0); self.nz(r & (1 << 8 * w) - 1, w)
        elif name in ("asl", "lsr", "rol", "ror", "inc", "dec"):
            r = a if mode == "acc" else self.rdn(ea, wm); c = self.p & C
            if name in ("asl", "rol"): carry(r >> 8 * wm - 1); r = r << 1 | (c if name == "rol" else 0)
            elif name in ("lsr", "ror"): carry(r & 1); r = r >> 1 | (c << 8 * wm - 1 if name == "ror" else 0)
            else: r += 1 if name == "inc" else -1
            if mode == "acc": seta(r)
            else: self.wrn(ea, r & ma, wm); self.nz(r & ma, wm)
        elif name == "bit":
            b = get(); self.p = self.p & ~Z | (0 if a & b else Z)
            if not imm: self.p = self.p & ~(N | V) | (N if b >> 8 * wm - 1 & 1 else 0) | (V if b >> 8 * wm - 2 & 1 else 0)
        elif name in ("tsb", "trb"):
            b = self.rdn(ea, wm); self.p = self.p & ~Z | (0 if a & b else Z); self.wrn(ea, b | a if name == "tsb" else b & ~a, wm)
        elif name in ("inx", "iny", "dex", "dey"):
            r = getattr(self, name[2]) + (1 if name[0] == "i" else -1) & mx; setattr(self, name[2], r); self.nz(r, wx)
        elif name in ("tax", "tay", "txy", "tyx", "tsx"):
            r = {"a": self.a, "x": self.x, "y": self.y, "s": self.s}[name[1]] & mx; setattr(self, name[2], r); self.nz(r, wx)
        elif name in ("txa", "tya"): seta(getattr(self, name[1]))
        elif name == "tcd": self.d = self.a; self.nz(self.d, 2)
        elif name == "tdc": self.a = self.d; self.nz(self.a, 2)
        elif name == "tsc": self.a = self.s; self.nz(self.a, 2)
        elif name == "xba": self.a = self.a >> 8 | (self.a & 255) << 8; self.nz(self.a & 255, 1)
        elif name == "pha": self.push(a, wm)
        elif name in ("phx", "phy"): self.push(getattr(self, name[2]) & mx, wx)
        elif name == "pla": seta(self.pull(wm))
        elif name in ("plx", "ply"): r = self.pull(wx); setattr(self, name[2], r); self.nz(r, wx)
        elif name == "phb": self.push(self.db)
        elif name == "phk": self.push(self.pb)
        elif name == "pea": self.push(v, 2)
        elif name == "plb": self.db = self.pull(); self.nz(self.db, 1)
        elif name == "phd": self.push(self.d, 2)
        elif name == "pld": self.d = self.pull(2); self.nz(self.d, 2)
        elif name == "php": self.push(self.p)
        elif name in ("plp", "rep", "sep"):
            self.p = self.pull() if name == "plp" else self.p & ~v if name == "rep" else self.p | v
            if self.p & X: self.x &= 255; self.y &= 255
        elif name in ("clc", "sec", "cld", "sed", "cli", "sei", "clv"):
            bit = {"c": C, "d": D, "i": I, "v": V}[name[2]]; self.p = self.p | bit if name[0] == "s" else self.p & ~bit
        elif mode == "rel8":
            f, want = {"bpl": (N, 0), "bmi": (N, 1), "bvc": (V, 0), "bvs": (V, 1), "bcc": (C, 0), "bcs": (C, 1),
                       "bne": (Z, 0), "beq": (Z, 1), "bra": (0, 0)}[name]
            if bool(self.p & f) == bool(want): self.pc = self.pc + (v ^ 128) - 128 & 0xFFFF
        elif name == "jmp":
            self.pc = v if mode == "abs" else self.rdn(self.pb << 16 | v + self.x & 0xFFFF, 2) if mode == "absix" else self.rdn(v, 2)
        elif name == "jml": self.pb, self.pc = v >> 16, v & 0xFFFF
        elif name == "jsr":
            self.push(self.pc - 1, 2); self.kinds = [*self.kinds, "jsr"]
            self.pc = v if mode == "abs" else self.rdn(self.pb << 16 | v + self.x & 0xFFFF, 2)
        elif name == "jsl": self.push(self.pb); self.push(self.pc - 1, 2); self.kinds = [*self.kinds, "jsl"]; self.pb, self.pc = v >> 16, v & 0xFFFF
        elif name in ("rts", "rtl"):
            self.pc = self.pull(2) + 1 & 0xFFFF
            if name == "rtl": self.pb = self.pull()
            self.kinds = list(self.kinds)[:-1]
            return self.s >= top - 1
        elif name == "mvn":
            self.db = v & 255
            for i in range(self.a + 1):
                self.wr(self.db << 16 | self.y, self.rd((v >> 8) << 16 | self.x)); self.x = self.x + 1 & 0xFFFF; self.y = self.y + 1 & 0xFFFF
            self.a = 0xFFFF
        elif name in ("nop", "wdm"): pass
        else: raise NotImplementedError("%s %s at %06X" % (name, mode, pc))
        return False
