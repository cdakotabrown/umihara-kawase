/* The elastic fishing line ($80BFDC-$80E258): casting, hooking, reeling, tracing around terrain, snapping.
 * docs/line.md has the overview; the names in capitals are explained in line.h. */
#include "line.h"

#define player_flags RAM16(0x0400)      /* GIRL_* in c/playermove.h */
enum { PLAYER_LEFT = 0x0001, PLAYER_ON_GROUND = 0x0002, PLAYER_ON_LADDER = 0x0800 };
#define player_x     RAM16(0x040C)
#define player_y     RAM16(0x040E)
#define pad_held     RAM16(0x0240)
#define BUTTON_LINE  0x0080             /* A */
#define MAP_SIZE     0x200
#define MAX_LENGTH   104                /* pixels, both for the cast and for reeling out */
#define SHANK        12                 /* pixels from the hook to its eye */

static LineNode *const hook = RAM_AT(LineNode, 0x0500), *const eye = RAM_AT(LineNode, 0x0510);

/* a point per LINE_DIR (0 = right, clockwise): $80BE33 */
static Point dir_vector(int dir) { return (Point){ roms16(0x80BE33 + dir * 4), roms16(0x80BE35 + dir * 4) }; }

/* ---- the way out of endless loops -------------------------------------------------------------------- */

/* The original can freeze for ever while it moves or traces the line, for example when the line was cast while the girl falls
 * below the map (docs/line.md, "Freezes"). Every loop below whose end depends on the terrain asks endless() at each turn. In parity
 * with the original it never says yes; otherwise the line vanishes once a frame has taken more turns than any real play does,
 * the way it does when the original finds no way to trace it. Only the state of this frame counts, so the same input always
 * gives the same game. */
#ifndef UMIHARA_PROGRAM
WEAK bool host_parity = true;           /* the tests compare with the original */
#else
extern bool host_parity;                /* pc/host.h */
#endif
unsigned line_turns;                    /* taken in this frame */
static bool endless(void) { return ++line_turns > LINE_MOST_TURNS && !host_parity; }
static bool was_endless(void) { return line_turns > LINE_MOST_TURNS && !host_parity; }

/* ---- platforms and terrain ------------------------------------------------------------------------- */

static s16 platform_dy(int slot) { return RAMS16(0x0440 + slot * 2); }      /* pixels moved this frame */
static s16 conveyor_dx(int slot) { return RAMS16(0x0460 + slot * 2); }
static u8 slot_flags(int slot) { return RAM8(0x0470 + slot); }
static int node_slot(const LineNode *n) { return n->flags >> 8 & 7; }
static void set_node_slot(LineNode *n, int slot) { n->flags = (n->flags & ~NODE_SLOT) | slot << 8; }

/* Terrain id at a pixel (shape in bits 3-7, platform slot in bits 0-2) and whether that very pixel is solid.
 * func_818858 returns the byte pair (id | right neighbour << 8) in X; func_818800 is the same test alone. */
typedef struct { bool solid; u16 id; } Probe;
static Probe probe(s16 x, s16 y) {
    if ((u16)y >= MAP_SIZE) y = y < 0 ? -1 : MAP_SIZE;
    u16 row = y + 0x20;
    u32 tile = 0x4000 + (row & ~7) * 8 + (x >> 3 & 63);
    u16 id = RAM16(tile);
    return (Probe){ rom8(0x8199C8 + (id & 0xF8) + (row & 7)) & 0x80 >> (x & 7), id };
}
static bool solid(s16 x, s16 y) { return probe(x, y).solid; }

/* func_8188A6: terrain id of the tile containing a pixel, solid or not */
static u8 terrain_id_at(s16 x, s16 y) {
    if ((u16)y >= MAP_SIZE) y = y < 0 ? 0 : MAP_SIZE - 1;
    return RAM8(0x4100 + (y & 0x1F8) * 8 + (x >> 3 & 63));
}

/* ---- shared leaves of other areas, ported here so that this file stands alone ----------------------- */

/* func_808968: ask for a sound effect unless a more important one is pending */
static void play_sound(u8 id) {
    u8 priority = rom8(0x8089A9 + id);
    if (id == 0x1B && RAM8(0x1A06) != 8) return;
    if (RAM16(0x1A06) & 0x8000 || hw_read8(0x2143) & 1)
        if (priority < RAM16(0x1A04)) return;
    RAM16(0x1A04) = priority;
    RAM16(0x1A06) = 0x8000 | id;
}
enum { SND_HOOK_TERRAIN = 1, SND_HOOK_OBJECT = 2, SND_SNAP = 3, SND_OBJECT_FREED = 8 };

/* func_808D00: direction of a vector, 1024 = full turn, 0 = right, 256 = down */
static u16 direction_of(s16 dx, s16 dy) {
    u16 ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    bool steep = ay >= ax;
    u8 t = arctangent(steep ? ax : ay, steep ? ay : ax);
    int quadrant = dy < 0 ? (dx < 0 ? 2 : 3) : (dx < 0 ? 1 : 0);
    bool falling = steep ^ (quadrant & 1);          /* the table runs backwards in this octant */
    return falling ? ((u8)(0xFF - t) + 1 + quadrant * 256) & 0x3FF : t | quadrant * 256;
}

/* func_808F18: sine and cosine, 512 = 1.0 */
static s16 sine(u16 angle) { return roms16(0x818000 + (angle & 0x3FF) * 2); }
static s16 cosine(u16 angle) { return sine(angle + 0x100); }

/* func_808C30: length of a vector (table-corrected maximum) */
static u16 vector_length(s16 dx, s16 dy) {
    u16 ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    u8 large = ax > ay ? ax : ay, small = ax > ay ? ay : ax;
    if (!large) return 0;
    return (large * 256 + large * rom8(0x808C7C + (u8)(small * 128 / large))) >> 8;     /* the index register is 8 bits wide */
}

/* func_819D45: a hooked creature gets away: some kinds cry out */
static void object_freed_sound(const u8 *object) {
    u16 flags = *(u16 *)object, kind = *(u16 *)(object + 0x1A);
    if (!(flags & 0x4000) && rom16(0x810012 + kind) >= 2) play_sound(SND_OBJECT_FREED);
}

/* ---- straight line against terrain ------------------------------------------------------------------ */

/* A moving terrain tile pointer: row * 64 + column, relative to map row 0. The column wraps like the
 * original's byte arithmetic (leaving the right edge enters the next row). */
static u8 tile_shape(u16 tile) {
    if (tile < 0x1000) return RAM8(0x4100 + tile);
    return RAM8(((tile - 0x1000) & 0x8000 ? 0x40C0 : 0x5100) + (tile & 63));       /* above the map / below it */
}
static bool column_solid(u16 tile, int px, int py) {
    return rom8(0x819908 + (tile_shape(tile) & 0xF8) + px) >> py & 1;
}

/* func_80DDE9: Bresenham from `from` to `to`, both ends included; true if no solid pixel is touched, else
 * *hit is the first one. Lengths are bytes (up to 255 pixels).
 * Quirk: straight up from pixel row 5 or 6 of a tile, a typo in the masks at $80E17F ($37 $73 for $3F $7F)
 * makes it overlook row 3, or rows 2 and 3, of the first tile.
 * Quirk: a steep line that is exactly 256 pixels wide moves sideways at every step (the original subtracts width - 1 and a borrow). */
bool line_clear(Point from, Point to, Point *hit) {
    if ((u16)from.y >= MAP_SIZE && (u16)to.y >= MAP_SIZE) return true;
    bool left = (s16)(to.x - from.x) < 0, up = (s16)(to.y - from.y) < 0;
    u16 dx = left ? from.x - to.x : to.x - from.x, dy = up ? from.y - to.y : to.y - from.y;
    u16 tile = (from.x >> 3 & 63) | ((u16)(from.y << 3) & 0xFFC0);
    int px = from.x & 7, py = from.y & 7;
    bool wide = dx >= dy;
    u8 major = wide ? dx : dy, minor = wide ? dy : dx;
    u8 error = major >> 1;
    int first_row = py;
    bool first_tile = true;

    int left_over = major;
    if (!dx) {                      /* counted from the tile's edge, in a byte: longer lines wrap */
        int before = up ? 7 - py : py;
        left_over = (u8)(before + major) - before;
        if (left_over < 0) return true;
    }
    for (; ; left_over--) {
        bool overlooked = !dx && up && first_tile && ((first_row == 5 && py == 3) || (first_row == 6 && (py == 2 || py == 3)));
        if (column_solid(tile, px, py) && !overlooked) {
            hit->x = (tile & 63) << 3 | px;
            hit->y = (tile & 0xFFC0) >> 3 | py;
            return false;
        }
        if (!left_over) return true;
        bool both = error < minor || (!wide && dx && !minor);
        error -= minor;
        if (both) error += major;
        for (int k = 0; k < 2; k++) {       /* the certain step first: the order counts where a column wraps at the map's side */
            if (k == !wide) {
                if (!wide && !both) continue;
                px += left ? -1 : 1;
                if (px & ~7) { px &= 7; tile = (tile & 0xFF00) | (u8)(tile + (left ? -1 : 1)); }
            } else {
                if (wide && !both) continue;
                py += up ? -1 : 1;
                if (py & ~7) { py &= 7; tile += up ? -64 : 64; first_tile = false; }
            }
        }
    }
}

/* ---- the chain of nodes ----------------------------------------------------------------------------- */

static int segments(void) { return line.chain / 16; }

/* the last node (the player) has no anchor or length: only these fields of it are ever moved */
static void copy_end(LineNode *to, const LineNode *from) {
    to->x = from->x; to->y = from->y; to->prev_x = from->prev_x; to->prev_y = from->prev_y; to->flags = from->flags;
}

/* func_80CBC9: make room for a node after node i. False when all 15 are in use. */
static bool insert_after(int i) {
    if (line.chain >= 0xE0) return false;
    line.chain += 16;
    int n = segments();
    copy_end(&line.node[n + 1], &line.node[n]);
    for (int k = n - 1; k > i; k--) line.node[k + 1] = line.node[k];
    return true;
}

/* loc_80C9ED, loc_80D869: close the gap after `count` nodes were removed, from node `first` on. The second routine
 * copies at least one whole node, so if only the player's node follows it also drags in one from behind the end
 * (harmless). */
static void close_gap(int first, int count, bool even_the_last) {
    line.chain -= 16 * count;
    LineNode *to = &line.node[first], *end = &line.node[segments() + 1];
    if (even_the_last && to == end) *to = to[count], to++, end++;
    for (; to < end; to++) *to = to[count];
    copy_end(to, to + count);
}

/* func_80D19E, func_80DD35: on which side of the segment a -> b, as it was last frame, is the point p now?
 * Only the sign matters. If p belongs to a platform, its movement is taken back first. */
static s16 side_of_old_segment(const LineNode *a, const LineNode *b, Point p) {
    u8 id = terrain_id_at((u16)p.x < MAP_SIZE ? p.x : p.x < 0 ? 0 : MAP_SIZE - 1, p.y);
    if (id >= 8) p.y -= platform_dy(id & 7);
#define MAG(v) ((u8)((s16)(v) < 0 ? -(v) : (v)))         /* the multiplier takes 8-bit magnitudes */
#define PRODUCT(v, w) (((s16)(v) < 0) ^ ((s16)(w) < 0) ? -(MAG(v) * MAG(w)) : MAG(v) * MAG(w))
    s16 bx = b->prev_x - a->prev_x, by = b->prev_y - a->prev_y, qx = p.x - a->prev_x, qy = p.y - a->prev_y;
    return PRODUCT(bx, qy) - PRODUCT(by, qx);
}

/* loc_80CB29 (func_80CAF0, func_80CB06): has the direction (dx, dy) swung past the 45 degree diagonal of the
 * corner the line turns around at n? Then it has to touch the corner pixel's other side too. */
static bool past_diagonal(const LineNode *n, s16 dx, s16 dy) {
    bool negative = ((n->x - n->anchor_x) ^ (n->y - n->anchor_y)) & 8;      /* the node is above or left of the pixel */
    switch ((n->flags >> 12 & 3) | negative << 2) {
    case 0: case 7: return (s16)(dy - dx) < 0;
    case 1: case 2: return (s16)(dx + dy) < 0;
    case 3: case 4: return (s16)(dx - dy) < 0;
    default:        return (s16)(dx + dy - 1) >= 0;                          /* 5, 6 */
    }
}

/* func_80CB06: does pivot node i have to become a pair? */
static bool must_pair(int i) {
    LineNode *n = &line.node[i];
    if ((n->flags & (NODE_VALID | NODE_KIND)) != (NODE_VALID | NODE_PIVOT)) return false;
    if (!((n[0].flags | n[1].flags) & NODE_MOVED)) return false;
    return past_diagonal(n, n[1].x - n[0].x, n[1].y - n[0].y);
}

/* loc_80C8FB: node i becomes a pair of nodes on the two sides of its corner pixel */
static bool make_pair(int i) {
    if (!insert_after(i)) return false;
    LineNode *a = &line.node[i], *b = a + 1;
    b->prev_x = a->prev_x; b->prev_y = a->prev_y;
    b->anchor_x = a->anchor_x; b->anchor_y = a->anchor_y;
    b->flags = (a->flags & ~(NODE_MOVED | NODE_KIND)) ^ (NODE_MOVED | NODE_BESIDE);
    a->flags = (a->flags & ~(NODE_MOVED | NODE_KIND)) | NODE_PAIRED;
    s16 ox = a->x - a->anchor_x, oy = a->y - a->anchor_y;       /* rotate the offset by 90 degrees */
    b->x = a->anchor_x + (a->flags & NODE_TURN ? oy : -oy);
    b->y = a->anchor_y + (a->flags & NODE_TURN ? -ox : ox);
    return true;
}

/* A signed product as $80C976 makes it: both 8-bit factors are written in one go, so that the high byte of each length ends up in
 * the other factor. Below 256 pixels that is the plain product. */
static s16 cross_product_term(s16 v, s16 w) {
    u16 a = v < 0 ? -v : v, b = w < 0 ? -w : w, product = (u8)(a | b >> 8) * (u8)(b | a >> 8);
    return (v < 0) != (w < 0) ? -product : product;
}

/* loc_80C94B: does the line still bend at node i, or has it swung free? */
static bool still_bent(int i) {
    LineNode *n = &line.node[i];
    if (i == 1 || !(n->flags & NODE_VALID)) return true;
    if (!((n[-1].flags | n[0].flags | n[1].flags) & NODE_MOVED)) return true;
    if ((n[-1].flags & (NODE_VALID | NODE_KIND)) == (NODE_VALID | NODE_PAIRED))
        return past_diagonal(&n[-1], n[1].x - n[-1].x, n[1].y - n[-1].y);
    s16 cross = cross_product_term(n[1].y - n[-1].y, n[0].x - n[-1].x) - cross_product_term(n[1].x - n[-1].x, n[0].y - n[-1].y);
    return cross && (cross < 0) == !!(n->flags & NODE_TURN);
}

/* ---- finding the corner the line has caught on ------------------------------------------------------ */

/* Sector of a direction, +4 left, +2 up, +1 when more than half as steep as wide (1:2 is the terrain's only slope) */
static int sector_of(s16 dx, s16 dy) {
    int s = 0;
    if (dx < 0) { s = 4; dx = -dx; }
    if (dy < 0) { s += 2; dy = -dy; }
    return s + ((u16)(dy * 2) >= (u16)dx);
}

/* Clockwise order of the sectors: $80D196 */
static int sector_distance(int s, int t) {
    int d = (rom8(0x80D196 + s) - rom8(0x80D196 + t)) & 7;
    return d & 4 ? -d & 7 : d;
}

static u8 shape_row(u8 id, int row) { return rom8(0x80D23F + (id & 0xF8) + row); }     /* bit 7 = leftmost pixel */
static u8 map_tile(int tile) { return RAM8(0x4000 + tile); }       /* can run off the map into other memory */

/* func_80CE86 / func_80CF0D: follow a 1:2 slope (pairs of tiles, one row up or down per pair) to the right or
 * left. Leaves *tile at the last slope tile and *row at its corner. Returns nonzero if the terrain goes on in
 * the next column, as a level surface.
 * Quirk: ends that need the tile beside them checked ($80CEED, $80CF74) look up its platform slot instead of
 * its shape, which always reads "empty". */
static u8 follow_slope(u16 *tile, int *row, bool right, s16 stride) {
    u16 t = *tile;
    u8 expected = map_tile(t) & 0xF8, id;
    do {
        if (endless()) return 0;
        expected ^= 8;
        *tile = t;
        t += right ? 1 : -1;
        if (!(expected & 8) == right) t += right ? stride : -stride;
        id = map_tile(t) & 0xF8;
    } while (id == expected);
    int end = expected >> 3 & 7;
    *row = rom8((right ? 0x80CEFD : 0x80CF84) + end);
    if (rom8((right ? 0x80CF05 : 0x80CF8C) + end) != 2) return 0;
    t = *tile + (right ? stride : -stride);
    u8 beyond = rom8(0x80D23F + ((map_tile(t) | 7) ^ *row)) & (right ? 0x02 : 0x40);
    if (beyond) *tile = t;
    return beyond;
}

typedef struct { u16 tile; int row; s16 x; } Corner;

/* loc_80CCDB, CD45, CDCF, CE36: from a solid tile, walk along its surface to the end of the wall or floor the line
 * is bent around. which: 0 = right end of an underside, 1 = right end of a top, 2 and 3 = the left ends.
 *
 * Game bug: when a slope runs into a level surface the walk should go on from there, but $80CCCA and $80CDBE
 * (lda #$FFFF / rts) were assembled for a 16-bit A and are reached with an 8-bit one, so the CPU runs their bytes, and
 * the code after them, as other instructions. slope_misread() is what that does at the right ends in the lucky case;
 * otherwise (false here) the original runs on into garbage. */
static u8 mirrored_rom(u32 a) { return rom8(a & 0x1FFFFF); }       /* 1 MiB of ROM repeats every 32 banks */
static bool slope_misread(u16 tile, u16 step, bool added) {
    bool carry = added ? tile < step : (u16)(tile + step) >= step;                      /* of the tile step before it */
    carry = 0xFF - mirrored_rom(0x30C260 + tile) - !carry >= 0;                         /* lda #$FF / sbc $30C260,x */
    return (u8)(0xC0 - mirrored_rom(0xCCA120 + tile) - !carry) & 0x80;                  /* lda #$C0 / sbc $CCA120,x / bmi */
}
static bool walk_to_corner(int which, int sector, Corner *c, int *slips) {
    static const u8 slope_shape[4] = { 22, 18, 20, 16 };    /* and the next one: the other half of the pair */
    bool right = which < 2, underside = !(which & 1);
    u8 near_edge = right ? 0x01 : 0x80, far_edge = right ? 0x80 : 0x01;     /* columns that touch the next tile */
    c->row = 0;
    for (;;) {
        if (endless()) return false;
        u8 shape = map_tile(c->tile) >> 3;
        if (!shape) break;
        if ((shape & 0x1E) == slope_shape[which]) {
            s16 stride = which == 0 || which == 3 ? -64 : 64;
            bool steep = sector & 1, go_right = right ? steep : !steep;
            u8 goes_on = follow_slope(&c->tile, &c->row, go_right, stride);
            if (!goes_on) {
                c->x = (c->tile << 3 & 0x1F8) | (right ? (steep ? 7 : 1) : (steep ? 0 : 6));
                return true;
            }
            if (!right || !slope_misread(c->tile, stride, go_right)) return false;
            ++*slips;                       /* one return address too many on the stack */
            which = 0; underside = true;    /* and always on into the code for undersides */
            continue;
        }
        u8 edge = rom8((underside ? 0x80D136 : 0x80D116) + shape);
        if (underside ? edge & 0x80 : !edge) {       /* solid up to the tile's border: look at the next row */
            int next = c->tile + (underside ? 64 : -64);
            u8 id = map_tile(next) & 0xF8;
            if (id && shape_row(id, underside ? 0 : 7) & near_edge) {
                c->tile = next; c->row = underside ? 0 : 7;
                continue;
            }
            edge = underside ? 7 : 0;
        }
        c->row = edge;
        int beside = c->tile + (right ? 1 : -1);
        u8 id = map_tile(beside) & 0xF8;
        if (!id || !(shape_row(id, c->row) & far_edge)) break;
        c->tile = beside;
    }
    c->x = (c->tile << 3 & 0x1F8) | (right ? 7 : 0);
    return true;
}

typedef struct { Point at, anchor; u16 flags; } Bend;

/* func_80CC20: the segment after node i runs into terrain at `hit`; find the corner it must bend around. The corner
 * reached from the hit pixel may lie in a quite different direction; then search again from there. */
static bool find_corner(int i, Point hit, Bend *bend) {
    LineNode *n = &line.node[i];
    u16 flags;
    if (n[1].flags & NODE_HINT) flags = n[1].flags & NODE_HINT_TURN ? NODE_TURN : 0;
    else flags = side_of_old_segment(&n[0], &n[1], hit) < 0 ? NODE_TURN : 0;
    int sector = sector_of(n[1].x - n[0].x, n[1].y - n[0].y), slips = 0;

    bool walk = true;
    int which = 0;
    Corner c = { 0 };
    for (;;) {
        if (walk) {
            which = rom8(0x80D186 + ((flags & NODE_TURN ? 8 : 0) | (sector & 6))) >> 1;
            c.tile = (u16)((hit.y & 0xFFF8) << 3 | (hit.x >> 3 & 63)) + 0x100;
            if (!walk_to_corner(which, sector, &c, &slips)) return false;   /* the real game runs into garbage */
        }
        walk = true;
        bend->anchor.x = c.x;
        bend->anchor.y = ((c.tile >> 3 & 0x3F8) | c.row) - 32;
        flags = (flags & ~NODE_SLOT) | (map_tile(c.tile) & 7) << 8;

        /* the node goes to the side of the corner pixel that the line reaches first */
        int side = ((flags & NODE_TURN ? 8 : 0) | which * 2) & 0x0E;
        s16 ox = roms16(0x80D156 + side), oy = roms16(0x80D16E + side);
        flags = (flags & ~NODE_BESIDE) | (ox ? NODE_BESIDE : 0);
        bend->at = (Point){ bend->anchor.x + ox, bend->anchor.y + oy };
        s16 dx = bend->at.x - n->x, dy = bend->at.y - n->y;

        /* On a sector's border both neighbours count. */
        int high = 0, low = 0;
        if (dx || dy) {
            u16 ax = dx < 0 ? -dx : dx, ay2 = (dy < 0 ? -dy : dy) * 2;
            high = low = dx < 0 ? 4 : 0;
            if (!dx) low = 4;                               /* straight up or down: either side */
            if (dy < 0) { high += 2; low += 2; }
            else if (!dy) low += 2;                         /* level: either side */
            if (ay2 >= ax) high++;
            if (ay2 > ax) low++;
            if (high != sector && low != sector) {
                int next = sector_distance(sector, low) < sector_distance(sector, high) ? low : high;
                hit = bend->anchor;
                sector = next;
                if (!--line.budget) return false;
                continue;
            }
        }

        bool turned_past;       /* the line already leaves this side at more than 45 degrees: use the other one */
        switch (which) {
        case 0:  turned_past = (s16)(dx + dy - 1) < 0; break;
        case 1:  turned_past = (s16)(dy - dx) >= 0; break;
        case 2:  turned_past = (s16)(dx - dy) >= 0; break;
        default: turned_past = (s16)(dx + dy) >= 0; break;
        }
        flags &= ~NODE_KIND;
        if (turned_past) {
            bend->at.x = bend->anchor.x + roms16(0x80D15E + side);
            bend->at.y = bend->anchor.y + roms16(0x80D176 + side);
            flags ^= NODE_BESIDE;
            if (n->anchor_x == bend->anchor.x && n->anchor_y == bend->anchor.y) n->flags |= NODE_PAIRED;
        } else flags |= NODE_PIVOT;
        if (slips) {            /* the surplus return address: the end is run again with leftover registers */
            slips--;
            c.x = flags;
            c.tile = turned_past ? 0x0500 + i * 16 : which * 2;
            walk = false;
            continue;
        }
        bend->flags = flags;
        return true;
    }
}

/* ---- the hook's pose --------------------------------------------------------------------------------- */

static Point shank_end(u8 angle) {          /* $80DC35: circle of radius 12 */
    return (Point){ hook->x + roms16(0x80DC35 + (angle & 0xFC)), hook->y + roms16(0x80DC37 + (angle & 0xFC)) };
}

/* func_80D2FF: can the hook lie at this angle? Its shank and the pixels next to the eye must be free.
 * *eye_at is the eye's place, *hit what is in the way.
 * Quirk: the line test keeps |dy| in the variable that holds the bearing ($86). */
static bool shank_fits(u8 angle, Point *eye_at, Point *hit, int *bearing) {
    Point e = *eye_at = shank_end(angle);
    *hit = e;
    if ((u16)e.x >= MAP_SIZE) return false;
    if ((u16)hook->y < MAP_SIZE || (u16)e.y < MAP_SIZE) *bearing = e.y < hook->y ? hook->y - e.y : e.y - hook->y;
    if (!line_clear((Point){ hook->x, hook->y }, e, hit)) return false;
    for (int k = 0; k < (angle & 0x3C ? 2 : 1); k++) {      /* one neighbour ahead, two when it lies askew */
        u32 v = 0x80D37D + (angle >> 6) * 4 + k * 4;
        *hit = (Point){ e.x + roms16(v), e.y + roms16(v + 2) };
        if (solid(hit->x, hit->y)) return false;
    }
    return true;
}

static void set_hook_angle(u8 angle) { hook->flags = (hook->flags & 0xFF00) | angle; }

static void place_eye(u8 angle, Point at) {
    set_hook_angle(angle);
    eye->x = at.x; eye->y = at.y;
    eye->flags |= NODE_MOVED;
}

/* loc_80DA41: the eye leads and the hook trails behind it, turning by at most 32/256 per frame towards `bearing`.
 * Quirk: which way is decided from the turn + 32, so for turns of 96-127 it goes the long way round. */
static void trail_hook(u16 bearing) {
    if (solid(eye->x, eye->y)) {            /* push the eye out of terrain that moved over it, across the line */
        LineNode *next = eye + 1;
        bool side = side_of_old_segment(eye, next, (Point){ eye->x, eye->y }) < 0;
        s16 px = next->prev_y - eye->prev_y, py = eye->prev_x - next->prev_x;
        if (side) { px = -px; py = -py; }
        u16 ax = px < 0 ? -px : px, ay = py < 0 ? -py : py;
        s16 sx = 0, sy = 0;
        if (ax < ay) sy = py < 0 ? -1 : 1; else sx = px < 0 ? -1 : 1;
        do { eye->x += sx; eye->y += sy; } while (solid(eye->x, eye->y) && !endless());
    }
    u8 angle = hook->flags, wanted = (u16)(bearing + 0x208) >> 2 & 0xFC, turn = (wanted - angle) & 0xFC;
    if (turn && (u8)(turn + 0x20) >= 0x41) wanted = (turn + 0x20) & 0x80 ? angle - 0x20 : angle + 0x20;
    set_hook_angle(wanted & 0xFC);
    Point arm = { roms16(0x80DC35 + (wanted & 0xFC)), roms16(0x80DC37 + (wanted & 0xFC)) };
    hook->x = eye->x - arm.x; hook->y = eye->y - arm.y;
}

/* loc_80DB23: the hook is fixed and its eye swings towards the line, up to 12/256 per frame, as far as terrain allows.
 * Between two different platforms it is crushed. */
static void swing_eye(int bearing) {
    LineNode *next = eye + 1;
    u8 wanted = (direction_of(next->x - hook->x, next->y - hook->y) + 8) >> 2 & 0xFC;
    u8 angle = hook->flags, turn = (angle - wanted) & 0xFC;
    bool forward = !(turn & 0x80);          /* which way to back off when something is in the way */
    int steps = (u8)(turn & 0x80 ? -turn : turn) >> 2;
    if (steps > 3) steps = 3;
    Point at, hit;

    if (!shank_fits(angle, &at, &hit, &bearing)) {    /* terrain has moved into the hook: turn away from it */
        u8 id = terrain_id_at(hit.x, hit.y);
        bool away = side_of_old_segment(hook, eye, hit) < 0;
        if (away != forward) steps = 0;
        forward = away;
        for (;;) {                      /* no end if the hook fits at no angle */
            if (endless()) return;
            angle += forward ? 4 : -4;
            steps--;
            if (shank_fits(angle, &at, &hit, &bearing)) break;
            if ((terrain_id_at(hit.x, hit.y) ^ id) & 7) {
                line.flags = (line.flags & ~(LINE_HOOKED | LINE_FLYING)) | LINE_CUT;
                trail_hook(bearing);
                return;
            }
        }
    }
    if (steps > 0) {
        angle += forward ? -steps * 4 : steps * 4;
        for (int tries = 65; !shank_fits(angle, &at, &hit, &bearing) && --tries; ) angle += forward ? 4 : -4;
    }
    place_eye(angle, at);
}

/* ---- platforms and conveyors carry the line ---------------------------------------------------------- */

/* One pixel out of the way of something that moved by dy into a point that was at old_y: +1 = up, -1 = down.
 * (The callers subtract it.) */
static s16 way_out(s16 y, s16 old_y, s16 dy) {
    u16 before = y - dy;
    if (before == (u16)old_y) return dy >= 0 ? 1 : -1;
    return before >= (u16)old_y ? 1 : -1;
}

static void let_go(int *bearing) {          /* loc_80D4F7: nothing left under the hook */
    line.flags &= ~(LINE_HOOKED | LINE_FLYING);
    *bearing = (hook->flags & 0xFF) << 2 ^ 0x200;
}

static void face_anchor(void) {             /* loc_80D6AD */
    int dir = (hook->anchor_y - hook->y) & 3;
    if (!dir) dir = (hook->anchor_x - hook->x) & 2;
    line.flags = (line.flags & ~LINE_DIR) | LINE_CARRIED | dir * 2;
    if (hook->x != hook->prev_x || hook->y != hook->prev_y) hook->flags |= NODE_MOVED;
}

/* loc_80D521: a conveyor moves the hook along its surface, around the corners, clockwise for positive speed */
static void convey_hook(int *bearing, s16 stale) {
    s16 dx = conveyor_dx(node_slot(hook));
    if (!node_slot(hook) || !dx) return;
    if (line.flags & 1) {       /* stuck diagonally: first slide straight. `stale` is a leftover, see docs */
        int k = (line.flags + (stale >= 0)) & 6;
        Point to = { hook->x + roms16(0x80D56C + k), hook->y + roms16(0x80D574 + k) };
        if (solid(to.x, to.y)) { hook->anchor_x = to.x; hook->anchor_y = to.y; }
        else { hook->x = to.x; hook->y = to.y; }
        face_anchor();
        return;
    }
    Point in = dir_vector(line.flags & 6);                          /* towards the surface */
    Point to = { hook->anchor_x + in.y * dx, hook->anchor_y - in.x * dx };
    if ((u16)to.x >= MAP_SIZE) return;
    if ((u16)to.y >= MAP_SIZE) { let_go(bearing); line.flags |= LINE_LOST; return; }

#define SET_ANCHOR(px, py) (hook->anchor_x = (px), hook->anchor_y = (py))
#define SET_HOOK(px, py) (hook->x = (px), hook->y = (py))
    if (!solid(to.x, to.y)) {                                       /* past the edge: turn the corner */
        SET_HOOK(to.x, to.y);
        if (solid(to.x + in.x, to.y + in.y)) SET_ANCHOR(to.x + in.x, to.y + in.y);
        else hook->flags ^= NODE_BESIDE;
        face_anchor();
        return;
    }
    Point out = { to.x - in.x, to.y - in.y }, out2 = { out.x - in.x, out.y - in.y };
    if (!solid(out.x, out.y)) { SET_ANCHOR(to.x, to.y); SET_HOOK(out.x, out.y); }
    else {                                                          /* a step up of one pixel, or a wall */
        Probe p = probe(out2.x, out2.y);
        if (!p.solid) { SET_ANCHOR(out.x, out.y); SET_HOOK(out2.x, out2.y); }
        else if (!((p.id ^ node_slot(hook)) & 7)) { SET_ANCHOR(out2.x, out2.y); hook->flags ^= NODE_BESIDE; }
    }
    face_anchor();
}

/* loc_80D3B5: keep the hook on the surface it sticks to */
static void carry_hook(int *bearing, s16 stale) {
    int slot = node_slot(hook);
    s16 dy = platform_dy(slot);
    if (slot) {
        line.flags |= LINE_CARRIED;
        hook->y += dy; hook->anchor_y += dy;
        hook->flags |= NODE_MOVED;
        if (!solid(hook->anchor_x, hook->anchor_y)) {
            line.flags &= ~LINE_CARRIED;
            hook->y -= dy; hook->anchor_y -= dy;
            hook->flags &= ~NODE_MOVED;
        }
    }
    Probe p = probe(hook->x, hook->y), q;
    if (p.solid) {                          /* pushed by something else */
        s16 step = way_out(hook->y, hook->prev_y, platform_dy(p.id & 7));
        do { hook->anchor_y -= step; hook->y -= step; } while (solid(hook->x, hook->y) && !endless());
        q = probe(hook->anchor_x, hook->anchor_y);
        if (!q.solid) {
            hook->anchor_x = hook->x; hook->anchor_y = hook->y + step;
            line.flags = (line.flags & ~LINE_DIR) | (step > 0 ? 2 : 6);
        }
    } else {
        q = probe(hook->anchor_x, hook->anchor_y);
        if (!q.solid) {                     /* the surface slipped away by a pixel? */
            s16 shift = 1;
            q = probe(hook->anchor_x, hook->anchor_y + 1);
            if (!q.solid) { shift = -1; q = probe(hook->anchor_x, hook->anchor_y - 1); }
            if (q.solid) stale = q.id;
            if (!q.solid || solid(hook->x, hook->y + shift)) {
                let_go(bearing);
                convey_hook(bearing, stale);
                return;
            }
            hook->y += shift; hook->anchor_y += shift;
        }
    }
    set_node_slot(hook, q.id & 7);
    convey_hook(bearing, node_slot(hook));
}

/* Shift a node and its corner with the corner's platform. If the node sits right above/below its corner on the side
 * the platform is moving to, it is left for the "inside terrain" test instead. q = the pair's second node or 0. */
static void carry_node(LineNode *p, LineNode *q) {
    s16 dy = platform_dy(node_slot(p));
    if (!node_slot(p) || !dy) return;
    s16 offset = p->y - p->anchor_y;
    if (offset && (offset ^ dy) >= 0) return;
    p->y += dy; p->anchor_y += dy; p->flags |= NODE_MOVED;
    if (q) { q->y += dy; q->anchor_y = p->anchor_y; q->flags |= NODE_MOVED; }
    LineNode *level = q && !(q->flags & NODE_BESIDE) ? q : p;       /* the one above/below the corner, if any */
    if (level->flags & NODE_BESIDE) return;
    if ((s16)((level->y - level->anchor_y) ^ dy) < 0) return;
    p->y -= dy; p->anchor_y -= dy;
    if (q) { q->y -= dy; q->anchor_y -= dy; }
}

/* loc_80D709, loc_80D8B4: update corner node p (and its partner q). False: no way out was found. */
static bool update_corner(int i, bool pair) {
    LineNode *p = &line.node[i], *q = pair ? p + 1 : 0;
    carry_node(p, q);
    s16 step = 0;
    for (;;) {                              /* squeezed out by terrain moving into it */
        Probe in = probe(p->x, p->y);
        if (!in.solid && q) in = probe(q->x, q->y);
        if (!in.solid) break;
        if (!step) step = way_out(p->y, p->prev_y, platform_dy(in.id & 7));
        p->y -= step; p->anchor_y -= step; p->flags |= NODE_MOVED;
        if (q) { q->y -= step; q->anchor_y = p->anchor_y; q->flags |= NODE_MOVED; }
        if (!--line.budget) return false;
    }
    Probe corner = probe(p->anchor_x, p->anchor_y);
    if (corner.solid) {
        set_node_slot(p, corner.id & 7);
        if (q) set_node_slot(q, corner.id & 7);
        return true;
    }
    /* The corner pixel is gone: drop the node(s), but remember which way the line went round.
     * Quirk: for a pair the hint bit itself is not set (only NODE_HINT_TURN), so the hint has no effect. */
    const LineNode *old = pair ? q : p + 1;         /* whose previous position the successor takes over */
    s16 prev_x = old->prev_x, prev_y = old->prev_y;
    u16 hint = pair ? NODE_HINT_TURN : NODE_HINT | (p->flags & NODE_TURN ? NODE_HINT_TURN : 0);
    close_gap(i, pair ? 2 : 1, true);
    p->prev_x = prev_x; p->prev_y = prev_y;
    p->flags = ((p->flags | NODE_MOVED) & ~(NODE_HINT | NODE_HINT_TURN)) | hint;
    return true;
}

/* func_80D391: before the line is traced, everything it is attached to has moved. bearing: see line_update. */
static bool carry_line(int bearing, s16 stale) {
    line.flags &= ~LINE_CARRIED;
    u16 state = line.flags & LINE_STATE;
    if (!line.target && (state >= (LINE_OUT | LINE_HOOKED) || (state == LINE_OUT && bearing < 0)))
        carry_hook(&bearing, stale);

    for (int i = segments(); i > 0; i--) {
        LineNode *n = &line.node[i];
        if (!(n->flags & NODE_VALID)) continue;
        bool pair = (n[-1].flags & (NODE_VALID | NODE_KIND)) == (NODE_VALID | NODE_PAIRED);
        if (pair) i--;
        if (!update_corner(i, pair)) return false;
    }

    if ((line.flags & LINE_STATE) != LINE_OUT) { swing_eye(bearing); return true; }
    if (bearing < 0) {      /* caught on a corner: try all angles, nearest first, without moving the hook */
        for (int k = 0; k < 64; k++) {
            u8 angle = (hook->flags + (k & 1 ? -2 * k : 2 * k)) & 0xFC;
            Point at, hit;
            if (shank_fits(angle, &at, &hit, &bearing)) { place_eye(angle, at); return true; }
        }
    }
    trail_hook(bearing);
    return true;
}

/* ---- tracing the line --------------------------------------------------------------------------------- */

/* loc_80CB82: terrain that cuts lines (SLOT_CUTS_LINE) lies across the segment after node i: what is left starts here.
 * Unused: nothing in the ROM sets that flag. It would not work either: the player's own node is not moved down with the
 * rest, and the caller goes on from a node that may be past the shortened chain, which can empty it. */
static void cut_line_at(int i, Point at) {
    LineNode *n = &line.node[i];
    n->x = at.x; n->y = at.y;
    n->flags = (n->flags & 0x783F) | NODE_MOVED;
    line.chain -= (i - 1) * 16;
    if (line.chain) memmove(eye, n, line.chain);
    line.flags = (line.flags & ~(LINE_HOOKED | LINE_FLYING)) | LINE_CUT;
}

/* func_80C84B: move the line's ends and corners, bend it around terrain it now crosses, straighten it where it swung
 * free, and measure it. bearing: while the hook is coming back, the direction (1024 = full turn) from the line's next
 * node to the eye; -1 = the hook stays where it is. Returns false if there is no way to trace it (the original then
 * unwinds the stack to the caller of the line's frame update; see give_up). */
bool line_update(int bearing) {
    if (!(line.flags & LINE_OUT)) return true;
    line.budget = 64;
    line_turns = 0;
    LineNode *end = &line.node[segments() + 1];
    end->x = player_x - (player_flags & PLAYER_LEFT);
    end->y = player_y;
    if (end->x != end->prev_x || end->y != end->prev_y) end->flags |= NODE_MOVED;
    if (!carry_line(bearing, end->x - end->prev_x) || was_endless()) return false;

    /* The first segment is looked at even when carry_line dropped the only node (a stale eye, see state_returning). */
    int i = 1;
    for (bool more = true; more; ) {    /* a corner that is removed and found again and again never ends this */
        if (endless()) return false;
        LineNode *n = &line.node[i];
        Point hit;
        if ((n->flags & (NODE_VALID | NODE_KIND)) != (NODE_VALID | NODE_PAIRED) &&
            !line_clear((Point){ n[0].x, n[0].y }, (Point){ n[1].x, n[1].y }, &hit)) {
            Bend bend;
            if (!find_corner(i, hit, &bend)) return false;
            if (slot_flags(bend.flags >> 8 & 7) & SLOT_CUTS_LINE) {
                cut_line_at(i, bend.at);
                n = &line.node[--i];
            } else {
                if (!insert_after(i)) return false;
                n[1].prev_x = n[0].prev_x; n[1].prev_y = n[0].prev_y;
                n[1].flags = bend.flags | NODE_VALID | NODE_MOVED;
                n[1].anchor_x = bend.anchor.x; n[1].anchor_y = bend.anchor.y;
                n[1].x = bend.at.x; n[1].y = bend.at.y;
            }
        }
        if (must_pair(i) && !make_pair(i)) return false;
        if (!still_bent(i)) {
            close_gap(i, 1, false);
            line.node[--i].flags &= ~(NODE_PAIRED ^ NODE_PIVOT);          /* a pair becomes a pivot again */
            continue;                       /* and look at the longer segment again, whatever its number */
        }
        if ((n[0].flags | n[1].flags) & NODE_MOVED)
            n->length = (n->flags & (NODE_VALID | NODE_KIND)) == (NODE_VALID | NODE_PAIRED) ? 1
                      : vector_length(n[1].x - n[0].x, n[1].y - n[0].y);
        more = ++i <= segments();
    }
    if (!line.chain) return false;      /* no segment left: the original overwrites all of low RAM here and crashes */

    line.length = 0;
    for (i = segments() + 1; i >= 1; i--) {
        LineNode *n = &line.node[i];
        n->prev_x = n->x; n->prev_y = n->y;
        n->flags &= ~(NODE_MOVED | NODE_HINT | NODE_HINT_TURN);
        if (i <= segments()) line.length += n->length;
    }
    hook->length = SHANK;
    hook->prev_x = hook->x; hook->prev_y = hook->y;
    hook->flags &= ~NODE_MOVED;
    return true;
}

/* func_80C829 */
void line_init(void) {
    line.rest = 0x8000;
    line.length = 0;
    line.chain = 16;
    memset(line.node, 0, 15 * sizeof(LineNode));
}

/* ---- the torn-off hook ------------------------------------------------------------------------------- */

static void loose_hook_start(void) {        /* loc_80C734 */
    line.loose_x = hook->x << 4; line.loose_y = hook->y << 4;
    line.loose_angle = 0x8000 | (hook->flags & 0xFF);
    line.loose_spin = line.loose_vx < 0 ? -48 : 48;
}

/* func_80C6FE: the line snapped: the hook flies on along it, away from the player, at 4 pixels per frame */
void loose_hook_tear(void) {
    u16 angle = direction_of(eye[0].x - eye[1].x, eye[0].y - eye[1].y);
    line.loose_vx = cosine(angle) >> 3;
    line.loose_vy = sine(angle) >> 3;
    loose_hook_start();
}

/* func_80C6DD: it is flung off: 1.5 pixels per frame sideways, 4 up. Its only caller ($80C612) is unreachable. */
void loose_hook_fling(void) {
    line.loose_vx = (s16)(eye[0].x - eye[1].x) < 0 ? -24 : 24;
    line.loose_vy = -64;
    loose_hook_start();
}

/* func_80C76A: called by the drawing code. Gravity 5/16 pixel per frame^2, at most 6 pixels per frame. Stands still
 * while bit 9 of $0202 is set. False once it has fallen off the map (*pose is then not filled in). */
bool loose_hook_update(LoosePose *pose) {
    bool moving = !(RAM16(0x0202) & 0x0200);
    if (moving) {
        line.loose_vy += 5;
        if (line.loose_vy >= 96) line.loose_vy = 96;
        line.loose_x += line.loose_vx; line.loose_y += line.loose_vy;
    }
    pose->at = (Point){ (s16)line.loose_x >> 4, (s16)line.loose_y >> 4 };
    if (moving) {
        if ((u16)pose->at.y >= 0x220) { line.loose_angle = 0; return false; }
        if (line.loose_spin) line.loose_spin += line.loose_spin > 0 ? -1 : 1;
        line.loose_angle = 0x8000 | (u8)(line.loose_angle + line.loose_spin);
    }
    pose->angle = line.loose_angle;
    pose->frame = (u16)((line.loose_angle - line.loose_spin * 2) ^ 0x80) >> 5;
    return true;
}

/* ---- the states --------------------------------------------------------------------------------------- */

static void give_up(void) { line.flags &= LINE_PRESSED; }           /* loc_80BE93: the line just vanishes */
static void line_done(void) { give_up(); line.target = 0; }         /* loc_80C0CA: it is back */

/* func_80BFBB: did tracing find the line cut or the hook crushed? Then the hook is torn off. */
static bool line_was_cut(void) {
    if (!(line.flags & LINE_CUT)) return false;
    line.flags = (line.flags & ~LINE_CUT) | LINE_TORN;
    loose_hook_tear();
    play_sound(SND_SNAP);
    return true;
}

/* loc_80C389: let go of whatever is hooked; the hook comes back from the next frame on. A creature that was still
 * fighting is stunned for 120 frames. */
static void detach(void) {
    if (line.target && !(line.target & 0x8000)) {
        u8 *object = &wram[line.target];
        u16 *hooked = (u16 *)(object + 0x18);
        if (*hooked) {
            if (*hooked != 0xFFF0) object_freed_sound(object);
            *hooked = 120;
            *(u16 *)object &= 0xEF3F;
        }
    }
    line.flags &= ~(LINE_HOOKED | LINE_FLYING);
}

/* Trace the line and take its present length as the rest length. False if it is gone or cut (all done then). */
static bool update_and_relax(void) {
    if (!line_update(0)) { give_up(); return false; }
    line.rest = line.length ^ 0x8000;
    if (line_was_cut()) { detach(); return false; }
    return true;
}

static void release(void) { if (update_and_relax()) detach(); }     /* loc_80C378 */
static void set_hooked(void) { line.flags = (line.flags & ~(LINE_HOOKED | LINE_FLYING)) | LINE_HOOKED; }
static bool button_held(void) { return pad_held & BUTTON_LINE; }

/* loc_80BFDC: while coming back with the button held, the hook catches the corner the line was bent around.
 * The eye's node is that corner's node now. */
static void catch_corner(void) {
    line.target = 0;
    hook->x = eye->x; hook->y = eye->y;
    set_hook_angle((u16)(direction_of(eye[0].x - eye[1].x, eye[0].y - eye[1].y) + 0x208) >> 2 & 0xFC);
    int dir = 0;
    s16 to_corner = eye->anchor_x - eye->x;
    if (!to_corner) { dir = 2; to_corner = eye->anchor_y - eye->y; }
    if (to_corner < 0) dir += 4;
    line.flags = (line.flags & ~LINE_DIR) | dir;
    hook->flags = (hook->flags & 0x78FF) | (eye->flags & NODE_SLOT);
    hook->anchor_x = hook->x + dir_vector(dir).x; hook->anchor_y = hook->y + dir_vector(dir).y;
    eye->flags &= ~NODE_VALID;
    if (!line_update(-1)) { give_up(); return; }
    if (line_was_cut()) { detach(); return; }
    if (slot_flags(node_slot(hook)) & SLOT_NO_HOOK) { detach(); return; }
    set_hooked();
    line.rest = line.length ^ 0x8000;
    play_sound(SND_HOOK_TERRAIN);
}

/* func_80C667: v * new_length / old_length, rounded to nearest, halves towards zero */
s16 scale_to_length(s16 v, u16 new_length, u16 old_length) {
    s32 product = (s16)(v * 2) * ((u8)new_length >> 1) + (new_length & 1 ? v : 0);
    u16 size = product < 0 ? -product : product;
    u8 divisor = old_length;
    u16 q = divisor ? size / divisor : 0xFFFF, rest = divisor ? size % divisor : size;
    q += rest > old_length >> 1;
    return product < 0 ? -q : q;
}

/* loc_80C0D7: the hook comes back along the line at 8 pixels per frame */
static void state_returning(void) {
    line.length -= 8;
    if ((s16)line.length < 0) { line_done(); return; }
    s16 pull = -8;
    bool passed_corner = false;
    u16 old_length;
    for (;;) {
        old_length = eye->length;
        eye->length += pull;
        if ((s16)eye->length < 0) {                 /* past the first corner: drop it, the rest goes on from there */
            pull = eye->length;
            line.chain -= 16;
            /* Game bug: this can leave NODE_VALID set in the eye (see docs/line.md); the next cast then hangs. */
            if (!line.chain) { line_done(); return; }
            for (int k = 1; k <= segments(); k++) line.node[k] = line.node[k + 1];
            copy_end(&line.node[segments() + 1], &line.node[segments() + 2]);
            passed_corner = true;
            continue;
        }
        if (!button_held() || line.flags & (LINE_PRESSED | LINE_TORN | LINE_LOST) || player_flags & PLAYER_ON_LADDER ||
            slot_flags(node_slot(eye)) & SLOT_NO_HOOK) break;
        if (eye->length < 2) { pull = ~eye->length; continue; }     /* close to a corner: go right up to it */
        if (!passed_corner) break;
        catch_corner();
        return;
    }
    s16 dx = eye[0].x - eye[1].x, dy = eye[0].y - eye[1].y;
    eye->x = eye[1].x + scale_to_length(dx, eye->length, old_length);
    eye->y = eye[1].y + scale_to_length(dy, eye->length, old_length);
    eye->flags = (eye->flags & ~NODE_VALID) | NODE_MOVED;
    if (!line_update(direction_of(dx, dy))) { give_up(); return; }
    line_was_cut();
    line.flags = (line.flags & ~LINE_DIR) | ((hook->flags + 0x90) >> 5 & 7);
}

/* Creatures and items the hook can catch: 12 slots of $2A bytes from $0800 (owned by the object code) */
typedef struct {
    u16 flags;                      /* $8000 = in use, $1000 = being landed */
    u8 other1[0x0A];
    s16 x, y;                       /* +0C pixels */
    s16 half_width, half_height;    /* +10 */
    u8 other2[4];
    u16 hooked;                     /* +18: 0 free, 1-120 stunned, $FFFF on the hook, $FFF0 given in */
    u16 kind;                       /* +1A: descriptor in bank $81 */
    u8 other3[0x0C];
    s16 center_y;                   /* +28: hit box offset */
} Catch;

static void set_hook_free_of_platform(void) { hook->flags &= ~NODE_SLOT; }

/* loc_80C3C9: the hook sticks in the terrain at p, one step ahead of it */
static void hook_terrain(Point p) {
    if ((u16)p.x >= MAP_SIZE || (u16)p.y >= MAP_SIZE) { release(); return; }
    line.target = 0;
    set_hooked();
    Point ahead = dir_vector(line.flags & LINE_DIR);
    hook->anchor_x = hook->x + ahead.x; hook->anchor_y = hook->y + ahead.y;
    set_hook_free_of_platform();
    if (!update_and_relax()) return;
    hook->flags |= (terrain_id_at(hook->anchor_x, hook->anchor_y) & 7) << 8;
    play_sound(SND_HOOK_TERRAIN);
}

static s16 clamp_abs(s16 v, u8 limit) {
    u16 size = v < 0 ? -v : v;
    return size < limit ? v : v < 0 ? -limit : limit;
}

/* loc_80C446 */
static void hook_object(Catch *c) {
    if (!(c->hooked & 0x8000)) c->hooked = 0xFFFF;
    line.catch_timer = 0;
    line.grab_x = clamp_abs(hook->x - c->x, rom8(0x81000C + c->kind));      /* keep it inside the body */
    line.grab_y = clamp_abs(hook->y - c->y, rom8(0x81000D + c->kind));
    set_hooked();
    set_hook_free_of_platform();
    if (update_and_relax()) play_sound(SND_HOOK_OBJECT);
}

/* loc_80C22D: 4 pixels per frame in one of 8 directions, until something is hit, the button is released or 104 pixels
 * are out */
static void state_flying(void) {
    Probe p = probe(hook->x, hook->y);
    for (int tries = 1; p.solid; tries++) {         /* a platform moved over it: ride along */
        if (tries >= 8) { give_up(); return; }
        hook->y += platform_dy(p.id & 7);
        p = probe(hook->x, hook->y);
    }
    int steps = 4;
    if (line.flags & 1) {                           /* diagonal: 2.83 steps on average */
        steps = line.step_frac < 0xD4 ? 3 : 2;
        line.step_frac += steps == 3 ? 0x100 - 0xD4 : -0xD4;
    }
    Point step = dir_vector(line.flags & LINE_DIR);
    for (; steps; steps--) {
        Point to = { hook->x + step.x, hook->y + step.y };
        if ((u16)to.x >= MAP_SIZE) { hook_terrain(to); return; }
        p = probe(to.x, to.y);
        if (p.solid) {
            if (slot_flags(p.id & 7) & SLOT_NO_HOOK) { play_sound(SND_HOOK_TERRAIN); release(); }
            else hook_terrain(to);
            return;
        }
        hook->x = to.x; hook->y = to.y;
    }

    /* The nearest creature; fresh ones are preferred over stunned ones at the same distance. */
    u16 best = 0xFFFF;
    for (int i = 0; i < 12; i++) {
        Catch *c = RAM_AT(Catch, 0x0800) + i;
        if (!(c->flags & 0x8000) || c->flags & 0x1000) continue;
        s16 dx = c->x - hook->x, dy = c->y + c->center_y - hook->y;
        u16 score = ((dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy)) * 16 + c->hooked;
        if (score < best) { best = score; line.target = 0x0800 + i * sizeof(Catch); }
    }
    if (best != 0xFFFF) {
        Catch *c = RAM_AT(Catch, line.target);
        s16 dx = c->x - hook->x, dy = c->y + c->center_y - hook->y;
        if (dx >= -c->half_width && dx <= c->half_width && dy >= -c->half_height && dy <= c->half_height) {
            hook_object(c);
            return;
        }
    }
    line.target = 0;
    if (!update_and_relax()) return;
    if (!button_held() || line.flags & LINE_FORBIDDEN || line.length >= MAX_LENGTH) detach();
}

/* loc_80C54C: up lets the line out, down reels it in, when held alone for 6 frames: 1 pixel in the first frame, then 2
 * per frame. Returns the new rest length. */
static u16 reel(void) {
    enum { KEY_UP = 0x10, KEY_DOWN = 0x08, FRAME = 0x20, STARTED = 5 * FRAME };
    bool on_ground = player_flags & PLAYER_ON_GROUND;
    u8 key = (pad_held >> 7 & (pad_held & PAD_REEL ? KEY_UP | KEY_DOWN : 0x1E)) | on_ground;
    if ((key ^ line.reel_key) & 0x1F) { line.reel_key = key; return line.rest; }
    if (line.reel_key < 0x100 - FRAME) line.reel_key += FRAME;
    if (line.reel_key < STARTED) return line.rest;
    int amount = line.reel_key >= STARTED + FRAME ? 2 : 1;
    key &= 0x1E;

    u16 rest = line.rest;
    if (key == KEY_UP) return rest + amount < 0x8000 + MAX_LENGTH ? rest + amount : 0x8000 + MAX_LENGTH;
    if (key != KEY_DOWN) return rest;
    rest -= amount;
    if (!(rest & 0x8000) && !(line.target && !(line.target & 0x8000))) return 0x8000;   /* hooked creatures: may go below 0 */
    u16 stretch = 0x8000 - (u16)(rest - line.length);       /* how far it would be stretched */
    if (stretch <= 8 || stretch > 0x8000) return rest;
    if (stretch > 24) return line.rest;                     /* too tight to reel in */
    return on_ground ? rest + 1 : rest;
}

/* loc_80C4E6: attached */
static void state_hooked(void) {
    if (!button_held() || line.flags & LINE_FORBIDDEN) { release(); return; }
    if (line.target & 0x8000) {         /* part of a set piece in bank $82 ($8297C8, $829883 hook it) */
        const s16 *at = RAM_AT(s16, line.target & 0x7FFF);
        s16 x = ((u16)at[0] >> 3) + 8, y = ((u16)at[1] >> 3) + 8;
        if (solid(x, y)) { release(); return; }
        hook->x = x; hook->y = y;
    } else if (line.target) {
        const Catch *c = RAM_AT(Catch, line.target);
        hook->x = c->x + line.grab_x; hook->y = c->y + line.grab_y;
    }
    u16 rest = reel();
    if (rest != line.rest) { line.rest = rest; line.reel_anim++; } else line.reel_anim = 0;

    if (!line_update(0)) { give_up(); return; }
    if (line_was_cut()) { detach(); return; }

    s16 stretch = line.length - (line.rest - 0x8000);
    if (stretch >= 60) {
        line.strain += stretch - 60;
        if (line.strain >= 64) {
            line.flags = (line.flags & ~(LINE_HOOKED | LINE_FLYING)) | LINE_TORN;
            play_sound(SND_SNAP);
            loose_hook_tear();
            detach();
            return;
        }
    } else line.strain = 0;
    if (slot_flags(node_slot(hook)) & SLOT_NO_HOOK) detach();
}

/* loc_80C21A: jumped to by the line's frame update ($80BEA2) while LINE_OUT */
void line_state(void) {
    if (line.cast_anim != 32) line.cast_anim++;
    if (line.flags & LINE_HOOKED) state_hooked();
    else if (line.flags & LINE_FLYING) state_flying();
    else state_returning();
}
