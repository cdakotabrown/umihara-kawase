#!/usr/bin/env python3
"""List the sound data of the ROM: songs, sound effects, samples, and each track as events.

usage: tools/sound_dump.py [song N | sfx N | all] [-o build/sound.txt]     (no argument: just the lists)

The output is derived from the ROM: keep it under build/, never commit it. Formats: docs/sound.md."""
import argparse, os, sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROM = open(os.path.join(HERE, "baserom/umihara.sfc"), "rb").read()
BANK = ROM[0x1D * 0x8000 + 0x2000:]              # everything is an offset from $1DA000, banks laid end to end
SFX_ADDR, SONG_ADDR = 0x3100, 0x2000             # where the driver puts the sequence data in SPC RAM
SAMPLE_BASE = 0x4800

le16 = lambda b, o: b[o] | b[o + 1] << 8
le24 = lambda b, o: le16(b, o) | b[o + 2] << 16
SFX_SEQ, SONG_SEQ, SFX_SAMPLES, SONG_SAMPLES, SAMPLE_DATA, SAMPLE_DIR, SAMPLE_ADSR = (le24(BANK, i * 3) for i in range(7))
N_SONGS = (SAMPLE_DATA - SONG_SAMPLES) // 16
N_SAMPLES = (SAMPLE_DIR - SAMPLE_DATA) // 3

# argument bytes and meaning of the sequence commands ($50 up; anything not listed does nothing)
OPS = {0x50: (2, "goto"), 0x51: (2, "goto_if_counter_zero"), 0x52: (2, "goto_if_counter_nonzero"), 0x60: (1, "counter="),
       0x61: (0, "counter++"), 0x62: (0, "counter--"), 0xB0: (2, "adsr"), 0xC1: (0, "noise_on"), 0xC2: (0, "noise_off"),
       0xC4: (5, "echo_setup"), 0xC5: (0, "echo_on"), 0xC6: (0, "echo_off"), 0xC8: (3, "pitch_slide"),
       0xCA: (0, "pitch_slide_off"), 0xE0: (1, "pan"), 0xE1: (1, "detune"), 0xE2: (2, "pan_slide"), 0xE3: (2, "volume_slide"),
       0xE4: (1, "sample"), 0xE5: (2, "noise_freq_slide"), 0xE6: (1, "volume"), 0xE7: (2, "dsp_write"), 0xE8: (3, "vibrato"),
       0xE9: (0, "vibrato_off"), 0xEA: (1, "vibrato_fade_in"), 0xEB: (0, "phrases_off"), 0xEC: (3, "tremolo"),
       0xED: (0, "tremolo_off"), 0xF0: (0, "loop_point"), 0xF1: (0, "repeat{"), 0xF2: (0, "first_ending|"), 0xF3: (0, "}repeat"),
       0xF4: (2, "call"), 0xF5: (0, "return"), 0xF6: (1, "master_volume"), 0xF7: (2, "master_fade"), 0xF8: (0, "stop"),
       0xF9: (2, "tempo_slide"), 0xFA: (1, "tempo"), 0xFB: (2, "tie"), 0xFC: (1, "transpose"), 0xFD: (2, "rest"),
       0xFE: (0, "phrases_on"), 0xFF: (0, "loop")}
for _i in range(0x70, 0x90): OPS[_i] = (2, "noise_note_%02X" % (_i & 0x1F))
for _i in range(0x90, 0xA0): OPS[_i] = (0, "volume_step_%X" % (_i & 15))
for _i in range(0xB1, 0xB8): OPS[_i] = (1, "voice_reg_%d" % (_i & 7))
NOTES = "C C# D D# E F F# G G# A A# B".split()

class Sequence:
    """A block of sequence data as it lies in SPC RAM: phrase table address, then the bytes at `addr`."""
    def __init__(self, table, index, addr):
        o = le24(BANK, table + 3 * index)
        self.size = le16(BANK, o)
        self.phrases = le16(BANK, o + 4)
        self.mem = bytearray(0x10000)
        self.mem[addr:addr + self.size - 2] = BANK[o + 6:o + 4 + self.size]
        self.end = addr + self.size - 2

    def header(self, a):
        """tempo, then an on/off byte for each of 8 channels, then 8 track addresses"""
        m = self.mem
        return m[a], [(c, le16(m, a + 9 + 2 * c)) for c in range(8) if m[a + 1 + c]]

    def play(self, a, tempo, limit=20000):
        """Follow one track to its stop or loop command. Yields (tick, seconds, address, text)."""
        m, t, secs = self.mem, 0, 0.0
        phrases = False; back = None; call = 0; counter = 0
        rep_count = rep_start = rep_end = 0
        for _ in range(limit):
            at, op = a, m[a]; a += 1; wait = 0; stop = False
            if op < 0x50 and phrases and back is None:
                text = "phrase %d" % op; back = a
                a = le16(m, self.phrases + 2 * op)
            elif op < 0x50:
                wait, touch = m[a], m[a + 1]; a += 2
                text = "%-4s len %d gate %X vel %X" % ("d%d" % op if phrases else NOTES[op % 12] + str(op // 12), wait, touch >> 4, touch & 15)
            else:
                n, text = OPS.get(op, (0, "nop_%02X" % op))
                args = m[a:a + n]; a += n
                if op in (0xFB, 0xFD) or 0x70 <= op < 0x90: wait = args[0]
                if op in (0x50, 0x51, 0x52, 0xF4): text += " $%04X" % le16(args, 0)
                elif n: text += " " + " ".join("%d" % x for x in args)
                if op == 0x50 or op == 0x51 and not counter or op == 0x52 and counter:
                    if op == 0x50 and le16(args, 0) <= at: stop = True
                    a = le16(args, 0)
                elif op == 0x60: counter = args[0]
                elif op == 0x61: counter = counter + 1 & 255
                elif op == 0x62: counter = counter - 1 & 255
                elif op == 0xF1: rep_count, rep_start = 1, a
                elif op == 0xF2 and not rep_count: a = rep_end
                elif op == 0xF3: rep_end = a; rep_count -= 1; a = rep_start
                elif op == 0xF4: call, a = a, le16(args, 0)
                elif op == 0xF5: a = call
                elif op == 0xFA: tempo = args[0]
                elif op == 0xF9: tempo = args[1]                 # times below ignore the slide itself
                elif op == 0xFE: phrases = True
                elif op == 0xEB: phrases = False
                elif op == 0xFF and phrases and back is not None: a, back = back, None; text = "phrase_end"
                elif op in (0xF8, 0xFF): stop = True
            yield t, secs, at, text
            t += wait
            secs += wait * 256 / (max(tempo, 1) * 500)           # driver clock 500 Hz, one tick per 256/tempo clocks
            if stop:
                yield t, secs, at, "END (%s)" % ("stops" if op == 0xF8 else "loops"); return
        yield t, secs, a, "END (gave up)"

def describe(out, seq, addr, name, events):
    tempo, tracks = seq.header(addr)
    ends = [(list(seq.play(a, tempo))[-1]) for _, a in tracks]
    longest = max(ends, key=lambda e: e[1], default=(0, 0, 0, "-"))
    out("%s  $%04X  tempo %3d  channels %-15s %6.2f s %s" % (name, addr, tempo, ",".join(str(c) for c, _ in tracks) or "-",
                                                            longest[1], longest[3][4:]))
    if events:
        for c, a in tracks:
            out("  channel %d" % c)
            for t, _, at, text in seq.play(a, tempo): out("    %5d  $%04X  %s" % (t, at, text))

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", nargs="?", default="list", choices=["list", "song", "sfx", "all"])
    ap.add_argument("number", nargs="?", type=int)
    ap.add_argument("-o", default=os.path.join(HERE, "build/sound.txt"))
    a = ap.parse_args()
    f = open(a.o, "w")
    def out(s): f.write(s + "\n"); (a.what != "all") and print(s)
    want = lambda kind, i: a.what == "all" or a.what == kind and a.number in (None, i)
    show = lambda kind, i: a.what == "list" or want(kind, i)
    if a.what in ("list", "all"):
        out("samples (id: bytes, loop at, ADSR1 ADSR2 GAIN, pitch multiplier)")
        for i in range(1, N_SAMPLES):
            o, d, e = le24(BANK, SAMPLE_DATA + 3 * i), le24(BANK, SAMPLE_DIR + 3 * i), SAMPLE_ADSR + 6 * i
            start, loop = le16(BANK, d), le16(BANK, d + 2)
            out("  %2d: %5d  loop %5d  %s  x%.3f" % (i, le16(BANK, o), loop - start, BANK[e + 1:e + 4].hex(" "), (BANK[e + 4] << 8 | BANK[e + 5]) / 256))
        for i in range(-1, N_SONGS):
            row = BANK[SONG_SAMPLES + 16 * i:][:16] if i >= 0 else BANK[SFX_SAMPLES:][:16]
            used = [x for x in row if x]
            out("  %s samples %s = %d bytes" % ("song %d" % (i + 1) if i >= 0 else "sfx   ", " ".join(map(str, used)),
                                                sum(le16(BANK, le24(BANK, SAMPLE_DATA + 3 * x)) for x in used)))
    for i in range(N_SONGS):
        if show("song", i + 1): describe(out, Sequence(SONG_SEQ, i, SONG_ADDR), SONG_ADDR, "song %2d" % (i + 1), want("song", i + 1))
    fx = Sequence(SFX_SEQ, 0, SFX_ADDR)
    for i in range((min(le16(fx.mem, SFX_ADDR + 2 * k) for k in range(8)) - SFX_ADDR) // 2):
        if show("sfx", i + 1): describe(out, fx, le16(fx.mem, SFX_ADDR + 2 * i), "sfx $%02X" % (i + 1), want("sfx", i + 1))
    print("written to", a.o, file=sys.stderr)

if __name__ == "__main__":
    main()
