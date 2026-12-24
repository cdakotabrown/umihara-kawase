/* The sound data between pak and folder: samples as WAV, songs and effects as JSON. Formats: docs/sound.md.
 *
 * The block at $9DA000: seven 24-bit offsets (from its start) to the parts, and everything follows in a fixed order, each piece with the
 * four bytes 0, 0, 0, 8 after it, so that it can be put together again from its parts. */
#include "assets_inside.h"
#include <stdlib.h>
#include <math.h>

enum { SONGS = 10, SAMPLES = 28, LIST = 16, SONG_BYTES = 0x1100, EFFECT_BYTES = 0x1700, SONG_AT = 0x2000, EFFECTS_AT = 0x3100,
       SAMPLE_ROOM = 0xFF00 - 0x4800, BASE = 0x0010, RATE = 32000, HEAD = 0x18 };
enum { P_EFFECTS, P_SONGS, P_EFFECT_LIST, P_SONG_LISTS, P_SAMPLES, P_POINTS, P_VOICES };

typedef struct { u32 at, size; } Part;                   /* in the block */
typedef struct {
    Part sequence[SONGS + 1];                            /* 0 = the effects: { u16 size, address - 2 }, then `size` bytes */
    u32 list[SONGS + 1];                                 /* 16 sample numbers */
    Part sample[SAMPLES + 1];                            /* [0] unused */
    u32 loop[SAMPLES + 1], voice[SAMPLES + 1];           /* loop: bytes from the sample's start */
} Parts;

/* finds the parts and checks them; have = NULL: all of the block is there */
static bool parts_find(const u8 *b, const u8 *have, Parts *p, char *err, size_t n) {
    static const char damaged[] = "The sound data are damaged.";
#define NEED(at, size) do { u32 a_ = (at), s_ = (size); if (a_ > SOUND_ROOM || s_ > SOUND_ROOM - a_ || (have && s_ && memchr(have + a_, 0, s_))) return fail(err, n, "%s", damaged); } while (0)
    u32 head[7];
    NEED(0, 21);
    for (int i = 0; i < 7; i++) head[i] = get24(b + 3 * i);
    for (int i = 0; i <= SONGS; i++) {
        u32 entry = i ? head[P_SONGS] + 3 * (i - 1) : head[P_EFFECTS];
        NEED(entry, 3);
        u32 at = get24(b + entry);
        NEED(at, 4);
        p->sequence[i] = (Part){ at, get16(b + at) };
        NEED(at, 4 + p->sequence[i].size);
        if (p->sequence[i].size > (i ? SONG_BYTES : EFFECT_BYTES) || p->sequence[i].size < 28)
            return fail(err, n, i ? "Song %d is too long: it has %u bytes and %d are the most." : "The effects are too long (part %d): %u bytes and %d are the most.",
                        i, p->sequence[i].size, i ? SONG_BYTES : EFFECT_BYTES);
        p->list[i] = i ? head[P_SONG_LISTS] + LIST * (i - 1) : head[P_EFFECT_LIST];
        NEED(p->list[i], LIST);
    }
    for (int i = 1; i <= SAMPLES; i++) {
        NEED(head[P_SAMPLES] + 3 * i, 3); NEED(head[P_POINTS] + 3 * i, 3); NEED(head[P_VOICES] + 6 * i, 6);
        u32 at = get24(b + head[P_SAMPLES] + 3 * i), points = get24(b + head[P_POINTS] + 3 * i);
        NEED(at, 4); NEED(points, 4);
        u32 size = get16(b + at), loop = get16(b + points + 2) - BASE;
        NEED(at, 4 + size);
        if (!size || size % 9 || get16(b + at + 2) != BASE || get16(b + points) != BASE || loop > size || loop % 9 || !(b[at + 4 + size - 9] & 1))
            return fail(err, n, "%s", damaged);
        p->sample[i] = (Part){ at + 4, size };
        p->loop[i] = loop;
        p->voice[i] = head[P_VOICES] + 6 * i;
    }
    u32 effects = 0;
    for (int i = 0; i <= SONGS; i++) {
        u32 room = effects;
        bool end = false;
        for (int k = 0; k < LIST; k++) {
            u8 id = b[p->list[i] + k];
            if (!id) { end = true; continue; }
            if (end || id > SAMPLES) return fail(err, n, "Song %d asks for a sample that is not there.", i);
            for (int j = 0; j < k; j++) if (b[p->list[i] + j] == id) return fail(err, n, "Song %d has sample %d twice in its list.", i, id);
            room += p->sample[id].size;
        }
        if (!i) effects = room;
        if (room > SAMPLE_ROOM) return fail(err, n, "The samples of song %d and of the effects are too long together: %u bytes in the sound chip's form, and %d are the most.", i, room, SAMPLE_ROOM);
    }
    return true;
#undef NEED
}
bool sound_check(const Image *m, char *err, size_t n) {
    Parts p;
    return parts_find(m->rom + SOUND_AT, m->have + SOUND_AT, &p, err, n);
}

/* ================================================ samples ================================================ */
/* BRR: 9 bytes for 16 samples: { shift << 4 | filter << 2 | loops << 1 | last }, then 4 bits each */

static int brr_step(int nibble, int shift, int filter, int old, int older) {
    int v = shift <= 12 ? (nibble * (1 << shift)) >> 1 : nibble < 0 ? -2048 : 0;
    if (filter == 1) v += old + (-old >> 4);
    if (filter == 2) v += old * 2 + (-old * 3 >> 5) - older + (older >> 4);
    if (filter == 3) v += old * 2 + (-old * 13 >> 6) - older + (older * 3 >> 4);
    v = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
    return (s16)(v * 2) >> 1;
}
static void brr_decode(const u8 *brr, u32 size, s16 *out) {
    int old = 0, older = 0;
    for (u32 block = 0; block < size; block += 9)
        for (int i = 0; i < 16; i++) {
            int b = brr[block + 1 + i / 2], nibble = i & 1 ? b & 15 : b >> 4, v = brr_step((nibble ^ 8) - 8, brr[block] >> 4, brr[block] >> 2 & 3, old, older);
            older = old; old = v;
            *out++ = v * 2;
        }
}
/* the filter and shift with the smallest error for each block. The first block and the one the loop goes back to do not look
 * back, as what comes before them is not always the same. */
static void brr_encode(const s16 *in, u32 blocks, int loop_block, Bytes *out) {
    int old = 0, older = 0;
    for (u32 b = 0; b < blocks; b++, in += 16) {
        u8 best[9] = { 0 };
        int best_old = 0, best_older = 0;
        double least = INFINITY;
        for (int filter = 0; filter < (b && (int)b != loop_block ? 4 : 1); filter++)
            for (int shift = 0; shift <= 12; shift++) {
                u8 block[9] = { shift << 4 | filter << 2 | (loop_block >= 0) << 1 | (b == blocks - 1) };
                int o = old, oo = older;
                double error = 0;
                for (int i = 0; i < 16 && error < least; i++) {
                    int want = in[i] >> 1, zero = brr_step(0, shift, filter, o, oo);
                    int guess = (int)lrint((want - zero) * 2.0 / (1 << shift)), pick = 0, value = 0;
                    double off = INFINITY;
                    for (int g = guess - 1; g <= guess + 1; g++) {
                        int c = g < -8 ? -8 : g > 7 ? 7 : g, v = brr_step(c, shift, filter, o, oo);
                        if (fabs((double)v - want) < off) { off = fabs((double)v - want); pick = c; value = v; }
                    }
                    error += off * off;
                    block[1 + i / 2] |= (pick & 15) << (i & 1 ? 0 : 4);
                    oo = o; o = value;
                }
                if (error < least) { least = error; memcpy(best, block, 9); best_old = o; best_older = oo; }
            }
        bytes_add(out, best, 9);
        old = best_old; older = best_older;
    }
}

static bool sample_export(const char *path, const u8 *brr, u32 size, u32 loop, char *err, size_t n) {
    Wave w = { .rate = RATE, .count = size / 9 * 16, .loop = loop < size ? (int)(loop / 9 * 16) : -1 };
    w.sample = calloc(w.count, 2);
    brr_decode(brr, size, w.sample);
    bytes_add(&w.original, brr, size);
    bool ok = wav_write(path, &w, err, n);
    wave_free(&w);
    return ok;
}
/* An unedited file still has the original's BRR bytes with it, and they are taken if they give exactly these samples. */
static bool sample_build(const char *path, Bytes *brr, u32 *loop, char *err, size_t n) {
    Wave w;
    TRY(wav_read(path, &w, err, n));
    u32 size = w.original.size;
    bool same = size && size % 9 == 0 && size / 9 * 16 == (u32)w.count && !!(w.original.data[size - 9] & 2) == (w.loop >= 0) && w.original.data[size - 9] & 1;
    if (same) {
        s16 *s = calloc(w.count, 2);
        brr_decode(w.original.data, size, s);
        same = !memcmp(s, w.sample, w.count * 2) && (w.loop < 0 || w.loop % 16 == 0);
        free(s);
    }
    bool ok = true;
    if (same) bytes_add(brr, w.original.data, size);
    else if (w.count < 16 || w.count > 0x8000 * 16 / 9) ok = fail(err, n, "%s: a sample must have between 16 and 58240 samples, this one has %d.", path, w.count);
    else if (w.loop >= 0 && (w.loop % 16 || w.count % 16))
        ok = fail(err, n, "%s: for a sample that loops, the start of the loop and the length must be multiples of 16 (they are %d and %d).", path, w.loop, w.count);
    else {
        u32 blocks = (w.count + 15) / 16;
        s16 *s = calloc(blocks, 32);
        memcpy(s, w.sample, w.count * 2);
        brr_encode(s, blocks, w.loop >= 0 ? w.loop / 16 : -1, brr);
        free(s);
    }
    *loop = w.loop >= 0 ? (u32)w.loop / 16 * 9 : brr->size;
    wave_free(&w);
    return ok;
}

/* ================================================ songs ================================================ */

/* argument bytes of the track commands from $50 on; what is not listed does nothing and has none */
static const struct { u8 op, arguments; const char *name; } commands[] = {
    { 0x50, 2, "goto" }, { 0x51, 2, "goto_if_counter_zero" }, { 0x52, 2, "goto_if_counter_nonzero" }, { 0x60, 1, "counter" }, { 0x61, 0, "counter+1" },
    { 0x62, 0, "counter-1" }, { 0xB0, 2, "adsr" }, { 0xC1, 0, "noise_on" }, { 0xC2, 0, "noise_off" }, { 0xC4, 5, "echo_setup" }, { 0xC5, 0, "echo_on" },
    { 0xC6, 0, "echo_off" }, { 0xC8, 3, "pitch_slide" }, { 0xCA, 0, "pitch_slide_off" }, { 0xE0, 1, "pan" }, { 0xE1, 1, "detune" }, { 0xE2, 2, "pan_slide" },
    { 0xE3, 2, "volume_slide" }, { 0xE4, 1, "sample" }, { 0xE5, 2, "noise_slide" }, { 0xE6, 1, "volume" }, { 0xE7, 2, "dsp_write" }, { 0xE8, 3, "vibrato" },
    { 0xE9, 0, "vibrato_off" }, { 0xEA, 1, "vibrato_fade_in" }, { 0xEB, 0, "phrases_off" }, { 0xEC, 3, "tremolo" }, { 0xED, 0, "tremolo_off" },
    { 0xF0, 0, "loop_point" }, { 0xF1, 0, "repeat" }, { 0xF2, 0, "first_ending" }, { 0xF3, 0, "end_repeat" }, { 0xF4, 2, "call" }, { 0xF5, 0, "return" },
    { 0xF6, 1, "master_volume" }, { 0xF7, 2, "master_fade" }, { 0xF8, 0, "stop" }, { 0xF9, 2, "tempo_slide" }, { 0xFA, 1, "tempo" }, { 0xFB, 2, "tie" },
    { 0xFC, 1, "transpose" }, { 0xFD, 2, "rest" }, { 0xFE, 0, "phrases_on" }, { 0xFF, 0, "loop" },
};

/* One track as it plays, to its stop or loop: "tick: event". For reading only. ram = the sequence at its place in sound RAM. */
static void track_text(Bytes *out, const u8 *ram, u16 phrases, u16 at) {
    static const char *const key[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    u32 tick = 0;
    bool in_phrases = false;
    u16 back = 0, call = 0, repeat = 0, repeat_end = 0;
    u8 counter = 0, turns = 0;
    for (int i = 0; i < 20000; i++) {
        u16 here = at;
        u8 op = ram[at++], a = ram[at], b = ram[(u16)(at + 1)];
        u16 word = a | b << 8;
        bool stop = false;
        bytes_text(out, "%s\n      \"%u: ", i ? "," : "", tick);
        if (op < 0x50 && in_phrases && !back) {
            bytes_text(out, "phrase %d", op);
            back = at;
            at = ram[(u16)(phrases + 2 * op)] | ram[(u16)(phrases + 2 * op + 1)] << 8;
        } else if (op < 0x50 || (op >= 0x70 && op < 0x90)) {
            if (op >= 0x70) bytes_text(out, "noise %d", op & 31);
            else if (in_phrases) bytes_text(out, "drum %d", op);
            else bytes_text(out, "%s%d", key[op % 12], op / 12);
            bytes_text(out, " length %d gate %d velocity %d", a, b >> 4, b & 15);
            tick += a;
            at += 2;
        } else if (op >= 0x90 && op < 0xA0) bytes_text(out, "volume_step %d", op & 15);
        else if (op > 0xB0 && op < 0xB8) { bytes_text(out, "voice_register %d %d", op & 7, a); at++; }
        else {
            size_t k = 0;
            while (k < sizeof commands / sizeof *commands && commands[k].op != op) k++;
            if (k == sizeof commands / sizeof *commands) bytes_text(out, "nothing %d", op);
            else {
                bytes_text(out, "%s", commands[k].name);
                if ((op >= 0x50 && op <= 0x52) || op == 0xF4) bytes_text(out, " $%04X", word);
                else for (int j = 0; j < commands[k].arguments; j++) bytes_text(out, " %d", ram[(u16)(at + j)]);
                at += commands[k].arguments;
            }
            switch (op) {
            case 0x50: stop = word <= here; at = word; break;
            case 0x51: if (!counter) at = word; break;
            case 0x52: if (counter) at = word; break;
            case 0x60: counter = a; break;
            case 0x61: counter++; break;
            case 0x62: counter--; break;
            case 0xF1: turns = 1; repeat = at; break;
            case 0xF2: if (!turns) at = repeat_end; break;
            case 0xF3: repeat_end = at; turns--; at = repeat; break;
            case 0xF4: call = at; at = word; break;
            case 0xF5: at = call; break;
            case 0xFB: case 0xFD: tick += a; break;
            case 0xFE: in_phrases = true; break;
            case 0xEB: in_phrases = false; break;
            case 0xF8: stop = true; break;
            case 0xFF: if (in_phrases && back) { at = back; back = 0; } else stop = true; break;
            }
        }
        bytes_u8(out, '"');
        if (stop) return;
    }
}

static void numbers(Bytes *out, const char *name, const u8 *p, u32 count) {
    bytes_text(out, "  \"%s\": [", name);
    for (u32 i = 0; i < count; i++) bytes_text(out, "%s%s%d", i ? "," : "", i % 24 || count <= 24 ? i ? " " : "" : "\n    ", p[i]);
    bytes_text(out, "]");
}

static bool sequence_export(const char *path, const u8 *b, const Parts *p, int i, char *err, size_t n) {
    static u8 ram[0x10000];
    const u8 *q = b + p->sequence[i].at;
    u32 size = p->sequence[i].size, base = i ? SONG_AT : EFFECTS_AT;
    Bytes out = { 0 };
    int samples = 0;
    while (samples < LIST && b[p->list[i] + samples]) samples++;
    bytes_text(&out, "{\n");
    numbers(&out, "samples", b + p->list[i], samples);
    bytes_text(&out, ",\n  \"address\": %d,\n  \"phrase_table\": %d,\n", get16(q + 2), get16(q + 4));
    numbers(&out, "bytes", q + 6, size - 2);
    memset(ram, 0, sizeof ram);
    memcpy(ram + base, q + 6, size - 2);
    bytes_text(&out, ",\n  \"for_reading_only\": {");
    int headers = 1;
    if (!i) for (int k = 0; k < headers || !k; k++) {     /* the table of effects ends where the first header begins */
        int first = (get16(ram + base + 2 * k) - base) / 2;
        if (!k || first < headers) headers = first < 0 || first > 64 ? 0 : first;
    }
    bool comma = false;
    for (int k = 0; k < headers; k++) {
        u16 at = i ? base : get16(ram + base + 2 * k);
        bytes_text(&out, "%s\n    \"%s %d, tempo %d\": {", k ? "," : "", i ? "song" : "effect", i ? i : k + 1, ram[at]);
        comma = false;
        for (int c = 0; c < 8; c++) {
            if (!ram[(u16)(at + 1 + c)]) continue;
            u16 track = ram[(u16)(at + 9 + 2 * c)] | ram[(u16)(at + 10 + 2 * c)] << 8;
            bytes_text(&out, "%s\n     \"channel %d\": [", comma ? "," : "", c);
            track_text(&out, ram, get16(q + 4), track);
            bytes_text(&out, "]");
            comma = true;
        }
        bytes_text(&out, "}");
    }
    bytes_text(&out, "}\n}\n");
    bool ok = file_write(path, &out, err, n);
    bytes_free(&out);
    return ok;
}

bool sound_export(const char *folder, char *err, size_t n) {
    const u8 *b = rom + SOUND_AT;
    Parts p;
    char path[1100];
    TRY(parts_find(b, NULL, &p, err, n));
    for (int i = 0; i <= SONGS; i++) {
        if (i) snprintf(path, sizeof path, "%s/sound/song%02d.json", folder, i); else snprintf(path, sizeof path, "%s/sound/effects.json", folder);
        TRY(sequence_export(path, b, &p, i, err, n));
    }
    Bytes out = { 0 };
    bytes_text(&out, "{");
    for (int i = 1; i <= SAMPLES; i++) {
        const u8 *v = b + p.voice[i];
        snprintf(path, sizeof path, "%s/sound/sample%02d.wav", folder, i);
        if (!sample_export(path, b + p.sample[i].at, p.sample[i].size, p.loop[i], err, n)) { bytes_free(&out); return false; }
        bytes_text(&out, "%s\n  \"sample%02d\": { \"adsr\": [%d, %d], \"gain\": %d, \"pitch\": [%d, %d] }", i > 1 ? "," : "", i, v[1], v[2], v[3], v[4], v[5]);
    }
    bytes_text(&out, "\n}\n");
    snprintf(path, sizeof path, "%s/sound/samples.json", folder);
    bool ok = file_write(path, &out, err, n);
    bytes_free(&out);
    return ok;
}

/* ================================================ folder -> block ================================================ */

static bool read_numbers(const JsonFile *f, const Json *object, const char *key, int least, int most, u8 *out, int *count, char *err, size_t n) {
    const Json *j = json_get(object, key);
    int k = 0;
    if (!j || j->type != J_LIST || j->count < least || j->count > most) return fail(err, n, "%s: \"%s\" must be a list of %d to %d numbers.", f->path, key, least, most);
    for (const Json *e = j->first; e; e = e->next) {
        long v;
        if (!json_int(e, 0, 255, &v)) return fail(err, n, "%s: \"%s\" may only have whole numbers from 0 to 255.", f->path, key);
        out[k++] = v;
    }
    if (count) *count = k;
    return true;
}
static bool read_number(const JsonFile *f, const Json *object, const char *key, long low, long high, long *out, char *err, size_t n) {
    return json_int(json_get(object, key), low, high, out) || fail(err, n, "%s: \"%s\" must be a whole number from %ld to %ld.", f->path, key, low, high);
}

static void trailer(Bytes *b) { bytes_u8(b, 0); bytes_u8(b, 0); bytes_u8(b, 0); bytes_u8(b, 8); }
static void set24(Bytes *b, u32 at, u32 v) { put24(b->data + at, v); }

static bool sequence_build(const char *folder, int i, Bytes *b, u8 list[LIST], char *err, size_t n) {
    char path[1100];
    JsonFile f;
    static u8 bytes[EFFECT_BYTES];
    int count = 0;
    long address = 0, table = 0;
    if (i) snprintf(path, sizeof path, "%s/sound/song%02d.json", folder, i); else snprintf(path, sizeof path, "%s/sound/effects.json", folder);
    TRY(json_read(path, &f, err, n));
    memset(list, 0, LIST);
    bool ok = read_numbers(&f, f.root, "samples", 0, LIST, list, NULL, err, n) &&
              read_numbers(&f, f.root, "bytes", 26, (i ? SONG_BYTES : EFFECT_BYTES) - 2, bytes, &count, err, n) &&
              read_number(&f, f.root, "address", 0, 65535, &address, err, n) && read_number(&f, f.root, "phrase_table", 0, 65535, &table, err, n);
    json_free(&f);
    if (!ok) return false;
    bytes_u16(b, count + 2); bytes_u16(b, address); bytes_u16(b, table);
    bytes_add(b, bytes, count);
    trailer(b);
    return true;
}

bool sound_build(const char *folder, Image *m, char *err, size_t n) {
    Bytes b = { 0 };
    u8 list[SONGS + 1][LIST];
    char path[1100];
    u32 loop;
    bytes_add(&b, NULL, HEAD);
    set24(&b, 3 * P_EFFECTS, 0x15); set24(&b, 0x15, HEAD);
    bool ok = sequence_build(folder, 0, &b, list[0], err, n);
    set24(&b, 3 * P_EFFECT_LIST, b.size); bytes_add(&b, list[0], LIST);
    u32 songs = b.size;
    set24(&b, 3 * P_SONGS, songs); bytes_add(&b, NULL, 3 * SONGS);
    for (int i = 1; ok && i <= SONGS; i++) { set24(&b, songs + 3 * (i - 1), b.size); ok = sequence_build(folder, i, &b, list[i], err, n); }
    set24(&b, 3 * P_SONG_LISTS, b.size); bytes_add(&b, list[1], SONGS * LIST);
    u32 samples = b.size, points = samples + 3 * (SAMPLES + 1);
    set24(&b, 3 * P_SAMPLES, samples); set24(&b, 3 * P_POINTS, points); bytes_add(&b, NULL, 6 * (SAMPLES + 1));
    for (int i = 1; ok && i <= SAMPLES; i++) {
        Bytes brr = { 0 };
        snprintf(path, sizeof path, "%s/sound/sample%02d.wav", folder, i);
        ok = sample_build(path, &brr, &loop, err, n);
        if (ok) {
            bytes_u16(&b, 4); bytes_u16(&b, 0);
            set24(&b, points + 3 * i, b.size); bytes_u16(&b, BASE); bytes_u16(&b, BASE + loop);
            set24(&b, samples + 3 * i, b.size); bytes_u16(&b, brr.size); bytes_u16(&b, BASE);
            bytes_add(&b, brr.data, brr.size);
            trailer(&b);
        }
        bytes_free(&brr);
    }
    set24(&b, 3 * P_VOICES, b.size); bytes_add(&b, NULL, 6);
    JsonFile f = { 0 };
    snprintf(path, sizeof path, "%s/sound/samples.json", folder);
    ok = ok && json_read(path, &f, err, n);
    for (int i = 1; ok && i <= SAMPLES; i++) {
        char key[16];
        u8 v[6] = { 0 };
        long gain;
        snprintf(key, sizeof key, "sample%02d", i);
        const Json *j = json_get(f.root, key);
        ok = (j || fail(err, n, "%s: %s is missing.", path, key)) && read_numbers(&f, j, "adsr", 2, 2, v + 1, NULL, err, n) &&
             read_number(&f, j, "gain", 0, 255, &gain, err, n) && read_numbers(&f, j, "pitch", 2, 2, v + 4, NULL, err, n);
        if (ok) { v[3] = gain; bytes_add(&b, v, 6); }
    }
    json_free(&f);
    if (ok && b.size > SOUND_ROOM) ok = fail(err, n, "The sounds are too big together: %zu bytes, and %d are the most.", b.size, SOUND_ROOM);
    if (ok) image_put(m, SOUND_AT, b.data, b.size);
    bytes_free(&b);
    return ok;
}
