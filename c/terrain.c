/* Pixel-exact terrain: point lookups and moving a body against it; and the random number generator. */
#include "terrain.h"

#define rng_state RAM16(0x023C)

/* Each shape as eight row masks (leftmost pixel = bit 7) and as eight column masks (top pixel = bit 0) */
#define SHAPE_ROWS    0x8199C8
#define SHAPE_COLUMNS 0x819908

/* func_81D346: next pseudo-random number (add, rotate and xor, with the carries the 65816 leaves behind) */
u16 random_next(void) {
    u32 t = rng_state + 0x8765;
    u16 v = t << 1 | (t >> 16 & 1);              /* rol through the add's carry */
    u16 carry = t >> 15 & 1;
    v = (u16)(v << 8 | v >> 8) ^ 0xBCDE;
    u16 r = v >> 1 | carry << 15;  carry = v & 1;
    v = r >> 1 | carry << 15;      carry = r & 1;
    t = v + 0x1969 + carry;
    v = (u16)t >> 1 | (t >> 16) << 15;  carry = t & 1;
    return rng_state += v + carry;
}

/* ---- Points ------------------------------------------------------------------------------------------- */

static TerrainPoint probe(u8 id, u16 x, u16 row) {
    u8 mask = rom8(SHAPE_ROWS + (id & 0xF8) + row);
    return (TerrainPoint){ mask & 0x80 >> (x & 7), id, row };
}

/* func_818858: terrain at a pixel. Above the field it looks at the row just above it, below at the one just below
 * (both are copies of the edge, see TILE_MAP). */
TerrainPoint terrain_probe(u16 x, s16 y) {
    if ((u16)y >= 0x200) y = y < 0 ? -1 : 0x200;
    u16 from_top = y + 0x20;                      /* the map starts 32 pixels above the field */
    return probe(wram[TILE_MAP + (from_top >> 3) * 64 + (x >> 3 & 63)], x, from_top & 7);
}

/* func_818858, and func_818800, which is the same but preserves X and Y */
bool terrain_solid_at(u16 x, s16 y) { return terrain_probe(x, y).solid; }

/* func_8188A6: terrain id at a pixel, clamped to the field's first and last rows */
u8 terrain_id_at(u16 x, s16 y) {
    if ((u16)y >= 0x200) y = y < 0 ? 0 : 0x1FF;
    return wram[FIELD_MAP + (y >> 3) * 64 + (x >> 3 & 63)];
}

/* Biased 1/64 pixel y to one inside the field, still in 1/64 pixel */
static u16 clamp_to_field(u16 y) {
    if (y < 0x8000) return y;
    return y >= 0xC000 ? 0 : 0x7FC0;
}
static u16 field_tile(u16 x, u16 y) { return (y >> 9 & 63) * 64 + (x >> 9 & 63); }
static u16 pixel(u16 v) { return v >> 6 & 7; }     /* pixel within its tile of a 1/64 pixel coordinate */

/* func_8188CF: terrain at a 1/64 pixel position */
TerrainPoint terrain_probe_sub(u16 x, u16 y) {
    y = clamp_to_field(y - Y_ORIGIN);
    return probe(wram[FIELD_MAP + field_tile(x, y)], pixel(x), pixel(y));
}

/* func_818924: nonzero if anything is solid in the row of 14 pixels centred on x (the soles of a body) */
u8 terrain_row_solid(u16 x, u16 y) {
    x -= 7 * SUBPIXELS;
    y = clamp_to_field(y - Y_ORIGIN);
    const u8 *id = &wram[FIELD_MAP + field_tile(x, y)];
    u16 first = pixel(x);
    u32 span = 0xFFFC00 >> first;                 /* 14 pixels over three tiles, leftmost = bit 23 */
    u8 solid = 0;
    for (int i = 0; i < 3; i++)
        solid |= rom8(SHAPE_ROWS + (id[i] & 0xF8) + pixel(y)) & span >> (16 - 8 * i);
    return solid;
}

/* ---- Boxes -------------------------------------------------------------------------------------------- */

enum { BODY_WIDTH = 14, BODY_HEIGHT = 28 };
#define FIELD_RIGHT 0x7CC0                          /* first left edge at which the box leaves the field: 499 pixels */
#define MAP_TOP (Y_ORIGIN - 32 * SUBPIXELS)        /* biased y of TILE_MAP's first row */

static u8 columns_of(u8 id, u16 column) { return rom8(SHAPE_COLUMNS + (id & 0xF8) + column); }

/* func_81906F: which rows of a row of tiles have something solid within a body's width? tile = offset from
 * TILE_MAP of the leftmost tile, column = the body's first pixel in it. Bit 0 = top row. (The original samples
 * every second column, which is enough: the slopes are 2 pixels per step.) */
u8 terrain_rows_across(u16 tile, u16 column) {
    u8 rows = 0;
    for (u16 c = column; c < column + BODY_WIDTH; c++)
        rows |= columns_of(wram[TILE_MAP + tile + (c >> 3)], c & 7);
    return rows;
}

/* func_8189C0: does the body's box touch anything solid (or stick out of the field's sides)? Asked before
 * letting go of a ladder or grabbing a ledge. The box sits one pixel higher than the one body_move uses. */
bool body_blocked(const Body *b) {
    u16 left = b->x - 7 * SUBPIXELS;
    u16 top = b->y - Y_ORIGIN - 14 * SUBPIXELS - b->foot_gap;
    u32 row = (top >> 9) * 64;
    if (row >= 0x1000) {
        row = row < 0x1800 ? 0x1000 : 0xFF00;     /* above the field this was meant as -4 rows: it reads $7F4000 */
        top = 0;
    }
    RAM16(0x008C) = left; RAM16(0x008E) = top;        /* scratch, as in body_move */
    if (left >= FIELD_RIGHT) return true;
    u16 first = pixel(top);
    uint64_t body_rows = (((uint64_t)1 << BODY_HEIGHT) - 1) << first;
    for (int i = 0; i < 5; i++) {
        u32 tile = FIELD_MAP + row + 64 * i + (left >> 9) - TILE_MAP;
        u8 rows = 0;
        for (u16 c = pixel(left); c < pixel(left) + BODY_WIDTH; c++)
            rows |= columns_of(wram[TILE_MAP + tile + (c >> 3)], c & 7);
        if (rows & (u8)(body_rows >> 8 * i)) return true;
    }
    return false;
}

static u16 lowest_bit(u8 v)  { u16 n = 0; while (!(v >> n & 1)) n++; return n; }
static u16 highest_bit(u8 v) { u16 n = 7; while (!(v >> n & 1)) n--; return n; }
static u16 distance(u16 a, u16 b) { s16 d = a - b; return d < 0 ? -d : d; }

/* Row offset (a multiple of 64) in TILE_MAP of the tiles a box's top edge is in */
static u16 top_row(u16 top) {
    u16 row = ((u16)(top - MAP_TOP) >> 9) * 64;
    if (row >= 0x1100) row = row < 0x1900 ? 0x1100 : 0;
    return row;
}

/* The box's upper left corner overlaps something. How far down is the first free row? Looks at the tile rows from
 * the one the top edge is in, whose solid rows from the top edge down are `rows`. Returns pixels from that tile
 * row's top, or 0 when nothing is in the way. */
static u16 free_row_below(u16 tile, u16 column, u8 rows, bool sides_blocked, u8 *last_rows) {
    *last_rows = 0;
    if (!sides_blocked) {
        if (!rows) return 0;
        if (!(rows & 0x80)) { *last_rows = rows; return highest_bit(rows) + 1; }
    }
    for (int i = 1; i <= 2; i++)
        if ((*last_rows = terrain_rows_across(tile + 64 * i, column))) return 8 * i + highest_bit(*last_rows) + 1;
    return 8;
}

/* Which way the ground under one contacting tile slopes, from table $8192E2 */
enum { FLAT_LEFT = 0x20, FLAT_RIGHT = 0x10 };
static u8 slope_bits(u8 shape) {
    if (shape == SHAPE_EMPTY) return 0;
    if (shape == SHAPE_FLOOR_UP_LOW || shape == SHAPE_FLOOR_UP_HIGH) return MOVE_RISES_RIGHT | FLAT_RIGHT;
    if (shape == SHAPE_FLOOR_DOWN_HIGH || shape == SHAPE_FLOOR_DOWN_LOW) return MOVE_FALLS_RIGHT | FLAT_LEFT;
    return FLAT_LEFT | FLAT_RIGHT;
}

/* The feet rest on the ground at `sole` (field 1/64 pixels): slot << 8 and slope bits. */
static u16 ground_under(u16 left, u16 sole) {
    const u8 *id = &wram[FIELD_MAP + field_tile(left, sole)];
    u16 column = pixel(left);
    u32 span = 0xFFFC00 >> column;
    u8 shape[3], slot = 0;
    for (int i = 0; i < 3; i++) {
        u8 across = span >> (16 - 8 * i);
        if (i == 2 && column == 7) across = 0x1F;   /* typo in the table at $818DC5: should be $F8 */
        bool touching = rom8(SHAPE_ROWS + (id[i] & 0xF8) + pixel(sole)) & across;
        shape[i] = touching ? TERRAIN_SHAPE(id[i]) : SHAPE_EMPTY;
        if (touching && TERRAIN_SLOT(id[i]) > slot) slot = TERRAIN_SLOT(id[i]);     /* the highest slot wins */
    }
    /* A slope only counts if the uphill half of the body is not also held up by something on the other side */
    u16 middle = column + 7;
    const u8 *right = &shape[middle >> 3];
    u8 left_half = slope_bits(shape[0]) | (column >= 2 ? slope_bits(shape[1]) : 0);
    u8 right_half = slope_bits(right[0]) | ((middle & 7) >= 2 ? slope_bits(right[1]) : 0);
    u8 bits = (left_half & (MOVE_FALLS_RIGHT | FLAT_LEFT)) | (right_half & (MOVE_RISES_RIGHT | FLAT_RIGHT));
    if (bits & FLAT_RIGHT) bits &= ~MOVE_FALLS_RIGHT;
    if (bits & FLAT_LEFT) bits &= ~MOVE_RISES_RIGHT;
    return slot << 8 | (bits & (MOVE_FALLS_RIGHT | MOVE_RISES_RIGHT));
}

/* On a slope one edge of the box carries it, so its middle hangs above the ground. By how much (1/64 pixel, up
 * to 3 pixels)? tile = the tile row the ground was found in. */
static u16 gap_under_middle(u16 tile, u16 column, u16 top) {
    u16 middle = column + 7, sole_row = (pixel(top) + BODY_HEIGHT - 1) & 7, below = 0;
    tile += middle >> 3;
    u8 rows = columns_of(wram[TILE_MAP + tile], middle & 7);
    if (!rows) {
        rows = columns_of(wram[TILE_MAP + tile + 64], middle & 7);
        if (!rows) return 2 * SUBPIXELS;
        below = 8;
    }
    u16 gap = below + lowest_bit(rows) - sole_row;
    return (gap < 3 ? gap : 3) * SUBPIXELS;
}

/* The box does not fit at (left, top) at all: slide it sideways to a tile boundary if that is no further than about
 * two pixels beyond where it came from. Returns false if neither side will do. */
static bool push_out_sideways(u16 *left, u16 old_left, s16 vx, u16 *result) {
    u16 to_left = ((*left - 3 * SUBPIXELS) & 0xFE00) | 0xBF;      /* right edge just before a tile boundary */
    u16 to_right = (*left + 0x200) & 0xFE00;                      /* left edge on a tile boundary */
    bool can_left = to_left < 0x8000 && to_left + 2 * SUBPIXELS >= old_left;
    bool can_right = to_right < 0x7C80 && to_right - 2 * SUBPIXELS - 1 < old_left;
    if (!can_left && !can_right) return false;
    *result &= 0x0FFC;                                            /* start again, but keep the slot and slope */
    if (can_right && (!can_left || vx < 0)) { *result |= MOVE_WALL_LEFT;  *left = to_right; }
    else                                    { *result |= MOVE_WALL_RIGHT; *left = to_left; }
    return true;
}

/* One attempt at putting the box at (left, *top). Moves *top out of ceilings and floors; false if it cannot. */
static bool fit_vertically(u16 left, u16 old_left, u16 *top, u16 old_top, u16 *gap, u16 *result) {
    u16 column = pixel(left), slack = distance(left, old_left) >> 1;   /* a slope moves it 1 pixel per 2 across */
    u16 tile = top_row(*top) + (left >> 9 & 63);
    RAM16(0x0094) = tile;                             /* scratch, but octopus_bump finds it there */

    /* head: the first tile row, and both upper corners one tile further down */
    u16 right = column + 5;
    bool sides_blocked = columns_of(wram[TILE_MAP + tile + 64], column)
                      || columns_of(wram[TILE_MAP + tile + 65 + (right >> 3)], right & 7);
    u8 last_rows, rows = terrain_rows_across(tile, column) & 0xFF << pixel(*top);
    u16 down = free_row_below(tile, column, rows, sides_blocked, &last_rows);
    if (down) {
        u16 pushed = (*top & 0xFE00) + down * SUBPIXELS;
        if (last_rows >= 15 && last_rows < 255) pushed++;         /* the table lookup's high byte leaks in */
        u16 lower = *top >= old_top ? *top : old_top;
        if ((s16)(lower + slack - pushed) < -2 * SUBPIXELS) return false;
        *top = pushed;
        RAM16(0x0094) = tile += (down >> 3) * 64;
        *result |= MOVE_CEILING;
    }

    /* feet: first solid row from two tiles below the head on */
    u16 in_map = (u16)(*top - MAP_TOP) < 0x8800 ? *top : 0;
    int i;
    for (i = 2, rows = 0; i <= 4 && !rows; i++) {
        rows = terrain_rows_across(tile + 64 * i, column);
        if (i == 4) rows &= (2 << pixel(in_map)) - 1;
    }
    if (!rows) return true;                                       /* in the air */
    i--;
    u16 height = 8 * i + lowest_bit(rows) - pixel(in_map);        /* pixels from the box's top to the ground */
    if (height >= BODY_HEIGHT) return true;
    u16 ground_tile = tile + 64 * i;
    u16 lifted = *top - (BODY_HEIGHT - 1 - height) * SUBPIXELS;   /* its last row stays in the ground */
    if ((lifted ^ *top) & 0xFFC0 && *result & MOVE_CEILING) return false;
    u16 higher = *top < old_top ? *top : old_top;
    if ((s16)(higher - slack - lifted) >= 3 * SUBPIXELS) return false;      /* too high a step */
    *top = lifted;

    u16 sole = clamp_to_field(lifted - Y_ORIGIN + (BODY_HEIGHT - 1) * SUBPIXELS);
    *result = (*result | MOVE_GROUND) & ~(MOVE_FALLS_RIGHT | MOVE_RISES_RIGHT);
    *result |= ground_under(left, sole);

    /* did lifting it push the head into something? */
    u16 head_tile = ((u16)(lifted - MAP_TOP) >> 9) * 64 + (left >> 9 & 63);
    RAM16(0x0094) = head_tile & ~63;                  /* here the row alone */
    if (terrain_rows_across(head_tile, column) & 0xFF << pixel(lifted)) return false;

    if (*result & (MOVE_FALLS_RIGHT | MOVE_RISES_RIGHT)) {
        *gap = gap_under_middle(ground_tile, column, lifted);
        if (*gap < 2 * SUBPIXELS) *result &= ~(MOVE_FALLS_RIGHT | MOVE_RISES_RIGHT);
    }
    return true;
}

/* func_818B82: move a body by its velocity and settle it against the terrain. Ceilings push it down, floors up
 * (by at most 3 pixels plus the slope's share of the sideways movement), and when neither fits it is pushed back
 * sideways to the nearest tile boundary and tried again. Velocity is left alone: the caller acts on the result. */
u16 body_move(Body *b) {
    u16 result = 0, gap;
    u16 old_left = b->x - 7 * SUBPIXELS, left = old_left + b->vx;
    if (left >= 0xC000)          { result = MOVE_WALL_LEFT;  left = 0; }
    else if (left >= FIELD_RIGHT) { result = MOVE_WALL_RIGHT; left = FIELD_RIGHT - 1; }
    u16 old_top = b->y - 13 * SUBPIXELS - b->foot_gap, top;
    RAM16(0x008C) = old_left; RAM16(0x008E) = old_top;      /* scratch, but line_draw can find it there: LEFT_POSITION in metasprites.c */
    for (;;) {
        host_busy();
        gap = 0;
        top = old_top + b->vy;
        if (fit_vertically(left, old_left, &top, old_top, &gap, &result)) break;
        if (!push_out_sideways(&left, old_left, b->vx, &result)) {
            b->foot_gap = 0;
            return result | MOVE_CRUSHED;
        }
    }
    if (!(result & MOVE_GROUND)) gap = SUBPIXELS;
    b->foot_gap = gap;
    b->x = left + 7 * SUBPIXELS;
    b->y = top + 13 * SUBPIXELS + gap;
    return result;
}

/* func_818B6C: move, and remember what is underfoot */
u16 body_place(Body *b) {
    enum { UNDERFOOT = MOVE_SLOT | MOVE_FALLS_RIGHT | MOVE_RISES_RIGHT };
    b->flags &= ~UNDERFOOT;
    u16 result = body_move(b);
    if (result & MOVE_GROUND) b->flags |= result & UNDERFOOT;
    return result;
}

/* ---- Lines -------------------------------------------------------------------------------------------- */

/* The line tracer itself ($80DDE9-$80E283) is line_clear in c/line.c.
 *
 * func_80E29E, func_80E300 (first half): terrain id for its current tile, row * 64 + column with a signed row.
 * Rows outside the field read the copies of its edges. The originals go on to fetch all eight column masks to direct
 * page $F8-$FF, and one column's mask to $81. */
u8 terrain_id_for_line(u16 tile) {
    if (tile < 0x1000) return wram[FIELD_MAP + tile];
    return wram[(tile >= 0x9000 ? TILE_MAP + 0xC0 : FIELD_MAP + 0x1000) + (tile & 63)];
}
