/* umihara.pak: made from the player's ROM once, checked, and put into rom[]. Which bytes: cfg/assets.txt, compiled in as
 * assets_table.h. Everything the game relies on without checking is checked here, so that a damaged or hostile file cannot do harm. */
#include "assets_inside.h"
#include "stage.h"
#include "../c/fields.h"
#include "../c/metasprites.h"
#include <stdlib.h>
#include "assets_table.h"

const Asset *const assets = catalogue;
const int asset_count = sizeof catalogue / sizeof *catalogue;
const Loose *const loose = loose_list;
const int loose_count = sizeof loose_list / sizeof *loose_list;
/* where the i-th of the loose bytes belongs */
static u32 loose_at(int i) {
    const Loose *l = loose;
    while (i >= l->count) i -= l++->count;
    return l->at + i * l->step;
}

static const u8 pak_magic[8] = { 'U', 'M', 'I', 'P', 'A', 'K', '\r', '\n' };
enum { PAK_VERSION = 1, PAK_HEAD = 28, PAK_LIMIT = 4 << 20 };
_Static_assert((int)LOOSE_BYTES <= (int)LOOSE_MAX, "Image");
static const u8 rom_sha1[20] = { 0xc4, 0xda, 0x5c, 0x1a, 0xaf, 0x99, 0x8f, 0x0c, 0x71, 0x14, 0xad, 0xff, 0x04, 0x36, 0x24, 0x67, 0x28, 0xa2, 0x13, 0x9e };

static bool from_pak;                                    /* rom[] holds a pak, and these say what is in it */
static u8 held[ROM_SIZE], angle_known[65536];
void (*assets_outside)(u16 far_index);

/* ================================================ catalogue ================================================ */

const Asset *asset_find(AssetKind kind, const char *name) {
    for (int i = 0; i < asset_count; i++) if (assets[i].kind == kind && !strcmp(assets[i].name, name)) return &assets[i];
    return NULL;
}
bool asset_text(const Asset *a, const char *key, char out[400]) {
    size_t k = strlen(key);
    for (const char *p = a->params; *p; ) {
        size_t n = strcspn(p, " ");
        if (!strncmp(p, key, k) && p[k] == '=') { snprintf(out, 400, "%.*s", (int)(n - k - 1), p + k + 1); return true; }
        p += n + (p[n] == ' ');
    }
    return false;
}
int asset_number(const Asset *a, const char *key, int otherwise) {
    char s[400];
    return asset_text(a, key, s) ? atoi(s) : otherwise;
}
bool field_next(const char **list, Field *f) {
    if (!**list) return false;
    size_t n = strcspn(*list, ",");
    char type = 0;
    f->times = 1;
    int got = sscanf(*list, "%23[^:]:%c%d*%d", f->name, &type, &f->bits, &f->times);
    if (got < 3) return false;
    f->type = type;
    *list += n + ((*list)[n] == ',');
    return true;
}

/* The bytes that an edited pak must leave alone, the rest as zeros. The same as fixed_form in tools/find_assets.py. */
static void fixed_form(const Asset *a, u8 *b) {
    if (a->kind == A_RECORD) {
        char list[400];
        const char *p = list;
        Field f;
        u32 i = 0;
        if (!asset_text(a, "fields", list)) return;
        while (field_next(&p, &f) && i < a->size) {
            u32 size = f.bits / 8 * f.times;
            if (size > a->size - i) size = a->size - i;
            if (f.type != 'x' || !strcmp(f.name, "sprites")) memset(b + i, 0, size);
            i += size;
        }
    } else if (a->kind == A_CELLS) {
        bool start = true;
        for (u32 i = 0; i + 1 < a->size; i += 2) {
            if (start) start = false;
            else if (get16(b + i)) b[i] = b[i + 1] = 1;
            else start = true;
        }
    } else if (a->at == STAGE_LIST) {                 /* mods may give the ids without a stage one */
        for (int id = 0; id < 64; id++) if (stage_spare(id)) memcpy(b + 2 * id, b, 2);
    } else if (a->kind == A_MENUTEXT) {
        for (u32 i = 0; i < a->size; i++) if (b[i] < 0x80) b[i] = 0;
    } else if (a->kind == A_STAFFROLL) {
        for (u32 i = 4 * asset_number(a, "lines", 0); i + 1 < a->size; i += 2) if (get16(b + i) && !(b[i + 1] & 0x80)) put16(b + i, 1);
    }
}
static uint64_t short_sha1(const u8 *p, size_t n) {
    u8 d[20];
    uint64_t v = 0;
    sha1_of(p, n, d);
    for (int i = 0; i < 8; i++) v = v << 8 | d[i];
    return v;
}

/* the kinds that may move, as something points to them */
static bool can_move(const Asset *a) { return a->kind == A_MAP || a->kind == A_TILESET || (a->kind == A_SHEET && !a->check); }

/* The indices into the arctangent table that vectors longer than 255 pixels lead to, and that are not in the catalogue anyway:
 * the divider takes only the low byte of the long side (c/game.h). In rising order. */
int far_indices(u16 out[65536]) {
    static u8 found[65536], taken[ROM_SIZE];
    memset(found, 0, sizeof found);
    memset(taken, 0, sizeof taken);
    for (int i = 0; i < asset_count; i++) memset(taken + assets[i].at, 1, assets[i].size);
    for (u32 big = 256; big <= FAR_LIMIT; big++) {
        if (!(big & 255)) { found[0xFFFF] = 1; continue; }
        for (u32 small = 0; small <= big; small++) {
            u32 index = (u16)(small << 8 | small >> 8) / (big & 255), at = 0x808E05 + index;
            if (index > 256 && (at < 0x810000 || at >= 0x818000) && !taken[rom_offset(at)]) found[index] = 1;
        }
    }
    int n = 0;
    for (u32 i = 0; i < 65536; i++) if (found[i]) out[n++] = i;
    return n;
}

bool far_angle_known(u16 index) {
    u32 at = 0x808E05 + index;
    if (!from_pak || index <= 256 || angle_known[index] || (at >= 0x810000 && at < 0x818000) || held[rom_offset(at)]) return true;
    if (assets_outside) assets_outside(index);
    return false;
}

void assets_catalogue_map(u8 *map) {
    memset(map, 0, ROM_SIZE);
    for (int i = 0; i < asset_count; i++) if (!from_pak || assets[i].kind == A_BLANK) memset(map + assets[i].at, 1, assets[i].size);
    if (from_pak) for (u32 i = 0; i < ROM_SIZE; i++) map[i] |= held[i];
    else {
        static u16 far[65536];
        for (int i = 0, n = far_indices(far); i < n; i++) map[rom_offset(0x808E05 + far[i])] = 1;
        for (int i = 0; i < LOOSE_BYTES; i++) map[loose_at(i)] = 1;
    }
}

/* ================================================ compression ================================================ */
/* A flag byte for eight items, highest bit first. 0: a byte. 1: { count - 1 in the high nibble, 16 - distance in the low }, where 0 =
 * the next byte, and 0 again = the next word, and 0 again = the end. The 16 bytes before the start are zeros. */

bool lz_unpack(const u8 *rom_, const u8 *have, u32 at, u8 *out, size_t want, u32 *packed) {
    u32 from = at;
    size_t n = 0;
#define NEXT(v) do { if (at >= ROM_SIZE || (have && !have[at])) return false; v = rom_[at++]; } while (0)
    for (;;) {
        u8 flags;
        NEXT(flags);
        for (int item = 0; item < 8; item++, flags <<= 1) {
            u8 v;
            NEXT(v);
            if (!(flags & 0x80)) { if (n == want) return false; out[n++] = v; continue; }
            u32 count = v >> 4;
            if (!count) NEXT(count);
            if (!count) { u8 low, high; NEXT(low); NEXT(high); count = low | high << 8; }
            if (!count) { if (packed) *packed = at - from; return n == want; }
            size_t distance = 16 - (v & 15);
            if (++count > want - n) return false;
            for (; count--; n++) out[n] = n >= distance ? out[n - distance] : 0;
        }
    }
#undef NEXT
}

/* As the original's packer did it, byte for byte: always the longest match; of equals the farthest from 16 bytes on, else the nearest. */
void lz_pack(const u8 *data, size_t size, Bytes *out) {
    size_t flags = 0;
    int bit = 0;
#define ITEM(flag) do { if (!bit) { flags = out->size; bytes_u8(out, 0); bit = 0x80; } if (flag) out->data[flags] |= bit; bit >>= 1; } while (0)
    for (size_t p = 0; p < size; ) {
        size_t best = 0, distance = 0;
        for (size_t d = 1; d <= 16; d++) {
            size_t n = 0;
            while (p + n < size && n < 65536 && data[p + n] == (p + n >= d ? data[p + n - d] : 0)) n++;
            if (n > best || (n == best && n >= 16)) { best = n; distance = d; }
        }
        if (best < 2) { ITEM(0); bytes_u8(out, data[p++]); continue; }
        ITEM(1);
        p += best--;
        if (best < 16) bytes_u8(out, best << 4 | (16 - distance));
        else {
            bytes_u8(out, 16 - distance);
            if (best < 256) bytes_u8(out, best); else { bytes_u8(out, 0); bytes_u16(out, best); }
        }
    }
    ITEM(1);
    bytes_u32(out, 0);
#undef ITEM
}

/* ================================================ checks ================================================ */

static bool all_there(const u8 *have, u32 at, u32 size) {
    if (at > ROM_SIZE || size > ROM_SIZE - at) return false;
    return !have || !memchr(have + at, 0, size);
}

bool sheet_open(const u8 *rom_, const u8 *have, u32 at, Sheet *s) {
    if (!all_there(have, at, 6)) return false;
    u32 palette = get16(rom_ + at), big = get16(rom_ + at + 2), small = get16(rom_ + at + 4);
    if (palette % 32 || palette > 7 * 32 || big % 128 || small % 32) return false;
    *s = (Sheet){ .at = at, .palette = palette / 32, .big = big / 128, .small = small / 32, .frames = at + 6 + palette + big + small };
    if (!all_there(have, at, 6 + palette + big + small + 2)) return false;
    s->frame_count = get16(rom_ + s->frames);
    if (s->frame_count > 128 || !all_there(have, s->frames, 2 + 4 * s->frame_count)) return false;
    s->size = s->frames + 2 + 4 * s->frame_count - at;
    for (int f = 0; f < s->frame_count; f++) {
        u32 from = s->frames + get16(rom_ + s->frames + 2 + 4 * f), count = get16(rom_ + s->frames + 4 + 4 * f) & 0x7FFF;
        if (count > 128 || (count && !all_there(have, from, 6 * count))) return false;
        if (from + 6 * count - at > s->size) s->size = from + 6 * count - at;
    }
    return true;
}

static const char *stage_name(int id) { static char s[24]; snprintf(s, sizeof s, "Stage %02X", id); return s; }

/* What sheets_load (c/metasprites.c) will do with a stage's sheets: the original hangs or writes over other things when
 * there is too much. Returns the OBJ tiles used through *tiles_end, in units as object_tiles_end. */
static bool check_stage_sprites(const Image *m, int id, const FieldHeader *h, u32 *tiles_end, char *err, size_t n) {
    struct { u32 sheet, record; bool first; } slot[SLOT_COUNT] = { { 0 } };
    static u8 colours[0x200];
    u32 colour_end = 0x120, vram = 0x600, out = 2 * SLOT_COUNT, girl = rom_offset(0x81EC52);
    memset(colours, 0, sizeof colours);
    memcpy(colours + 0x100, m->rom + girl, 32);
    for (int i = 0; i < SLOT_COUNT; i++) {
        int class = i == 0 ? 1 : i == 7 ? 2 : i < 7 ? h->enemy[i - 1] : i == 8 ? 0 : h->mover[i - 9];
        if (!class) continue;
        u32 record = i < 8 ? 0x8000 | get16(m->rom + OBJECT_LIST + 2 * class) % 0x8000 : 0x10000 | get16(m->rom + MOVER_LIST + 2 * class) % 0x8000;
        u32 pointer = get24(m->rom + record + (i < 8 ? 8 : 10));
        slot[i].record = record;
        slot[i].sheet = pointer & 0xFFFF ? rom_offset(pointer) : rom_offset(0x81EF16);
        slot[i].first = true;
        bool same_colours = false;
        if (i >= 8) for (int k = i - 1; k >= 8; k--) if (slot[k].record && slot[k].sheet == slot[i].sheet) {
            slot[i].first = false;
            same_colours = m->rom[slot[k].record + 13] == get16(m->rom + record + 13);        /* as slot_sheet does it */
            break;
        }
        Sheet s;
        if (!sheet_open(m->rom, m->have, slot[i].sheet, &s)) return fail(err, n, "%s uses sprites that are damaged.", stage_name(id));
        /* colours */
        u8 choice = m->rom[record + (i < 8 ? 11 : 13)];
        u32 from = slot[i].sheet + 6 + (choice & 0xF0) * 2, size = choice ? (choice & 15) * 32 : s.palette * 32, at;
        if (choice && (u32)(choice >> 4) + (choice & 15) > s.palette) return fail(err, n, "%s: sprites with fewer colours than the game needs.", stage_name(id));
        if (size) {
            for (at = 0x100; at != colour_end; at += 32) if (at + size <= 0x200 && !memcmp(colours + at, m->rom + from, size)) break;
            if (at == colour_end) {
                if (at + size > 0x200) return fail(err, n, "%s has creatures and movers with too many different palettes: 7 are the most, and equal ones count once. "
                                                  "(The minnow and the butterflies share the girl's: change those together.)", stage_name(id));
                memcpy(colours + at, m->rom + from, size);
                colour_end += size;
            }
        }
        if (slot[i].first) for (u32 k = 0; k < s.big; k++) { vram += 0x20; if (!(vram & 0xF0)) vram += 0x100; }
        if (i < 8 || slot[i].first || !same_colours)
            for (int f = 0; f < s.frame_count; f++) out += 8 + 6 * (get16(m->rom + s.frames + 4 + 4 * f) & 0x7FFF) * (i && i < 8 ? 2 : 1);
    }
    u32 gap = vram + 0x100, end = vram / 16;
    for (int i = 0; i < SLOT_COUNT; i++) {
        Sheet s;
        if (!slot[i].first) continue;
        sheet_open(m->rom, m->have, slot[i].sheet, &s);
        for (u32 k = 0; k < s.small; k++) { vram += 0x10; if (!(vram & 0xF0) && gap) { vram = gap; gap = 0; } }
    }
    if (vram / 16 > end) end = vram / 16;
    if (end - 1 >= 0x200) return fail(err, n, "%s has too many sprite tiles: its creatures and movers together need %u of 512.", stage_name(id), end);
    if (out >= FRAMES_LAST) return fail(err, n, "%s: the frames of its creatures and movers have too many pieces.", stage_name(id));
    *tiles_end = end;
    return true;
}

/* Shafts take the marks they are made of, and pillars and shutters those beside them too (c/movers.c). If one of these is the second number of a pair, what is left means "she starts here", and the game hangs. So this goes through the marks as the game does; the first pair
 * that would be spoilt, or -1. */
int stage_spoilt_pair(const u8 map[4096], const FieldHeader *h) {
    static u8 m[4096 + 128];
    memcpy(m + 64, map, 4096); memset(m, 0, 64); memset(m + 64 + 4096, 0, 64);
    static u8 second[4096];
    memset(second, 0, sizeof second);
    for (int i = 0; i < 4095; i++) if (map[i] >= 1 && map[i] <= 3) { second[i + 1] = map[i] > 1; i++; }
    for (int i = 0; i < 4096; i++) {
        u8 id = m[64 + i];
        if (id >= 1 && id <= 3) { i++; continue; }
        if (id < 4 || id > 7) continue;
        int class = h->mover[id - 1], rows = 1;
        bool pillar = class == 14 || class == 15, endless = class == 8 || class == 9 || class == 38 || class == 39 || (class >= 44 && class <= 51) || class == 54 || class == 55 || class == 58 || class == 59;
        if (!pillar && !endless && !(class >= 10 && class <= 12) && class != 32 && class != 33 && class != 52 && class != 53 && class != 56 && class != 57) continue;
        for (; i + rows * 64 < 4096 && m[64 + i + rows * 64] == id; rows++) {                    /* take_column */
            if (second[i + rows * 64]) return i + rows * 64 - 1;
            m[64 + i + rows * 64] = 0;
        }
        if (!pillar && class != 12) continue;
        for (int k = class == 12 ? rows - 1 : -1; k <= (class == 12 ? rows - 1 : rows); k++)
            for (int side = class == 12 ? -1 : 1; side <= 1; side += 2) {
                int at = i + k * 64 + side;
                if (at < 0 || at >= 4096 || (class == 12 ? m[64 + at] : m[64 + at] & 7) != id) continue;
                if (second[at] && at > i) return at - 1;
                m[64 + at] = 0;
            }
    }
    return -1;
}
static bool check_stage(const Image *m, int id, char *err, size_t n) {
    const u32 at = 0x8000 | get16(m->rom + STAGE_LIST + 2 * id) % 0x8000;
    const FieldHeader *h = (const FieldHeader *)(m->rom + at);
    const char *name = stage_name(id);
    static u8 map[MAP_BYTES];
    if (!all_there(m->have, at, sizeof *h)) return fail(err, n, "%s: its header is missing.", name);
    if (!lz_unpack(m->rom, m->have, rom_offset(get24(h->map)), map, MAP_BYTES, NULL)) return fail(err, n, "%s: the map is damaged.", name);
    if (h->theme >= THEMES) return fail(err, n, "%s: there is no theme %d.", name, h->theme);
    if (h->music < 1 || h->music > 10) return fail(err, n, "%s: there is no song %d.", name, h->music);
    for (int i = 0; i < 6; i++) if (h->enemy[i] >= 64) return fail(err, n, "%s: there is no creature %d.", name, h->enemy[i]);
    for (int i = 0; i < 7; i++) if (h->mover[i] >= 64) return fail(err, n, "%s: there is no mover %d.", name, h->mover[i]);
    for (int i = 0; i < 4; i++) if (h->door[i] >= 64 && h->door[i] != FIELD_NONE) return fail(err, n, "%s: door %d leads nowhere.", name, i);
    if (h->backdrop_routine != 0xE602 && h->backdrop_routine != 0xE603) return fail(err, n, "%s: the water must be still or moving.", name);
    for (int i = 0; i < 16; i += 4) if ((h->time_limit >> i & 15) > 9) return fail(err, n, "%s: the time is not minutes and seconds.", name);

    /* what lies in the terrain (c/scene.c, field_scan_markers) */
    int starts = 0, doors[4] = { 0 };
    for (int i = 0; i < 4096; i++) if (map[i] >= 0xC0) return fail(err, n, "%s: unknown terrain %02X in column %d, row %d.", name, map[i], i % 64, i / 64);
    for (int i = 0; i < 4096; i++) {
        u8 kind = map[i], what = i < 4095 ? map[i + 1] : 0;
        if (kind < 1 || kind > 3) continue;
        if (kind == 1 && what && doors[(what - 1) & 3]++) return fail(err, n, "%s has door %d twice.", name, (what - 1) & 3);
        if (kind != 1 && !what) starts++;
        i++;
    }
    if (starts != 1) return fail(err, n, "%s must have one place where the girl starts, not %d.", name, starts);
    int spoilt = stage_spoilt_pair(map, h);
    if (spoilt >= 0) return fail(err, n, "%s: what is in column %d, row %d is too close to a lift, pillar or shutter. Leave a cell free between them.", name, spoilt % 64, spoilt / 64);
    for (int i = 0; i < 4095; i++) {                  /* bridges are made of planks two cells wide */
        if (map[i] >= 1 && map[i] <= 3) { i++; continue; }
        int class = map[i] >= 4 && map[i] < 8 ? h->mover[map[i] - 1] : 0, w = 1;
        if (class != 24 && class != 25 && !(class >= 28 && class <= 31)) continue;
        while (i + w < 4095 && map[i + w] == map[i]) w++;
        if (w % 2 && map[i + w] >= 1 && map[i + w] <= 3) return fail(err, n, "%s: the bridge in column %d, row %d would cover what is to the right of it.", name, i % 64, i / 64);
        i += w - 1;
    }

    /* its tiles: the list of those it uses, and the places after them */
    const u8 *info = map + 0x3000;
    int count = get16(info), bits = 0;
    for (int i = 0; i < THEME_TILES; i++) bits += info[2 + i / 8] >> (i & 7) & 1;
    if (count != bits) return fail(err, n, "%s: the map is damaged.", name);
    for (int i = 0; i < 4096; i++) if ((get16(map + 0x1000 + 2 * i) & 0x3FF) >= count) return fail(err, n, "%s: the map is damaged.", name);
    for (int i = 0; i < 6; i++) if (info[0x102 + i] < 1 || info[0x102 + i] > 15) return fail(err, n, "%s: the palettes are numbered 1 to 15.", name);
    u32 end = 0;
    TRY(check_stage_sprites(m, id, h, &end, err, n));
    if (end - 1 >= (u32)(0x3F2 - count) || count > 0x3F2)
        return fail(err, n, "%s uses too many different tiles: %d for the scenery and %u for creatures and movers, together at most 1010.", name, count, end);
    return true;
}

static bool check_parts(const Image *m, char *err, size_t n) {
    static u8 work[THEME_A_BYTES];
    for (int i = 0; i < asset_count; i++) {
        const Asset *a = &assets[i];
        if (a->kind == A_BLANK || can_move(a)) continue;
        if (!all_there(m->have, a->at, a->size)) return fail(err, n, "Something is missing: %s.", a->name);
        if (a->check) {
            memcpy(work, m->rom + a->at, a->size);
            fixed_form(a, work);
            if (short_sha1(work, a->size) != a->check) return fail(err, n, "%s is not as it was. That part cannot be edited (docs/assets.md).", a->name);
        }
        if (a->kind == A_REPLAY) {
            u32 k = a->at + 2;
            while (k + 1 < ROM_SIZE && all_there(m->have, k, 2) && m->rom[k + 1] && k - a->at < 4096) k += 2;
            if (k + 1 >= ROM_SIZE || !all_there(m->have, k, 2) || m->rom[k + 1]) return fail(err, n, "The recording %s has no end.", a->name);
        }
        if (a->kind == A_RECORD && strncmp(a->name, "critters/", 9) && strncmp(a->name, "enemies/", 8)) {
            u32 pointer = get24(m->rom + a->at + (a->name[0] == 'm' ? 10 : 8));
            Sheet s;
            if (!(pointer & 0xFFFF)) { if (asset_number(a, "frames", 0)) return fail(err, n, "%s has no sprites.", a->name); }
            else if (!sheet_open(m->rom, m->have, rom_offset(pointer), &s)) return fail(err, n, "The sprites of %s are damaged.", a->name);
            else if (s.frame_count < asset_number(a, "frames", 0)) return fail(err, n, "The sprites of %s have %d frames, but %d are needed.", a->name, s.frame_count, asset_number(a, "frames", 0));
            else for (int f = 0; f < s.frame_count; f++) {
                u32 list = s.frames + 2 + 4 * f;
                for (int k = 0; k < (get16(m->rom + list + 2) & 0x7FFF); k++) {
                    u16 attr = get16(m->rom + s.frames + get16(m->rom + list) + 6 * k + 4), tile = attr & 0x1FF;
                    if (attr & PIECE_BIG ? tile >= 4 * s.big : tile >= s.small)
                        return fail(err, n, "The sprites of %s: frame %d uses a tile that is not there.", a->name, f);
                }
            }
        }
    }
    for (int t = 0; t < THEMES; t++) {
        const u8 *p = m->rom + THEME_LIST + 8 * t;
        if (get16(p + 6) || !get16(p + 3) || !lz_unpack(m->rom, m->have, rom_offset(get24(p)), work, THEME_A_BYTES, NULL) ||
            !lz_unpack(m->rom, m->have, rom_offset(get24(p + 3)), work, THEME_B_BYTES, NULL)) return fail(err, n, "The tiles of theme %d are damaged.", t);
    }
    for (int id = 0; id < 64; id++) TRY(check_stage(m, id, err, n));
    return sound_check(m, err, n);
}

/* ================================================ the pak ================================================ */
/* All numbers little-endian: magic, u32 version, u32 ranges, u32 far angles, u32 size of the data, u32 0; then
 * { u32 at, size } for each range, rising and apart; { u16 index; u8 angle } for each far angle, rising; the loose bytes (assets_inside.h); the data of the
 * ranges; SHA-1 of all that. */

void image_put(Image *m, u32 at, const u8 *data, size_t size) {
    memcpy(m->rom + at, data, size);
    memset(m->have + at, 1, size);
}

bool image_save(const Image *m, const char *pak, char *err, size_t n) {
    Bytes ranges = { 0 }, angles = { 0 }, data = { 0 }, file = { 0 };
    for (u32 at = 0; at < ROM_SIZE; ) {
        if (!m->have[at]) { at++; continue; }
        u32 from = at;
        while (at < ROM_SIZE && m->have[at]) at++;
        bytes_u32(&ranges, from); bytes_u32(&ranges, at - from);
        bytes_add(&data, m->rom + from, at - from);
    }
    for (u32 i = 0; i < 65536; i++) if (m->angle_known[i]) { bytes_u16(&angles, i); bytes_u8(&angles, m->angle[i]); }
    bytes_add(&file, pak_magic, 8);
    bytes_u32(&file, PAK_VERSION); bytes_u32(&file, ranges.size / 8); bytes_u32(&file, angles.size / 3); bytes_u32(&file, data.size); bytes_u32(&file, 0);
    bytes_add(&file, ranges.data, ranges.size); bytes_add(&file, angles.data, angles.size);
    bytes_add(&file, m->loose, LOOSE_BYTES); bytes_add(&file, data.data, data.size);
    u8 digest[20];
    sha1_of(file.data, file.size, digest);
    bytes_add(&file, digest, 20);
    bool ok = file_write(pak, &file, err, n);
    bytes_free(&ranges); bytes_free(&angles); bytes_free(&data); bytes_free(&file);
    return ok;
}

bool assets_is_pak(const u8 *head, size_t size) { return size >= 8 && !memcmp(head, pak_magic, 8); }

static bool image_read(Image *m, const Bytes *f, char *err, size_t n) {
    static const char damaged[] = "The asset file is damaged. Please make it again from your ROM.";
    if (!assets_is_pak(f->data, f->size)) return fail(err, n, "This is not an asset file of this program.");
    if (f->size < PAK_HEAD + LOOSE_BYTES + 20) return fail(err, n, "%s", damaged);
    u32 version = get16(f->data + 8) | (u32)get16(f->data + 10) << 16;
#define WORD(at) (get16(f->data + (at)) | (u32)get16(f->data + (at) + 2) << 16)
    if (version != PAK_VERSION) return fail(err, n, "The asset file was made by another version of this program. Please make it again from your ROM.");
    u32 ranges = WORD(12), angles = WORD(16), size = WORD(20);
    if (ranges > ROM_SIZE / 2 || angles > 65536 || size > ROM_SIZE || WORD(24) ||
        f->size != (uint64_t)PAK_HEAD + 8ull * ranges + 3ull * angles + LOOSE_BYTES + size + 20) return fail(err, n, "%s", damaged);
    u8 digest[20];
    sha1_of(f->data, f->size - 20, digest);
    if (memcmp(digest, f->data + f->size - 20, 20)) return fail(err, n, "%s", damaged);

    const u8 *angle = f->data + PAK_HEAD + 8 * ranges, *data = angle + 3 * angles + LOOSE_BYTES;
    u32 used = 0, last = 0;
    for (u32 i = 0; i < ranges; i++) {
        u32 at = WORD(PAK_HEAD + 8 * i), length = WORD(PAK_HEAD + 8 * i + 4);
        if ((i && at <= last) || !length || at >= ROM_SIZE || length > ROM_SIZE - at || length > size - used) return fail(err, n, "%s", damaged);
        image_put(m, at, data + used, length);
        used += length;
        last = at + length;
    }
    if (used != size) return fail(err, n, "%s", damaged);
#undef WORD
    for (u32 i = 0; i < angles; i++) {
        u16 index = get16(angle + 3 * i);
        if (index <= 256 || (i && index <= get16(angle + 3 * i - 3))) return fail(err, n, "%s", damaged);
        m->angle_known[index] = 1;
        m->angle[index] = angle[3 * i + 2];
    }
    memcpy(m->loose, angle + 3 * angles, LOOSE_BYTES);
    return true;
}

/* the far angles and lengths are the ones of the original: play depends on them */
static bool check_far(const Image *m, char *err, size_t n) {
    static u16 index[65536];
    static u8 b[FAR_COUNT + LOOSE_BYTES];
    int count = far_indices(index), there = 0;
    for (u32 i = 0; i < 65536; i++) there += m->angle_known[i];
    bool ok = count == FAR_COUNT && there == FAR_COUNT;
    for (int i = 0; ok && i < count; i++) { ok = m->angle_known[index[i]]; b[i] = m->angle[index[i]]; }
    memcpy(b + FAR_COUNT, m->loose, LOOSE_BYTES);
    return (ok && short_sha1(b, sizeof b) == far_check) || fail(err, n, "maths/far_angles or one of the lists after it is not as it was. That part cannot be edited (docs/assets.md).");
}

static Image *image_new(void) { Image *m = calloc(1, sizeof *m); if (!m) { fprintf(stderr, "out of memory\n"); abort(); } return m; }

bool image_check(const Image *m, char *err, size_t n) { return check_parts(m, err, n) && check_far(m, err, n); }

static bool rom_image(const u8 *image, size_t size, Image *m, char *err, size_t n) {
    if (assets_is_pak(image, size)) return fail(err, n, "This is an asset file already, not a ROM.");
    if (size == ROM_SIZE + 512) { image += 512; size -= 512; }
    if (size != ROM_SIZE)
        return fail(err, n, "This is not the game's ROM: that has 1048576 bytes (or 512 more with a copier's header), this file has %zu.%s", size,
                    size > 4 && !memcmp(image, "PK\3\4", 4) ? " It is a ZIP archive: please unpack it first." : "");
    u8 digest[20];
    sha1_of(image, size, digest);
    if (memcmp(digest, rom_sha1, 20))
        return fail(err, n, "This file has the right size, but it is not the original Japanese ROM of Umihara Kawase for the Super Famicom, "
                            "or it is damaged or changed. A translated or patched ROM does not work here.");
    static u16 far[65536];
    for (int i = 0; i < asset_count; i++) if (assets[i].kind != A_BLANK) image_put(m, assets[i].at, image + assets[i].at, assets[i].size);
    for (int i = 0, k = far_indices(far); i < k; i++) { m->angle_known[far[i]] = 1; m->angle[far[i]] = image[rom_offset(0x808E05 + far[i])]; }
    for (int i = 0; i < LOOSE_BYTES; i++) m->loose[i] = image[loose_at(i)];
    return image_check(m, err, n);
}
bool assets_import(const u8 *image, size_t size, const char *pak, char *err, size_t n) {
    Image *m = image_new();
    bool ok = rom_image(image, size, m, err, n) && image_save(m, pak, err, n);
    free(m);
    return ok;
}
static Image *loaded;
unsigned images_used;
bool image_loaded(Image *m) { if (loaded) *m = *loaded; return loaded; }
void image_keep(const Image *m) { if (loaded) *loaded = *m; }
void image_use(const Image *m) {
    Image *whole = image_new();
    *whole = *m;
    if (!loaded) loaded = image_new();
    *loaded = *m;
    images_used++;
    for (u32 i = 0; i < 65536; i++) if (m->angle_known[i] && !m->have[rom_offset(0x808E05 + i)]) image_put(whole, rom_offset(0x808E05 + i), &m->angle[i], 1);
    for (int i = 0; i < LOOSE_BYTES; i++) image_put(whole, loose_at(i), &m->loose[i], 1);
    memcpy(rom, whole->rom, ROM_SIZE);
    memcpy(held, whole->have, ROM_SIZE);
    memcpy(angle_known, whole->angle_known, sizeof angle_known);
    from_pak = true;
    free(whole);
}
bool assets_load_rom(const u8 *image, size_t size, char *err, size_t n) {
    Image *m = image_new();
    bool ok = rom_image(image, size, m, err, n);
    if (ok) image_use(m);
    free(m);
    return ok;
}

bool assets_load(const char *pak, char *err, size_t n) {
    Bytes f;
    TRY(file_read(pak, PAK_LIMIT, &f, err, n));
    Image *m = image_new();
    bool ok = image_read(m, &f, err, n) && image_check(m, err, n);
    bytes_free(&f);
    if (ok) image_use(m);
    free(m);
    return ok;
}
