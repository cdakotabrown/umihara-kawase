/* The game without a window, for tests.
 *   umihara_headless file [options]        file: a ROM, a pak, or a folder made by --export or by the program (its assets/)
 *   umihara_headless --import rom out.pak | --export in.pak folder | --build folder out.pak        (assets.h; status 1 = failed)
 * N counts logic frames (the times the game's task has waited for the next frame).
 *   --frames N                 stop then (600)
 *   --mod folder               with such a folder: files laid over it. May be given again, the last one wins
 *   --field ID                 play only this stage, again and again (host_field_alone)
 *   --field ID:FILE.tmj        this file in its place   ID:=FILE.tmj   write the stage there, read it again and play that
 *   --keys "60:start,64:,..."  held from the given logic frame on: names joined by +
 *   --pad2 "60:start,..."      the same for a second pad, which is connected then
 *   --sram file                battery RAM, read and written back
 *   --poke "N:addr=value,..."  write a WRAM byte (hexadecimal, 25B=06) at every vblank from N on; N+C: only while C logic frames begin
 *   --parity log               compare with the real game (parity.h); most other options mean nothing then
 *   --width W                  picture width, 256 (original) to 432, even
 *   --shot N,file              the first picture that shows logic frame N, as raw RGB. May be given again
 *   --dump N,file              wram, vram, cgram, oam at the end of N
 *   --hash N                   every N frames a line: HASH frame wram vram cgram oam picture sound sram
 *   --state-save N,file        save a state at N and go on. May be given again
 *   --state-load file          begin with that state. N and the keys go on counting where it was made
 *   --state N,k                save at N, run k frames, go back, run them again: memory must come out the same
 *   --rewind                   keep a rewind history, and tell its size at the end
 *   --rewind-test N,k          every N frames go back k frames, compare memory at every step, and play them again with the same input
 *   --rewind-at N,k,m          once, at N, go back k frames, then play m frames and stop. The battery RAM stays, as for a player
 *   --stress seed,m            for m logic frames, save, load and go back at random, as a player might; the battery RAM stays
 *   --stuck-at N               behave as if a logic frame soon after N did not end (host_busy, docs/state.md). A frame that really does
 *                              not end is given up in the same way, but then the exit status is 3
 *   --turns                    tell how often the loops watched by host_busy turned, at most in one frame
 *   --waits                    a line WAIT N for each video frame beyond the first after logic frame N: the game waits for the sound
 *   --time                     tell how long states took
 *   --early                    the Enhanced picture: a field's frame is shown at once (host_early)
 *   --steady                   and its water does not flicker
 *   --stretch                  wide pictures: the backdrop over the whole width
 *   --pictures                 a line for each picture: PICTURE logic-frame where-the-task-is hash
 *   --quiet                    no summary at the end */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "parity.h"
#include "state.h"
#include <time.h>
#if __has_include("assets.h")
#include "assets.h"
#include "assets_files.h"
#include "stage.h"
#define HAVE_ASSETS
#endif
#if __has_include("video.h")
#include "video.h"
#define HAVE_VIDEO
#else
enum { VIEW_MAX = 256 };
static int view_width = 256;
#endif
#include "snes/snes.h"

extern u8 vram[0x10000], cgram[0x200], oam[0x220];
static u32 picture[VIEW_MAX * 224];
static unsigned long limit = 600, dump_at = -1;
static const char *dump_file;
static struct { unsigned long at; const char *file; } shots[256];
static int shot_count;
typedef struct { unsigned long at; u16 pad; } Key;
static Key *keys[2];
static int key_count[2];
static bool has_pad2;
static struct { unsigned long at, end; u32 addr; u8 value; } pokes[256];
static int poke_count;
static unsigned long hash_every;
static bool tell_waits, tell_turns, tell_pictures;
static unsigned long back_at = -1, back_by, back_play, stuck_at = -1;
static int stuck_count;
static uint64_t stress;
static unsigned long stress_left, stress_saves, stress_loads, stress_backs, stress_replaced, stress_furthest;
static void stuck_notice(const char *text) {
    printf("STUCK, goes on at %lu: %s\n", host_yields, text);
    if (host_most_turns == HOST_MOST_TURNS) stuck_count++;
    host_most_turns = HOST_MOST_TURNS;
}

static u16 parse_buttons(char *s) {
    static const char *name[] = { "b", "y", "select", "start", "up", "down", "left", "right", "a", "x", "l", "r" };
    u16 pad = 0;
    for (char *p = strtok(s, "+"); p; p = strtok(NULL, "+"))
        for (int i = 0; i < 12; i++) if (!strcmp(p, name[i])) pad |= 0x8000 >> i;
    return pad;
}
static void parse_keys(int player, const char *s) {
    while (*s) {
        char *end, word[64] = "";
        if (key_count[player] % 1024 == 0) keys[player] = realloc(keys[player], (key_count[player] + 1024) * sizeof(Key));
        Key *k = &keys[player][key_count[player]++];
        k->at = strtoul(s, &end, 10);
        s = *end == ':' ? end + 1 : end;
        size_t n = strcspn(s, ",");
        snprintf(word, sizeof word, "%.*s", (int)n, s);
        k->pad = parse_buttons(word);
        s += n + (s[n] == ',');
    }
}
static void parse_pokes(const char *s) {
    unsigned addr, value;
    int used;
    while (*s && poke_count < 256) {
        char *end;
        unsigned long at = strtoul(s, &end, 10), count = *end == '+' ? strtoul(end + 1, &end, 10) : 0;
        if (sscanf(end, ":%x=%x%n", &addr, &value, &used) != 2) break;
        if (addr >= sizeof wram) host_fail("--poke: the address must be below 20000");
        pokes[poke_count].at = at; pokes[poke_count].end = count ? at + count : -1ul;
        pokes[poke_count].addr = addr; pokes[poke_count++].value = value;
        s = end + used;
        s += *s == ',';
    }
    if (*s) host_fail("--poke: expected frame:address=value,...");
}
static void poke(void) { for (int i = 0; i < poke_count; i++) if (pokes[i].at <= host_yields && host_yields < pokes[i].end) wram[pokes[i].addr] = pokes[i].value; }

u16 frontend_pad(int player) {
    for (int i = key_count[player] - 1; i >= 0; i--) if (keys[player][i].at <= host_yields) return keys[player][i].pad;
    return 0;
}
bool frontend_pad_connected(int player) { return player == 0 || has_pad2; }

static uint64_t hash(const void *what, size_t n) {
    uint64_t h = n, w;
    for (const u8 *p = what; n; p += 8, n -= 8) { memcpy(&w, p, 8); h = (h ^ w) * 0x9E3779B97F4A7C15; h ^= h >> 29; }
    return h;
}
static uint64_t all_memory(void) {
    return hash(wram, sizeof wram) ^ hash(sram, sizeof sram) * 3 ^ hash(vram, sizeof vram) * 5 ^ hash(cgram, sizeof cgram) * 7 ^ hash(oam, sizeof oam) * 9;
}

/* what --rewind-test expects, by logic frame and by video frame */
typedef struct { uint64_t *is; size_t room; } Seen;
static Seen seen_memory, seen_picture, seen_sound;
static unsigned long rewind_every, rewind_by, rewind_next, tested, bad_memory, bad_picture, bad_sound, first_bad, silent_until;
static void expect(Seen *s, unsigned long n, uint64_t h, unsigned long *bad) {
    h |= 1;                                                             /* 0 = not seen yet */
    if (n >= s->room) {
        size_t room = n * 2 + 1024;
        s->is = realloc(s->is, room * sizeof *s->is);
        memset(s->is + s->room, 0, (room - s->room) * sizeof *s->is);
        s->room = room;
    }
    if (!s->is[n]) { s->is[n] = h; return; }
    tested++;
    if (s->is[n] != h && !(*bad)++ && !first_bad) first_bad = host_yields;
}
static uint64_t yielded[2][7];                                               /* for the HASH line, which waits for the picture that shows this */

void frontend_yield(void) {
    if (hash_every && host_yields % hash_every == 0) {
        uint64_t *y = yielded[host_yields & 1];
        y[0] = host_yields; y[1] = hash(wram, sizeof wram); y[2] = hash(vram, sizeof vram);
        y[3] = hash(cgram, sizeof cgram); y[4] = hash(oam, sizeof oam); y[6] = hash(sram, sizeof sram);
    }
    if (rewind_every) expect(&seen_memory, host_yields, all_memory(), &bad_memory);
    if (host_yields == dump_at) {
        FILE *f = fopen(dump_file, "wb");
        fwrite(wram, 1, sizeof wram, f); fwrite(vram, 1, sizeof vram, f); fwrite(cgram, 1, sizeof cgram, f); fwrite(oam, 1, sizeof oam, f);
        fclose(f);
    }
}
/* ---- states and rewind ---- */
static struct { unsigned long at; const char *file; } saves[256];
static int save_count;
static const char *load_file;
static bool timing, keep_history;
static unsigned long state_at = -1, state_run;
static int state_step;
static uint64_t state_hash;
static u8 *state_data;
static size_t state_size;
static char err[200];
static double slowest_step, slowest_settle;

static double ms(void) { return clock() * 1e3 / CLOCKS_PER_SEC; }
static unsigned dice(unsigned n) { stress ^= stress << 13; stress ^= stress >> 7; stress ^= stress << 17; return (stress >> 16) % n; }
static void stress_turn(void) {
    static struct { u8 *data; size_t size; } slot[2];
    if (!stress_left--) { limit = 0; stress_left = 0; return; }
    stress_replaced += state_replaced_sram;
    state_replaced_sram = false;
    if (host_yields > stress_furthest) stress_furthest = host_yields;
    int i = dice(2);
    /* rare enough that the game gets further between them */
    for (unsigned what; (what = dice(600)) < 10; i = dice(2)) {          /* sometimes one after the other, at the same moment */
        if (what < 6) {
            free(slot[i].data);
            if (!(slot[i].data = state_pack(&slot[i].size, err, sizeof err))) host_fail(err);
            stress_saves++;
        } else if (what == 6) {
            if (!slot[i].data) continue;
            if (!state_unpack(slot[i].data, slot[i].size, err, sizeof err)) { printf("NOT LOADED at %lu: %s\n", host_yields, err); state_unsettled++; }
            stress_loads++;
        } else {
            for (unsigned k = dice(2) ? dice(300) : dice(5); k-- && state_rewind_step(); ) {}
            stress_backs++;
        }
    }
}
/* the copies are made when the task waits; keep them right after going back, too */
static void copies(void) { memcpy(vram, snes.vram, sizeof vram); memcpy(cgram, snes.cgram, sizeof cgram); memcpy(oam, snes.oam, sizeof oam); }

void frontend_checkpoint(void) {
    static double began;
    if (began) { double t = ms() - began; if (t > slowest_settle) slowest_settle = t; began = 0; }
    if (load_file) {
        double t = ms();
        if (!state_load(load_file, err, sizeof err)) host_fail(err);
        if (timing) printf("LOADED %lu %.1f ms\n", host_yields, ms() - t);
        if (state_replaced_sram) printf("BATTERY RAM REPLACED\n");
        load_file = NULL;
        copies();
        frontend_yield();                                               /* as if the frame had just been played */
    }
    for (int i = 0; i < save_count; i++) if (saves[i].at == host_yields) {
        double t = ms();
        if (!state_save(saves[i].file, err, sizeof err)) printf("NOT SAVED %lu %s\n", host_yields, err);
        else if (timing) printf("SAVED %lu %.1f ms, %s\n", host_yields, ms() - t, state_moment());
        saves[i].at = -1;
    }
    if (state_step == 0 && host_yields == state_at) {
        state_step = 1;
        if (!(state_data = state_pack(&state_size, err, sizeof err))) host_fail(err);
    } else if (state_step && state_step < 3 && host_yields == state_at + state_run) {
        copies();
        if (state_step == 2) printf("quick save: %s\n", state_hash == all_memory() ? "same" : "DIFFERENT");
        else {
            state_hash = all_memory();
            if (!state_unpack(state_data, state_size, err, sizeof err)) host_fail(err);
        }
        state_step++;
    }
    if (stress) stress_turn();
    if (host_yields == stuck_at) { host_most_turns = 0; stuck_at = -1; }
    if (host_yields == back_at) {
        back_at = -1;
        for (unsigned long k = 0; k < back_by && state_rewind_step(); k++) {}
        limit = host_yields + back_play;
        copies();
    }
    if (rewind_every && host_yields >= rewind_next && rewind_next) {
        rewind_next += rewind_every;
        for (unsigned long k = 0; k < rewind_by; k++) {
            unsigned long before = host_yields;
            double t = ms();
            if (!state_rewind_step()) break;
            if ((t = ms() - t) > slowest_step) slowest_step = t;
            if (host_yields + 1 != before) { printf("REWIND from %lu to %lu\n", before, host_yields); bad_memory++; }
            copies();
            if (host_yields) expect(&seen_memory, host_yields, all_memory(), &bad_memory);
        }
        silent_until = snes.frame + 1;
        if (timing) began = ms();
    }
}

void frontend_frame(void) {
    static int16_t sink[2048];
    uint64_t sound = 0;
    int got;
    do { got = apu_take_samples(sink, 1024); sound = sound * 31 + hash(sink, got / 2 * 8); } while (got == 1024);
    unsigned long shown = host_yields - 1;            /* uploaded at the vblank before this picture */
    size_t pixels = view_width * 224;
    uint64_t *y = yielded[shown & 1];
    if (y[0] && y[0] == shown) {
        y[5] = hash(picture, pixels * 4);
        printf("HASH %lu", shown);
        for (int i = 1; i < 6; i++) printf(" %016llx", (unsigned long long)y[i]);
        printf(" %016llx %016llx\n", (unsigned long long)sound, (unsigned long long)y[6]);
        y[0] = 0;
    }
    if (tell_pictures) printf("PICTURE %lu %s %016llx\n", host_yields, state_here() ? state_moment() : "-", (unsigned long long)hash(picture, pixels * 4));
    static unsigned long last = -1;
    if (tell_waits && host_yields == last) printf("WAIT %lu\n", host_yields);
    last = host_yields;
    if (rewind_every) {
        expect(&seen_picture, snes.frame, hash(picture, pixels * 4), &bad_picture);
        if (snes.frame > silent_until) expect(&seen_sound, snes.frame, sound, &bad_sound);
    }
    for (int i = 0; i < shot_count; i++) {
        if (shots[i].at != shown || !shots[i].file) continue;
        FILE *f = fopen(shots[i].file, "wb");
        if (!f) host_fail("cannot write the picture");
        for (size_t p = 0; p < pixels; p++) { fputc(picture[p] >> 16, f); fputc(picture[p] >> 8, f); fputc(picture[p], f); }
        fclose(f);
        shots[i].file = NULL;
    }
    if (host_yields >= limit) host_quit();
}

static size_t read_file(const char *path, u8 *to, size_t n) {
    FILE *f = fopen(path, "rb");
    size_t got = f ? fread(to, 1, n, f) : 0;
    if (f) fclose(f);
    return got;
}
static u8 data[0x100201];

/* --import, --export, --build */
static int convert(char **arg) {
#ifdef HAVE_ASSETS
    bool good = !strcmp(arg[0], "--import") ? assets_import(data, read_file(arg[1], data, sizeof data), arg[2], err, sizeof err)
              : !strcmp(arg[0], "--export") ? assets_load(arg[1], err, sizeof err) && assets_export(arg[2], err, sizeof err)
              : assets_build(arg[1], arg[2], err, sizeof err);
    if (!good) fprintf(stderr, "%s\n", err);
    return !good;
#else
    host_fail("this build has no assets.c");
    return 1;
#endif
}

int main(int argc, char **argv) {
    const char *image = NULL, *save = NULL, *mod[8], *field_file = NULL;
    int mod_count = 0;
    bool quiet = false;
    if (argc == 4 && (!strcmp(argv[1], "--import") || !strcmp(argv[1], "--export") || !strcmp(argv[1], "--build"))) return convert(argv + 1);
    for (int i = 1; i < argc; i++) {
        char *arg = argv[i], *value = i + 1 < argc ? argv[i + 1] : "", *end;
        if (!strcmp(arg, "--quiet")) { quiet = true; continue; }
        if (!strcmp(arg, "--early")) { host_early = true; continue; }
        if (!strcmp(arg, "--steady")) { host_steady_water = true; continue; }
        if (!strcmp(arg, "--pictures")) { tell_pictures = true; continue; }
#ifdef HAVE_VIDEO
        if (!strcmp(arg, "--stretch")) { video_stretch_backdrop = true; continue; }
#endif
        if (!strcmp(arg, "--rewind")) { keep_history = true; continue; }
        if (!strcmp(arg, "--turns")) { tell_turns = true; continue; }
        if (!strcmp(arg, "--waits")) { tell_waits = true; continue; }
        if (!strcmp(arg, "--time")) { timing = true; continue; }
        if (arg[0] != '-') { image = arg; continue; }
        i++;
        if (!strcmp(arg, "--parity")) { if (!parity_open(value)) host_fail("cannot read the parity log"); host_parity = true; limit = -1; }
        else if (!strcmp(arg, "--frames")) limit = strtoul(value, NULL, 10);
        else if (!strcmp(arg, "--sram")) save = value;
        else if (!strcmp(arg, "--state")) { state_at = strtoul(value, &end, 10); state_run = strtoul(end + 1, NULL, 10); }
        else if (!strcmp(arg, "--state-save") && save_count < 256) { saves[save_count].at = strtoul(value, &end, 10); saves[save_count++].file = end + 1; }
        else if (!strcmp(arg, "--state-load")) load_file = value;
        else if (!strcmp(arg, "--rewind-test")) {
            rewind_every = rewind_next = strtoul(value, &end, 10);
            rewind_by = *end ? strtoul(end + 1, NULL, 10) : 60;
            state_rewind_sram = true;
            if (!rewind_every) host_fail("--rewind-test N,k: N must be at least 1");
        }
        else if (!strcmp(arg, "--rewind-at")) {
            if (sscanf(value, "%lu,%lu,%lu", &back_at, &back_by, &back_play) != 3) host_fail("--rewind-at N,k,m");
            keep_history = true;
        }
        else if (!strcmp(arg, "--stress")) {
            if (sscanf(value, "%lu,%lu", &back_play, &stress_left) != 2) host_fail("--stress seed,m");
            stress = back_play * 0x9E3779B97F4A7C15 | 1; keep_history = true; limit = -1;
        }
        else if (!strcmp(arg, "--field")) { host_field_alone = strtol(value, &end, 16); field_file = *end == ':' ? end + 1 : NULL; }     /* ID or ID:FILE.tmj */
        else if (!strcmp(arg, "--mod") && mod_count < 8) mod[mod_count++] = value;
        else if (!strcmp(arg, "--stuck-at")) stuck_at = strtoul(value, NULL, 10);
        else if (!strcmp(arg, "--keys")) parse_keys(0, value);
        else if (!strcmp(arg, "--pad2")) { parse_keys(1, value); has_pad2 = true; }
        else if (!strcmp(arg, "--poke")) { parse_pokes(value); host_poke = poke; }
        else if (!strcmp(arg, "--hash")) hash_every = strtoul(value, NULL, 10);
        else if (!strcmp(arg, "--width")) {
            view_width = atoi(value);
            if (view_width < 256 || view_width > VIEW_MAX || view_width & 1) host_fail("--width: not possible in this build");
        }
        else if (!strcmp(arg, "--dump")) { dump_at = strtoul(value, &end, 10); dump_file = end + 1; }
        else if (!strcmp(arg, "--shot") && shot_count < 256) { shots[shot_count].at = strtoul(value, &end, 10); shots[shot_count++].file = end + 1; }
        else host_fail("unknown option");
    }
#ifdef HAVE_ASSETS
    char inside[1200];                                /* a folder of ordinary files, and mods after it: --mod FOLDER */
    snprintf(inside, sizeof inside, "%s/fixed.json", image ? image : "");
    bool folder = image && file_exists(inside);
    if (folder && !assets_load_folder(image, mod, mod_count, err, sizeof err)) host_fail(err);
#else
    enum { folder = 0 };
#endif
    size_t size = folder ? 1 : image ? read_file(image, data, sizeof data) : 0;
    if (!size) host_fail("usage: umihara_headless rom [options], see pc/headless.c");
#ifdef HAVE_ASSETS
    if (folder) {} else if (assets_is_pak(data, size)) { if (!assets_load(image, err, sizeof err)) host_fail(err); }
    else
#endif
    host_load_image(data, size);
#ifdef HAVE_ASSETS
    static StageDoc doc;                              /* --field ID:FILE: this file is the field; ID:= : read, written, read again and put there */
    if (field_file && *field_file == '=') {
        if (!stage_from_game(host_field_alone, &doc) || !stage_write(field_file + 1, &doc, err, sizeof err)) host_fail(err);
        field_file++;
    }
    if (field_file && (!stage_read(field_file, &doc, err, sizeof err) || !stage_put(&doc, host_field_alone, err, sizeof err))) host_fail(err);
#endif
    if (save && read_file(save, sram, sizeof sram) != sizeof sram) memset(sram, 0, sizeof sram);
    if (shot_count || hash_every || rewind_every) ppu_fb = picture;
    if (rewind_every || keep_history) state_rewind_enable(true);
    host_notice = stuck_notice;
    host_run();
    FILE *f;
    if (save && (f = fopen(save, "wb"))) { fwrite(sram, 1, sizeof sram, f); fclose(f); }
    if (rewind_every) {
        if (bad_memory || bad_picture || bad_sound)
            printf("rewind: DIFFERENT, first at %lu: %lu memories, %lu pictures, %lu sounds of %lu\n", first_bad, bad_memory, bad_picture, bad_sound, tested);
        else printf("rewind: same (%lu comparisons)\n", tested);
        if (timing) printf("slowest step back %.1f ms, slowest going on (with one frame) %.1f ms\n", slowest_step, slowest_settle);
    }
    if (keep_history || (rewind_every && timing)) printf("rewind history: %lu frames in %lu bytes\n", (unsigned long)state_rewind_frames(), (unsigned long)state_rewind_bytes());
    if (!quiet) printf("ran %lu logic frames, %lu video frames\n", host_yields, snes.frame);
    if (stress) printf("stress: %lu saved, %lu loaded, %lu times back; the battery RAM came back %lu times; got to %lu\n", stress_saves, stress_loads, stress_backs, stress_replaced, stress_furthest);
    else if (state_replaced_sram && !load_file) printf("BATTERY RAM REPLACED at the end\n");
    if (state_unsettled) printf("COULD NOT GO ON from %u moments\n", state_unsettled);
    if (tell_turns) printf("turns: at most %u in a frame\n", host_turns_seen);
    return bad_memory || bad_picture || state_unsettled ? 1 : stuck_count ? 3 : 0;
}
