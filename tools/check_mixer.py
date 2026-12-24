#!/usr/bin/env python3
"""The program's sound (pc/native_sound.c) against LakeSnes's emulation of the console's.

usage: tools/check_mixer.py [mixer] [song] [state] [answers] [--seconds 20] [--jobs 6]    all if none is named; song:3,9 = only those scripts
                                                                     (1-8 songs, 9 effects, 10 song 1 with effects)

mixer   the same DSP writes and sound RAM into our mixer and LakeSnes's dsp.c: every sample and the echo buffer must be
        equal. All songs with effects over them, and random registers over random sound RAM.
song    the same requests to the native driver and to the original program on LakeSnes's SPC700 (pc/snes/apu_glue.c):
        every note must start with the same voice registers, in the same order; prints how far time and sound are apart.
state   a save state taken and put back anywhere (in the middle of effects and fades, too) gives the same samples again, and
        the sound test leaves no trace.
answers the native driver answers every packet at once, whatever is asked for in whatever order: requests without a pause, resets
        in the middle of a load, states put back, the sound test entered and left at any moment. Afterwards a song still starts,
        a fade ends, no voice hangs. And every song and effect alone: sounds, does not clip, one-shots end."""
import argparse, array, math, os, shutil, statistics, subprocess, sys
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LAKE = os.path.join(HERE, "pc/lakesnes")
ROM = os.path.join(HERE, "baserom/umihara.sfc")

COMMON = r'''
#include <stdio.h>
#include <stdlib.h>
#include "%(here)s/c/sound.h"
u8 wram[0x20000], rom[0x100000];
uint64_t mclk = 186;
enum { FRAME = 262 * 1364 };
int port_clocks;
void (*idle)(void);                           /* so that no sound is lost while we wait */
void apu_port_write(int, uint8_t); uint8_t apu_port_read(int); void apu_glue_init(void); int apu_take_samples(int16_t *, int);
void hw_write8(u16 r, u8 v) { apu_port_write(r & 3, v); mclk += port_clocks; if (idle) idle(); }
void hw_write16(u16 r, u16 v) { hw_write8(r, v); hw_write8(r + 1, v >> 8); }
u8 hw_read8(u16 r) { return apu_port_read(r & 3); }
void apu_wait(u8 port, u8 v) {
    uint64_t start = mclk;
    while (apu_port_read(port) != v) { mclk += 48; if (idle) idle(); if (mclk - start > 600ull * FRAME) { fprintf(stderr, "no answer\n"); exit(2); } }
    mclk += port_clocks;
}
void command(int c, int p) { RAM8(0x1900) = c; RAM8(0x1902) = p; sound_command(); mclk += 20 * port_clocks; }
void load_rom(void) { FILE *f = fopen("%(rom)s", "rb"); if (!f || fread(rom, 1, sizeof rom, f) != sizeof rom) exit(3); fclose(f); }
/* the script: "frame:command,parameter ..." */
typedef struct { int frame, c, p; } Request;
int parse(char **a, int n, Request *r) { for (int i = 0; i < n; i++) sscanf(a[i], "%%d:%%d,%%d", &r[i].frame, &r[i].c, &r[i].p); return n; }
'''

MIXER = r'''
#include "%(here)s/pc/native_sound.c"
#include "%(lake)s/apu.h"
#include "%(lake)s/dsp.h"
static Apu lake; static Dsp *dsp;
static long samples, writes;
static void to_lake(uint64_t t, u8 r, u8 v) { dsp_write(dsp, r, v); writes++; }
static void differ(const char *what, int a, int b) { printf("FAIL sample %%ld: %%s: LakeSnes %%d ours %%d\n", samples, what, a, b); exit(1); }
static void step(void) {
    mixer_step(ring[ring_made++ %% RING]); s.sample++;
    dsp_cycle(dsp);
    int at = dsp->sampleOffset - 1 & 0x3FF;
    s16 *o = ring[(ring_made - 1) %% RING];
    if (dsp->sampleBuffer[at * 2] != o[0]) differ("left", dsp->sampleBuffer[at * 2], o[0]);
    if (dsp->sampleBuffer[at * 2 + 1] != o[1]) differ("right", dsp->sampleBuffer[at * 2 + 1], o[1]);
    if (++samples %% 64 == 0 && memcmp(lake.ram, s.ram, 0x10000)) differ("echo buffer", 0, 0);
}
static void sync(void) { memcpy(lake.ram, s.ram, 0x10000); }
static void start(void) {
    memset(&lake, 0, sizeof lake); lake.dsp = dsp = dsp_init(&lake); dsp_reset(dsp);
    apu_glue_init(); testing = true; sound_trace = to_lake; sync();
}
int main(int n, char **a) {
    load_rom();
    int kind = atoi(a[1]), seconds = atoi(a[2]);
    srand(kind);
    start();
    if (kind < 100) {
        sound_init(); command(3, 1); command(2, kind); sync();
        for (long i = 0; i < (long)seconds * SOUND_RATE; i++) {
            if (i %% 20011 == 20000) { command(1, rand() %% 26 + 1); sync(); }
            if (i %% 200003 == 200000) { command(4, rand() %% 2 ? 9 : 10); sync(); }
            bool pass = s.sample * CYCLES >= s.driver_busy && timer_periods(0) != s.timer_seen[0];
            driver_step(); if (pass) sync();
            step();
        }
    } else {
        for (int i = 0; i < 0x10000; i++) s.ram[i] = rand() >> 8;
        for (int i = 0; i < 0x10000; i += rand() %% 64) if (rand() %% 2) s.ram[i] &= ~1;      /* fewer ends */
        sync();
        for (int r = 0; r < 128; r++) if (r != 0x7C) register_write(&(Write){ 0, r, 0 });     /* as the driver does */
        for (long i = 0; i < (long)seconds * SOUND_RATE; i++) {
            if (rand() %% 40 == 0) {
                Write w = { 0, rand() >> 4 & 127, rand() >> 4 };
                if (w.reg == FLAGS) w.value &= rand() %% 8 ? 0x1F : 0xFF;
                if (rand() %% 6 == 0) { w.reg = KEY_ON; }
                if (w.reg != 0x7C) register_write(&w);
            }
            step();
        }
    }
    printf("%%ld samples, %%ld writes\n", samples, writes);
    return 0;
}
'''

PLAY = r'''
extern void (*sound_trace)(uint64_t, u8, u8);
%(hooks)s
static FILE *pcm; static int16_t buffer[2048];
static void drain(void) { static uint64_t last; if (mclk - last < FRAME / 8) return; last = mclk; int k; while ((k = apu_take_samples(buffer, 1024))) fwrite(buffer, 4, k, pcm); }
int main(int n, char **a) {        /* frames, pcm file, log file, requests */
    Request r[64]; int count = parse(a + 4, n - 4, r), frames = atoi(a[1]);
    pcm = fopen(a[2], "wb"); writes = fopen(a[3], "wb");
    load_rom(); port_clocks = %(port_clocks)d;
    hook();
    apu_glue_init(); idle = drain; sound_init(); mclk += 60000;
    uint64_t next = mclk;
    for (int f = 0; f < frames; f++) {
        for (int i = 0; i < count; i++) if (r[i].frame == f) { note(255, r[i].c); command(r[i].c, r[i].p); }
        next += FRAME; if (mclk > next) next = mclk;
        while (mclk < next) { mclk += FRAME / 8; if (mclk > next) mclk = next; drain(); }
    }
    return 0;
}
'''
HOOKS_NATIVE = r'''
static FILE *writes; static uint64_t last;
static void put(uint64_t t, u8 r, u8 v) { uint32_t x[2] = { t, r << 8 | v }; fwrite(x, 4, 2, writes); last = t; }
static void note(u8 r, u8 v) { put(last, r, v); }
static void hook(void) { sound_trace = put; }
'''
HOOKS_LAKE = r'''
#include "%(lake)s/apu.h"
#include "%(lake)s/dsp.h"
static FILE *writes; static Dsp *dsp;
static void put(uint64_t t, u8 r, u8 v) { uint32_t x[2] = { t, r << 8 | v }; fwrite(x, 4, 2, writes); }
void __real_dsp_write(Dsp *d, uint8_t r, uint8_t v);
uint64_t made; void __real_dsp_cycle(Dsp *d);
void __wrap_dsp_cycle(Dsp *d) { __real_dsp_cycle(d); made++; }
void __wrap_dsp_write(Dsp *d, uint8_t r, uint8_t v) { put(made, r, v); __real_dsp_write(d, r, v); }
static void note(u8 r, u8 v) { put(made, r, v); }
static void hook(void) {}
'''

STATE = r'''
#include "%(here)s/pc/native_sound.c"
static int16_t a[2][SOUND_RATE * 12];
static void run(int16_t *to) { memset(to, 0, sizeof a[0]); for (int f = 0; f < 55; f++) { mclk += FRAME; int k; while ((k = apu_take_samples(to, 1024))) to += 2 * k; if (f == 20) command(1, 8); if (f == 30) command(4, 5); if (f == 40) command(2, 7); } }
int main(void) {
    load_rom(); apu_glue_init(); sound_init(); command(3, 1); command(2, 5);
    static u8 keep[0x20000]; static int16_t test[2048];
    for (int round = 0; round < 40; round++) {
        mclk += FRAME * (round + 1) + 12345 * round;
        while (apu_take_samples(test, 1024)) {}
        if (round %% 3 == 0) command(1, round %% 26 + 1);
        if (round %% 4 == 1) { command(4, round / 4 %% 3 + 1); if (round & 8) command(1, 8); mclk += FRAME * (round %% 5) + 777 * round; while (apu_take_samples(test, 1024)) {} }     /* inside a fade */
        StateHandler *sh = sh_init(true, NULL, 0); apu_glue_state(sh);
        memcpy(keep, wram, sizeof keep); uint64_t then = mclk;
        run(a[0]);
        StateHandler *back = sh_init(false, sh->data, sh->offset); apu_glue_state(back);
        if (back->offset != sh->offset) { puts("FAIL: size"); return 1; }
        sh_free(back); memcpy(wram, keep, sizeof keep); mclk = then;
        sound_test_begin(); sound_test_song(round %% 8 + 1); sound_test_samples(test, 1000); sound_test_effect(3); sound_test_samples(test, 1000);
        if (round %% 2) sound_test_stop();
        sound_test_end();
        if (memcmp(wram, keep, sizeof keep)) { puts("FAIL: the sound test changed WRAM"); return 1; }
        run(a[1]);
        if (memcmp(a[0], a[1], sizeof a[0])) {
            int i = 0; while (a[0][i] == a[1][i]) i++;
            printf("FAIL round %%d: sample %%d\n", round, i / 2); return 1; }
        for (int i = 0; i < 200; i++) sh->data[rand() %% sh->offset] = rand();         /* damaged: it only must not crash */
        back = sh_init(false, sh->data, sh->offset); apu_glue_state(back); sh_free(back);
        run(a[1]);
        back = sh_init(false, sh->data, 100); apu_glue_state(back); sh_free(back); sh_free(sh);
        run(a[1]);
        apu_glue_init(); sound_init(); command(3, 1); command(2, 5);
    }
    puts("40 states"); return 0;
}
'''

MEASURE = r'''
/* two pieces of sound: pcm file, first frame, pcm file, first frame, frames -> level difference in dB: whole piece; median of
 * windows of 20 ms, each side on its own; the largest in a third-octave band (Hann windows of 4096) */
#include <complex.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
enum { N = 4096, WINDOW = 641, BANDS = 24 };
static const double PI = 3.14159265358979323846;
static int16_t *load(const char *name, long from, long frames) {
    int16_t *p = malloc(frames * 4 + 4); FILE *f = fopen(name, "rb");
    if (!f || fseek(f, from * 4, SEEK_SET) || fread(p, 4, frames, f) != frames) { printf("FAIL: %s is too short\n", name); exit(1); }
    fclose(f); return p;
}
static double power(const int16_t *p, long frames, int step) {           /* mean square */
    double sum = 0; for (long i = 0; i < frames; i++) sum += (double)p[i * step] * p[i * step]; return sum / frames;
}
static void fft(double complex *x, int n) {
    for (int i = 1, j = 0; i < n; i++) { int bit = n >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) { double complex t = x[i]; x[i] = x[j]; x[j] = t; } }
    for (int size = 2; size <= n; size *= 2) for (int k = 0; k < size / 2; k++) {
        double complex w = cexp(-2 * PI * I * k / size);
        for (int i = k; i < n; i += size) { double complex b = w * x[i + size / 2]; x[i + size / 2] = x[i] - b; x[i] += b; }
    }
}
static void bands(const int16_t *p, long frames, double *db) {
    static double sum[N / 2 + 1]; memset(sum, 0, sizeof sum); static double complex x[N]; long pieces = frames / N;
    for (long w = 0; w < pieces; w++) {
        for (int i = 0; i < N; i++) x[i] = (p[(w * N + i) * 2] + p[(w * N + i) * 2 + 1]) * (0.5 - 0.5 * cos(2 * PI * i / (N - 1)));
        fft(x, N); for (int i = 0; i <= N / 2; i++) sum[i] += creal(x[i]) * creal(x[i]) + cimag(x[i]) * cimag(x[i]);
    }
    for (int b = 0; b < BANDS; b++) {
        int from = 60 * pow(2, b / 3.0) * N / 32040, to = 60 * pow(2, (b + 1) / 3.0) * N / 32040; if (to <= from) to = from + 1;
        double t = 0; for (int i = from; i < to; i++) t += sum[i] / pieces; db[b] = 10 * log10(t + 1);
    }
}
static int up(const void *a, const void *b) { double x = *(double *)a, y = *(double *)b; return x < y ? -1 : x > y; }
int main(int n, char **a) {
    long frames = atol(a[5]), windows = frames / WINDOW * 2; if (frames < N) { puts("FAIL: too short"); return 1; }
    int16_t *p = load(a[1], atol(a[2]), frames), *q = load(a[3], atol(a[4]), frames);
    double *d = malloc(windows * sizeof *d), x[BANDS], y[BANDS], most = 0;
    for (long w = 0; w < windows; w++) { long at = w / 2 * WINDOW * 2 + w % 2; d[w] = fabs(10 * log10((power(p + at, WINDOW, 2) + 100) / (power(q + at, WINDOW, 2) + 100))); }
    qsort(d, windows, sizeof *d, up); bands(p, frames, x); bands(q, frames, y);
    for (int b = 0; b < BANDS; b++) most = fmax(most, fabs(x[b] - y[b]));
    printf("%.6f %.6f %.6f\n", 10 * log10((power(p, frames * 2, 1) + 1e-9) / (power(q, frames * 2, 1) + 1e-9)), (d[windows / 2 - 1] + d[windows / 2]) / 2, most);
    return 0;
}
'''

ANSWERS = r'''
#include "%(here)s/pc/native_sound.c"
#include <setjmp.h>
static jmp_buf power; static long reset_in = -1, asked, resets, tests, states;
static s16 pcm[2 * 1024];
static int round_, bad;
static void fail(const char *what, int n) { printf("FAIL round %%d: %%s (%%d)\n", round_, what, n); if (++bad > 4) exit(1); }
/* instead of COMMON's: no waiting at all */
void hw_write8(u16 r, u8 v) { if (reset_in >= 0 && reset_in-- == 0) longjmp(power, 1); apu_port_write(r & 3, v); }
void hw_write16(u16 r, u16 v) { hw_write8(r, v); hw_write8(r + 1, v >> 8); }
u8 hw_read8(u16 r) { return apu_port_read(r & 3); }
void apu_wait(u8 port, u8 v) { asked++; if (apu_port_read(port) != v) { fail("no answer", v); exit(1); } }
static void ask_for(int c, int p) { RAM8(0x1900) = c; RAM8(0x1902) = p; sound_command(); }
static int most;                              /* loudest sample */
static void play(uint64_t clocks) {
    for (uint64_t end = mclk + clocks; mclk < end;) {
        mclk += end - mclk < FRAME ? end - mclk : FRAME; int k;
        while ((k = apu_take_samples(pcm, 1024))) for (int i = 0; i < 2 * k; i++) if (abs(pcm[i]) > most) most = abs(pcm[i]);
    }
}
static bool play_until(int bits, int frames) { while (hw_read8(0x2143) & bits && frames--) play(FRAME); return !(hw_read8(0x2143) & bits); }
static void quiet(const char *when) {         /* all voices at rest */
    for (int i = 0; i < 8; i++) if (s.voice[i].level) fail(when, i);
}
static void begin(void) { memset(wram, 0, sizeof wram); apu_glue_init(); sound_init(); ask_for(3, 1); }
/* As the game asks (c/kernel.c): a song only after the old one was told to fade, which makes the driver forget its number; 5 after 4.
 * Otherwise the original, too, is silent. */
static bool song, ducked;
static void change(int to, bool wait) {
    if (song) { ask_for(4, 1); if (wait && !play_until(4, 240)) fail("the fade does not end", 0); }
    ask_for(3, 1); ask_for(2, to); song = true; ducked = false;      /* 9 and 10 have no tracks */
}
static u8 keep[0x20000];
int main(int n, char **a) {
    load_rom(); srand(1);
    int rounds = atoi(a[1]);
    for (round_ = 0; round_ < rounds; round_++) {
        if (setjmp(power)) resets++;
        reset_in = -1; song = ducked = false;
        begin();
        for (int i = rand() %% 40; i; i--) {
            switch (rand() %% 12) {
            case 0: case 1: ask_for(1, rand() %% 26 + 1); break;
            case 2: case 3: change(rand() %% 10 + 1, rand() %% 2); break;
            case 4: if (song) { ask_for(4, ducked ? 5 : 4); ducked = !ducked; } break;
            case 5: if (song && rand() %% 2) ask_for(4, rand() %% 3 + 1); else ask_for(4, rand() %% 2 + 9); break;
            case 6: sound_test_begin(); tests++;
                for (int k = rand() %% 5; k; k--) { rand() %% 3 ? sound_test_song(rand() %% 8 + 1) : rand() %% 3 ? sound_test_effect(rand() %% 26 + 1) : sound_test_stop(); sound_test_samples(pcm, rand() %% 1024); }
                sound_test_end(); break;
            case 7: { StateHandler *sh = sh_init(true, NULL, 0); apu_glue_state(sh); memcpy(keep, wram, sizeof keep); states++;
                bool had = song, was = ducked;
                change(rand() %% 8 + 1, false); ask_for(1, 8); play(rand() %% (9 * FRAME)); song = had; ducked = was;
                StateHandler *back = sh_init(false, sh->data, sh->offset); apu_glue_state(back); memcpy(wram, keep, sizeof keep); sh_free(back); sh_free(sh); break; }
            case 8: if (rand() %% 3 == 0) { reset_in = rand() %% 9000; change(rand() %% 8 + 1, false); reset_in = -1; } break;
            }
            if (rand() %% 3) play(rand() %% (rand() %% 4 ? FRAME : 60 * FRAME));
        }
        change(round_ %% 8 + 1, true); play(20 * FRAME); most = 0; play(100 * FRAME);
        if (most < 1000) fail("no song", most);
        if (!(hw_read8(0x2143) & 2)) fail("says no song is playing", 0);
        ask_for(3, 1); play(90 * FRAME); quiet("a voice hangs");
    }
    static const int short_songs[] = { 3, 5, 9, 10 };        /* long silent, or without tracks: a fade must end all the same */
    for (int i = 0; i < 12; i++) {
        round_ = i; begin(); ask_for(3, 1); ask_for(2, short_songs[i %% 4]);
        play(i < 4 ? 0 : i < 8 ? 40 * FRAME : 1500 * FRAME);
        ask_for(4, i %% 3 + 1); if (!play_until(4, 300)) fail("a fade without a song does not end", short_songs[i %% 4]);
    }
    for (int i = 1; i <= 8 + 25; i++) {
        round_ = i; begin(); most = 0;
        if (i <= 8) { ask_for(3, 1); ask_for(2, i); play(6600ull * FRAME); if (i == 3 || i == 5) quiet("the song ends with a note standing"); }
        else { ask_for(1, i - 8); if (!play_until(1, 600)) fail("the effect does not end", i - 8); play(60 * FRAME); quiet("the effect leaves a note"); }
        if (most < 1000 || most >= 32767) fail(i <= 8 ? "loudest sample of the song" : "loudest sample of the effect", most);
    }
    if (!bad) printf("%%d rounds, %%ld answers at once; %%ld resets in a load, %%ld sound tests, %%ld states; 8 songs and 25 effects sound, none clips\n", rounds, asked, resets, tests, states);
    return bad != 0;
}
'''

DIR = os.path.join(HERE, "build", "check_mixer", str(os.getpid()))     # own folder: runs may overlap
def build(name, source, extra=(), flags=(), common=COMMON):
    names = {"here": HERE, "lake": LAKE, "rom": ROM}
    c, exe = os.path.join(DIR, name + ".c"), os.path.join(DIR, name)
    open(c, "w").write(common % names + source % names)
    subprocess.run(["gcc", "-O2", "-g", "-w", "-DUMIHARA_PROGRAM", "-fno-strict-aliasing", "-fwrapv", *flags, "-I", LAKE, "-I", os.path.join(HERE, "pc/snes"), "-o", exe, c,
                    os.path.join(HERE, "c/sound.c"), os.path.join(LAKE, "statehandler.c"), *extra, "-lm"], check=True, env=dict(os.environ, TMPDIR=DIR))
    return exe
JOBS = 6
def lake(*names): return [os.path.join(LAKE, n) for n in names]
def both(jobs):
    out = []
    for i in range(0, len(jobs), JOBS):
        running = [subprocess.Popen(j, env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"), stdout=subprocess.PIPE, text=True) for j in jobs[i:i + JOBS]]
        out += [(p.communicate()[0].strip(), p.returncode) for p in running]
    return out

def check_mixer(seconds):
    exe = build("mixer", MIXER, [os.path.join(HERE, "c/spcdriver.c")] + lake("dsp.c"))
    kinds = list(range(1, 9)) + list(range(100, 124))
    results = both([[exe, str(k), str(seconds)] for k in kinds])
    bad = [(k, r) for k, r in zip(kinds, results) if r[1]]
    print("%s mixer: %d of %d runs the same (8 songs, 24 random)" % ("FAIL" if bad else "PASS", len(kinds) - len(bad), len(kinds)))
    for k, r in bad[:5]: print("  ", k, *r)
    return not bad

def check_state():
    exe = build("state", STATE, [os.path.join(HERE, "c/spcdriver.c")], ["-fsanitize=address,undefined", "-fno-sanitize=alignment"])
    out, code = both([[exe]])[0]
    print("%s state: %s" % ("FAIL" if code or "FAIL" in out else "PASS", out)); return not code

def check_answers():
    common = COMMON[:COMMON.index("void hw_write8")] + COMMON[COMMON.index("void load_rom"):]
    exe = build("answers", ANSWERS, [os.path.join(HERE, "c/spcdriver.c")], common=common)
    out, code = both([[exe, "150"]])[0]
    print("%s answers: %s" % ("FAIL" if code or "FAIL" in out else "PASS", out)); return not code

def notes(log):
    """-> for each voice its notes: sample, pitch, then everything else the voice was set to at that moment"""
    reg, out = {}, [[] for _ in range(8)]
    for t, w in zip(log[::2], log[1::2]):
        r, v = w >> 8, w & 255
        if r == 0x4C and v:
            for i in range(8):
                if v >> i & 1: out[i].append((t, reg.get(i << 4 | 2, 0) | reg.get(i << 4 | 3, 0) << 8, tuple(reg.get(i << 4 | k) for k in (0, 1, 4, 5, 6, 7)) + tuple(reg.get(k, 0) >> i & 1 for k in (0x3D, 0x4D))))
        reg[r] = v
    return out

def report(word, name, ours, original):
    (pcm, a), (pcm0, b) = ours, original
    pairs = [(v, x, y) for v in range(8) for x, y in zip(a[v], b[v])]
    if not pairs: print("FAIL %s: no notes" % name); return False
    differ = [x for x in pairs if x[1][2] != x[2][2]]
    lost = sum(abs(len(x) - len(y)) > 1 for x, y in zip(a, b))        # the end may cut one off
    d = [y[0] - x[0] for _, x, y in pairs]; start = int(statistics.median(d)); ms = [abs(t - start) / 32.04 for t in d]
    cents = max(abs(1200 * math.log2(max(x[1], 1) / max(y[1], 1))) for _, x, y in pairs)
    first = min(x[1][0] for x in pairs)
    length = min(os.path.getsize(pcm) // 4 - first, os.path.getsize(pcm0) // 4 - first - start)
    r = subprocess.run([os.path.join(DIR, "measure"), pcm, str(first), pcm0, str(first + start), str(length)], stdout=subprocess.PIPE, text=True)
    if r.returncode: print("FAIL %s: %s" % (name, r.stdout.strip())); return False
    level, window, band = map(float, r.stdout.split())
    good = not differ and not lost
    print("%s %-17s %d of %d notes set up the same, pitch within %.1f cents, time within %.1f ms (average %.1f); level %+.2f dB, in 20 ms windows +-%.1f (median), in third-octave bands +-%.1f at most; starts %.2f s sooner"
          % (word if good or word != "PASS" else "FAIL", name, len(pairs) - len(differ), len(pairs), cents, max(ms), sum(ms) / len(ms), level, window, band, start / 32040))
    for v, x, y in differ[:2]: print("   voice %d: ours %s, original %s" % (v, x, y))
    return good

def check_song(seconds, only):
    names = {"here": HERE, "lake": LAKE, "rom": ROM}
    source = lambda hooks, clocks: PLAY.replace("%(hooks)s", hooks).replace("%(port_clocks)d", str(clocks))
    open(os.path.join(DIR, "measure.c"), "w").write(MEASURE)
    subprocess.run(["gcc", "-O2", "-w", "-o", os.path.join(DIR, "measure"), os.path.join(DIR, "measure.c"), "-lm"], check=True)
    native = build("native", source(HOOKS_NATIVE, 0), [os.path.join(HERE, "pc/native_sound.c"), os.path.join(HERE, "c/spcdriver.c")])
    real = build("real", source(HOOKS_LAKE, 100), lake("apu.c", "dsp.c", "spc.c") + [os.path.join(HERE, "pc/snes/apu_glue.c")],
                 ["-Wl,--wrap=dsp_write", "-Wl,--wrap=dsp_cycle"])
    later = build("later", source(HOOKS_LAKE, 107), lake("apu.c", "dsp.c", "spc.c") + [os.path.join(HERE, "pc/snes/apu_glue.c")],
                  ["-Wl,--wrap=dsp_write", "-Wl,--wrap=dsp_cycle"])     # the original again, with other timing of the main CPU
    scripts = [("song %d" % n, ["30:3,1", "90:2,%d" % n]) for n in range(1, 9)]
    scripts.append(("effects", ["30:3,1"] + ["%d:1,%d" % (90 + 45 * i, i + 1) for i in range(26)]))
    scripts.append(("song 1 + effects", ["30:3,1", "90:2,1"] + ["%d:1,%d" % (200 + 45 * i, i + 1) for i in range(26)]))
    scripts = [(i, s) for i, s in enumerate(scripts) if not only or i + 1 in only]
    jobs = [[exe, str(seconds * 60)] + [os.path.join(DIR, tag + str(i) + x) for x in (".pcm", ".log")] + script
            for i, (_, script) in scripts for tag, exe in (("native", native), ("real", real), ("later", later))]
    ok = all(code == 0 for _, code in both(jobs))
    for i, (name, script) in scripts:
        side = {}
        for tag in "native", "real", "later":
            log = array.array("I", open(os.path.join(DIR, "%s%d.log" % (tag, i)), "rb").read())
            side[tag] = os.path.join(DIR, "%s%d.pcm" % (tag, i)), notes(log)
        ok &= report("PASS", name, side["native"], side["real"])
        report("  (original against itself)", "", side["later"], side["real"])
        for tag in side:
            for x in ".pcm", ".log": os.unlink(os.path.join(DIR, "%s%d%s" % (tag, i, x)))
    return ok

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("names", nargs="*"); ap.add_argument("--seconds", type=int, default=20); ap.add_argument("--jobs", type=int, default=6)
    a = ap.parse_args(); global JOBS; JOBS = max(1, a.jobs)
    ok = True
    names = [n.partition(":") for n in a.names or ["mixer", "song", "state", "answers"]]
    for name, _, only in names:
        if name not in ("mixer", "song", "state", "answers") or only and name != "song": ap.error("no such part: " + name + _ + only)
    os.makedirs(DIR)
    try:
        for name, _, only in names:
            if name == "mixer": ok &= check_mixer(a.seconds)
            if name == "song": ok &= check_song(a.seconds, [int(x) for x in only.split(",") if x])
            if name == "state": ok &= check_state()
            if name == "answers": ok &= check_answers()
    finally: shutil.rmtree(DIR)
    sys.exit(not ok)
if __name__ == "__main__": main()
