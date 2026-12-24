/* Sees every read of rom[], for tools/check_assets.py. The game is compiled with -fsanitize=kernel-address and every check as a
 * call (the options are in check_assets.py), without the sanitizer's own runtime: the compiler then calls
 * __asan_load*_noabort(address) before every read, through rom8 or through a pointer into rom[] alike, and these are the
 * functions below. No line of the game knows about it. Environment:
 *   ASSET_READS=file   write 1 MiB at the end, one byte per ROM byte: 1 = read
 *   ASSET_STRICT=1     stop with status 3 at the first read outside the catalogue (cfg/assets.txt), or at a vector whose angle is
 *                      not in the pak (the ordinary build computes that angle)
 * And a run that makes no progress for 8 seconds of its own time stops with status 4 and says where it is. */
#include <signal.h>
#include <sys/time.h>
#include <stdio.h>
#include <stdlib.h>
#include <execinfo.h>
#include "../pc/assets.h"
#include "../pc/host.h"
#include "../pc/state.h"

static u8 seen[sizeof rom], allowed[sizeof rom];
static bool strict, playing;                             /* playing: the pak is loaded, and `allowed` is what is really in it */

static void write_reads(void) {
    FILE *f = fopen(getenv("ASSET_READS"), "wb");
    if (f) { fwrite(seen, 1, sizeof seen, f); fclose(f); }
}
static void where(void) {
    void *stack[24];
    backtrace_symbols_fd(stack, backtrace(stack, 24), 2);
}
static void angle_outside(u16 index) {
    fprintf(stderr, "read outside the catalogue: far angle %u, frame %lu\n", index, host_yields);
    where();
    _Exit(3);
}
static void tick(int number) {
    static unsigned long last;
    static int idle;
    (void)number;
    if (host_yields != last || !host_yields) { last = host_yields; idle = 0; return; }
    if (++idle < 8) return;
    fprintf(stderr, "no progress at frame %lu\n", host_yields);
    where();
    _Exit(4);
}
__attribute__((constructor)) static void begin(void) {
    signal(SIGVTALRM, tick);
    setitimer(ITIMER_VIRTUAL, &(struct itimerval){ { 1, 0 }, { 1, 0 } }, NULL);
    strict = getenv("ASSET_STRICT") != NULL;
    if (strict) { assets_catalogue_map(allowed); assets_outside = angle_outside; }
    if (getenv("ASSET_READS")) atexit(write_reads);
}
static void rom_read(uintptr_t at, size_t n) {
    uintptr_t o = at - (uintptr_t)rom;
    if (o >= sizeof rom) return;
    for (size_t i = 0; i < n && o + i < sizeof rom; i++) {
        seen[o + i] = 1;
        if (!strict || allowed[o + i]) continue;
        if (!playing) { assets_catalogue_map(allowed); if (allowed[o + i]) continue; }     /* an edited pak has other places */
        fprintf(stderr, "read outside the catalogue: $%02X%04X (%zu bytes), frame %lu\n", (unsigned)((o + i) >> 15 | 0x80),
                (unsigned)((o + i) & 0x7FFF) | 0x8000, n, host_yields);
        where();
        _Exit(3);
    }
}
#define LOAD(n) void __asan_load##n##_noabort(uintptr_t a) { rom_read(a, n); } void __asan_store##n##_noabort(uintptr_t a) { (void)a; }
LOAD(1) LOAD(2) LOAD(4) LOAD(8) LOAD(16)
void __asan_loadN_noabort(uintptr_t a, size_t n) { rom_read(a, n); }
void __asan_storeN_noabort(uintptr_t a, size_t n) { (void)a; (void)n; }
void __asan_handle_no_return(void) {}
/* the compiler does not check these three: the watching build calls them for real (-fno-builtin) and is linked with --wrap for them */
void *__wrap_memcpy(void *to, const void *from, size_t n) {
    rom_read((uintptr_t)from, n);
    for (size_t i = 0; i < n; i++) ((volatile u8 *)to)[i] = ((const u8 *)from)[i];
    return to;
}
void *__wrap_memmove(void *to, const void *from, size_t n) {
    if (to <= from) return __wrap_memcpy(to, from, n);
    rom_read((uintptr_t)from, n);
    while (n--) ((volatile u8 *)to)[n] = ((const u8 *)from)[n];
    return to;
}
int __wrap_memcmp(const void *a, const void *b, size_t n) {
    const u8 *p = a, *q = b;
    rom_read((uintptr_t)a, n); rom_read((uintptr_t)b, n);
    for (size_t i = 0; i < n; i++) if (p[i] != q[i]) return p[i] - q[i];
    return 0;
}
/* pc/coro.c tells a sanitizer about its stacks */
void __sanitizer_start_switch_fiber(void **save, const void *bottom, size_t size) { (void)save; (void)bottom; (void)size; }
void __sanitizer_finish_switch_fiber(void *save, const void **bottom, size_t *size) { (void)save; (void)bottom; (void)size; }
void __asan_unpoison_memory_region(void const volatile *a, size_t n) { (void)a; (void)n; }

/* ---- a player who gets everywhere. ASSET_GUIDE=mode:seed:argument; all start a game and press random buttons, except idle and monkey
 *   idle          nothing: title and demonstrations
 *   tour:1:06,3C  700 frames in each of these fields
 *   doors:1:2F    begin in this field, then stand in front of door 0 every time, to the ending if it leads there
 *   far:1:0A      stay in this field; hold the girl in one of its corners half of the time, so that all who aim do it from far away
 *   monkey:1      title, menus, replays: keys that make sense there; now and then the last life is lost
 *   song:1:07     the title plays this song, and from frame 400 on every effect there is, one after the other
 * ASSET_SAVE=N,file saves a state at logic frame N and prints the buttons held in it: a hang at frame N can then be repeated by
 * any build (umihara_headless --state-load file --keys N:buttons) without the guide.
 * Linked with --wrap for frontend_checkpoint, frontend_pad, replay_menu_screen and sound_command, so that headless.c need not know. */
void __real_frontend_checkpoint(void);
u16 __real_frontend_pad(int player);
void __real_replay_menu_screen(void);
static char mode;
static u32 seed;
static int ids[64], id_count, tour_at, up_for;
static bool in_menu, with_line;
void __wrap_replay_menu_screen(void) { in_menu = true; __real_replay_menu_screen(); in_menu = false; }
static u32 chance(u32 n) { seed = seed * 1103515245 + 12345; return (seed >> 12) % n; }

__attribute__((constructor)) static void guide_begin(void) {
    const char *g = getenv("ASSET_GUIDE"), *p;
    if (!g) return;
    with_line = g[0] == 'F' || g[0] == 'D';
    mode = g[0] | 0x20;
    if ((p = strchr(g, ':'))) seed = strtoul(p + 1, NULL, 10) * 7919 + 13;
    if (p && (p = strchr(p + 1, ':'))) for (p++; *p && id_count < 64; p += strcspn(p, ","), p += *p == ',') ids[id_count++] = strtoul(p, NULL, 16);
}
/* A line that is out goes first: moved with it, the girl would hang on a line through walls, which the game cannot have made itself
 * and hangs on, the original too. ASSET_GUIDE modes in capitals (Far, Doors) leave the line. */
static void place(u16 x, u16 y) {
    if (!with_line) { RAM16(0x0608) &= 0x1000; RAM16(0x060C) = 0; }
    RAM16(0x0404) = x; RAM16(0x0406) = y; RAM16(0x0408) = RAM16(0x040A) = 0;
}
void __real_sound_command(void);
void __wrap_sound_command(void) {                    /* 2 = load a song (c/sound.c) */
    if (mode == 's' && RAM8(0x1900) == 2 && RAM8(0x1902)) RAM8(0x1902) = ids[0];
    __real_sound_command();
}
static void guide(void) {
    if (up_for) up_for--;
    if (!mode || mode == 'i') return;
    if (mode == 's') {
        if (host_yields >= 400 && host_yields % 40 == 0) RAM16(0x1A06) = 0x8000 | host_yields / 40 % 32;
        return;
    }
    bool playing = RAM8(0x0201) & 0x40 && (RAM8(0x0205) & 0x83) == 0x80;
    u16 flags = RAM16(0x0202), at = RAM16(0x0250);
    if (!playing || flags & 0x8A00) return;
    if (mode == 'm') { if (at >= 200 && !chance(300)) { RAM8(0x025A) = 0; RAM16(0x0202) |= 0x8000; } return; }
    if (at == 1) RAM8(0x025A) = 0x10;
    if (mode == 't' && at >= 700) { RAM8(0x025B) = ids[++tour_at % id_count]; RAM16(0x0202) |= 0x8000; }
    if ((mode == 'd' || mode == 'f') && !tour_at) { tour_at = 1; RAM8(0x025B) = ids[0]; RAM16(0x0202) |= 0x8000; return; }
    if (mode == 'f' && at % 400 >= 200) {
        static const u16 corner[4][2] = { { 0x0400, 0x4400 }, { 0x7C00, 0x4400 }, { 0x7C00, 0xB800 }, { 0x0400, 0xB800 } };
        const u16 *c = corner[at / 400 % 4];
        if (!RAM16(0x043C)) place(c[0], c[1]);
    }
    if (mode == 'd' && RAM16(0x0224) == 12) {
        if (at == 240 && !RAM16(0x04C2)) RAM16(0x0202) |= 2;
        if (at >= 300 && at % 60 == 0) {
            u16 cell = RAM16(0x04C2) ? RAM16(0x04C2) : RAM16(0x04C4);
            place(cell % 64 * 512 + 512, 0x4000 + cell / 64 * 512 + 191);
            up_for = 30;
        }
    }
}
static u16 guide_pad(int player) {
    enum { B = 0x8000, Y = 0x4000, SELECT = 0x2000, START = 0x1000, UP = 0x0800, DOWN = 0x0400, LEFT = 0x0200, RIGHT = 0x0100, A = 0x80 };
    static unsigned long changed = -1;
    static u16 held;
    unsigned long now = host_yields;
    if (player || !mode) return __real_frontend_pad(player);
    if (mode == 'i' || mode == 's') return 0;
    if (mode != 'm') {
        if (now >= 400 && now < 1000 && now % 60 < 4) return START;
        if (now < 1000) return 0;
        if (up_for) return up_for % 8 < 5 ? UP : 0;
        if (now / 12 != changed) {
            changed = now / 12;
            held = (u16[]){ LEFT, RIGHT, LEFT, RIGHT, LEFT | UP, RIGHT | UP, DOWN, 0 }[chance(8)] | (chance(3) ? 0 : B) | (chance(2) ? 0 : Y);
        }
        return held;
    }
    if (now / 8 != changed) {
        static const u16 menu[] = { A, A, A, A, DOWN, DOWN, UP, LEFT, RIGHT, B }, pause[] = { SELECT, SELECT, SELECT, START, START, 0, 0, 0 },
                         title[] = { DOWN, START, START, START, 0, 0, SELECT, UP }, play[] = { LEFT, RIGHT, LEFT | Y, RIGHT | Y, B, A, 0, UP };
        changed = now / 8;
        held = in_menu ? menu[chance(10)] : RAM16(0x0202) & 0x0200 ? pause[chance(8)] : !RAM16(0x0204) ? title[chance(8)] :
               RAM16(0x0250) >= 200 && !chance(10) ? START : play[chance(8)];
    }
    return now % 8 < 3 || RAM16(0x0204) ? held : 0;
}

static unsigned long save_at = -1;
void __wrap_frontend_checkpoint(void) {
    static char err[200];
    const char *ask = getenv("ASSET_SAVE"), *file = ask ? strchr(ask, ',') : NULL;
    if (strict && !playing) { assets_catalogue_map(allowed); playing = true; }
    __real_frontend_checkpoint();
    guide();
    if (!file || host_yields != strtoul(ask, NULL, 10)) return;
    if (!state_save(file + 1, err, sizeof err)) host_fail(err);
    save_at = host_yields;
}
u16 __wrap_frontend_pad(int player) {
    static const char *name[] = { "b", "y", "select", "start", "up", "down", "left", "right", "a", "x", "l", "r" };
    u16 pad = guide_pad(player);
    if (player || host_yields != save_at) return pad;
    save_at = -1;
    printf("SAVED %lu:", host_yields);
    for (int i = 0, n = 0; i < 12; i++) if (pad & 0x8000 >> i) printf("%s%s", n++ ? "+" : "", name[i]);
    printf("\n");
    fflush(stdout);
    return pad;
}
