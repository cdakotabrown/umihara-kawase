/* See parity.h; the log is written by tools/lua/u_lockstep.lua, whose header describes its lines. */
#include "parity.h"
#include "host.h"
#include <stdio.h>
#include <stdlib.h>
#include "snes/snes.h"

void nmi_handler(void);

static FILE *log_file;
static char line[256];                               /* the next event not yet used */
static long frame, limit, dump_frame = -1;
static const char *dump_path;
static u8 included[0x20000];                         /* 0xFF, or 0 for WRAM that is not compared */
static int connected = 1;
static u8 apu_value;
static long apu_left;

static void next_line(void) {
    do {
        if (!fgets(line, sizeof line, log_file)) strcpy(line, "E");
    } while (!strchr("XKPANMYE", line[0]) || (line[1] != ' ' && line[0] != 'E'));
}

static void finish(int status) { fflush(NULL); exit(status); }

/* who asked, for tools/pclockstep.py, which turns the offsets into function names */
#ifdef __GLIBC__
#include <execinfo.h>
#include <signal.h>
static void print_callers(void) {
    void *at[16];
    fflush(stdout);
    backtrace_symbols_fd(at, backtrace(at, 16), 2);
}
static void hung(int sig) {
    printf("PARITY HANG %ld the program was still running\n", frame + 1);
    print_callers();
    _Exit(1);
}
static void watch_for_hangs(void) { signal(SIGTERM, hung); }        /* tools/pclockstep.py loses patience */
#else
static void print_callers(void) {}
static void watch_for_hangs(void) {}
#endif

static void out_of_step(const char *what) {
    line[strcspn(line, "\r\n")] = 0;
    printf("PARITY SYNC %ld %s; next in the log: %s\n", frame + 1, what, line);
    print_callers();
    finish(1);
}

static long video_checks, video_skipped;
static void end_of_log(void) {
    printf("PARITY OK %ld video %ld skipped %ld\n", frame, video_checks, video_skipped);
    finish(0);
}

/* Uploads that the game did in the middle of this frame's logic, logged with the place where it was interrupted. They are
 * repeated where the C gets to the same place: `from..to` is the code that comes next, and as much waits in the VRAM queue. */
enum { ANYWHERE = 0x800000, QUEUE_END = 0x02F2 };    /* anywhere: the next event is behind them in the log, so they are due */
static void repeat_uploads(u32 from, u32 to) {
    for (; line[0] == 'N'; next_line()) {
        unsigned at = 0, queue = 0;
        sscanf(line + 1, "%x %x", &at, &queue);
        at &= 0x7FFFFF;
        if (at < from || at >= to || (to != ANYWHERE && queue && queue != RAM16(QUEUE_END))) return;
        nmi_handler();
    }
}
void host_long_work(u32 from, u32 to) { if (host_parity) repeat_uploads(from & 0x7FFFFF, to & 0x7FFFFF); }

bool parity_open(const char *path) {
    char *ask = getenv("PARITY_DUMP"), *comma;        /* "frame,file": parity_dump_at without help from the host */
    if (ask && (comma = strchr(ask, ','))) parity_dump_at(atol(ask), comma + 1);
    watch_for_hangs();
    log_file = fopen(path, "r");
    if (!log_file) return false;
    memset(included, 0xFF, sizeof included);
    for (next_line(); line[0] == 'X'; next_line()) {
        unsigned a, b;
        if (sscanf(line + 1, "%x %x", &a, &b) != 2 || a >= sizeof wram) return false;
        for (; a <= b && a < sizeof wram; a++) included[a] = 0;
    }
    return line[0] == 'P' || line[0] == 'K';
}

void parity_read_pads(u16 *joy1, u16 *joy2, u8 *nmis) {
    unsigned j1, j2, conn, count, at, value;
    if (line[0] == 'E') end_of_log();
    for (; line[0] == 'K' && sscanf(line, "K %x %x", &at, &value) == 2; next_line())
        if (at < sizeof wram) wram[at] = value;       /* the scenario's changes, made where the game's were */
    if (sscanf(line, "P %x %x %u %x", &j1, &j2, &conn, &count) != 4) out_of_step("pads read");
    *joy1 = j1; *joy2 = j2; *nmis = count;
    connected = conn;
    next_line();
    repeat_uploads(0x008000, 0x008178);               /* before the game's task went on, */
    static const u32 after_yield[] = { 0x008640, 0x008786, 0x00EB52, 0x00EC25, 0x02C906 };     /* or just after: loops that... */
    for (int i = 0; i < 5; i++) repeat_uploads(after_yield[i], after_yield[i] + 7);            /* ...now take "frame ready" back */
}

u8 parity_joyser(int port) { return connected >> port & 1; }

u8 parity_apuio3(void) {
    if (!apu_left) {
        repeat_uploads(0, ANYWHERE);
        if (line[0] == 'E') end_of_log();
        unsigned v;
        if (sscanf(line, "A %x %ld", &v, &apu_left) != 2) out_of_step("$2143 read more often than by the game");
        apu_value = v;
        next_line();
    }
    apu_left--;
    return apu_value;
}

/* The game's NMIs that upload in mid-logic nearly all come while it waits for the sound CPU to take a song. */
void parity_apu_wait(void) { repeat_uploads(0x1D8000, 0x1DA000); }

static u32 hash(const u8 *p, u32 size, const u8 *mask) {
    u32 h = 0;
    for (u32 i = 0; i < size; i += 4) {
        u32 w, m = 0xFFFFFFFF;
        memcpy(&w, p + i, 4);
        if (mask) memcpy(&m, mask + i, 4);
        h = h * 31 + (w & m);
    }
    return h;
}

static void dump(void) {
    FILE *f = fopen(dump_path, "wb");
    if (!f) { perror(dump_path); finish(2); }
    fwrite(wram, 1, sizeof wram, f);
    fwrite(vram, 1, sizeof vram, f);
    fwrite(cgram, 1, sizeof cgram, f);
    fwrite(oam, 1, sizeof oam, f);
    fwrite(sram, 1, sizeof sram, f);
    fclose(f);
    finish(0);
}

void parity_yield(void) {
    /* What is left was not repeated at its place: what it uploads may have changed since. If video memory differs now, that proves
     * nothing; it is counted as skipped. */
    bool unsure = line[0] == 'N';
    repeat_uploads(0, ANYWHERE);
    if (unsure) { memcpy(vram, snes.vram, sizeof vram); memcpy(cgram, snes.cgram, sizeof cgram); memcpy(oam, snes.oam, sizeof oam); }
    if (line[0] == 'E') end_of_log();
    bool dumping = frame + 1 == dump_frame, menu_differs = false;
    if (line[0] == 'M' && !apu_left) {                /* only inside the replay menu: its list and blinking counter */
        u32 h = 0;
        for (int a = 0xD0; a <= 0xDB; a++) if (a != 0xD6 && a != 0xD7) h = h * 31 + wram[a];
        for (int a = 0xE0; a <= 0xE1; a++) h = h * 31 + wram[a];
        menu_differs = h != strtoul(line + 1, NULL, 16);
        next_line();
    }
    if (!dumping && (apu_left || line[0] != 'Y')) out_of_step("$2143 read less often than by the game");
    frame++;
    if (dumping) dump();

    static int tracing = -1;                          /* PARITY_TRACE=1: where the run gets to */
    if (tracing < 0) tracing = getenv("PARITY_TRACE") != NULL;
    static u16 shown[3];
    u16 now[3] = { wram[0x25B], RAM16(0x0204), RAM16(0x0202) & 0xCA02 };       /* over, cleared, ending, paused, boss beaten */
    if (tracing && memcmp(shown, now, sizeof now)) {
        memcpy(shown, now, sizeof now);
        printf("%ld: field id %02X game flags %04X stage flags %04X lives %02X time %d\n", frame, now[0], now[1], now[2], wram[0x25A], RAM16(0x0252));
    }

    long n;
    unsigned want[7];
    static const char *const names[7] = { "low", "7E", "7F", "vram", "cgram", "oam", "sram" };
    int parts = sscanf(line, "Y %ld %x %x %x %x %x %x %x", &n, &want[0], &want[1], &want[2], &want[3], &want[4], &want[5],
                       &want[6]) - 1;
    if ((parts != 1 && parts != 7) || n != frame) out_of_step("frame numbers differ (damaged log?)");
    u32 have[7] = { hash(wram, 0x2000, included) };
    if (parts > 1) {                                  /* the big ones only every few frames */
        have[1] = hash(wram + 0x2000, 0xE000, included + 0x2000);
        have[2] = hash(wram + 0x10000, 0x10000, included + 0x10000);
        have[3] = hash(vram, sizeof vram, NULL);
        have[4] = hash(cgram, sizeof cgram, NULL);
        have[5] = hash(oam, sizeof oam, NULL);
        have[6] = hash(sram, sizeof sram, NULL);
        unsure = unsure && (have[3] != want[3] || have[4] != want[4] || have[5] != want[5]);
        if (unsure) video_skipped++; else video_checks++;
    }
    if (dump_frame < 0) {
        bool differs = menu_differs;
        if (differs) printf("PARITY DIFF %ld menu", frame);
        for (int i = 0; i < parts; i++) {
            if (have[i] == want[i] || (unsure && i >= 3 && i <= 5)) continue;
            if (!differs) printf("PARITY DIFF %ld", frame);
            printf(" %s", names[i]);
            differs = true;
        }
        if (differs) { putchar('\n'); finish(1); }
    }
    if (limit && frame >= limit) end_of_log();
    next_line();
}

/* host_draw() leaves everything but the pixels as it was; the picture for the player is already done */
void parity_uploaded(void) {
    static long every = -1;
    static const char *folder;
    if (every < 0) {
        char *ask = getenv("PARITY_BEFORE"), *comma = ask ? strchr(ask, ',') : NULL;
        every = comma ? atol(ask) : 0;
        folder = comma ? comma + 1 : NULL;
    }
    if (every <= 0 || !ppu_fb || !frame || frame % every) return;
    char path[600];
    snprintf(path, sizeof path, "%s/%ld.before", folder, frame);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); finish(2); }
    host_draw();
    for (int i = 0; i < 256 * 224; i++) { fputc(ppu_fb[i] >> 16, f); fputc(ppu_fb[i] >> 8, f); fputc(ppu_fb[i], f); }
    fclose(f);
}

long parity_frame(void) { return frame; }
void parity_limit(long frames) { limit = frames; }
void parity_dump_at(long n, const char *path) { dump_frame = n; dump_path = path; }
