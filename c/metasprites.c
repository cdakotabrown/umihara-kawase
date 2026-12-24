/* Sprite sheets: load the graphics of a stage's objects, build their frame tables, draw them. See docs/metasprites.md. */
#include "metasprites.h"
#include "critters.h"
#include "kernel.h"
#include "movers.h"
#include "view.h"

/* ------------------------------------------------------------------ OAM */

/* One hardware sprite. Ordinary ones fill the shadow OAM upwards from oam_low, foreground ones downwards from
 * oam_high. The PPU's priority rotation starts at oam_high (sprites_end), so the latter cover all others.
 * False = the two have met. */
static bool put_sprite(const Piece *p, s16 x, s16 y, bool in_front) {
    if (oam_low >= oam_high) return false;
    u16 sx = x + p->dx, sy = y + p->dy;
    if (sy >= 0xE0 && sy < 0xFFE0) return true;                  /* off screen: takes no slot */
    if (sx >= 0x100 && sx < 0xFFE0) {
        view_piece(sx, sy, p->attr | 0x2000, p->attr & PIECE_BIG, (in_front ? oam_high : oam_low) / 4, in_front);
        return true;
    }
    u16 at;
    if (in_front) at = oam_high -= 4;
    else { at = oam_low; oam_low += 4; }
    Sprite *s = &oam_shadow[at / 4];
    s->x = sx; s->y = sy;
    s->attr = p->attr | 0x2000;
    u8 *extra = &wram[0x1DE0 + at / 16];                         /* 2 bits per sprite: x bit 8, size */
    int shift = at / 4 % 4 * 2;
    *extra = (*extra & ~(3 << shift)) | (sx >> 15 | (p->attr & PIECE_BIG ? 2 : 0)) << shift;
    return true;
}

/* What drawing leaves behind in $8C-$8F. The hook's last picture is made from it when a torn-off hook falls off the map (line_draw). */
#define LEFT_COUNT    RAM16(0x008C)
#define LEFT_POSITION RAM16(0x008E)

/* func_81E811. BUG in the original: when OAM is full it leaves through an `rts` although it was called with `jsl`,
 * and the return address is off by a byte: the game would crash. Presumably 128 sprites are never reached. */
void draw_pieces(u16 pieces, u16 count, s16 x, s16 y) {
    const Piece *p = RAM_AT(Piece, FRAMES + pieces);
    LEFT_COUNT = count == DRAW_IN_FRONT ? count : count & 0x7FFF;
    for (int n = count & 0x7FFF; n; n--, p++) {
        u16 sx = x + p->dx, sy = y + p->dy;
        if (!put_sprite(p, x, y, count & DRAW_IN_FRONT)) return;
        if (sy < 0xE0 || sy >= 0xFFE0) LEFT_POSITION = sy << 8 | (sx < 0x100 || sx >= 0xFFE0 ? sx & 0xFF : 0);
        LEFT_COUNT--;
    }
}

/* func_81EAFE: the same for frames of a single piece (all critters, dizzy stars); only bit 15 of count is looked at */
void draw_piece(u16 piece, u16 count, s16 x, s16 y) {
    put_sprite(RAM_AT(Piece, FRAMES + piece), x, y, count & DRAW_IN_FRONT);
}

static const FrameEntry *slot_frames(int slot) { return RAM_AT(FrameEntry, FRAMES + RAM16(FRAMES + slot * 2)); }

/* ------------------------------------------------------------------ drawing objects */

typedef struct {                /* the fields used here of the objects at $0800 (docs/objects.md) */
    u16 flags;                  /* 00 bit 15 live, bit 14 no stars, bit 0 faces right */
    u8 unused02[10];
    s16 px, py;                 /* 0C */
    u8 unused10[8];
    u16 stunned;                /* 18 frames left */
    u16 descr;                  /* 1A descriptor in bank $81 */
    u8 unused1C;
    u8 pose;                    /* 1D frame - 1; bit 7 = flicker, bit 6 = its phase */
    u16 slot;                   /* 1E */
    u8 unused20[10];
} ObjectView;
enum { OBJECTS = 0x0800, OBJECT_SIZE = 0x2A, OBJECT_COUNT = 12, DESCR_STARS_Y = 0x12 };

/* func_81EA43: one of the stars circling above a dizzy head; the lower half of the circle (sin > 0) is in front of it */
static void star_draw(u16 owner, u16 phase, s16 x, s16 y, s16 lift, int radius) {
    static const u8 twinkle[8] = { 0, 0, 1, 1, 1, 2, 2, 2 };     /* bytes at $81EAB6, frames 14-16 of the common sheet */
    SinCos dir = sine_cosine(phase);
    y += (s8)(dir.sin >> 7) + lift;
    x += (s8)((u16)(dir.cos * (radius + 1)) >> 8);
    int frame = 14 + twinkle[(owner / 32 + stage_frame) & 7];
    draw_piece(slot_frames(0)[frame * 2].pieces, phase & 0x200 ? 0 : DRAW_IN_FRONT, x, y);
}

/* func_81EA0B: three stars, a third of a turn apart. Shortly before the end they spiral in; a time with bit 15 set
 * (the unlimited stun of a fish on the hook, probably) makes them pulse instead. */
void dizzy_stars_draw(u16 owner, s16 x, s16 y, s16 lift, s16 frames_left) {
    int radius;
    if (frames_left < 0) radius = ((frames_left & 0x0F) >> 1 ^ 7) + 1;
    else radius = frames_left >> 2 < 8 ? frames_left >> 2 : 8;
    LEFT_COUNT = radius; LEFT_POSITION = lift - 0x80;
    u16 phase = (stage_frame & 0xFF) * 8 + owner;
    for (int i = 0; i < 3; i++) star_draw(owner, phase + i * 0x155, x, y, lift, radius);
}

/* func_81E791 */
void object_draw(u16 object) {
    ObjectView *o = RAM_AT(ObjectView, object);
    s16 x = o->px - bg1_scroll_x, y = o->py - bg1_scroll_y;
    u16 stars_y = rom16(0x810000 + o->descr + DESCR_STARS_Y);
    int frame;
    if (o->stunned && stars_y != 1 && !(o->flags & 0x4000)) {
        if (stars_y & 0x8000) dizzy_stars_draw(object, x, y, (stars_y ^ 0x80) + 0x80, o->stunned);  /* func_81E9F9 */
        if (o->stunned < 0x40 && !(o->stunned & 8)) return;      /* blinks when about to wake up */
        frame = 0;
    } else {
        if (o->pose & 0x80) {
            o->pose ^= 0x40;
            if (o->pose & 0x40) return;                          /* every other frame */
        }
        frame = (o->pose & 0x7F) + 1;
    }
    FrameEntry f = slot_frames(o->slot)[frame * 2 + (~o->flags & 1)];
    draw_pieces(f.pieces, f.count, x, y);
}

/* func_81E72A: the girl's stars first, then the objects */
void objects_draw(void) {
    u16 dizzy = RAM16(0x0434);
    view_begin();
    if (dizzy) dizzy_stars_draw(0x0400, RAM16(0x040C) - bg1_scroll_x, RAM16(0x040E) - bg1_scroll_y, -20, dizzy);
    for (int i = 0; i < OBJECT_COUNT; i++)
        if (RAM16(OBJECTS + i * OBJECT_SIZE) & 0x8000) object_draw(OBJECTS + i * OBJECT_SIZE);
}

/* func_81EABE */
void critter_draw(u16 critter) {
    const Critter *c = RAM_AT(Critter, critter);
    int frame = c->frame >> 8 & 0x7F, mirrored = c->frame >> 15;
    FrameEntry f = slot_frames(c->flags & CRITTER_SPRITE)[frame * 2 + mirrored];
    draw_piece(f.pieces, f.count, c->px - bg1_scroll_x, c->py - bg1_scroll_y);
}

/* func_81E770 */
void critters_draw(void) {
    for (int i = 0; i < CRITTER_COUNT; i++)
        if (critters[i].flags & CRITTER_LIVE) critter_draw(CRITTERS + i * sizeof(Critter));
}

/* ------------------------------------------------------------------ loading */

/* func_81EC72: BG palette row 1, colours 16-31 (used by the text layers, probably) */
void sprite_palette_load(void) { memcpy(wram + PALETTE + 0x20, rom + 0xEC32, 32); }

/* func_81EE5D: which sheet goes in a slot. Movers may share one: then only the palette can differ.
 * A mover without graphics gets an empty sheet. */
SlotSheet slot_sheet(int slot) {
    SlotSheet s = { 0, 0, false, false, -1 };
    if (!(slot_ids[slot] & 0x8000)) {
        u32 d = 0x810000 | object_descr[slot];
        s.sheet = rom24(d + 8);
        s.palette = rom8(d + 11);
        return s;
    }
    const u16 *descr = mover_descr - FIRST_MOVER_SLOT;           /* same index as slot_ids */
    u32 d = 0x820000 | descr[slot];
    s.sheet = rom24(d + 10);
    s.palette = rom8(d + 13);
    if (!rom16(d + 10)) { s.sheet = 0x81EF16; return s; }        /* sic: tests the low 16 bits only */
    for (int i = slot - 1; i >= FIRST_MOVER_SLOT; i--) {     /* the original also tries slot 7, which is not a descriptor */
        if (!descr[i]) continue;                         /* an empty slot (the original compares low RAM there, $000A) */
        u32 other = 0x820000 | descr[i];
        if (rom24(other + 10) != s.sheet) continue;
        slot_big_tiles[slot] = slot_big_tiles[i];
        slot_small_tiles[slot] = slot_small_tiles[i];
        s.same_as = i;
        s.have_tiles = true;
        s.have_all = rom8(other + 13) == rom16(d + 13);          /* sic: byte against word, so byte 14 must be 0 */
        break;
    }
    return s;
}

/* func_81EF1E: put the sheet's colours in the OBJ half of the palette, or find them there.
 * palette byte: 0 = all of the sheet's colours; else high nibble = first row of 16, low nibble = number of rows. */
void sheet_load_palette(int slot, const SlotSheet *s, u16 *palette_end) {
    enum { OBJ_COLOURS = 0x100, LIMIT = 0x200 };                 /* bytes */
    slot_palette[slot] = *palette_end << 4 & 0x0E00;
    u32 from = s->sheet + sizeof(SheetHeader) + (s->palette & 0xF0) * 2;
    int words = s->palette ? (s->palette & 0x0F) * 16 : rom16(s->sheet) / 2;
    if (!words) return;
    int at;
    for (at = OBJ_COLOURS; at != *palette_end; at += 32) {
        int i = 0;
        while (i < words && RAM16(PALETTE + at + i * 2) == rom16(from + i * 2)) i++;
        if (i == words && at + words * 2 <= LIMIT) {             /* already there */
            slot_palette[slot] = at << 4 & 0x0E00;
            return;
        }
    }
    *palette_end += words * 2;
    while (*palette_end > LIMIT) host_busy();                    /* the original hangs here: a data error */
    for (int i = 0; i < words; i++) RAM16(PALETTE + at + i * 2) = rom16(from + i * 2);
}

static void vram_words(u32 *from, int words) {
    for (; words; words--, *from += 2) hw_write16(0x2118, rom16(*from));
}

/* func_81EFB8: 16x16 tiles, stored as top half, bottom half; 8 fit in a double row of VRAM */
void sheet_load_big_tiles(int slot, u32 sheet, u16 *vram, u16 *tile) {
    slot_big_tiles[slot] = *tile;
    u16 size = rom16(sheet + 2);
    *tile = (*tile + size / 32) & 0x1FF;
    u32 from = sheet + sizeof(SheetHeader) + rom16(sheet);
    for (int n = size / 128; n; n--) {
        hw_write16(0x2116, *vram);
        vram_words(&from, 32);
        hw_write16(0x2116, *vram + 0x100);
        vram_words(&from, 32);
        *vram += 0x20;
        if (!(*vram & 0xF0)) *vram += 0x100;                     /* skip the row of bottom halves */
    }
}

/* func_81F031: 8x8 tiles. They fill the rest of the row the big ones ended in, then *gap: the rest of the row below. */
void sheet_load_small_tiles(int slot, u32 sheet, u16 *vram, u16 *gap, u16 *tile) {
    slot_small_tiles[slot] = *tile;
    u16 size = rom16(sheet + 4);
    if (!size) return;
    *tile = (*tile + size / 32) & 0x1FF;
    u32 from = sheet + sizeof(SheetHeader) + rom16(sheet) + rom16(sheet + 2);
    for (int n = size / 32; n; n--) {
        hw_write16(0x2116, *vram);
        vram_words(&from, 16);
        *vram += 0x10;
        if (!(*vram & 0xF0) && *gap) { *vram = *gap; *gap = 0; }
    }
}

/* func_81F09A: translate a sheet's frame list into RAM: a FrameEntry pair per frame, then the pieces with final tile
 * numbers and palette. Object slots 1-7 also get mirrored pieces; movers and effects use one picture for both. */
u16 sheet_build_frames(int slot, u32 sheet, u16 out, SmallTileMap m) {
    RAM16(FRAMES + slot * 2) = out;
    u32 list = sheet + sizeof(SheetHeader) + rom16(sheet) + rom16(sheet + 2) + rom16(sheet + 4);
    int frames = rom16(list);
    FrameEntry *entries = RAM_AT(FrameEntry, FRAMES + out);
    u16 end = out + frames * 8;
    for (int f = 0; f < frames; f++) {
        u32 from = list + rom16(list + 2 + f * 4);
        u16 count = rom16(list + 4 + f * 4);
        entries[f * 2] = entries[f * 2 + 1] = (FrameEntry){ end, count };
        for (int n = count & 0x7FFF; n; n--, from += sizeof(Piece), end += sizeof(Piece)) {
            u16 attr = rom16(from + 4);
            if (attr & PIECE_BIG) {
                /* n-th 16x16 tile -> VRAM column n % 8 * 2, double row n / 8 */
                attr = ((attr + slot_big_tiles[slot]) & 0xFFE0) + ((attr + slot_big_tiles[slot]) & 0x1C) / 2 + 0x60;
            } else {
                attr += slot_small_tiles[slot];
                attr += (attr & 0x1FF) < m.row_start ? m.first_row : m.later_rows;
            }
            *RAM_AT(Piece, FRAMES + end) = (Piece){ rom16(from), rom16(from + 2), attr + slot_palette[slot] };
        }
    }
    if (slot == 0 || slot >= FIRST_MOVER_SLOT) return end;
    for (int f = 0; f < frames; f++) {
        const Piece *p = RAM_AT(Piece, FRAMES + entries[f * 2].pieces);
        entries[f * 2 + 1].pieces = end;
        for (int n = entries[f * 2].count & 0x7FFF; n; n--, p++, end += sizeof(Piece))
            *RAM_AT(Piece, FRAMES + end) = (Piece){ -(p->dx + (p->attr & PIECE_BIG ? 16 : 8)), p->dy, p->attr ^ PIECE_FLIP_X };
    }
    return end;
}

/* func_81ED87: big tiles of all slots, then small tiles, then the frame tables. slot_sheet is asked again each time:
 * for a mover that shares a sheet it also copies the tile numbers, which the pass before has just settled. */
void sheets_load(void) {
    enum { OBJ_TILES = 0x0600 };
    u16 palette_end = 0x120, vram = OBJ_TILES, tile = 0;
    hw_write8(0x2115, 0x80);
    for (int i = 0; i < SLOT_COUNT; i++) {
        if (!slot_ids[i]) continue;
        SlotSheet s = slot_sheet(i);
        sheet_load_palette(i, &s, &palette_end);
        if (!s.have_tiles) sheet_load_big_tiles(i, s.sheet, &vram, &tile);
    }
    /* The big tiles end in the middle of a double row: columns up to 15 of its upper row are used first,
     * then those of its lower row, then whole rows. */
    u16 upper = vram / 16, gap = vram + 0x100;
    object_tiles_end = upper;
    SmallTileMap m;
    m.first_row = upper & 0x1FF;
    m.row_start = 16 - (upper & 15);
    m.later_rows = m.first_row + 16 - m.row_start;
    tile = 0;
    for (int i = 0; i < SLOT_COUNT; i++) {
        if (!slot_ids[i]) continue;
        SlotSheet s = slot_sheet(i);
        if (!s.have_tiles) sheet_load_small_tiles(i, s.sheet, &vram, &gap, &tile);
    }
    if (vram / 16 >= object_tiles_end) object_tiles_end = vram / 16;

    u16 out = 2 * SLOT_COUNT;                                    /* from FRAMES, as all pointers in the tables */
    for (int i = 0; i < SLOT_COUNT; i++) {
        if (!slot_ids[i]) continue;
        SlotSheet s = slot_sheet(i);
        if (s.have_all) RAM16(FRAMES + i * 2) = RAM16(FRAMES + s.same_as * 2);
        else out = sheet_build_frames(i, s.sheet, out, m);
    }
    while (out >= FRAMES_LAST) host_busy();                      /* the original hangs here: a data error */
}

/* func_81EC81: at the start of a stage, clear the OBJ tiles, reset the water, read which objects and movers the
 * stage uses, and load their sheets */
void stage_objects_load(void) {
    memset(wram + PALETTE + 0x100, 0, 0x100);
    memcpy(wram + PALETTE + 0x100, rom + 0xEC52, 32);            /* the girl's colours, probably */
    hw_write8(0x2115, 0x80);
    hw_write16(0x2116, 0);
    for (int i = 0; i < 0x600; i++) hw_write16(0x2118, 0);

    water_level_px = RAM16(0x0BB6) = stage_word(0x1B);
    water_y = water_y_before = water_level_px * PIXEL + MAP_TOP;
    RAM16(0x0BB4) = RAM16(0x0BB0) = RAM16(0x0BB8) = 0;
    water_speed_px = 0;

    enum { EFFECTS = 1, SPLASH = 2 };
    object_classes[0] = EFFECTS;
    object_classes[7] = SPLASH;
    mover_classes[0] = 0;
    for (int i = 0; i < 6; i++) object_classes[1 + i] = stage_word(0x06 + i) & 0xFF;
    for (int i = 0; i < 7; i++) mover_classes[1 + i] = stage_word(0x14 + i) & 0xFF;
    for (int i = 0; i < 8; i++) {
        u16 object = object_classes[i], mover = mover_classes[i];
        object_descr[i] = object ? rom16(0x81D3E9 + object * 2) : 0;
        mover_descr[i] = mover ? rom16(0x82A75B + mover * 2) : 0;
        slot_ids[i] = object;
        slot_ids[FIRST_MOVER_SLOT + i] = mover ? mover | 0x8000 : 0;
    }
    sheets_load();
    movers_init();
}
