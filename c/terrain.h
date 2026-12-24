/* Terrain map lookups, body-versus-terrain movement. See docs/terrain.md. */
#ifndef TERRAIN_H
#define TERRAIN_H
#include "game.h"

/* $7E4000: 64 tiles per row, 8x8 pixel tiles, one terrain id byte each. The field (64x64 tiles, 512x512 pixels)
 * starts at the fifth row; four rows above and below repeat its first and last rows' solid shapes. */
#define TILE_MAP 0x4000
#define FIELD_MAP 0x4100

/* A terrain id is shape << 3 | low bits. Shape 0: the low bits are a marker (ladder, door, spawn point).
 * Any other shape: they are the slot, 0 = plain ground, 1-7 = the field's movers and special surfaces, whose velocity
 * and SURFACE_ flags are in tables at $0440-$047F (written by the mover code). */
#define TERRAIN_SHAPE(id) ((id) >> 3 & 31)
#define TERRAIN_SLOT(id)  ((id) & 7)
enum { MARK_NONE = 0, MARK_LADDER = 1, MARK_DOOR = 2, MARK_TAKEN = 3 };
/* surface_flags[slot] at $0470, as the player and the line read them */
enum SurfaceFlag {
    SURFACE_NO_HOOK = 0x20,      /* the hook does not stick */
    SURFACE_SLIPPERY = 0x40,     /* ice: a quarter to an eighth of the grip, and slopes pull you down... */
    SURFACE_NO_SLIDE = 0x08,     /* ...unless this is set (no mover class sets it) */
    SURFACE_WET_ONLY = 0x04,     /* unused as well: slippery only below the water surface, where the current also pushes */
    SURFACE_DEADLY = 0x80        /* spikes: standing on it kills */
};
#define surface_velocity_x(slot) RAMS16(0x0450 + 2 * (slot))    /* 1/64 pixel per frame */
#define surface_step_y(slot)     RAMS16(0x0440 + 2 * (slot))    /* pixels this frame */
#define surface_step_x(slot)     RAMS16(0x0460 + 2 * (slot))
#define surface_flags(slot)      RAM8(0x0470 + (slot))
enum TerrainShape {
    SHAPE_EMPTY = 0,             /* 1-7: floor filling the bottom n pixels */
    SHAPE_FULL = 8,              /* 9-15: ceiling filling the top 16-n pixels */
    SHAPE_FLOOR_UP_LOW = 16,     /* floor rising to the right, 1 pixel every 2: lower half, then upper half */
    SHAPE_FLOOR_UP_HIGH = 17,
    SHAPE_FLOOR_DOWN_HIGH = 18,  /* floor falling to the right: upper half, then lower half */
    SHAPE_FLOOR_DOWN_LOW = 19,
    SHAPE_CEIL_DOWN_HIGH = 20,   /* ceiling coming down to the right: its edge in the tile's upper, then lower half */
    SHAPE_CEIL_DOWN_LOW = 21,
    SHAPE_CEIL_UP_LOW = 22,      /* ceiling going up to the right */
    SHAPE_CEIL_UP_HIGH = 23,
    SHAPE_COUNT = 24             /* 24-31 have no masks: the tables run into other data */
};

/* What moves: the player ($0400) and objects copy theirs to direct page $A0-$AB while they run.
 * Positions are in 1/64 pixel; y has $4000 (256 pixels) added so that it stays positive above the field. */
#define SUBPIXELS 64
enum { PIXEL = SUBPIXELS, TILE = 8 * PIXEL };     /* one pixel, one 8-pixel terrain cell, in position units */
#define Y_ORIGIN 0x4000
typedef struct {
    u16 flags;                   /* bits 6-10 are the slope and slot bits of the last MoveResult */
    s16 foot_gap;                /* how far the drawn body sinks below its box: follows slopes smoothly */
    u16 x, y;                    /* centre of a box 14 pixels wide and 28 high */
    s16 vx, vy;                  /* 1/64 pixel per frame */
} Body;
#define BODY_WORK 0xA0           /* direct page address of the working copy */

typedef enum {
    MOVE_CRUSHED = 0x0001,            /* no room left: position not updated */
    MOVE_FALLS_RIGHT = 0x0040,        /* standing on a slope falling to the right */
    MOVE_RISES_RIGHT = 0x0080,        /* standing on a slope rising to the right */
    MOVE_SLOT = 0x0700,               /* slot underfoot */
    MOVE_WALL_RIGHT = 0x1000,         /* stopped by a wall (or the field's edge) on that side */
    MOVE_WALL_LEFT = 0x2000,
    MOVE_CEILING = 0x4000,
    MOVE_GROUND = 0x8000
} MoveResult;

u16 random_next(void);

/* point lookups */
typedef struct { bool solid; u8 id, row; } TerrainPoint;
bool terrain_solid_at(u16 x, s16 y);                 /* pixels */
TerrainPoint terrain_probe(u16 x, s16 y);            /* the same, plus the id (slot) and the row in the tile */
u8 terrain_id_at(u16 x, s16 y);                      /* pixels; clamped to the field */
TerrainPoint terrain_probe_sub(u16 x, u16 y);        /* 1/64 pixel, y biased by Y_ORIGIN */
u8 terrain_row_solid(u16 x, u16 y);                  /* 14 pixels wide row centred on x, units as above */

/* boxes */
u8 terrain_rows_across(u16 tile, u16 column);
bool body_blocked(const Body *b);
u16 body_move(Body *b);                              /* MoveResult bits */
u16 body_place(Body *b);                             /* the same, and stores the slope and slot in b->flags */

/* for tracing the fishing line (c/line.c) */
u8 terrain_id_for_line(u16 tile);
#endif
