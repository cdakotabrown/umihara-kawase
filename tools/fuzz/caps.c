/* Coverage-guided fuzzing of every functest TEST, starting from its captures: C against the ROM's own code (objects/emu.c).
 * A call starts from the registers and WRAM of a captured entry and changes a few of the values the routine reads. A state that makes
 * the ROM run instructions not seen before joins the captures as a starting point, so rare branches are reached step by step.
 * usage: caps <calls per routine> [part/parts] [seed] [name of a TEST, or -]     run by run.sh; env EMU_COVER: map of what was compared,
 *   CAPS_DUMP: folder for states that differ
 * States the game cannot produce are described, with the reason, in possible() below. */
#include "objects/emu.h"
#include "../../c/tests/test.h"
#include <setjmp.h>
#include <stdint.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
u8 rom[0x100000], wram[0x20000];
static Test *tests;
void test_register(Test *t) { t->next = tests; tests = t; }
void hw_write8(u16 reg, u8 v) {}
void hw_write16(u16 reg, u16 v) {}
u8 hw_read8(u16 reg) { return 0; }

typedef struct { u16 a, x, y, s, d; u8 dbr, p, wram[0x20000]; } State;
enum { STARTS = 60, CAPTURES = 24, LISTED = 30000 };
static State *start[STARTS]; static int starts;
static u8 out[sizeof(State)], ignore[0x20000], watch[0x20000], is_listed[0x20000], covered[0x100000];
static int listed[LISTED], count;                       /* the WRAM bytes the routine has been seen to read */
static State now;
static u32 seed = 1;
static u32 rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }

static sigjmp_buf back;
static void on_signal(int s) { siglongjmp(back, s); }

static void set_ignore(const Test *t) {
    memset(ignore, 0, sizeof ignore);
    memset(ignore + 0x1D00, 1, 0x300);
    for (const char *p = t->ignore; *p;) {
        char *e; int lo = strtol(p, &e, 16), hi = lo;
        if (*e == '-') hi = strtol(e + 1, &e, 16);
        for (int a = lo; a <= hi; a++) ignore[a] = 1;
        p = *e == ',' ? e + 1 : e;
        if (!*e) break;
    }
}

#define W(a) (*(u16 *)&now.wram[a])
#include "possible.h"

/* The numbers the routine compares with, adds and subtracts, from the instructions seen so far: what makes rare branches go */
static u16 number[256]; static int numbers;
static void collect_number(int o) {
    int op = rom[o], k = 0;
    if (op != 0xC9 && op != 0xC0 && op != 0xE0 && op != 0xE9 && op != 0x69 && op != 0x89) return;
    u16 v = rom[o + 1] | rom[o + 2] << 8;              /* of an 8-bit instruction the high byte is wrong; the low one is used too */
    while (k < numbers && number[k] != v) k++;
    if (k == numbers && numbers < 256) number[numbers++] = v;
}

static u16 changed_value(u16 v, u16 other) {
    if (numbers && rnd() % 3 == 0) {
        u16 c = number[rnd() % numbers] + rnd() % 3 - 1;
        switch (rnd() % 6) {
        case 0: return (v & 0xFF00) | (c & 0xFF);
        case 1: return (v & 0xC000) | (c & 0x3FFF);
        case 2: return c & 0xFF;
        case 3: return v ^ c;
        default: return c;
        }
    }
    switch (rnd() % 8) {
    case 0: case 1: return other;
    case 2: return v + rnd() % 17 - 8;
    case 3: return v + rnd() % 513 - 256;
    case 4: return v ^ 1 << rnd() % 16;
    case 5: return rnd() % 4 ? rnd() % 8 : 0;
    case 6: return rnd() % 256;
    default: return rnd() % 3 ? -v : rnd();
    }
}

/* $82 is left over from other routines; the only birth handler that takes its slot from there ($CDF0) belongs to a class that no
 * thrower of the 64 fields uses: check_leftovers.py birth_slots */
static int left_over(u32 address, int a) { return address == 0x81CC76 && (a == 0x82 || a == 0x83); }

/* Rules that possible.h does not have. The crab counts its state's low byte from 0 to 5, plus $08 and $80; with $FF the original's
 * increment would reach the round in the high byte. An anemone aims with $805A counted down to $8001 and then shoots
 * ($81B47A, $81B577), so $8000 does not occur. The rod's angle is an even number up to 32: all who write it
 * ($809A42, $809A84, $80A4DB, $80A50A, $80A5BD, $80A5DD, $80BE80) mask with $1E or store 32 or 0. The
 * hook's angle is a multiple of 4. */
/* 1 = the game cannot get into this state; each line says why. Differences from such states are no errors of the C. */
static int odd(u32 address) {
    if (address == 0x80B86E && now.wram[0xCC]) {                                 /* a line stretched to 16 times its length: it snaps long before */
        int dx = abs(W(0x0088) - W(0x008C)), dy = abs(W(0x008A) - W(0x008E));
        if ((dx > dy ? dx : dy) + 1 >= 16 * now.wram[0xCC]) return 1;
    }
    for (int i = 0; i < 16; i += 4) if ((W(0x026E) >> i & 15) > 9) return 1;           /* the clock is BCD, minutes and seconds; fields give 10 minutes at most */
    if ((W(0x026E) & 0xFF) > 0x59 || W(0x026E) >= 0x9900) return 1;
    if (address == 0x80BEA2) {
        if ((W(0x0608) & 0x6000) == 0x6000) return 1;      /* the line is cast or attached, never both: every write of one ($80C4B3 and its like) takes away the other with #$9FFF */
        if (W(0x0608) & 0x8000 && (u16)(W(0x0500) + 1) > 513) return 1;                  /* the hook of a line that is out: it is let go at the map's sides ($80C3C9), so it stands at -1 to 512 */
        if (W(0x0508) & 0xB800) return 1;                  /* the hook: angle, slot and NODE_MOVED; the cast writes the whole word ($80BF73), nothing sets the other bits */
        for (int k = 1; k < 8; k++) if (now.wram[0x0470 + k] & 1) return 1;              /* ground that cuts lines: nothing in the game sets it: $0470 gets $80, $60, $A0, $4C and 0 ($828599-$8285EA, $829E5B, $82804E) */
    }
    if (W(0x0402) > 3 * 64) return 1;                      /* how far she stands above the ground of a slope: BodyMove, the only writer, leaves 0 to 3 pixels ($818F2C); none in 1394 captures has more */
    if (address >= 0x819A00 && address < 0x81D000 && W(0x00A2) > 3 * 64) return 1;      /* the same for the creature being handled, */
    if (W(0x0420) > 0xFE) return 1;                        /* the girl's picture: there are not that many */
    if (W(0x0616) & 1 || W(0x0616) > 32) return 1;         /* the rod: 0-30, even, or 32 at rest (rod_angle in c/playermove.c) */
    if (W(0x0508) & 3) return 1;                           /* the hook's angle: always masked with $FC */
    for (int o = 0x0800; o < 0x09F8; o += 42) {
        if (!(W(o) & 0x8000)) continue;
        if (!W(o + 0x1A)) return 1;                        /* an object without a class: the class is written first ($81CCF0, the only writer; the one empty slot that is ever thrown from is in DIFFERENCES of coverage.py) */
        if (W(o + 2) > 3 * 64) return 1;                   /* and for the others */
        if (W(o + 0x1A) == 0xD89C && W(o + 0x20) & 0x70) return 1;                      /* the crab's state: bits 0-2, 7-11 and 15 only */
        u16 update = rom[0x8000 | W(o + 0x1A) & 0x7FFF] | rom[0x8000 | (W(o + 0x1A) + 1) & 0x7FFF] << 8;
        if ((update == 0xB421 || update == 0xB428 || update == 0xB42F) && W(o + 0x22) == 0x8000) return 1;   /* an anemone's timer: it shoots and starts again in the frame it gets there */
    }
    return 0;
}

/* no room: every free place of a pool becomes a copy of one that is taken (objects at $0800, critters at $0A00) */
static void fill_pool(int from, int size, int places) {
    int taken = -1;
    for (int i = rnd() % places, k = 0; k < places; k++, i = (i + 1) % places) if (W(from + i * size) & 0x8000) { taken = i; break; }
    if (taken < 0) return;
    for (int i = 0; i < places; i++) if (!(W(from + i * size) & 0x8000)) memcpy(&now.wram[from + i * size], &now.wram[from + taken * size], size);
}

/* Situations that chance does not find. 1: made, and possible although possible.h allows it only near the captured one. */
static int arrange(u32 address) {
    u16 c = W(0x0090);
    if (address == 0x81DBD3 && c >= 0x0A00 && c < 0x0B80 && rnd() % 8 == 0) {     /* a minnow swims out at the side and comes in at the other */
        W(c + 4) = rnd() % 2 ? 0x8400 + rnd() % 64 - 32 : 0xFC00 + rnd() % 64 - 32; return 1; }
    if (address == 0x81E6A3 && c >= 0x0A00 && c < 0x0B80 && rnd() % 4 == 0) {     /* a ball creeps over a corner the line bends round */
        int nodes = 2 + rnd() % 5, k = rnd() % nodes;
        W(0x0600) = nodes * 16; W(0x0608) = 0xC000;
        for (int i = 0; i <= nodes; i++) { int n = 0x0500 + 16 * i; W(n + 8) = i ? 0x8000 : 0; W(n + 10) = rnd() % 200; }
        W(0x050C + 16 * k) = (W(c + 4) >> 6) + rnd() % 3 - 1; W(0x050E + 16 * k) = ((u16)(W(c + 6) - 0x4000) >> 6) + rnd() % 3 - 1;
        return 1; }
    if (address == 0x80B86E && rnd() % 8 == 0) {                                  /* a piece of line across an edge of the screen */
        W(0x0088) = 200 + rnd() % 90; W(0x008C) = 200 + rnd() % 90; W(0x008A) = rnd() % 224; W(0x008E) = rnd() % 224; return 1; }
    if (address == 0x80BEA2 && (W(0x0608) & 0xE000) == 0xA000 && rnd() % 4 == 0) {  /* the flying hook meets a creature in a narrow gap: moving ground cuts the line */
        int c = 0x0800 + 42 * (rnd() % 12), x = W(0x0500) & 0x1FF, y = W(0x0502) & 0x1FF;
        if (!(W(c) & 0x8000) || W(c + 0x1A) < 0xD400) return 0;
        W(c) &= ~0x1000; W(c + 0x0C) = x + rnd() % 9 - 4; W(c + 0x0E) = y - W(c + 0x28) + rnd() % 9 - 4; W(0x0508) &= 0x40FC;    /* in flight it is on no platform */
        for (int k = 0; k < 9; k++) if (k != 4 && rnd() % 2) {
            int column = (x >> 3) + k % 3 - 1, row = (y + 0x20 >> 3) + k / 3 - 1;
            if (column >= 0 && column < 64 && row >= 0 && row < 72) now.wram[0x4000 + row * 64 + column] = 0x40 | rnd() % 8; }
        return 0; }      /* the rest of the state has to be possible all the same */
    if (address == 0x80972F && W(0x0400) & 0x1000 && rnd() % 4 == 0) {            /* climbing onto a ledge, ground closes in on her, or the ledge has moved */
        int column = W(0x0404) >> 9, row = (u16)(W(0x0406) - 0x4000 + 0x0800) >> 9;
        for (int k = 0; k < 15; k++) if (rnd() % 3 == 0) {
            int c = column + k % 3 - 1, r = row + k / 3 - 2;
            if (c >= 0 && c < 64 && r >= 0 && r < 72) now.wram[0x4000 + r * 64 + c] = rnd() % 4 ? 0x40 : 0; }
    }
    if (address == 0x80972F && rnd() % 16 == 0) { W(0x042A) = 0xFA00 + rnd() % 0x80; W(0x0426) = 1 + rnd() % 15; }          /* hanging far over an edge */
    if (address == 0x80E990 && rnd() % 4 == 0) {                                  /* a second passes; the clock warns at some */
        static const u16 at[] = { 0x21, 0x31, 0x12, 0x11, 0x01, 0x00, 0x100, 0x1000 };
        now.wram[0x026D] = 1; W(0x0202) &= ~0x0400; W(0x026E) = at[rnd() % 8]; return 1; }
    return 0;
}

static int touched[16], touches;
static void change(const Test *t) {
    touches = 0;
    int full = t->addr >= 0x81CB6D && t->addr < 0x81D000 ? 4 : 24;
    if (rnd() % full == 0) fill_pool(0x0800, 42, 12);
    if (rnd() % 24 == 0) fill_pool(0x0A00, 32, 12);
    for (int n = rnd() % 5 + (rnd() % 8 == 0 ? rnd() % 6 : 0); n > 0; n--) {
        const State *other = start[rnd() % starts];
        if (!count && fixed_registers(t->addr)) return;
        if (!count || (rnd() % 12 == 0 && !fixed_registers(t->addr))) {
            u16 *r[] = { &now.a, &now.x, &now.y }; const u16 o[] = { other->a, other->x, other->y };
            int k = rnd() % 3; *r[k] = changed_value(*r[k], o[k]);
            if (now.p & 0x10) now.x &= 255, now.y &= 255;
            touched[touches++] = -1 - k; continue;
        }
        /* low RAM decides, the maps and tables above it are data: favour the former */
        int a; for (int tries = 0; a = listed[rnd() % count], a >= 0x2000 && ++tries < 6;);
        if (frozen(a) || left_over(t->addr, a)) continue;
        if (a >= 0x4000 && a < 0x5200) {                    /* terrain: only what a map has somewhere */
            now.wram[a] = other->wram[0x4000 + rnd() % 0x1200]; touched[touches++] = a; continue; }
        if (a < 0x1FFFF && is_listed[a + 1] && !(a & 1) && !frozen(a + 1)) W(a) = changed_value(W(a), other->wram[a] | other->wram[a + 1] << 8);
        else now.wram[a] = changed_value(now.wram[a], other->wram[a]);
        touched[touches++] = a;
    }
}

int main(int argc, char **argv) {
    FILE *f = fopen("baserom/umihara.sfc", "rb");
    if (argc < 2 || !f || fread(rom, 1, sizeof rom, f) != sizeof rom) return 2;
    fclose(f);
    const char *dump = getenv("CAPS_DUMP");
    int calls = atoi(argv[1]), part = 0, parts = 1, index = 0, routines = 0, different = 0;
    if (argc > 2) sscanf(argv[2], "%d/%d", &part, &parts);
    u32 seed0 = (argc > 3 ? atoi(argv[3]) : 0) * 7919 + 12345;
    struct sigaction sa = { .sa_handler = on_signal, .sa_flags = SA_NODEFER };
    sigaction(SIGSEGV, &sa, 0); sigaction(SIGALRM, &sa, 0); sigaction(SIGFPE, &sa, 0); sigaction(SIGBUS, &sa, 0); sigaction(SIGABRT, &sa, 0);
    setvbuf(stdout, 0, _IOLBF, 0);
    for (int i = 0; i < STARTS; i++) start[i] = malloc(sizeof(State));
    for (Test *t = tests; t; t = t->next) {
        if (argc > 4 && strcmp(argv[4], "-") && strcmp(argv[4], t->name)) continue;
        if (index++ % parts != part || skipped(t->addr)) continue;
        char path[300]; sprintf(path, "build/cap/%06X.cap", t->addr);
        starts = 0;
        if ((f = fopen(path, "rb"))) {
            while (starts < CAPTURES && fread(start[starts], 1, sizeof(State), f) == sizeof(State) && fread(out, 1, sizeof out, f) == sizeof out) starts++;
            fclose(f);
        }
        if (!starts) continue;
        set_ignore(t); seed = seed0;
        memset(is_listed, 0, sizeof is_listed); count = numbers = 0;
        int same = 0, bad = 0, no_return = 0, refused = 0, gave_up = 0, before = starts;
        /* a routine that takes long gets fewer calls: the limit is on instructions */
        for (long n = 0, work = 0; n < calls && work < calls * 20000L; n++) {
            const State *from = start[n < before ? n : rnd() % starts]; now = *from;
            touches = 0;
            int arranged = 0;
            if (n >= before) change(t), arranged = arrange(t->addr);
            if (n >= before && (odd(t->addr) || (!possible(t->addr, from) && !arranged))) { refused++; continue; }
            memcpy(emem, now.wram, sizeof emem); memset(watch, 0, sizeof watch); emu_watch = watch;
            memset(emu_seen, 0, sizeof emu_seen);
            E = (ECpu){ now.a, now.x, now.y, now.s, now.d, 0, t->addr >> 16, now.dbr, now.p };
            int failed = emu_until_return(t->addr, 400000);
            work += emu_steps;
            if (failed) { no_return++; continue; }
            if ((s16)(E.s - now.s) > 3) { gave_up++; continue; }     /* $80BE93: unwinds to the caller of LineFrame; seen there */
            memcpy(wram, now.wram, sizeof wram);
            Regs r = { now.a, now.x, now.y, now.s, now.d, now.dbr, now.p, 0 };
            int sig = sigsetjmp(back, 1);
            if (!sig) { alarm(3); t->fn(&r); }
            alarm(0);
            int d = sig != 0;
            if (sig && bad < 3) printf("  %s #%ld: signal %d\n", t->name, n, sig);
            for (int a = 0; a < 0x20000; a++) if (wram[a] != emem[a] && !ignore[a] && d++ < 8 && bad < 3)
                printf("  %s #%ld $%05X was %02X game %02X ours %02X\n", t->name, n, a, now.wram[a], emem[a], wram[a]);
#define REG(flag, reg, ours, game) if (r.check & flag && (ours) != (game)) { if (bad < 3) printf("  %s #%ld %s game %04X ours %04X\n", t->name, n, reg, game, ours); d++; }
            REG(CHECK_A, "A", r.a, E.a) REG(CHECK_X, "X", r.x, E.x) REG(CHECK_Y, "Y", r.y, E.y) REG(CHECK_A8, "A.b", r.a & 255, E.a & 255)
            REG(CHECK_C, "C", r.p & 1, E.p & 1) REG(CHECK_Z, "Z", r.p >> 1 & 1, E.p >> 1 & 1) REG(CHECK_N, "N", r.p >> 7, E.p >> 7)
            if (d) {
                if (dump) {                     /* the state, as a capture (entry twice): for replay_caps.c or a debugger */
                    sprintf(path, "%s/%06X.%d.cap", dump, t->addr, bad); f = fopen(path, "wb");
                    fwrite(&now, 1, sizeof now, f); fwrite(&now, 1, sizeof now, f); fclose(f);
                }
                if (bad++ < 3) {
                    printf("    changed:");
                    for (int i = 0; i < touches; i++) if (touched[i] < 0) printf(" %c", "AXY"[-1 - touched[i]]); else printf(" $%05X=%04X", touched[i], W(touched[i]));
                    printf("   A=%04X X=%04X Y=%04X\n", now.a, now.x, now.y);
                }
                continue;
            }
            same++;
            int fresh = 0;
            for (int o = 0; o < 0x100000; o += 8) if (*(uint64_t *)&emu_seen[o]) for (int k = 0; k < 8; k++)
                if (emu_seen[o + k] && !covered[o + k]) covered[o + k] = fresh = 1;
            for (int o = 0; fresh && o < 0x100000; o += 8) if (*(uint64_t *)&emu_seen[o]) for (int k = 0; k < 8; k++) if (emu_seen[o + k]) collect_number(o + k);
            if (fresh && n >= before) *start[starts < STARTS ? starts++ : before + rnd() % (STARTS - before)] = now;
            if (fresh || n < 200) for (int a = 0; a < 0x20000; a++)
                if (watch[a] == 1 && !is_listed[a] && count < LISTED) is_listed[a] = 1, listed[count++] = a;
        }
        printf("fuzz %06X %-24s ok %d bad %d no return %d gave up %d impossible %d starts %d+%d\n", t->addr, t->name, same, bad, no_return, gave_up, refused, before, starts - before);
        routines++; different += bad != 0;
    }
    if (getenv("EMU_COVER") && (f = fopen(getenv("EMU_COVER"), "wb"))) { fwrite(covered, 1, sizeof covered, f); fclose(f); }
    printf("%d routines, %d with differences\n", routines, different);
    return 0;
}
