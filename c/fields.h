/* Fields (stages): header table, packed map, doors. Data formats: docs/fields.md */
#ifndef FIELDS_H
#define FIELDS_H
#include "game.h"

enum { FIELD_TABLE = 0x81F218, FIELD_COUNT = 64, FIELD_NONE = 0xFF };   /* 0xFF as a door target = ending */
enum { MAP_W = 64, MAP_H = 64, FIELD_UNPACKED_SIZE = 0x3108 };

/* One 37-byte header in bank $81. Names after what the loader does with each byte. */
typedef struct __attribute__((packed)) {
    u8  map[3];             /* +00 24-bit pointer to the packed map */
    u8  theme;              /* +03 0-6: tile set, palettes, backdrop. Bit 2 picks the second replay icon */
    u8  number;             /* +04 the number shown as FIELD nn (the id is internal) */
    u8  music;              /* +05 */
    u8  enemy[6];           /* +06 enemy class for slots 1-6 */
    struct { u8 weight, limit; } spawn[4];  /* +0C slots 1-4: cost of one more, and pressure above which none appear */
    u8  mover[7];           /* +14 mover class for slots 1-7 (c/movers.c) */
    u16 water_level;        /* +1B pixels from the map's top */
    u16 backdrop_routine;   /* +1D bank $80: $E602 = still, $E603 = the water surface rises and falls */
    u16 time_limit;         /* +1F BCD minutes:seconds */
    u8  door[4];            /* +21 field id behind door 0-3 */
} FieldHeader;

/* what a map cell with shape 0 (id < 8) means in the packed map; the cell to its right holds the argument */
enum { CELL_EMPTY = 0, CELL_DOOR = 1, CELL_ACTOR_LEFT = 2, CELL_ACTOR_RIGHT = 3, CELL_MOVER_FIRST = 4 };

typedef struct {
    int start_x, start_y; bool faces_right;
    struct { bool present; int x, y; } door[4];     /* cells */
} FieldLayout;

const FieldHeader *field_header(u8 id);
u8   field_after_door(u8 id, int door);             /* FIELD_NONE = the game is finished */
u8   field_final_from(u8 id);
u32  field_unpack(u32 src, u8 *out);
void field_scan_layout(const u8 *map, FieldLayout *out);
void cell_to_position(u16 cell, u16 *x, u16 *y);
#endif
