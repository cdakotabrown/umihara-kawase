/* Runs one area's TESTs against captures of the real routine (see test.h, tools/functest.py).
 * usage: prog list | prog run <rom> <capture dir> [name] */
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>
#include "test.h"

u8 wram[0x20000], rom[0x100000];
static Test *tests;
void test_register(Test *t) { t->next = tests; tests = t; }
void hw_write8(u16 reg, u8 v) {}
void hw_write16(u16 reg, u16 v) {}
u8 hw_read8(u16 reg) { return 0; }

typedef struct { u16 a, x, y, s, d; u8 dbr, p; } FileRegs;       /* 12 bytes, then 128 KiB of WRAM */
static u8 in[12 + 0x20000], out[12 + 0x20000];

static int ignored(const Test *t, int a) {
    if (a >= 0x1D00 && a < 0x2000) return 1;                     /* task stacks and task table */
    for (const char *p = t->ignore; *p;) {
        char *e; int lo = strtol(p, &e, 16), hi = lo;
        if (*e == '-') hi = strtol(e + 1, &e, 16);
        if (a >= lo && a <= hi) return 1;
        p = *e == ',' ? e + 1 : e;
        if (!*e) break;
    }
    return 0;
}

static int one(const Test *t, int n) {
    FileRegs fi, fo; memcpy(&fi, in, 12); memcpy(&fo, out, 12);
    memcpy(wram, in + 12, sizeof wram);
    Regs r = { fi.a, fi.x, fi.y, fi.s, fi.d, fi.dbr, fi.p, 0 };
    alarm(5);
    t->fn(&r);
    int bad = 0;
    for (int a = 0; a < 0x20000; a++)
        if (wram[a] != out[12 + a] && !ignored(t, a) && bad++ < 12)
            printf("    sample %d  $%05X: was %02X, game %02X, ours %02X\n", n, a, in[12 + a], out[12 + a], wram[a]);
#define REG(flag, nm, ours, game) if (r.check & flag && (ours) != (game)) { bad++; \
        printf("    sample %d  %s: game %04X, ours %04X\n", n, nm, game, ours); }
    REG(CHECK_A, "A", r.a, fo.a) REG(CHECK_X, "X", r.x, fo.x) REG(CHECK_Y, "Y", r.y, fo.y)
    REG(CHECK_A8, "A.b", r.a & 255, fo.a & 255)
    REG(CHECK_C, "C", r.p & 1, fo.p & 1) REG(CHECK_Z, "Z", r.p >> 1 & 1, fo.p >> 1 & 1) REG(CHECK_N, "N", r.p >> 7, fo.p >> 7)
    if (bad > 12) printf("    sample %d  ... %d differences\n", n, bad);
    fflush(stdout);
    return bad != 0;
}

int main(int argc, char **argv) {
    if (argc < 4) { for (Test *t = tests; t; t = t->next) printf("%06X %s\n", t->addr, t->name); return 0; }
    FILE *f = fopen(argv[2], "rb");
    if (!f || fread(rom, 1, sizeof rom, f) != sizeof rom) { puts("cannot read ROM"); return 2; }
    fclose(f);
    int failed = 0;
    for (Test *t = tests; t; t = t->next) {
        if (argc > 4 && strcmp(argv[4], t->name)) continue;
        char path[600]; snprintf(path, sizeof path, "%s/%06X.cap", argv[3], t->addr);
        int n = 0, bad = 0, changed = 0;
        f = fopen(path, "rb");
        while (f && fread(in, 1, sizeof in, f) == sizeof in && fread(out, 1, sizeof out, f) == sizeof out) {
            for (int a = 0; a < 0x1D00; a++) if (in[12 + a] != out[12 + a]) { changed++; break; }
            fflush(stdout);
            pid_t p = fork(); int st;
            if (!p) _exit(one(t, n));
            waitpid(p, &st, 0);
            if (WIFSIGNALED(st)) printf("    sample %d  died: signal %d (call to an unlinked function, or a loop?)\n", n, WTERMSIG(st));
            bad += st != 0; n++;
        }
        if (f) fclose(f);
        printf("%s %06X %s: %d/%d samples match (%d changed low RAM)\n", !n ? "NODATA" : bad ? "FAIL" : "PASS", t->addr, t->name, n - bad, n, changed);
        failed += bad || !n;
    }
    return failed != 0;
}
