#!/usr/bin/env python3
"""Disassemble the sound CPU's program (SPC700) from the ROM into build/spc.s, following the code from its start.

usage: tools/spc_dis.py [-o build/spc.s] [--entry ADDR ...]

The output is derived from the ROM: keep it under build/, never commit it. What the program does: docs/sound.md,
in C: c/spcdriver.c. Bytes no path reaches are listed as data. Jump tables (`jmp [!a+x]`) are followed as long as
their entries point into the program and the table has not run into code or a target of its own."""
import argparse, os

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROGRAM = 0x1D * 0x8000 + 0x0808                 # $9D8808: { u16 length, address; bytes } ..., { 0, start }

# operand kinds: d direct page, a absolute, i immediate, r relative, b a bit of a 13-bit address, u upper page
_ALU = ["or", "and", "eor", "cmp", "adc", "sbc"]
OPS = {}
def _add(op, text, kinds=""): OPS[op] = (text, kinds)
for _i, _n in enumerate(_ALU):
    b = _i * 0x20
    _add(b + 0x04, _n + " a, {0}", "d"); _add(b + 0x05, _n + " a, {0}", "a"); _add(b + 0x06, _n + " a, (x)")
    _add(b + 0x07, _n + " a, [{0}+x]", "d"); _add(b + 0x08, _n + " a, #{0}", "i"); _add(b + 0x09, _n + " {1}, {0}", "dd")
    _add(b + 0x14, _n + " a, {0}+x", "d"); _add(b + 0x15, _n + " a, {0}+x", "a"); _add(b + 0x16, _n + " a, {0}+y", "a")
    _add(b + 0x17, _n + " a, [{0}]+y", "d"); _add(b + 0x18, _n + " {1}, #{0}", "id"); _add(b + 0x19, _n + " (x), (y)")
for _i, _n in enumerate(["asl", "rol", "lsr", "ror", "dec", "inc"]):
    b = _i * 0x20
    _add(b + 0x0B, _n + " {0}", "d"); _add(b + 0x0C, _n + " {0}", "a"); _add(b + 0x1B, _n + " {0}+x", "d"); _add(b + 0x1C, _n + " a")
for _i in range(8):
    _add(_i * 0x20 + 0x02, "set1 {0}.%d" % _i, "d"); _add(_i * 0x20 + 0x12, "clr1 {0}.%d" % _i, "d")
    _add(_i * 0x20 + 0x03, "bbs {0}.%d, {1}" % _i, "dr"); _add(_i * 0x20 + 0x13, "bbc {0}.%d, {1}" % _i, "dr")
    _add(_i * 0x20 + 0x10, ["bpl", "bmi", "bvc", "bvs", "bcc", "bcs", "bne", "beq"][_i] + " {0}", "r")
for _i in range(16): _add(_i * 16 + 1, "tcall %d" % _i)
for _op, _t in {0x00: "nop", 0x0D: "push psw", 0x2D: "push a", 0x4D: "push x", 0x6D: "push y", 0x8E: "pop psw", 0xAE: "pop a",
                0xCE: "pop x", 0xEE: "pop y", 0x0F: "brk", 0x20: "clrp", 0x40: "setp", 0x60: "clrc", 0x80: "setc", 0xA0: "ei",
                0xC0: "di", 0xE0: "clrv", 0xED: "notc", 0x1D: "dec x", 0x3D: "inc x", 0xDC: "dec y", 0xFC: "inc y", 0x5D: "mov x, a",
                0x7D: "mov a, x", 0x9D: "mov x, sp", 0xBD: "mov sp, x", 0xDD: "mov a, y", 0xFD: "mov y, a", 0x6F: "ret", 0x7F: "reti",
                0x9E: "div ya, x", 0xCF: "mul ya", 0x9F: "xcn a", 0xBE: "das a", 0xDF: "daa a", 0xAF: "mov (x)+, a", 0xBF: "mov a, (x)+",
                0xC6: "mov (x), a", 0xE6: "mov a, (x)", 0xEF: "sleep", 0xFF: "stop"}.items(): _add(_op, _t)
for _op, _t, _k in [(0x0A, "or1 c, {0}", "b"), (0x2A, "or1 c, /{0}", "b"), (0x4A, "and1 c, {0}", "b"), (0x6A, "and1 c, /{0}", "b"),
    (0x8A, "eor1 c, {0}", "b"), (0xAA, "mov1 c, {0}", "b"), (0xCA, "mov1 {0}, c", "b"), (0xEA, "not1 {0}", "b"),
    (0x0E, "tset1 {0}", "a"), (0x4E, "tclr1 {0}", "a"), (0x1A, "decw {0}", "d"), (0x3A, "incw {0}", "d"), (0x5A, "cmpw ya, {0}", "d"),
    (0x7A, "addw ya, {0}", "d"), (0x9A, "subw ya, {0}", "d"), (0xBA, "movw ya, {0}", "d"), (0xDA, "movw {0}, ya", "d"),
    (0x1E, "cmp x, {0}", "a"), (0x3E, "cmp x, {0}", "d"), (0xC8, "cmp x, #{0}", "i"), (0x5E, "cmp y, {0}", "a"), (0x7E, "cmp y, {0}", "d"),
    (0xAD, "cmp y, #{0}", "i"), (0x1F, "jmp [{0}+x]", "a"), (0x5F, "jmp {0}", "a"), (0x3F, "call {0}", "a"), (0x4F, "pcall {0}", "u"),
    (0x2F, "bra {0}", "r"), (0x2E, "cbne {0}, {1}", "dr"), (0xDE, "cbne {0}+x, {1}", "dr"), (0x6E, "dbnz {0}, {1}", "dr"),
    (0xFE, "dbnz y, {0}", "r"), (0x8D, "mov y, #{0}", "i"), (0xCD, "mov x, #{0}", "i"), (0xE8, "mov a, #{0}", "i"),
    (0x8F, "mov {1}, #{0}", "id"), (0xFA, "mov {1}, {0}", "dd"), (0xC4, "mov {0}, a", "d"), (0xC5, "mov {0}, a", "a"),
    (0xC7, "mov [{0}+x], a", "d"), (0xC9, "mov {0}, x", "a"), (0xCB, "mov {0}, y", "d"), (0xCC, "mov {0}, y", "a"),
    (0xD4, "mov {0}+x, a", "d"), (0xD5, "mov {0}+x, a", "a"), (0xD6, "mov {0}+y, a", "a"), (0xD7, "mov [{0}]+y, a", "d"),
    (0xD8, "mov {0}, x", "d"), (0xD9, "mov {0}+y, x", "d"), (0xDB, "mov {0}+x, y", "d"), (0xE4, "mov a, {0}", "d"),
    (0xE5, "mov a, {0}", "a"), (0xE7, "mov a, [{0}+x]", "d"), (0xE9, "mov x, {0}", "a"), (0xEB, "mov y, {0}", "d"),
    (0xEC, "mov y, {0}", "a"), (0xF4, "mov a, {0}+x", "d"), (0xF5, "mov a, {0}+x", "a"), (0xF6, "mov a, {0}+y", "a"),
    (0xF7, "mov a, [{0}]+y", "d"), (0xF8, "mov x, {0}", "d"), (0xF9, "mov x, {0}+y", "d"), (0xFB, "mov y, {0}+x", "d")]: _add(_op, _t, _k)
assert len(OPS) == 256
# the track commands' handlers, reached by a self-modified jmp at $087E: outside phrases, in a song's track with phrases on, in a phrase
COMMAND_TABLES = {0x18C0: 0xB0, 0x1A20: 0xB0, 0x1B80: 0xB0}      # one entry for each command from $50
ENDS = {0x1F, 0x2F, 0x5F, 0x6F, 0x7F, 0x0F, 0xEF, 0xFF}
IO = {0xF0: "TEST", 0xF1: "CONTROL", 0xF2: "DSPADDR", 0xF3: "DSPDATA", 0xF4: "PORT0", 0xF5: "PORT1", 0xF6: "PORT2", 0xF7: "PORT3",
      0xFA: "T0TARGET", 0xFB: "T1TARGET", 0xFC: "T2TARGET", 0xFD: "T0OUT", 0xFE: "T1OUT", 0xFF: "T2OUT"}

def load():
    """The blocks as uploaded: [(address, bytes)], start address."""
    rom, at, blocks = open(os.path.join(HERE, "baserom/umihara.sfc"), "rb").read(), PROGRAM, []
    while True:
        n, a = (int.from_bytes(rom[at + i:at + i + 2], "little") for i in (0, 2))
        if not n: return blocks, a
        blocks.append((a, rom[at + 4:at + 4 + n])); at += 4 + n

class Program:
    def __init__(self, entries=()):
        self.blocks, self.start = load()
        self.mem = bytearray(0x10000)
        for a, b in self.blocks: self.mem[a:a + len(b)] = b
        self.lo, self.hi = self.blocks[0][0], self.blocks[0][0] + len(self.blocks[0][1])
        self.size, self.refs, self.tables = {}, {}, {}      # instruction lengths; target -> kinds; table -> entries
        self.trace([self.start, *entries])
        for t, n in COMMAND_TABLES.items():
            self.tables[t] = n
            for i in range(n):
                e = self.mem[t + 2 * i] | self.mem[t + 2 * i + 1] << 8
                self.refs.setdefault(e, set()).add("jump"); self.trace([e])
        done = False
        while not done:                                     # tables last: by then code marks where they end
            done = True
            for t in list(self.tables):
                n = self.tables[t]
                if t in COMMAND_TABLES: continue
                while self.lo <= t + 2 * n < self.hi and t + 2 * n not in self.covered() and t + 2 * n not in self.refs:
                    e = self.mem[t + 2 * n] | self.mem[t + 2 * n + 1] << 8
                    if not self.lo <= e < self.hi: break
                    n += 1; done = False; self.tables[t] = n
                    self.refs.setdefault(e, set()).add("jump"); self.trace([e])
    def covered(self): return {a + i for a, n in self.size.items() for i in range(n)}
    def decode(self, a):
        """-> length, text, [branch targets], is_call"""
        m, op = self.mem, self.mem[a]; text, kinds = OPS[op]
        p, args, to = a + 1, [], []
        for k in kinds:
            if k in "ab":
                v = m[p] | m[p + 1] << 8; p += 2
                if k == "b": args.append("$%04X.%d" % (v & 0x1FFF, v >> 13)); continue
                args.append("$%04X" % v)
                if op in (0x3F, 0x5F): to.append(v)
            else:
                v = m[p]; p += 1
                if k == "r": v = p + v - (v >> 7 << 8); to.append(v); args.append("$%04X" % v)
                elif k == "u": to.append(0xFF00 | v); args.append("$FF%02X" % v)
                elif k == "d": args.append(IO.get(v, "$%02X" % v))
                else: args.append("$%02X" % v)
        return p - a, text.format(*args), to, op == 0x3F
    def trace(self, todo):
        while todo:
            a = todo.pop()
            while self.lo <= a < self.hi and a not in self.size:
                n, _, to, call = self.decode(a); self.size[a] = n
                for t in to: self.refs.setdefault(t, set()).add("call" if call else "jump"); todo.append(t)
                if self.mem[a] == 0x1F: self.tables.setdefault(self.mem[a + 1] | self.mem[a + 2] << 8, 0)
                if self.mem[a] in ENDS: break
                a += n
    def listing(self):
        for base, data in self.blocks:
            yield "; ---- $%04X, %d bytes" % (base, len(data))
            a, words = base, {t + 2 * i for t, n in self.tables.items() for i in range(n)}
            while a < base + len(data):
                if a in self.refs: yield "%s_%04X:" % ("sub" if "call" in self.refs[a] else "loc", a)
                if a in self.size:
                    n, text, _, _ = self.decode(a)
                    yield "  %04X  %-9s %s" % (a, self.mem[a:a + n].hex(" "), text)
                    if self.mem[a] in ENDS: yield ""
                elif a in words:
                    if a in self.tables: yield "table_%04X:" % a
                    n = 2; yield "  %04X            .word $%04X" % (a, self.mem[a] | self.mem[a + 1] << 8)
                else:
                    n = 1
                    while n < 16 and a + n < base + len(data) and not {a + n} & (self.size.keys() | words | self.refs.keys()): n += 1
                    yield "  %04X            .byte %s" % (a, ", ".join("$%02X" % b for b in self.mem[a:a + n]))
                a += n

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-o", default=os.path.join(HERE, "build/spc.s"))
    ap.add_argument("--entry", type=lambda s: int(s, 16), action="append", default=[])
    a = ap.parse_args()
    p = Program(a.entry)
    os.makedirs(os.path.dirname(a.o), exist_ok=True)
    with open(a.o, "w") as f: f.write("\n".join(p.listing()) + "\n")
    print("%s: %d instructions, %d of %d bytes are code" % (a.o, len(p.size), sum(p.size.values()), p.hi - p.lo))

if __name__ == "__main__":
    main()
