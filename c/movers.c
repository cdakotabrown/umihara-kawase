/* Conveyors, lifts, pillars, waves of blocks and hanging bridges. They all work by rewriting ids in the terrain map
 * every time they cross a pixel, so the collision code needs no special cases: a platform is three rows of cells, the
 * outer two being partial tiles (one id per pixel of height) and the middle one solid. */
#include "movers.h"
#include "fields.h"
#include "kernel.h"
#include "metasprites.h"
#include "line.h"
#include "playermove.h"
#include "terrain.h"

#define cell_id(c)   RAM8(0x4100 + (u16)(c))
#define cell_pair(c) RAM16(0x4100 + (u16)(c))      /* two neighbouring cells: everything here is 16 pixels wide */
enum { ROW = MAP_W, NOTHING = 0x0303, SOLID = 0x4040, SHAPE_BITS = 0xF8F8, MAP_CELLS = MAP_W * MAP_H };

/* Partial tiles (pairs of terrain ids), by how many pixels of the 8 the surface has moved. Overlapping views of one table. */
enum { EDGE_TOP_UP = 0x82883E, EDGE_TOP_DOWN = 0x828840, EDGE_BELOW = 0x10,   /* add for the row under the platform */
       CEILING_TIP = 0x828860, FLOOR_TIP = 0x828872 };

static u16 owned(u16 pair, int slot) { return pair & SHAPE_BITS ? pair | slot * 0x0101 : pair; }
static s16 asr(s16 v, int n) { return v >> n; }
static s16 clamp(s16 v, s16 lo, s16 hi) { return v < lo ? lo : v > hi ? hi : v; }
static u16 descriptor(int slot) { return mover_descr[slot]; }

/* func_82815D */
static int marker_slot(u16 cell) { return ((cell_id(cell) - 1) & 7) + 1; }

/* ---- setting up ------------------------------------------------------------------------------------------ */

/* func_828177: a horizontal run of equal markers; erases it, returns its length in cells */
static int take_row(u16 cell) {
    u8 id = cell_id(cell);
    int n = 0;
    do cell_id(cell + n++) = 0; while (((cell + n) & (MAP_W - 1)) && cell_id(cell + n) == id);
    return n;
}

/* func_8281A7: a vertical run of equal markers; erases all but the first, returns its height (64 per row) */
static u16 take_column(u16 cell) {
    u8 id = cell_id(cell);
    u16 c = cell + ROW;
    for (; c < MAP_CELLS && cell_id(c) == id; c += ROW) cell_id(c) = 0;
    return c - cell;
}

/* func_828347. The game hangs if a field has more than six. */
static Column *free_column(Lift *l) {
    Column *c = l->column;
    while (c->cell) c++;
    return c;
}

/* $83F9 for each class: $0303 is "nothing", but keeps the markers' cells recognisable as used */
static void clear_shaft(u16 cell, int rows) {
    for (; rows; rows--, cell += ROW) cell_pair(cell) = NOTHING;
}

/* func_82866A: a loop lift's shaft is a column of markers; a second marker beside it says where the first platform starts */
static void loop_lift_register(int slot, u16 cell) {
    Lift *l = mover_state(Lift, marker_slot(cell));
    Column *col = free_column(l);
    u8 id = cell_id(cell);
    col->cell = cell - ROW;
    col->height = take_column(cell) + 2 * ROW;
    u16 c = col->cell;
    for (int rows = (u8)(col->height >> 6); rows; rows--, c += ROW)
        if (cell_id(c + 1) == id) {
            cell_pair(c) = 0;
            l->pos = (u16)(rows * 8) % l->travel;
            return;
        }
}

/* func_8286C7: shafts of the other lifts, which must all be equally high */
static Column *shaft_register(int slot, u16 cell) {
    Lift *l = mover_state(Lift, marker_slot(cell));
    Column *col = free_column(l);
    col->cell = cell - ROW;
    col->height = take_column(cell) + ROW;
    if (col == l->column) l->travel = col->height;
    return col;
}

/* func_828CBC: a marker beside the bottom of a shutter's shaft makes it open for someone coming from that side */
static void shutter_register(int slot, u16 cell) {
    u8 id = cell_id(cell) & 7;
    Column *col = shaft_register(slot, cell);
    u16 below = col->cell + mover_state(Lift, marker_slot(cell))->travel;
    u16 sides = 0;
    if (cell_id(below - ROW + 1) == id) { cell_id(below - ROW + 1) = 0; sides |= 1; }
    if (cell_id(below - ROW - 1) == id) { cell_id(below - ROW - 1) = 0; sides |= 2; }
    col->height = sides;
}

/* func_828E4A: a marker beside a pillar's shaft delays its start by 8 frames per row and turns it round */
static void pillar_register(int slot, u16 cell) {
    int id = cell_id(cell) & 7;
    Lift *l = mover_state(Lift, marker_slot(cell));
    Column *col = shaft_register(slot, cell);
    u16 c = col->cell;
    int rows = (u8)(col->height >> 6);
    for (int k = 1; k <= rows + 1; k++, c += ROW) {
        if ((cell_id(c + 1) & 7) != id) continue;
        cell_id(c + 1) = 0;
        if (l->pause != (u8)(k * 8)) l->speed = -l->speed;
        l->pause = k * 8;
    }
}

/* func_8290AB: a row of markers becomes a travelling wave. The tilemap under it holds the artwork: a background block and
 * then the eight stages of a block rising. An even number of markers makes the wave run the other way. */
static void wave_register(int slot, u16 cell) {
    Wave *w = mover_state(Wave, marker_slot(cell));
    Column *place = free_column((Lift *)w);
    int length = take_row(cell);
    int blocks = (length + 1) / 2;
    place->cell = blocks;
    place->height = wave_rows_used;
    wave_rows_used += sizeof(WaveRow) + blocks * 4;
    WaveRow *row = RAM_AT(WaveRow, WAVE_ROWS + place->height);
    row->cell = cell;
    row->step = length & 1 ? -w->step_per_block : w->step_per_block;
    row->phase = 0xFFFF;

    u16 *art = &RAM16(w->tiles), *screen = &RAM16(0x2000 + cell * 2);
    u16 left = screen[0], right = screen[1];
    for (int i = 0; i < (blocks < 9 ? blocks : 9); i++, art += 2, screen += 2) {
        art[0] = screen[0]; art[1] = screen[1];
        screen[0] = left;   screen[1] = right;
    }
}

/* func_8292E8: turn a row of markers into solid ground cut up into planks. An even number of markers reserves twice the
 * memory: a bridge that breaks needs 8 bytes per plank. Until a bridge first moves only the left cell of each plank
 * belongs to its slot (an accident: the scratch byte that was cleared for the purpose is reused by func_828177).
 * Returns how many markers there were, plus one. */
static int bridge_register(u16 cell, u8 right_owner, Bridge **out) {
    u16 owner = cell_id(cell) | right_owner << 8;
    BridgeSet *set = mover_state(BridgeSet, marker_slot(cell));
    int length = take_row(cell) + 1, planks = length / 2;
    for (int i = 0; i < planks; i++) cell_pair(cell + i * 2) = SOLID | owner;
    u16 *entry = set->bridge;
    while (*entry) entry++;
    int size = sizeof(Bridge) + planks * sizeof(Plank) * (length & 1 ? 2 : 1);
    *entry = BRIDGE_POOL + bridge_pool_used;
    bridge_pool_used += size;
    Bridge *b = *out = RAM_AT(Bridge, *entry);
    memset(b, 0, size);
    b->cell = cell;
    b->planks = planks;
    return length;
}
static void firm_bridge_register(int slot, u16 cell) {              /* $8292BB */
    Bridge *b;
    bridge_register(cell, 0, &b);
    b->contact = BRIDGE_IDLE;
}
static void breakable_bridge_register(int slot, u16 cell) {         /* $8292CB */
    Bridge *b;
    int length = bridge_register(cell, 0, &b);
    b->hold = length & 1 ? 0x80 : 0xC0;
    b->contact = BRIDGE_IDLE;
}
static void falling_floor_register(int slot, u16 cell) {            /* $829AF1: until it falls it is plain ground of this slot */
    Bridge *b;
    bridge_register(cell, cell_id(cell + 1), &b);
}

/* ---- simple surfaces ------------------------------------------------------------------------------------ */

static void surface_deadly(int slot)          { RAM16(0x0470 + slot) = SLOT_DEADLY; }                    /* $828599 */
static void surface_ice(int slot)             { RAM16(0x0470 + slot) = SLOT_SLIPPERY | SLOT_NO_HOOK; }   /* $8285A4 */
static void surface_deadly_no_hook(int slot)  { RAM16(0x0470 + slot) = SLOT_DEADLY | SLOT_NO_HOOK; }     /* $8285AF */
static void surface_wet(int slot) { RAM16(0x0470 + slot) = SLOT_SLIPPERY | SLOT_LEVEL | SLOT_WET_ONLY; } /* $829E57 */

/* speeds are 1/64 pixel per frame */
static void conveyor_right(int slot)      { slot_speed_x(slot) = 0x20; }     /* $8285BA: half a pixel per frame */
static void conveyor_left(int slot)       { slot_speed_x(slot) = -0x20; }    /* $8285C5 */
static void conveyor_fast(int slot)       { slot_speed_x(slot) = 0x40; }     /* $8285D0 */
static void conveyor_deadly(int slot)     { slot_speed_x(slot) = 0x20; surface_deadly(slot); }           /* $8285DB */

/* $8285EE: rotate four palette entries (113-116) each time the belt has moved a pixel, so its marks seem to move */
void conveyor_update(int slot) {
    u16 *travelled = mover_state(u16, slot), before = *travelled;
    *travelled += slot_speed_x(slot);
    if (!((*travelled ^ before) & 0xFFC0)) return;
    u16 *colour = &RAM16(PALETTE + 113 * 2);
    if ((s16)(*travelled - before) < 0) {
        u16 first = colour[0];
        memmove(colour, colour + 1, 3 * 2);
        colour[3] = first;
    } else {
        u16 last = colour[3];
        memmove(colour + 1, colour, 3 * 2);
        colour[0] = last;
    }
    palette_start = 113;
    palette_count = 6;
}

/* func_8280F3: turn slot speeds into whole pixels for things that move by pixels (the hook, enemies). $0478 + slot is the
 * fraction. Slippery surfaces drag nothing along. */
void surface_shift_update(void) {
    for (int slot = 7; slot >= 0; slot--) {
        if (!slot_speed_x(slot) || slot_flags(slot) & SLOT_SLIPPERY) continue;
        u16 sum = RAM8(0x0478 + slot) + slot_speed_x(slot) * 4;
        RAM8(0x0478 + slot) = sum;
        mover_shift_x(slot) = (s8)(sum >> 8);
    }
}

/* ---- platforms in shafts -------------------------------------------------------------------------------- */

/* func_828884: write a platform (partial row, solid row, partial row) at y pixels in a shaft. Two of these four-cell
 * writes overlap nothing: a platform is 4 cells (32 pixels) wide. False = below the end of the shaft. */
static bool stamp_wide(const Column *c, int slot, s16 y, u32 edge, u16 height) {
    int phase = (y & 7) * 2;
    s16 row = (y & ~7) * 8;
    if (row >= 0) {
        if (row >= height) return false;
        cell_pair(c->cell + row) = cell_pair(c->cell + row + 2) = owned(rom16(edge + phase), slot);
    }
    if ((row += ROW) >= 0) {
        if (row >= height) return false;
        cell_pair(c->cell + row) = cell_pair(c->cell + row + 2) = SOLID | slot * 0x0101;
    }
    if ((u16)(row += ROW) >= height) return false;
    cell_pair(c->cell + row) = cell_pair(c->cell + row + 2) = owned(rom16(edge + (phase | EDGE_BELOW)), slot);
    return true;
}

/* $828902 */
static void erase_wide(const Column *c, s16 y, u16 height) {
    s16 row = (y & ~7) * 8;
    for (int i = 0; i < 3; i++, row += ROW) {
        if (row < 0 && i < 2) continue;
        if ((u16)row >= height) return;
        cell_pair(c->cell + row) = cell_pair(c->cell + row + 2) = NOTHING;
    }
}

/* $828957 (solid = 5), $82895E (solid = 3): a block one pair of cells wide and `solid` rows high */
static void stamp_block(const Column *c, int slot, s16 y, u32 edge, u16 height, int solid) {
    int phase = (y & 7) * 2;
    s16 row = (y & ~7) * 8;
    if (row >= 0) {
        if (row >= height) return;
        cell_pair(c->cell + row) = owned(rom16(edge + phase), slot);
    }
    row += ROW;
    for (; solid; solid--, row += ROW) {
        if (row < 0) continue;
        if (row >= height) return;
        cell_pair(c->cell + row) = SOLID | slot * 0x0101;
    }
    if ((u16)row >= height) return;
    cell_pair(c->cell + row) = owned(rom16(edge + (phase | EDGE_BELOW)), slot);
}

/* $8289E7 / $8289EE */
static void erase_block(const Column *c, s16 y, u16 height, int solid) {
    s16 row = (y & ~7) * 8;
    for (int i = 0; i < solid + 2; i++, row += ROW) {
        if (row < 0) continue;
        if (row >= height) return;
        cell_pair(c->cell + row) = NOTHING;
    }
}

/* $828755/$828766 */
static void loop_lift_place(int slot) {
    Lift *l = mover_state(Lift, slot);
    for (int i = 0; i < MOVER_COLUMNS; i++)
        if (l->column[i].cell) clear_shaft(l->column[i].cell, (u8)(l->column[i].height >> 6));
}
static void loop_lift_place_deadly(int slot) {
    slot_flags(slot) |= SLOT_DEADLY;
    loop_lift_place(slot);
}

/* $8287FB */
static void loop_lift_stamp(int slot, u32 edge) {
    Lift *l = mover_state(Lift, slot);
    for (int i = 0; i < MOVER_COLUMNS; i++) {
        const Column *c = &l->column[i];
        if (!c->cell) continue;
        for (s16 y = l->pos - 16; stamp_wide(c, slot, y, edge, c->height); y += l->travel) {}
    }
}

/* $828799: an endless chain of platforms, rising */
void loop_lift_up(int slot) {
    Lift *l = mover_state(Lift, slot);
    u16 sum = (l->fraction | l->pause << 8) + l->speed;
    l->fraction = sum; l->pause = 0;
    if (sum < 0x100) { slot_drift_y(slot) = 0; return; }
    if (--l->pos < 0) l->pos = l->travel - 1;
    slot_drift_y(slot) = -1;
    loop_lift_stamp(slot, EDGE_TOP_UP);
}

/* $8287CD: ... and sinking */
void loop_lift_down(int slot) {
    Lift *l = mover_state(Lift, slot);
    u16 sum = (l->fraction | l->pause << 8) + l->speed;
    l->fraction = sum; l->pause = 0;
    if (sum < 0x100) { slot_drift_y(slot) = 0; return; }
    if (++l->pos >= l->travel) l->pos = 0;
    slot_drift_y(slot) = 1;
    loop_lift_stamp(slot, EDGE_TOP_DOWN);
}

/* ---- what weighs on a mover ----------------------------------------------------------------------------- */

/* The stretched part of the line, 0 to 32 pixels: the pull it exerts */
static int line_tension(void) { return clamp((s16)((line.length - line.rest) ^ 0x8000) - 4, 0, 0x20); }

/* $8282C4: a sum of sines (512 = 1.0) times the tension, in 1/256 pixel per frame per frame */
static s16 pull_from_sines(s16 sines) {
    s32 product = sines * line_tension();
    return asr((s16)((product >> 8) + (product >> 7 & 1)), 2);
}

static s16 downward(const LineNode *from, const LineNode *to) { return sine(angle_of(to->x - from->x, to->y - from->y)); }

/* func_82821F: the vertical pull of the line on everything of this slot it is hooked into or bent around */
s16 line_pull_on(int slot) {
    if ((line.flags & (LINE_OUT | LINE_HOOKED)) != (LINE_OUT | LINE_HOOKED)) return 0;
    s16 sines = 0;
    for (int n = line.chain / 16; n >= 1; n--) {
        const LineNode *node = &line.node[n];
        if (n == 1) {                                               /* the line starts at the hook's eye, but node 0 knows the slot */
            if ((line.node[0].flags >> 8 & 7) == slot) sines += downward(node, node + 1);
        } else if (node->flags & NODE_VALID && (node->flags >> 8 & 7) == slot)
            sines += downward(node, node + 1) + downward(node, node - 1);
    }
    return sines ? pull_from_sines(sines) : 0;
}

static bool girl_stands_on(int slot) { return girl.flags & GIRL_GROUNDED && (girl.flags >> 8 & 7) == slot; }

/* func_828309: standing on it while the line pulls her: pulled upwards she presses less, downwards more */
static s16 girl_line_pull(int slot) {
    if (!girl_stands_on(slot)) return 0;
    const LineNode *last = RAM_AT(LineNode, 0x0500 + line.chain);
    s16 sines = downward(last + 1, last);
    return sines ? pull_from_sines(sines) : 0;
}

/* func_828B3B: is the girl squashed now that the platform has moved? Meant to be skipped if it has not, but by then the
 * register with the old position holds her flags: a lift that stands still also stops dead when she is squashed. */
static bool girl_is_squashed(const Lift *l) {
    if (girl.flags & GIRL_ON_LADDER || girl.flags == (u16)l->pos) return false;
    Body *work = RAM_AT(Body, BODY_WORK);
    *work = (Body){ .foot_gap = girl.sink, .x = girl.x, .y = girl.y };
    return body_move(work) & MOVE_CRUSHED;
}

/* The lifts that respond to weight, and shutters, differ in shape */
typedef struct { int solid; bool wide; int rest; int lowest; } LiftShape;

static void lift_erase(int slot, const LiftShape *s) {              /* $828C82 */
    Lift *l = mover_state(Lift, slot);
    for (int i = 0; i < MOVER_COLUMNS; i++) {
        if (!l->column[i].cell) continue;
        if (s->wide) erase_wide(&l->column[i], l->pos - 8, l->travel + ROW);
        else         erase_block(&l->column[i], l->pos - 8, l->travel + ROW, s->solid);
    }
}
static void lift_stamp(int slot, const LiftShape *s) {              /* func_828C48 */
    Lift *l = mover_state(Lift, slot);
    for (int i = 0; i < MOVER_COLUMNS; i++) {
        if (!l->column[i].cell) continue;
        if (s->wide) stamp_wide(&l->column[i], slot, l->pos - 8, EDGE_TOP_UP, l->travel + ROW);
        else         stamp_block(&l->column[i], slot, l->pos - 8, EDGE_TOP_UP, l->travel + ROW, s->solid);
    }
}

/* func_828B72: forces, then movement */
static void counterweight_move(int slot, const LiftShape *s) {
    Lift *l = mover_state(Lift, slot);
    s16 v = l->speed;
    if ((girl.flags >> 8 & 7) == slot && girl.flags & (GIRL_GROUNDED | GIRL_ON_LEDGE))
        v += asr(girl.last_vy, 1) + 8;                             /* her weight, and how hard she landed */
    v += line_pull_on(slot);
    v += girl_line_pull(slot);
    if ((s16)(v - s->rest) < 0)      { v += 2; if ((s16)(v - s->rest) >= 0) v = s->rest; }
    else if (v != s->rest)           { v -= 2; if ((s16)(v - s->rest) < 0) v = s->rest; }
    l->speed = v = clamp(v, -0x80, 0x80);

    u16 sum = l->fraction + v;
    l->fraction = sum;
    u16 lowest = (l->travel >> 3) + s->lowest;
    s16 pos = l->pos + (s8)(sum >> 8) - 8;
    if ((u16)pos >= lowest) pos = pos < 0 ? 0 : lowest;
    pos += 8;
    if (pos != l->pos) lift_erase(slot, s);
    slot_drift_y(slot) = pos - l->pos;
    l->pos = pos;
}

/* $828A87 / $828ADB: move; if that squashes the girl, put everything back and stop dead */
static void counterweight_update(int slot, const LiftShape *s) {
    Lift *l = mover_state(Lift, slot);
    s16 before = l->pos;
    counterweight_move(slot, s);
    if (l->pos != before) lift_stamp(slot, s);
    if (girl_is_squashed(l)) {
        lift_erase(slot, s);
        l->pos = before;
        l->speed = 0;
        slot_drift_y(slot) = 0;
        lift_stamp(slot, s);
    }
}

/* rest = the speed it settles at when nobody touches it */
void counterweight_rising(int slot)  { counterweight_update(slot, &(LiftShape){ .wide = true, .rest = -0x40, .lowest = -8 }); }   /* $828A70 */
void counterweight_level(int slot)   { counterweight_update(slot, &(LiftShape){ .wide = true, .rest = 0, .lowest = -8 }); }       /* $828A7E */
void counterweight_sinking(int slot) { counterweight_update(slot, &(LiftShape){ .solid = 5, .rest = 0x60, .lowest = -0x28 }); }   /* $828ADB */

static void counterweight_init(int slot) { mover_state(Lift, slot)->pos = 1; }                          /* $828A32 */
static void counterweight_init_deadly(int slot) { slot_flags(slot) |= SLOT_DEADLY; counterweight_init(slot); }  /* $828A1D */
static void counterweight_place(int slot) {                                                              /* $828A3C */
    Lift *l = mover_state(Lift, slot);
    for (int i = 0; i < MOVER_COLUMNS; i++)
        if (l->column[i].cell) clear_shaft(l->column[i].cell, (u8)(l->travel >> 6));
}

/* func_828D56, first half: is she at the foot of the shutter, on a side that opens it? */
static bool shutter_wanted(const Lift *l) {
    static const struct { int left, width; } reach[4] = { {0}, {0x27, 0x11}, {0x01, 0x11}, {0x27, 0x2F} };  /* $828D4A */
    if (!(girl.flags & GIRL_GROUNDED)) return false;
    bool wanted = false;
    for (int i = 0; i < MOVER_COLUMNS; i++) {
        int sides = l->column[i].height & 3;
        if (!sides) continue;
        u16 x = (l->column[i].cell & 63) * 8 + reach[sides].left - girl.px;
        u16 y = ((l->column[i].cell + l->travel) >> 6 & 63) * 8 - girl.py;
        if (x < reach[sides].width && y < 8) wanted = true;
    }
    return wanted;
}

/* $828CF9: a block that slides up out of the way after she has stood beside it for 16 frames, and comes down
 * 16 frames after she left */
void shutter_update(int slot) {
    static const LiftShape shape = { .solid = 3 };
    enum { OPEN_DELAY = 16, HIGHEST = -0x18, SFX_SHUTTER = 0x15 };
    Lift *l = mover_state(Lift, slot);
    s16 before = l->pos, pos = before;
    int timer = l->fraction;
    bool sound = false;
    if (shutter_wanted(l)) {
        if (++timer == OPEN_DELAY) sound = true;
        if (timer > OPEN_DELAY) timer = OPEN_DELAY;
    } else {
        if (--timer == 0) sound = true;
        if (timer < 0) timer = 0;
    }
    if (sound) sound_effect(SFX_SHUTTER);
    /* quirk: an accepted sound request leaves $80 in the high byte the timer is then compared with, so the
     * shutter starts one frame late */
    bool stalled = sound && sfx_pending == (SFX_SHUTTER | 0x8000);
    l->fraction = timer;
    if (!stalled && timer == OPEN_DELAY) pos--;
    if (!stalled && timer == 0) pos++;
    u16 lowest = (l->travel >> 3) - 0x11;
    if (stalled) {}
    else if (pos < 0) { if (pos < HIGHEST) pos = HIGHEST; }
    else if (pos > lowest && (timer == 0 || timer == OPEN_DELAY)) pos = lowest;

    slot_drift_y(slot) = pos - before;
    l->pos = pos;
    if (pos != before) lift_erase(slot, &shape);    /* quirk: at the new place, so a sliver stays behind when it leaves a row */
    lift_stamp(slot, &shape);
    if (girl_is_squashed(l)) {
        lift_erase(slot, &shape);
        l->pos = before;
        slot_drift_y(slot) = 0;
        lift_stamp(slot, &shape);
    }
}

/* ---- pillars -------------------------------------------------------------------------------------------- */

static void pillar_init(int slot) {                                 /* $828E2D */
    Lift *l = mover_state(Lift, slot);
    l->speed = 0x100;
    l->fraction = l->pause = 0;
    l->pos = -1;
}
/* $828E3E. $FFFF in the first height field: drawn as sprites. The code for drawing pillars with map tiles
 * instead ($828EF0-$828F5A) is still there but nothing leaves the field at another value. */
static void pillar_place(int slot) {
    mover_state(Lift, slot)->column[0].height = 0xFFFF;
    counterweight_place(slot);
}
static void floor_pillar_place(int slot) {                          /* $828F87: starts retracted into the floor */
    Lift *l = mover_state(Lift, slot);
    l->speed = -l->speed;
    l->pos = (l->travel >> 3) + 8;
    pillar_place(slot);
}

/* func_829013: move the tip between `top` and the end of the shaft, resting 16 frames at both. False = resting */
static bool pillar_move(int slot, int top) {
    Lift *l = mover_state(Lift, slot);
    u16 bottom = (l->travel >> 3) + 8 + top;
    u16 sum = l->fraction + l->speed;
    l->fraction = sum;
    slot_drift_y(slot) = 0;
    if (!(sum >> 8)) return false;
    if (l->pause) { l->pause--; return false; }
    s16 pos = l->pos + (s8)(sum >> 8);
    if ((s16)(pos - top) < 0)  { l->speed = -l->speed; l->pause = 16; pos = top; }
    if ((u16)pos >= bottom)    { l->speed = -l->speed; l->pause = 16; pos = bottom - 1; }
    slot_drift_y(slot) = pos - l->pos;
    l->pos = pos;
    return true;
}

/* $828EA1 / $828FAF: only the row the tip is in changes */
static void pillar_update(int slot, int top, u32 tip) {
    if (!pillar_move(slot, top)) return;
    Lift *l = mover_state(Lift, slot);
    bool up = slot_drift_y(slot) < 0;
    s16 y = l->pos - (up ? 0 : 1);
    if (y < 0) return;
    u16 ids = rom16(tip + ((y & 7) + (up ? 0 : 1)) * 2) | slot * 0x0101;
    if (!(ids & SHAPE_BITS)) ids = NOTHING;
    for (int i = 0; i < MOVER_COLUMNS; i++) {
        u16 cell = l->column[i].cell;
        if (cell) cell_pair(cell + (y & ~7) * 8) = cell_pair(cell + (y & ~7) * 8 + 2) = ids;
    }
}
void pillar_from_ceiling(int slot) { pillar_update(slot, 0, CEILING_TIP); }
void pillar_from_floor(int slot)   { pillar_update(slot, 1, FLOOR_TIP); }

/* ---- redrawing the map ---------------------------------------------------------------------------------- */

/* Send `width` tiles of the map, starting at `cell`, to VRAM if their row is on screen. BG1 is two 32x32 screens side by
 * side; a piece that crosses from one to the other needs two transfers. */
static void upload_cells(u16 cell, int width, bool all_blank) {
    if ((u16)((cell >> 6 & 63) * 8 - bg1_scroll_y + 8) >= 0xF0) return;
    u32 from = 0x7E2000 + cell * 2;
    u16 at = 0x4000 + (cell & 0x20 ? 0x400 : 0) + (cell >> 6 & 31) * 32 + (cell & 31);
    int first = 32 - (cell & 31);
    if (first >= width) { vram_queue_add(from, at, width * 2); return; }
    vram_queue_add(from, at, first * 2);
    vram_queue_add(all_blank ? from : from + first * 2, (at & 0xFFE0) + 0x400, (width - first) * 2);
}

/* func_8283FF: copy `rows` rows of tilemap words from $7E:source into the map at `cell`, and to the screen */
void redraw_cells(u16 cell, u16 source, int width, int rows) {
    for (; rows; rows--, cell += ROW, source += width * 2) {
        memmove(&RAM16(0x2000 + cell * 2), &RAM16(source), width * 2);
        upload_cells(cell, width, false);
    }
}

/* ---- waves of blocks ------------------------------------------------------------------------------------ */

static void wave_init(int slot) {                                   /* $82908C: also uses the next slot, which must be empty */
    Wave *w = mover_state(Wave, slot);
    w->speed = 0x0E;
    w->step_per_block = 0x12;
    w->wavelength = 0x100;
    w->tiles = BRIDGE_POOL + bridge_pool_used;
    bridge_pool_used += 9 * 4;
}

/* func_829178 */
static void wave_row_update(int slot, const Wave *w, WaveRow *r, int blocks, u32 shapes) {
    u16 before = r->phase;
    r->phase += w->speed;
    if (!((r->phase ^ before) & 0xFFF0)) {
        /* No step this frame, so the blocks should carry nobody: the slot numbers are to be taken out of their cells.
         * Bug: the row's cell is fetched from low RAM instead of $7E5800 ($82924E: lda $00,x), so this hits some
         * other place of the map and the blocks keep their drift. */
        u16 cell = RAM16((u8 *)r - wram - WAVE_ROWS);
        for (int i = 0; i < blocks; i++) cell_pair(cell + i * 2) &= SHAPE_BITS;
        return;
    }
    u16 t = r->phase >> 4, half = w->wavelength / 2;
    for (int i = 0; i < blocks; i++, t += r->step) {
        u16 u = t & (w->wavelength - 1), ids;
        const u16 *art;
        if (u >= half) {                                            /* gone */
            art = &RAM16(w->tiles);
            ids = NOTHING;
        } else {
            int stage = u < 8 ? u : u >= half - 8 ? (int)u - half : 8;  /* 0-7 rising, 8 up, -8..-1 sinking */
            art = &RAM16(w->tiles + 4 + rom8(0x829263 + stage + 8));
            ids = rom16(shapes + (stage + 8) * 2);
            if (ids & 0x0707) ids = (ids & 0xF9F9) + slot * 0x0101; /* shapes marked 3 instead of 0/2 belong to slot + 1 */
        }
        r->tile[i].left = art[0];
        r->tile[i].right = art[1];
        cell_pair(r->cell + i * 2) = ids;
    }
    redraw_cells(r->cell, (u16)((u8 *)r->tile - wram), blocks * 2, 1);
}

static void wave_update(int slot, u32 shapes) {
    Wave *w = mover_state(Wave, slot);
    slot_drift_y(slot) = 1;                                         /* blocks on their way down */
    slot_drift_y(slot + 1) = -1;                                    /* and up */
    for (int i = 0; i < MOVER_COLUMNS; i++)
        if (w->place[i].blocks) wave_row_update(slot, w, RAM_AT(WaveRow, WAVE_ROWS + w->place[i].row), w->place[i].blocks, shapes);
}
void wave_upright(int slot) { wave_update(slot, 0x829274); }        /* $829131 */
void wave_hanging(int slot) { wave_update(slot, 0x829296); }        /* $829138 */

/* func_8284C2: replace map tiles by blank ones, for ground whose picture is now a sprite */
void blank_cells(u16 cell, int width, int rows) {
    for (; rows; rows--, cell += ROW) {
        memset(&RAM16(0x2000 + cell * 2), 0, width * 2);
        upload_cells(cell, width, true);
    }
}

/* ---- hanging bridges ------------------------------------------------------------------------------------ */

#define plank_quarter(px, left) ((u16)((px) - (left)) >> 2 & 0x7F)      /* 4 pixels each; bits 2-6 = plank */
static u16 cell_left(u16 cell) { return (cell & 0x3F) * 8; }
static u16 cell_top(u16 cell)  { return (cell >> 6 & 0x3F) * 8; }

/* func_8296E2: overloaded (class 25 only). It tears 20 frames later, beside the plank that took the load. */
static void bridge_tear(int slot, Bridge *b, int plank, int quarter) {
    if (!(mover_classes[slot] & 1) || b->contact & BRIDGE_BREAKING) return;
    bool right = b->hold & 0x80 ? b->hold & 0x40 : quarter & 2;
    int cut = (plank + right) & 0x0F;
    if (cut == 0) cut = 1;
    if (cut == b->planks) cut--;
    b->contact = BRIDGE_BREAKING | cut << 8 | 20;
}

/* func_82968F: the plank the hook holds on to, or -1 */
static int plank_with_hook(const Bridge *b, int *quarter) {
    if ((line.flags & (LINE_OUT | LINE_HOOKED)) != (LINE_OUT | LINE_HOOKED) || line.target) return -1;
    if ((u16)(cell_top(b->cell) - line.node[0].y + 0x16) >= 0x35) return -1;
    *quarter = plank_quarter(line.node[0].x, cell_left(b->cell));
    return *quarter >> 2 < b->planks ? *quarter >> 2 : -1;
}

/* A body whose centre is at px, py stands on this plank, or -1: the bridge hangs 2 to 26 pixels below the centre */
static int plank_under(const Bridge *b, u16 px, u16 py, int *quarter) {
    if ((u16)(cell_top(b->cell) - py - 2) >= 0x19) return -1;
    *quarter = plank_quarter(px, cell_left(b->cell));
    return *quarter >> 2 < b->planks ? *quarter >> 2 : -1;
}

/* func_829532: everything that weighs on the bridge. Returns the quarter the girl stands on or BRIDGE_IDLE */
static u16 bridge_loads(int slot, Bridge *b) {
    enum { GIRL_WEIGHT = 0x20, HARD_LANDING = 0x80, HARD_PULL = 0x24 };
    u16 contact = BRIDGE_IDLE;
    int quarter, k;
    if (girl.flags & GIRL_GROUNDED && (k = plank_under(b, girl.px, girl.py, &quarter)) >= 0) {
        contact = quarter;
        b->plank[k].vy += GIRL_WEIGHT;
        if (b->contact & BRIDGE_UNLOADED && girl.last_vy >= HARD_LANDING) {
            bridge_tear(slot, b, k, quarter);
            b->contact |= BRIDGE_JERK;
        }
    }
    if ((k = plank_with_hook(b, &quarter)) >= 0) {
        s16 pull = sine((line.node[0].flags & 0xFF) * 4) * line_tension() >> 8;
        b->plank[k].vy += pull;
        if (pull >= HARD_PULL) {
            bridge_tear(slot, b, k, quarter);
            b->contact |= BRIDGE_JERK;
        }
    }
    for (int i = 0; i < 12; i++) {                                  /* objects at $0800; +$1A = their class's descriptor */
        u16 o = 0x0800 + i * 0x2A;
        if (!(RAM16(o) & 0x8000) || !(RAM16(o) & 2)) continue;
        if ((k = plank_under(b, RAM16(o + 0x0C), RAM16(o + 0x0E), &quarter)) < 0) continue;
        s16 weight = 0x20 - rom16(0x810000 | (u16)(RAM16(o + 0x1A) + 0x0E));
        if (weight >= 0) b->plank[k].vy += weight < 0x30 ? weight : 0x30;
    }
    return contact;
}

/* $8293E3: every plank is pulled towards its two neighbours, and the shape is written into the terrain */
static void bridge_swing(int slot, Bridge *b) {
    s16 left = 0;                                                   /* the ends hang at height 0 */
    for (int k = 0; k < b->planks; k++) {
        Plank *p = &b->plank[k];
        s16 right = k == b->planks - 1 ? 0 : p[1].y, before = p->y, y = 0;
        if (right | left | p->y | p->vy) {
            s16 v = left + right - 2 * p->y + p->vy;
            if (!(stage_frame & 1)) {                               /* damping: 1/32 and a bit, every other frame */
                v -= (v > 0) - (v < 0);
                v -= asr(v + 16, 5);
            }
            p->vy = v = clamp(v, -0x60, 0x60);
            y = p->y + asr(clamp(v, -0x20, 0x20) + 2, 2);
            y = left + clamp(y - left, -16, 16);                    /* never more than 2 pixels from one plank to the next */
            y = right + clamp(y - right, -16, 16);
            p->y = y;
        }
        u16 cell = b->cell + k * 2;
        s16 moved = ((y | 7) - before) & ~7;                        /* whole pixels */
        u16 owner = 0;                                              /* slot for sinking planks, slot + 1 for rising ones */
        if (moved) {
            owner = (moved > 0 ? slot : slot + 1) * 0x0101;
            cell_pair(cell + (before & ~63)) = cell_pair(cell + (before & ~63) + ROW) = 0;
        }
        u32 edge = EDGE_TOP_UP + (y >> 3 & 7) * 2;
        cell_pair(cell + (y & ~63)) = rom16(edge) | owner;
        cell_pair(cell + (y & ~63) + ROW) = rom16(edge + EDGE_BELOW) | owner;
        left = before;
    }
}

/* the line now holds a loose plank instead of terrain */
static void hook_to_plank(const LoosePlank *p) {
    line.target = 0x8000 | (u16)((const u8 *)p - wram);
    line.grab_x = line.grab_y = 0;
    sound_effect(1);
}

/* $829725: the terrain goes, and planks become free bodies linked into two chains */
static void bridge_break(Bridge *b) {
    sound_effect(0x13);
    for (int k = 0; k < b->planks; k++) {
        u16 cell = b->cell + k * 2 + (b->plank[k].y & ~63);
        cell_pair(cell) = cell_pair(cell + ROW) = 0;
    }
    LoosePlank *loose = (LoosePlank *)b->plank;
    for (int k = b->planks - 1; k >= 0; k--) {                      /* in place, from the end */
        Plank p = b->plank[k];
        loose[k] = (LoosePlank){ cell_left(b->cell) * 8 + k * 128, cell_top(b->cell) * 8 + p.y, 0, p.vy };
    }
    int quarter, k = plank_with_hook(b, &quarter);
    if (k >= 0) hook_to_plank(&loose[k]);
}

/* func_829A0E: the line pulls the plank it holds, and with less and less force those between it and the bank */
static void loose_chain_pull(Bridge *b, int hooked) {
    LoosePlank *p = (LoosePlank *)b->plank + hooked;
    int force = clamp(((line.length - line.rest) ^ 0x8000) - 4, 0, 0x20) * 2 >> 4;
    SinCos dir = sine_cosine((line.node[0].flags & 0xFF) * 4);
    s16 fx = dir.cos * force >> 8, fy = dir.sin * force >> 8;
    bool left_part = (b->contact >> 8 & 0x0F) >= hooked + 1;
    int count = left_part ? hooked + 1 : b->planks - (hooked + 1);
    for (; count; count--, p += left_part ? -1 : 1) {
        p->vx_angle = (p->vx_angle & 0xF000) | ((p->vx_angle + fx) & 0x0FFF);
        p->vy += fy;
        fx -= asr(fx + 2, 2);
        fy -= asr(fy + 2, 2);
    }
}

/* 128 * d / length, the way the hardware divider gets it (d is taken modulo 256) */
static u16 to_link_length(s16 d, u16 length) {
    u16 dividend = ((u16)((d < 0 ? -d : d) << 8) | 0x40) >> 1;
    u8 divisor = length;
    return divisor ? dividend / divisor : 0xFFFF;
}

/* $8297D9: each plank hangs from its neighbour on the bank's side, 16 pixels away; the first and last from the bank */
static void loose_planks_update(Bridge *b) {
    enum { LINK = 128, HALF = 64, GRAVITY = 0x18 };
    LoosePlank *loose = (LoosePlank *)b->plank;
    if ((line.flags & (LINE_OUT | LINE_HOOKED)) == (LINE_OUT | LINE_HOOKED) && line.target & 0x8000) {
        s16 from = (line.target & 0x7FFF) + 6 - (u16)((u8 *)b - wram);
        if (from >= 0 && (from >> 3) < b->planks) loose_chain_pull(b, (from >> 3) - 1);   /* quirk: not the last plank */
    }
    int left_part = b->contact >> 8 & 0x0F;
    u16 bank_x = cell_left(b->cell) * 8, bank_y = cell_top(b->cell) * 8;
    u16 before_x = bank_x - HALF, before_y = bank_y;
    bool at_bank = true;
    for (int k = 0; k < b->planks; k++) {
        LoosePlank *p = &loose[k];
        bool from_left = k < left_part;
        if ((line.flags & LINE_STATE) == (LINE_OUT | LINE_FLYING)   /* a flying hook catches it */
            && (u16)((p->x >> 3) - line.node[0].x) >= 0xFFF0 && (u16)((p->y >> 3) - line.node[0].y) >= 0xFFF0
            && !terrain_solid_at((p->x >> 3) + 8, (p->y >> 3) + 8)) {
            line.flags = (line.flags & ~(LINE_HOOKED | LINE_FLYING)) | LINE_HOOKED;
            hook_to_plank(p);
        }
        u16 ref_x, ref_y;
        if (from_left)                 { ref_x = before_x; ref_y = before_y; }
        else if (k == b->planks - 1)   { ref_x = bank_x + b->planks * LINK - HALF; ref_y = bank_y; at_bank = true; }
        else                           { ref_x = p[1].x; ref_y = p[1].y; }

        s16 vx = (s16)(p->vx_angle << 4) >> 4;
        s16 dx = asr(vx + 4, 3) + p->x - ref_x, dy = asr(p->vy + 4, 3) + p->y - ref_y;
        /* the 12-bit speed is rounded before its sign is extended */
        dx = (s16)((((p->vx_angle + 4) >> 3 & 0x1FF) ^ 0x100) - 0x100) + p->x - ref_x;
        u16 length = vector_length(dx, dy);
        before_x = p->x; before_y = p->y;
        if (at_bank) length *= 2;
        at_bank = false;
        if (length == LINK) {
            p->x = ref_x + dx;
            p->y = ref_y + dy;
        } else {
            u16 x = to_link_length(dx, length), y = to_link_length(dy, length);
            p->x = dx < 0 ? ref_x - x : ref_x + x;
            p->y = dy < 0 ? ref_y - y : ref_y + y;
            u16 angle = angle_of(p->x - ref_x, p->y - ref_y);
            u16 picture = ((angle + 0x20) & 0x3C0) << 6;
            if (!from_left) picture ^= 0x8000;
            p->vx_angle = (p->vx_angle & 0x0FFF) | picture;
        }
        if (!(stage_frame & 1)) {                                   /* speed = the way really covered, less an eighth */
            p->vx_angle = (p->vx_angle & 0xF000) | ((p->x - before_x) * 7 & 0x0FFF);
            p->vy = (p->y - before_y) * 7 + GRAVITY;
        }
    }
}

/* func_829391 */
static void bridge_update(int slot, Bridge *b) {
    if (!(b->contact & BRIDGE_BREAKING)) {
        u16 now = bridge_loads(slot, b);
        if (now & BRIDGE_UNLOADED && !(b->contact & (BRIDGE_BREAKING | BRIDGE_UNLOADED)))   /* she just jumped: it kicks back */
            /* quirk: if the hook pulled hard in the same frame, BRIDGE_JERK is still in there and the speed lands $1000 bytes further on */
            *(s16 *)((u8 *)&b->plank[0].vy + (b->contact & ~3)) = clamp(girl.vy, -0x60, 0);
        if (!(b->contact & BRIDGE_BREAKING)) {
            b->contact = now;
            bridge_swing(slot, b);
            return;
        }
    }
    if (!(b->contact & BRIDGE_COUNTDOWN)) { loose_planks_update(b); return; }
    b->contact--;
    if (!(b->contact & BRIDGE_COUNTDOWN)) { bridge_break(b); return; }
    if (b->contact & BRIDGE_JERK) b->plank[b->contact >> 8 & 0x0F].vy += 0x20;
    bridge_swing(slot, b);
}

/* $829335 */
void bridges_update(int slot) {
    slot_drift_y(slot) = 1;                                         /* read by whoever stands on a sinking plank */
    slot_drift_y(slot + 1) = -1;                                    /* ... on a rising one */
    for (int i = 0; i < MOVER_COLUMNS; i++) {
        u16 at = mover_state(BridgeSet, slot)->bridge[i];
        if (at) bridge_update(slot, RAM_AT(Bridge, at));
    }
}

/* ---- floors that fall (classes 28-31: finished, but no field uses them) ----------------------------------- */

/* func_8283B2: does the girl stand on this row of ground? Her centre is 12-16 pixels above it, up to 8 beside it */
static bool girl_on_span(u16 cell, int cells) {
    if (!(girl.flags & GIRL_GROUNDED) || (u16)(cell_top(cell) - girl.py - 12) >= 5) return false;
    u16 x = girl.px - cell_left(cell);
    return x >= 0xFFF8 || x < cells * 8 + 8;
}

/* is this line node anchored in the slot's ground, and in which block of the floor? -1 = none */
static int block_with_node(int slot, const Bridge *b, int n) {
    const LineNode *node = &line.node[n];
    if ((n && !(node->flags & NODE_VALID)) || (node->flags >> 8 & 7) != slot) return -1;
    if ((u16)(node->anchor_y - cell_top(b->cell)) >= 8) return -1;
    int block = (u16)(node->anchor_x - cell_left(b->cell)) >> 4;
    return block < b->planks ? block : -1;
}
static bool pulled_hard(int slot) { return line_pull_on(slot) >= 6; }

/* a falling block: faster by 1 each frame. True when it is out of sight */
static bool block_fall(Plank *p) {
    if (++p->vy >= 0x24) p->vy = 0x20;
    p->y += p->vy;
    return p->y >= FLOOR_BOTTOM;
}

/* func_829B52 */
static void falling_floor_step(int slot, Bridge *b, bool in_tilemap) {
    if (b->contact == 0) {
        bool shaken = girl_stands_on(slot) && girl_on_span(b->cell, b->planks * 2);
        if (!shaken && pulled_hard(slot))
            for (int n = 0; n <= line.chain / 16; n++) shaken |= block_with_node(slot, b, n) >= 0;
        if (!shaken) return;
        b->contact = FLOOR_DELAY;
        if (in_tilemap) blank_cells(b->cell, b->planks * 2, 1);
    } else if (!(b->contact & 0x8000)) {
        b->contact--;
        for (int k = 0; k < b->planks; k++) b->plank[k].y = (k & 1 ? 8 : 0) ^ (b->contact * 2 & 8);    /* rattle */
        if (b->contact) return;
        b->contact = FLOOR_FALLING;
        /* one end drops first: the left one on odd rows, the right one on even rows (probably just for variety) */
        s16 step = (b->cell & ROW ? 8 : -8), v = step < 0 ? (b->planks - 1) * 4 : 0;
        for (int k = 0; k < b->planks; k++, v += step) b->plank[k].vy = v;
        for (int k = 0; k < b->planks; k++) cell_pair(b->cell + k * 2) = 0;
    } else if (b->contact != FLOOR_GONE) {
        int left = b->planks;
        for (int k = 0; k < b->planks; k++) left -= block_fall(&b->plank[k]);
        if (!left) b->contact = FLOOR_GONE;
    }
}
/* $829B0A (class 28), $829B03 (class 29: the floor's picture is part of the map until it is touched) */
void falling_floor_update(int slot, bool in_tilemap) {
    for (int i = 0; i < MOVER_COLUMNS; i++) {
        u16 at = mover_state(BridgeSet, slot)->bridge[i];
        if (at) falling_floor_step(slot, RAM_AT(Bridge, at), in_tilemap);
    }
}

/* The crumbling floor falls block by block. A block's vy says which state it is in. */
enum { BLOCK_FIRM = 0x8000, BLOCK_SHAKING = 0x8001 };               /* shaking: $8000 + frames left; anything else: speed */

static void crumbling_floor_place(int slot) {                       /* $829C84 */
    for (int i = 0; i < MOVER_COLUMNS; i++) {
        u16 at = mover_state(BridgeSet, slot)->bridge[i];
        if (!at) continue;
        Bridge *b = RAM_AT(Bridge, at);
        for (int k = 0; k < b->planks; k++) b->plank[k].vy = BLOCK_FIRM;
    }
}

/* func_829E19 */
static void block_touch(Bridge *b, int k, bool in_tilemap) {
    k &= 0x0F;
    if (k >= b->planks || b->plank[k].y || (u16)b->plank[k].vy != BLOCK_FIRM) return;
    b->plank[k].vy = BLOCK_FIRM + FLOOR_DELAY;
    if (in_tilemap) blank_cells(b->cell + k * 2, 2, 1);
}

/* func_829CFB */
static void crumbling_floor_step(int slot, Bridge *b, bool in_tilemap) {
    if (girl_stands_on(slot) && girl_on_span(b->cell, b->planks * 2)) {     /* her feet are 14 pixels wide */
        u16 left = girl.px - cell_left(b->cell) - 7, right = left + 13;
        block_touch(b, left >> 4, in_tilemap);
        if ((left ^ right) & 0xF0) block_touch(b, right >> 4, in_tilemap);
    }
    if (pulled_hard(slot))
        for (int n = 0; n <= line.chain / 16; n++) {
            int k = block_with_node(slot, b, n);
            if (k >= 0) block_touch(b, k, in_tilemap);
        }
    int left = b->planks;
    for (int k = 0; k < b->planks; k++) {
        Plank *p = &b->plank[k];
        u16 frames = p->vy ^ BLOCK_FIRM;
        if (frames == 0) {
            if (p->y && --left == 0) b->contact |= 0x8000;          /* all gone: stop updating */
        } else if (frames < 0x100) {
            if (--frames) {
                p->vy = BLOCK_FIRM | frames;
                p->y = frames * 2 & 8;
            } else {
                cell_pair(b->cell + k * 2) = 0;
                p->vy = -4;
            }
        } else if (block_fall(p)) {
            p->vy = BLOCK_FIRM;
            p->y = FLOOR_BOTTOM;
        }
    }
}
/* $829CAF (class 30), $829CA8 (class 31) */
void crumbling_floor_update(int slot, bool in_tilemap) {
    for (int i = 0; i < MOVER_COLUMNS; i++) {
        u16 at = mover_state(BridgeSet, slot)->bridge[i];
        if (at && !(RAM_AT(Bridge, at)->contact & 0x8000)) crumbling_floor_step(slot, RAM_AT(Bridge, at), in_tilemap);
    }
}

/* ---- the exit of a boss field --------------------------------------------------------------------------- */

/* $82A382: the door is a mover too. When the boss is beaten it becomes door 0. */
void boss_exit_update(int slot) {
    enum { STAGE_BOSS_BEATEN = 0x0002 };
    Lift *l = mover_state(Lift, slot);
    l->pos = 16;
    if (!(stage_flags & STAGE_BOSS_BEATEN)) return;
    l->speed = -1;
    for (int i = 0; i < MOVER_COLUMNS; i++) {
        if (!l->column[i].cell) continue;
        u16 cell = l->column[i].cell + ROW;
        l->column[i].cell = 0;
        cell_pair(cell) = 0x0002;                                   /* TERRAIN_DOOR, as $80B03A leaves the other doors */
        RAM16(0x04C2) = cell;                                       /* door 0 */
    }
}

/* ---- drawing -------------------------------------------------------------------------------------------- */

/* picture `n` after the descriptor's first one. All pointers of the frame tables are offsets from $7E8000. */
static FrameEntry mover_picture(int slot, int n) {
    u8 first = rom8(0x820000 | (u16)(descriptor(slot) + 0x0E));
    return *RAM_AT(FrameEntry, FRAMES + RAM16(FRAMES + (slot + FIRST_MOVER_SLOT) * 2) + (u8)(first + n) * 8);
}
static s16 screen_x(u16 cell) { return cell_left(cell) - bg1_scroll_x; }
static s16 screen_y(u16 cell) { return cell_top(cell) - bg1_scroll_y; }

/* $82A3FC, $82A3C3 (deadly ones: seen one row further) */
static void loop_lift_draw(int slot, int extra) {
    const Lift *l = mover_state(Lift, slot);
    FrameEntry f = mover_picture(slot, 0);
    for (int i = 0; i < MOVER_COLUMNS; i++) {
        const Column *c = &l->column[i];
        if (!c->cell) continue;
        for (s16 y = l->pos - 16; y < 0 || (y & ~7) * 8 < c->height + extra; y += l->travel)
            draw_pieces(f.pieces, f.count, screen_x(c->cell), screen_y(c->cell) + y);
    }
}
static void loop_lift_draw_plain(int slot)  { loop_lift_draw(slot, 0); }
static void loop_lift_draw_deadly(int slot) { loop_lift_draw(slot, ROW); }

static void lift_draw(int slot) {                                   /* $82A484 */
    const Lift *l = mover_state(Lift, slot);
    FrameEntry f = mover_picture(slot, 0);
    for (int i = 0; i < MOVER_COLUMNS; i++)
        if (l->column[i].cell)
            draw_pieces(f.pieces, f.count, screen_x(l->column[i].cell), screen_y(l->column[i].cell) + l->pos - 8);
}

/* $82A6A0 / $82A6F8: one picture per 16 pixels of length */
static void pillar_draw(int slot, bool from_floor) {
    const Lift *l = mover_state(Lift, slot);
    s16 length = from_floor ? (l->travel >> 3) + 8 - l->pos : l->pos - 1;
    s16 y = from_floor ? l->pos : l->pos - 1;
    FrameEntry f = mover_picture(slot, (length < 0 ? 0 : length) >> 4);
    for (int i = 0; i < MOVER_COLUMNS; i++)
        if (l->column[i].cell)
            draw_pieces(f.pieces, f.count, screen_x(l->column[i].cell), screen_y(l->column[i].cell) + y);
}
static void ceiling_pillar_draw(int slot) { pillar_draw(slot, false); }
static void floor_pillar_draw(int slot)   { pillar_draw(slot, true); }

/* func_82A5A8 / func_82A659 */
static void planks_draw(int slot, const Bridge *b, bool skip_firm) {
    FrameEntry f = mover_picture(slot, 0);
    for (int k = 0; k < b->planks; k++) {
        if (skip_firm && (u16)b->plank[k].vy == BLOCK_FIRM) continue;
        draw_piece(f.pieces, f.count, screen_x(b->cell) + k * 16, screen_y(b->cell) + asr(b->plank[k].y, 3));
    }
}
/* func_82A5EB: 16 pictures, one per direction */
static void loose_planks_draw(int slot, const Bridge *b) {
    const LoosePlank *p = (const LoosePlank *)b->plank;
    u16 count = mover_picture(slot, 0).count;
    for (int k = 0; k < b->planks; k++, p++)
        draw_piece(mover_picture(slot, p->vx_angle >> 12).pieces, count, (p->x >> 3) - bg1_scroll_x, (p->y >> 3) - bg1_scroll_y);
}

typedef enum { DRAW_FIRM_BRIDGE, DRAW_BREAKABLE_BRIDGE, DRAW_SPRITE_FLOOR, DRAW_TILE_FLOOR, DRAW_TILE_BLOCKS } PlankStyle;
static void bridges_draw(int slot, PlankStyle style) {
    for (int i = 0; i < MOVER_COLUMNS; i++) {
        u16 at = mover_state(BridgeSet, slot)->bridge[i];
        if (!at) continue;
        const Bridge *b = RAM_AT(Bridge, at);
        bool gone = b->contact == FLOOR_GONE;
        switch (style) {
        case DRAW_FIRM_BRIDGE:      planks_draw(slot, b, false); break;                             /* $82A4EC */
        case DRAW_BREAKABLE_BRIDGE:                                                                /* $82A50E */
            if ((b->contact & 0x80FF) == BRIDGE_BREAKING) loose_planks_draw(slot, b); else planks_draw(slot, b, false);
            break;
        case DRAW_SPRITE_FLOOR:     if (!gone) planks_draw(slot, b, false); break;                  /* $82A554 */
        case DRAW_TILE_FLOOR:       if (!gone && b->contact) planks_draw(slot, b, false); break;    /* $82A57D */
        case DRAW_TILE_BLOCKS:      if (!gone) planks_draw(slot, b, true); break;                   /* $82A630 */
        }
    }
}
static void firm_bridges_draw(int slot)      { bridges_draw(slot, DRAW_FIRM_BRIDGE); }
static void breakable_bridges_draw(int slot) { bridges_draw(slot, DRAW_BREAKABLE_BRIDGE); }
static void sprite_floors_draw(int slot)     { bridges_draw(slot, DRAW_SPRITE_FLOOR); }
static void tile_floors_draw(int slot)       { bridges_draw(slot, DRAW_TILE_FLOOR); }
static void tile_blocks_draw(int slot)       { bridges_draw(slot, DRAW_TILE_BLOCKS); }

/* ---- the classes ---------------------------------------------------------------------------------------- */

static void lift_slow(int slot, u16 travel, s16 speed) { Lift *l = mover_state(Lift, slot); l->speed = speed; l->travel = travel; }
static void loop_lift_init_96(int slot)       { lift_slow(slot, 96, 0x80); }      /* $82870A; also the shutter's */
static void loop_lift_init_384(int slot)      { lift_slow(slot, 384, 0x80); }     /* $828719 */
static void loop_lift_init_128(int slot)      { lift_slow(slot, 128, 0x80); }     /* $828728, $828737 */
static void loop_lift_init_160(int slot)      { lift_slow(slot, 160, 0xA0); }     /* $828746 */
static void falling_tiles_update(int slot)    { falling_floor_update(slot, true); }
static void falling_sprites_update(int slot)  { falling_floor_update(slot, false); }
static void crumbling_tiles_update(int slot)  { crumbling_floor_update(slot, true); }
static void crumbling_sprites_update(int slot){ crumbling_floor_update(slot, false); }
static void bridge_init(int slot) {}          /* $8292B8 -> $828584: hangs the game unless the next slot is free (it is used too) */

/* The descriptors at $82A7DC: five methods, then what to draw it with. Table $82A75B turns a class number into one. */
typedef struct {
    void (*update)(int slot), (*init)(int slot), (*place)(int slot);
    void (*registers)(int slot, u16 cell);      /* a cell with this slot's marker was found in the map */
    void (*draw)(int slot);
} MoverClass;

#define LOOP_LIFT(dir, init, place, draw) { loop_lift_##dir, init, place, loop_lift_register, draw }
#define COUNTERWEIGHT(kind, init) { counterweight_##kind, init, counterweight_place, (void (*)(int, u16))shaft_register, lift_draw }

static const MoverClass *mover_class(u8 id) {
    static const MoverClass
        belt_right = { conveyor_update, conveyor_right }, belt_left = { 0, conveyor_left }, belt_fast = { 0, conveyor_fast },
        belt_deadly = { 0, conveyor_deadly },
        spikes = { 0, surface_deadly }, ice = { 0, surface_ice }, slick_spikes = { 0, surface_deadly_no_hook }, wet = { 0, 0, surface_wet },
        up_96 = LOOP_LIFT(up, loop_lift_init_96, loop_lift_place, loop_lift_draw_plain),
        down_96 = LOOP_LIFT(down, loop_lift_init_96, loop_lift_place, loop_lift_draw_plain),
        up_384 = LOOP_LIFT(up, loop_lift_init_384, loop_lift_place, loop_lift_draw_plain),
        down_384 = LOOP_LIFT(down, loop_lift_init_384, loop_lift_place, loop_lift_draw_plain),
        up_128 = LOOP_LIFT(up, loop_lift_init_128, loop_lift_place, loop_lift_draw_plain),
        down_128 = LOOP_LIFT(down, loop_lift_init_128, loop_lift_place, loop_lift_draw_plain),
        up_160 = LOOP_LIFT(up, loop_lift_init_160, loop_lift_place, loop_lift_draw_plain),
        down_160 = LOOP_LIFT(down, loop_lift_init_160, loop_lift_place, loop_lift_draw_plain),
        up_deadly = LOOP_LIFT(up, loop_lift_init_128, loop_lift_place_deadly, loop_lift_draw_deadly),
        down_deadly = LOOP_LIFT(down, loop_lift_init_128, loop_lift_place_deadly, loop_lift_draw_deadly),
        weight_level = COUNTERWEIGHT(level, counterweight_init), weight_sinking = COUNTERWEIGHT(sinking, counterweight_init),
        weight_rising = COUNTERWEIGHT(rising, counterweight_init), weight_deadly = COUNTERWEIGHT(rising, counterweight_init_deadly),
        shutter = { shutter_update, loop_lift_init_96, counterweight_place, shutter_register, lift_draw },
        ceiling_pillar = { pillar_from_ceiling, pillar_init, pillar_place, pillar_register, ceiling_pillar_draw },
        floor_pillar = { pillar_from_floor, pillar_init, floor_pillar_place, pillar_register, floor_pillar_draw },
        wave_up = { wave_upright, wave_init, 0, wave_register }, wave_down = { wave_hanging, wave_init, 0, wave_register },
        firm_bridge = { bridges_update, bridge_init, 0, firm_bridge_register, firm_bridges_draw },
        breakable_bridge = { bridges_update, bridge_init, 0, breakable_bridge_register, breakable_bridges_draw },
        falling_sprites = { falling_sprites_update, 0, 0, falling_floor_register, sprite_floors_draw },
        falling_tiles = { falling_tiles_update, 0, 0, falling_floor_register, tile_floors_draw },
        crumbling_sprites = { crumbling_sprites_update, 0, crumbling_floor_place, falling_floor_register, sprite_floors_draw },
        crumbling_tiles = { crumbling_tiles_update, 0, crumbling_floor_place, falling_floor_register, tile_blocks_draw },
        boss_exit = { boss_exit_update, 0, 0, (void (*)(int, u16))shaft_register, lift_draw },
        paths = { paths_update, 0, paths_place, paths_register }, growing_columns = { growing_columns_update };
    switch (id) {
    case 5: return &belt_left;        case 6: return &belt_fast;       case 7: return &belt_deadly;
    case 8: return &up_96;            case 9: return &down_96;         case 10: return &weight_level;
    case 11: return &weight_sinking;  case 12: return &shutter;        case 14: return &ceiling_pillar;
    case 15: return &floor_pillar;    case 16: return &wave_up;        case 17: return &wave_down;
    case 24: return &firm_bridge;     case 25: return &breakable_bridge;
    case 28: return &falling_sprites; case 29: return &falling_tiles;
    case 30: return &crumbling_sprites; case 31: return &crumbling_tiles;
    case 32: case 33: case 52: case 53: case 56: return &weight_rising;
    case 34: return &wet;
    case 35: return &paths;           case 36: return &growing_columns;     /* c/pathmovers.c; no field uses them */
    case 38: return &up_384;          case 39: return &down_384;       case 40: return &boss_exit;
    case 41: return &spikes;          case 42: return &ice;            case 43: return &slick_spikes;
    case 44: case 48: case 54: return &up_128;   case 45: case 49: case 55: return &down_128;
    case 46: case 50: return &up_deadly;         case 47: case 51: return &down_deadly;
    case 57: return &weight_deadly;   case 58: return &up_160;         case 59: return &down_160;
    default: return &belt_right;      /* also class 0: "nothing" is a conveyor no tile belongs to */
    }
}
static const MoverClass *class_in(int slot) { return mover_descr[slot] ? mover_class(mover_classes[slot]) : 0; }

/* func_828037: forget the last field's movers; called before the map is unpacked */
void movers_init(void) {
    memset(&RAM16(0x0440), 0, 0x30);                                /* drift, speed, shift */
    memset(&RAM16(0x0470), 0, 16);                                  /* flags, fractions */
    memset(&RAM16(0x0700), 0, 7 * 32);
    bridge_pool_used = wave_rows_used = 0;
    for (int slot = 1; slot < MOVER_SLOTS; slot++) {
        const MoverClass *c = class_in(slot);
        if (c && c->init) c->init(slot);
    }
}

/* func_828593: $80B03A found marker 4-7 in the map */
void movers_register(int slot, u16 cell) {
    const MoverClass *c = class_in(slot);
    if (c && c->registers) c->registers(slot, cell);
}

/* func_828097: after all markers have been read */
void movers_place(void) {
    for (int slot = 1; slot < MOVER_SLOTS; slot++) {
        const MoverClass *c = class_in(slot);
        if (c && c->place) c->place(slot);
    }
}

/* func_8280C5: every frame, before the girl moves */
void movers_update(void) {
    surface_shift_update();
    for (int slot = 1; slot < MOVER_SLOTS; slot++) {
        const MoverClass *c = class_in(slot);
        if (c && c->update) c->update(slot);
    }
}

/* func_828132 */
void movers_draw(void) {
    for (int slot = 1; slot < MOVER_SLOTS; slot++) {
        const MoverClass *c = class_in(slot);
        if (c && c->draw) c->draw(slot);
    }
}
