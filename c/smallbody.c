/* Collision of small things with the terrain: snails, clams, frogs (12x12 box) and flying points. */
#include "smallbody.h"

enum { BOX = 12, HALF = 6 * SUBPIXELS };
#define FIELD_RIGHT 0x7D40                               /* first left edge at which the box leaves the field */
#define COLUMN_MASKS 0x819908                           /* solid rows of each column of each shape, bit 0 = top */
#define ROW_MASKS    0x8199C8                           /* solid columns of each row of each shape, bit 7 = left */
#define SLOPE_OF_SHAPE 0x81970B                         /* MOVE_FALLS_RIGHT / MOVE_RISES_RIGHT per shape */

static u16 pixel(u16 v) { return v >> 6 & 7; }
static int lowest_bit(u8 v)  { int n = 0; while (n < 7 && !(v >> n & 1)) n++; return v ? n : 0; }
static int highest_bit(u8 v) { int n = 7; while (n > 0 && !(v >> n & 1)) n--; return n; }
static int magnitude(s16 v) { return v < 0 ? -v : v; }

/* The solid rows a box at (left, top) overlaps, one byte per tile row, bit 0 = the tile's top row. The box touches
 * two or three tile rows. Coordinates count from the field's corner. */
typedef struct {
    u8 rows[4];
    int first;                                          /* the box's top row within the first tile */
    int pair;                                           /* index of the last two tile rows */
} Overlap;
static bool overlap(u16 left, u16 top, Overlap *o) {
    u8 *rows = o->rows;
    memset(o, 0, sizeof *o);
    int first = pixel(top);
    if (left >= FIELD_RIGHT) first = left >> 8 & 7;     /* quirk: 8-bit load, so this is the column's high byte */
    else if (top >= 0x8000) first = 0;
    int end = first + BOX - 1;
    o->first = first;
    o->pair = (end >> 3) - 1;
    if (left >= FIELD_RIGHT) {                           /* beyond the sides everything is solid */
        rows[0] = 0xFF << first;
        for (int i = 1; i < end >> 3; i++) rows[i] = 0xFF;
        rows[end >> 3] = (2 << (end & 7)) - 1;
        o->pair = 0;                                    /* quirk: one less than for real terrain */
        return true;
    }
    u16 tile;                                           /* above and below the field: its repeated edge rows */
    if (top < 0x8000) tile = FIELD_MAP + (top >> 9) * 64;
    else tile = TILE_MAP + (top & 0x4000 ? 0 : 0x1100);
    tile += left >> 9 & 63;

    /* every second column is enough: slopes are 2 pixels per step */
    u16 column = pixel(left), last = (column & ~1) + BOX - 2 + (column & 1) * 2;
    u8 any = 0;
    for (int i = 0; i <= end >> 3; i++, tile += 64) {
        for (u16 c = column & ~1; c <= last; c += 2)
            rows[i] |= rom8(COLUMN_MASKS + (wram[tile + (c >> 3)] & 0xF8) + (c & 7));
        if (i == 0) rows[i] &= 0xFF << first;
        if (i == end >> 3) rows[i] &= (2 << (end & 7)) - 1;
        any |= rows[i];
    }
    return any;
}

/* func_8194FC: does the box touch anything solid where it is? */
bool small_body_blocked(const Body *b) {
    Overlap o;
    return overlap(b->x - HALF, b->y - Y_ORIGIN - HALF, &o);
}

/* Moves the box at column `left` out of the ground or the ceiling, whichever is nearer, to a new *y. Fails, meaning
 * that it is a wall, when that takes more than twice the sideways speed or when it then still touches something. */
static bool settle(u16 left, u16 *y, u16 old_y, int speed, u16 *result) {
    u16 top = *y - Y_ORIGIN - HALF;
    Overlap o;
    while (overlap(left, top, &o)) {
        host_busy();
        const u8 *rows = o.rows;
        int i = o.pair, first = o.first;
        if (*result & (MOVE_GROUND | MOVE_CEILING)) return false;
        u8 up = 0xFF, down = 0xFF;                      /* pixels; 255 = no use */
        if (!rows[i]) i++;                              /* topmost solid row in the lower two tiles */
        if (rows[i])      up = BOX - (8 * i + lowest_bit(rows[i]) - first);
        if (rows[1])      down = 8 + highest_bit(rows[1]) - first;
        else if (rows[0]) down = highest_bit(rows[0]) - first;
        if (down >= up) {
            u16 lifted = (*y - up * SUBPIXELS) | 0x3F;
            if (speed < 2 * (s16)(old_y - lifted - SUBPIXELS)) return false;
            top = (top - up * SUBPIXELS) | 0x3F;
            *y = lifted;
            *result = (*result & 0x3FFF) | MOVE_GROUND;
        } else {
            u16 shift = (u8)(down + 1) * SUBPIXELS, lowered = (*y + shift) & 0xFFC0;
            if (speed < 2 * (s16)(lowered - old_y - SUBPIXELS)) return false;
            top = (top + shift) & 0xFFC0;
            *y = lowered;
            *result = (*result & 0x3FFF) | MOVE_CEILING;
        }
    }
    return true;
}

/* func_819324: move by the velocity. The box climbs slopes of up to 63 degrees; at anything steeper it is put back at
 * the wall's tile boundary and tried again. Velocity is left alone. The position is stored even when crushed. */
u16 small_body_move(Body *b) {
    u16 result = 0, x = b->x + b->vx, y;
    for (;;) {
        host_busy();
        u16 left = x - HALF;
        y = b->y + b->vy;
        if (settle(left, &y, b->y, magnitude(b->vx), &result)) break;
        bool crushed;                                   /* it would end up further back than where it came from */
        if (b->vx < 0) {
            x = ((left & 0xFE00) + 0x200) + HALF;       /* left edge onto the next tile boundary */
            crushed = (u16)(x - 1) >= b->x;
        } else {
            x = (((left + 0x2C0) & 0xFE00) - 1 - 0x2C0) + HALF;     /* right edge just before one */
            crushed = x < b->x;
        }
        if (crushed) { result |= MOVE_CRUSHED; break; }
        result = (result & 0x0FFF) | (b->vx < 0 ? MOVE_WALL_LEFT : MOVE_WALL_RIGHT);
    }
    b->x = x;
    b->y = y;
    return result;
}

static u16 clamp_to_field(u16 v) { return v < 0x8000 ? v : v & 0x4000 ? 0 : 0x7FC0; }

/* func_819636: what the box stands on: the highest slot among the tiles under its bottom row, and slope bits */
u16 small_body_ground(const Body *b) {
    u16 left = clamp_to_field(b->x - HALF), sole = clamp_to_field(b->y - Y_ORIGIN + HALF);
    const u8 *id = &wram[FIELD_MAP + (sole >> 9) * 64 + (left >> 9)];
    int start = pixel(left), end = start + BOX;
    u8 slope = 0, slot = 0;
    for (int i = 0; 8 * i < end; i++) {
        if (!(id[i] & 0xF8)) continue;
        u8 under = 0xFF;
        if (i == 0) under >>= start;
        if (end < 8 * i + 8) under &= 0xFF00 >> (end - 8 * i);
        if (!(rom8(ROW_MASKS + (id[i] & 0xF8) + pixel(sole)) & under)) continue;
        slope |= rom8(SLOPE_OF_SHAPE + TERRAIN_SHAPE(id[i]));
        if (TERRAIN_SLOT(id[i]) > slot) slot = TERRAIN_SLOT(id[i]);
    }
    return (slot << 8 | slope) & (MOVE_SLOT | MOVE_FALLS_RIGHT | MOVE_RISES_RIGHT);
}

/* func_81930A */
u16 small_body_place(Body *b) {
    b->flags &= ~(MOVE_SLOT | MOVE_FALLS_RIGHT | MOVE_RISES_RIGHT);
    u16 result = small_body_move(b);
    if (result & MOVE_GROUND) b->flags |= small_body_ground(b);
    return result;
}

/* First free pixel above (or below) a point inside a solid tile; if that is in the next tile and solid too, looks
 * once more from there. Returns false if both are blocked. */
static bool free_above(u16 x, u16 y, u8 id, u16 *out) {
    for (int tries = 2; tries; tries--) {
        int top = lowest_bit(rom8(COLUMN_MASKS + (id & 0xF8) + pixel(x)));
        y = ((y & 0xFE00) | top * SUBPIXELS) - 1;
        *out = y;
        if ((y & 0x1FF) != 0x1FF) return true;
        TerrainPoint p = terrain_probe_sub(x, y);
        if (!p.solid) return true;
        id = p.id;
    }
    return false;
}
static bool free_below(u16 x, u16 y, u8 id, u16 *out) {
    for (int tries = 2; tries; tries--) {
        int bottom = highest_bit(rom8(COLUMN_MASKS + (id & 0xF8) + pixel(x)));
        y = ((y & 0xFE00) | bottom * SUBPIXELS) + SUBPIXELS;
        *out = y;
        if (y & 0x1FF) return true;
        TerrainPoint p = terrain_probe_sub(x, y);
        if (!p.solid) return true;
        id = p.id;
    }
    return false;
}

/* loc_8197CA: move a point. Ending up in something solid, it is put above or below it, whichever is nearer to where
 * it came from, if that is less than the sideways speed (+2 pixels); else it stops at the wall's side. */
u16 point_move(u16 *px, u16 *py, s16 dx, s16 dy) {
    u16 old_y = *py, x = *px + dx, y = old_y + dy, result = 0;
    RAM16(0x008E) = old_y;                                  /* scratch that line_draw can find: LEFT_POSITION in metasprites.c */
    int limit = 0x8000 ^ (u16)magnitude(dx);                /* 0 for a speed of -0x8000 */
    for (;;) {
        host_busy();
        if (x < 0x8000) {
            TerrainPoint p = terrain_probe_sub(x, y);
            if (!p.solid) break;
            u16 above, below;
            int rise = free_above(x, y, p.id, &above) ? (u16)(old_y - above + 0x7F80) : 0xFFFF;
            int drop = free_below(x, y, p.id, &below) ? (u16)(below - old_y + 0x7F80) : 0xFFFF;
            if (drop < rise ? drop < limit : rise < limit) {
                y = drop < rise ? below : above;
                result |= drop < rise ? MOVE_CEILING : MOVE_GROUND;
                break;
            }
        }
        if (dx < 0) { x = (x | 0x3F) + 1;     result = MOVE_WALL_LEFT; }
        else        { x = (x & 0xFFC0) - 1;   result = MOVE_WALL_RIGHT; }
    }
    RAM16(0x008C) = result & (MOVE_WALL_LEFT | MOVE_WALL_RIGHT);          /* the same */
    *px = x; *py = y;
    return result;
}
