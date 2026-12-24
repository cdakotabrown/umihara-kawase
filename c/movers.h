/* Movers: ground that moves or has a special surface (bank $82, $8000-$A7DB). See docs/movers.md.
 *
 * Terrain ids carry a slot number in their low 3 bits. Slot 0 is plain terrain; slots 1-7 belong to the seven movers a
 * field header lists. Whoever stands on (or hooks into) a tile looks up the slot's speed, drift and flags. */
#ifndef MOVERS_H
#define MOVERS_H
#include "game.h"

enum { MOVER_SLOTS = 8, MOVER_COLUMNS = 6 };

/* $0700 + 32 * (slot - 1): the state of one mover. A mover may stand in up to six places of the map at once,
 * all moving in step; "cell" is an offset into the 64-wide terrain map. */
typedef struct { u16 cell, height; } Column;            /* height in map bytes: 64 per 8-pixel row */

typedef struct {                                        /* lifts and pillars */
    s16 speed;              /* 1/256 pixel per frame */
    u16 travel;             /* loop lifts: pixels between two platforms of the chain; others: height of the shaft (64 per row) */
    u8  fraction, pause;    /* frames to wait (pillars) */
    s16 pos;                /* pixels below the top of the shaft */
    Column column[MOVER_COLUMNS];
} Lift;

typedef struct {                                        /* rows of blocks that appear and vanish in a travelling wave */
    s16 speed;              /* 1/16 step per frame */
    s16 step_per_block;     /* phase difference between neighbouring blocks */
    u16 wavelength;         /* steps; blocks exist during the first half */
    u16 tiles;              /* RAM address of nine 2-tile pictures: background, then eight stages of rising */
    struct { u16 blocks, row; } place[MOVER_COLUMNS];   /* row: offset of a WaveRow */
} Wave;

typedef struct { u16 cell; s16 step; u16 phase; struct { u16 left, right; } tile[]; } WaveRow;    /* at $7E5800 */

typedef struct {                                        /* hanging bridges */
    u8 unused[8];
    u16 bridge[12];         /* RAM addresses of Bridge, 0 = none */
} BridgeSet;

typedef struct { s16 y, vy; } Plank;                    /* 16 pixels wide; 1/8 pixel below the anchor row */
typedef struct {
    u16 cell;
    u8  planks;
    u8  hold;               /* breakable, $80: it always tears left ($40 clear) or right ($40 set) of the loaded plank */
    u16 contact;            /* BRIDGE_*, or 4 * plank + quarter the girl stands on */
    Plank plank[];
} Bridge;

/* A broken bridge: the same record, with loose planks in place of Plank. Positions in 1/8 pixel, speeds 1/64 per frame */
typedef struct { u16 x, y, vx_angle; s16 vy; } LoosePlank;    /* vx_angle: speed in bits 0-11, picture (16 to a turn) above */
/* A floor that falls: the same record too; contact counts down and is then FLOOR_FALLING, finally FLOOR_GONE */
enum { FLOOR_FALLING = 0xFFFF, FLOOR_GONE = 0xFFFE, FLOOR_DELAY = 30, FLOOR_BOTTOM = 0x300 };

enum { BRIDGE_IDLE = 0x7FFF, BRIDGE_UNLOADED = 0x4000, BRIDGE_BREAKING = 0x8000, BRIDGE_CUT_PLANK = 0x0F00, BRIDGE_JERK = 0x1000,
       BRIDGE_COUNTDOWN = 0x00FF };

#define mover_shift_x(slot) RAMS16(0x0460 + (slot) * 2)   /* whole pixels the surface moved in x this frame */
#define mover_state(type, slot) RAM_AT(type, 0x0700 + ((slot) - 1) * 32)
enum { WAVE_ROWS = 0x5800, WAVE_ROWS_SIZE = 0x800, BRIDGE_POOL = 0x0680, BRIDGE_POOL_SIZE = 0x7C };
#define bridge_pool_used RAM16(0x06FC)
#define wave_rows_used   RAM16(0x06FE)

/* called by the field loader and the frame loop */
void movers_init(void);
void movers_register(int slot, u16 cell);
void movers_place(void);
void movers_update(void);
void movers_draw(void);

/* shared with other areas */
void redraw_cells(u16 cell, u16 source, int width, int rows);
void blank_cells(u16 cell, int width, int rows);         /* func_8284BE: empties cells of the tilemap */
void surface_shift_update(void);

/* the pieces, exposed for the tests */
void conveyor_update(int slot);
void loop_lift_up(int slot);
void loop_lift_down(int slot);
void counterweight_rising(int slot);
void counterweight_level(int slot);
void counterweight_sinking(int slot);
void shutter_update(int slot);
void pillar_from_ceiling(int slot);
void pillar_from_floor(int slot);
void wave_upright(int slot);
void wave_hanging(int slot);
void bridges_update(int slot);
void falling_floor_update(int slot, bool in_tilemap);
void crumbling_floor_update(int slot, bool in_tilemap);
void boss_exit_update(int slot);
s16  line_pull_on(int slot);

/* c/pathmovers.c: classes 35 and 36 */
void paths_register(int slot, u16 cell);
void paths_place(int slot);
void paths_update(int slot);
void growing_columns_update(int slot);
#endif
