/* Mover classes 35 and 36: columns that grow out of the floor or the ceiling, one after another along a path drawn in the
 * map ($829E62-$82A381). No field uses them. Class 35 reads the path and starts the columns; class 36, which has to be in
 * the next slot, moves them. Compared with the original on invented maps only (tools/check_movers.py 35).
 *
 * The path in the map: a source is a block of 2 x 2 markers. From there on the next marker is the nearest one straight up,
 * right, down or left; several equally near ones are branches. A marker with another marker value t (1-7) under it is a
 * place for a column: t = 1 grows up from the floor below it, t = 2 down from the ceiling above it. Values above 2 give
 * a column that never moves. */
#include "movers.h"
#include "fields.h"
#include "playermove.h"

#define cell_id(c)   RAM8(0x4100 + (u16)(c))
#define cell_pair(c) RAM16(0x4100 + (u16)(c))
#define step_at(at)  RAM16(WAVE_ROWS + (at))
enum { ROW = MAP_W, MAP_CELLS = MAP_W * MAP_H, SHAPE_BITS = 0xF8F8, SOLID = 0x4040 };

/* The path as a list of words in the pool of the waves, ended by 0 */
enum { STEP_COLUMN = 0x8000,        /* bits 12-14 kind of column, 0-11 cell of the floor or ceiling */
       STEP_BRANCH = 0x1000,        /* bits 0-11: where in the pool the other branch goes on */
       STEP_CELL   = 0x0FFF };
enum { WALKER_LIVE = 0x8000, WALKERS = 9 };
typedef struct { u16 at, wait; } Walker;            /* class 35: a place in the list, and frames until its column starts */

enum { COLUMNS = 8, PIXEL_STEP = 0x40, PHASE = 0x1C0, CROSSED = 0x600, HEIGHT = 0xF000, ONE_ROW = 0x1000 };
typedef struct { u16 cell, pos; } GrowingColumn;    /* cell: of its tip, kind in bits 12-14. pos: 1/64 pixel in bits 0-8, rows in 12-15 */

static s16 kind_speed(int kind) { return rom16(0x82A1CF + kind * 2); }                  /* -1 pixel, +1 pixel, else 0 */
static u16 kind_highest(int kind) { return rom16(0x82A1EF + kind * 2); }                /* 8 rows */
static u16 kind_delay(int kind) { return rom16(0x82A20F + kind * 2) & 0xFF; }           /* 48 frames */
static bool kind_searches_up(int kind) { return rom16(0x82A20F + kind * 2) & 0x8000; }
static int step_kind(u16 at) { return step_at(at) >> 12 & 7; }

/* ---- reading the path ------------------------------------------------------------------------------------- */

static const s16 direction[4] = { -ROW, 1, ROW, -1 };       /* $82A06D */

typedef struct { u16 distance[4], cell[4], nearest; } Ways;

/* $829ED6: the nearest marker in each direction but the one we came from, up to 16 cells away. A direction looks no farther
 * than the best one before it. Of a vertical run of markers only the topmost counts. */
static Ways look_around(u16 cell, int id, int not_there) {
    Ways w = { .distance = { 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF }, .nearest = 0xFFFE };
    int limit = 16;
    for (int d = 0; d < 4; d++) {
        if (d == not_there) continue;
        u16 c = cell;
        for (int n = 0; n < limit; n++) {
            c += direction[d];
            if (c >= MAP_CELLS || cell_id(c) >= 8) break;
            if (cell_id(c) != id || cell_id(c - ROW) == id) continue;
            w.distance[d] = n;
            w.cell[d] = c;
            limit = n + 1;
            break;
        }
    }
    for (int d = 0; d < 4; d++) if (w.distance[d] < w.nearest) w.nearest = w.distance[d];
    return w;
}

/* loc_829FEB: take the marker away; if there is a column to it, look for its floor or ceiling */
static u16 take_marker(u16 cell, u16 at) {
    int kind = cell_id(cell + ROW);
    cell_id(cell) = 0;
    if (kind == 0 || kind >= 8) return at;
    cell_id(cell + ROW) = 0;
    u16 c = cell;
    do { host_busy(); c += kind_searches_up(kind) ? -ROW : ROW; } while (cell_id(c) < 8);     /* the game hangs if there is none */
    step_at(at) = STEP_COLUMN | kind << 12 | c;
    return at + 2;
}

/* The path from one source to all its ends, depth first. Returns the end of the list. */
static u16 read_path(u16 cell, int id, u16 at) {
    struct { u16 cell, step; } branch[11];                          /* the game hangs if there are more */
    int branches = 0, came_from = -1;
    for (;;) {
        host_busy();
        Ways w = look_around(cell, id, came_from);
        if (w.nearest == 0xFFFE) {
            step_at(at) = 0;
            at += 2;
            if (!branches) return at;
            u16 step = branch[--branches].step;
            came_from = step_at(step) / 2 ^ 2;
            step_at(step) = STEP_BRANCH | at;
            cell = branch[branches].cell;
        } else {
            int d = 3, ways = 0;
            for (int i = 0; i < 4; i++) ways += w.distance[i] == w.nearest;
            for (;; d--) {                                          /* the last one is followed now, the others later */
                if (w.distance[d] != w.nearest) continue;
                if (!--ways) break;
                branch[branches].cell = w.cell[d];
                branch[branches++].step = at;
                step_at(at) = d * 2;                                /* until the branch is read: its direction */
                at += 2;
            }
            came_from = d ^ 2;
            cell = w.cell[d];
        }
        at = take_marker(cell, at);
    }
}

/* func_829E62: the first marker found makes it read the paths of all sources in the map */
void paths_register(int slot, u16 cell) {
    Walker *walkers = mover_state(Walker, ((cell_id(cell) - 1) & 7) + 1);
    int id = cell_id(cell) & 7;                                     /* 7 hangs the game: there is no next slot */
    u16 at = wave_rows_used;
    for (u16 c = 0; c < MAP_CELLS; c++) {
        if (cell_pair(c) != id * 0x0101 || cell_pair(c + ROW) != id * 0x0101) continue;
        cell_pair(c) = cell_pair(c + ROW) = 0;
        Walker *w = walkers;
        while (w->at) w++;                                          /* more than 9 hang the game */
        *w = (Walker){ WALKER_LIVE | at, 1 };
        at = read_path(c, id, at);
        c = 0xFFFF;                                                 /* the search starts again from the top */
    }
    wave_rows_used = at;
}

/* ---- walking along it --------------------------------------------------------------------------------------- */

/* func_82A075 */
void paths_place(int slot) {
    Walker *w = mover_state(Walker, slot);
    for (int i = 0; i < WALKERS; i++)
        if (w[i].at & WALKER_LIVE) w[i].wait = kind_delay(step_kind(w[i].at & ~WALKER_LIVE));
}

/* func_82A147: hand a column to the mover in the next slot; if it has 8 already this one is left out */
static void column_start(int slot, u16 step) {
    GrowingColumn *c = mover_state(GrowingColumn, slot + 1);
    for (int i = 0; i < COLUMNS; i++)
        if (!c[i].cell) {
            c[i].cell = step & 0x7FFF;
            c[i].pos = kind_speed(step >> 12 & 7) < 0 ? 0 : 0x1FF;
            return;
        }
}

/* func_82A0D3: start the column of this step, let new walkers go down the branches and find the next column */
static void walker_step(int slot, Walker *walkers, Walker *me) {
    u16 at = me->at & ~WALKER_LIVE;
    column_start(slot, step_at(at));                                /* the game hangs if this is no STEP_COLUMN */
    while ((step_at(at += 2) & 0xF000) == STEP_BRANCH) {
        u16 other = step_at(at) & STEP_CELL;
        Walker *w = walkers;
        while (w->at) w++;                                          /* with all 9 in use the game crashes */
        /* one frame more for those paths_update still comes to in this frame */
        *w = (Walker){ WALKER_LIVE | other, kind_delay(step_kind(other)) + (w >= me) };
    }
    *me = step_at(at) ? (Walker){ WALKER_LIVE | at, kind_delay(step_kind(at)) } : (Walker){ 0, 0 };
}

/* func_82A0A3 */
void paths_update(int slot) {
    Walker *w = mover_state(Walker, slot);
    for (int i = 0; i < WALKERS; i++)
        if (w[i].at & WALKER_LIVE && !--w[i].wait) walker_step(slot, w, &w[i]);
}

/* ---- the columns -------------------------------------------------------------------------------------------- */

/* func_82A24F: one pixel further. Rising ones carry the slot before this one, whose drift is upwards. */
static void column_grow(int slot, GrowingColumn *c) {
    int kind = c->cell >> 12;
    bool up = kind_speed(kind) < 0;
    s16 onwards = up ? -ROW : ROW;
    u16 before = c->pos, now = (before & 0xFE00) | ((before + kind_speed(kind)) & 0x7FF);
    c->pos = now;
    if (now & CROSSED) {                                            /* into the next cell */
        u16 cell = (c->cell + (s8)((now & CROSSED) >> 3)) & STEP_CELL;
        redraw_cells(cell, WAVE_ROWS, 2, 1);                        /* tiles that nobody has put there: the path is */
        c->cell = (c->cell & 0xF000) | cell;
        c->pos = (now & 0xF1FF) + ONE_ROW + 0x800;                  /* bit 11 has no meaning */
    }
    u16 cell = c->cell & STEP_CELL;
    u16 ids = (now ^ before) & (CROSSED | PHASE) ? (up ? slot - 1 : slot) * 0x0101 : 0;
    ids |= rom16((up ? 0x82A23F : 0x82A22F) + ((now & PHASE) >> 6) * 2);
    if ((ids & SHAPE_BITS) == SOLID) {
        u16 next = cell + onwards;
        if (next >= MAP_CELLS || cell_pair(next) & SHAPE_BITS || (c->pos & HEIGHT) == kind_highest(kind)) {
            c->cell = 0;                                            /* done */
            ids = up ? 0x3838 : 0x4848;
        }
    }
    cell_pair(cell) = ids;
    /* the cells behind the tip become solid, and get the slot number, once */
    u16 fill = (ids & 0x0707) | SOLID;
    cell -= onwards;
    if (cell_pair(cell) == fill) return;
    for (int rows = (u16)(c->pos - ONE_ROW) >> 12; rows; rows--, cell -= onwards) cell_pair(cell) = fill;
}

/* func_82A185 */
void growing_columns_update(int slot) {
    slot_drift_y(slot - 1) = -1;
    slot_drift_y(slot) = 1;
    GrowingColumn *c = mover_state(GrowingColumn, slot);
    for (int i = 0; i < COLUMNS; i++) if (c[i].cell) column_grow(slot, &c[i]);
}
