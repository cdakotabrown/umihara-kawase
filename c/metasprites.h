/* Sprite sheets: loading a stage's object graphics into VRAM, and drawing objects out of 8x8/16x16 pieces.
 * See docs/metasprites.md. */
#ifndef METASPRITES_H
#define METASPRITES_H
#include "game.h"

/* A sheet in ROM: the header, then palette bytes, 16x16 tiles, 8x8 tiles, and the frame list. */
typedef struct __attribute__((packed)) { u16 palette_size, big_size, small_size; } SheetHeader;

/* One piece, relative to the object's position. attr is the OAM word, except that bit 13 means 16x16
 * (every sprite is drawn with priority 2) and that tile numbers in ROM are relative to the sheet. */
typedef struct __attribute__((packed)) { s16 dx, dy; u16 attr; } Piece;
enum { PIECE_BIG = 0x2000, PIECE_FLIP_X = 0x4000 };

/* The frame tables built in RAM at FRAMES; every pointer in them is an offset from there. The first 16 words
 * are one per slot, its list; each frame has
 * two entries: as stored, and mirrored. count bit 15 = draw in front of all sprites without it. */
typedef struct __attribute__((packed)) { u16 pieces, count; } FrameEntry;
enum { FRAMES = 0x8000, FRAMES_LAST = 0x2FFD, DRAW_IN_FRONT = 0x8000 };

/* 16 sheets per stage: slots 0-7 are objects (0 = common effects), 8-15 the movers of bank $82. All in bank $7E. */
enum { SLOT_COUNT = 16, FIRST_MOVER_SLOT = 8 };
#define slot_ids         (&RAM16(0x5460))        /* class number of each slot, bit 15 = mover, 0 = empty */
#define slot_palette     (&RAM16(0x5400))        /* OBJ palette number << 9 */
#define slot_big_tiles   (&RAM16(0x5420))        /* first tile number of the 16x16 part */
#define slot_small_tiles (&RAM16(0x5440))
#define object_classes   (&RAM16(0x0480))        /* [8] class numbers, then their descriptors in bank $81 */
#define object_descr     (&RAM16(0x0490))
#define mover_classes    (&RAM16(0x0660))
#define mover_descr      (&RAM16(0x0670))

typedef struct { u32 sheet; u8 palette; bool have_tiles, have_all; int same_as; } SlotSheet;

/* drawing */
void draw_pieces(u16 pieces, u16 count, s16 x, s16 y);           /* func_81E811 */
void draw_piece(u16 piece, u16 count, s16 x, s16 y);             /* func_81EAFE: exactly one */
void objects_draw(void);                                         /* func_81E72A */
void critters_draw(void);                                        /* func_81E770 */
void object_draw(u16 object);                                    /* func_81E791 */
void critter_draw(u16 critter);                                  /* func_81EABE */
void dizzy_stars_draw(u16 owner, s16 x, s16 y, s16 lift, s16 frames_left); /* func_81EA0B */

/* loading */
void sprite_palette_load(void);                                  /* func_81EC72 */
void stage_objects_load(void);                                   /* func_81EC81 */
void sheets_load(void);                                          /* func_81ED87 */
SlotSheet slot_sheet(int slot);                                  /* func_81EE5D */
void sheet_load_palette(int slot, const SlotSheet *s, u16 *palette_end);            /* func_81EF1E */
void sheet_load_big_tiles(int slot, u32 sheet, u16 *vram, u16 *tile);              /* func_81EFB8 */
void sheet_load_small_tiles(int slot, u32 sheet, u16 *vram, u16 *gap, u16 *tile);  /* func_81F031 */

typedef struct { u16 row_start, first_row, later_rows; } SmallTileMap; /* where the 8x8 tiles really went, see .c */
u16 sheet_build_frames(int slot, u32 sheet, u16 out, SmallTileMap m);              /* func_81F09A: new end */

#endif
