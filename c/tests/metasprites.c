#include "test.h"
#include "../metasprites.h"
#include "../kernel.h"

/* needs --deps kernel */
#define DP "0080-0093,0098-00C1,00C4-00CF"  /* the loader's and drawing code's scratch variables */
#define DRAWN "0080-008B,0090-0093,0098-00C1,00C4-00CF"     /* without $8C-$8F, which line_draw uses afterwards */
#define W(a) RAM16(a)
#define SHEET (W(0x0090) | (u32)RAM8(0x0092) << 16)
#define SLOT (W(0x00C0) / 2)

TEST(0x81E811, draw_pieces, DRAWN, { draw_pieces(r->x, W(0x008C), W(0x0080), W(0x0082)); })
TEST(0x81EAFE, draw_piece, DP, { draw_piece(r->x, r->y, W(0x0080), W(0x0082)); })
TEST(0x81E72A, objects_draw, DRAWN, { objects_draw(); })
TEST(0x81E770, critters_draw, DP, { critters_draw(); })
TEST(0x81E791, object_draw, DRAWN, { object_draw(W(0x0090)); })
TEST(0x81EABE, critter_draw, DP, { critter_draw(W(0x0090)); })
TEST(0x81EA0B, dizzy_stars_draw, DRAWN, { dizzy_stars_draw(W(0x0090), W(0x0080), W(0x0082), W(0x008E) + 0x80, r->a); })
TEST(0x81EC72, sprite_palette_load, "", { sprite_palette_load(); })
TEST(0x81EE5D, slot_sheet, DP, {
    SlotSheet s = slot_sheet(SLOT);
    r->a = s.palette; r->p = s.have_tiles; r->check = CHECK_A8 | CHECK_C; })   /* the caller keeps the low byte of A only */
TEST(0x81EF1E, sheet_load_palette, DP, {
    SlotSheet s = { SHEET }; s.palette = RAM8(0x0093);
    sheet_load_palette(SLOT, &s, &W(0x0094)); })
TEST(0x81EFB8, sheet_load_big_tiles, DP, { sheet_load_big_tiles(SLOT, SHEET, &W(0x0096), &W(0x00C2)); })
TEST(0x81F031, sheet_load_small_tiles, DP, { sheet_load_small_tiles(SLOT, SHEET, &W(0x0096), &W(0x0094), &W(0x00C2)); })
TEST(0x81F09A, sheet_build_frames, "0080-00CF", {
    sheet_build_frames(SLOT, SHEET, W(0x0096), (SmallTileMap){ W(0x008A), W(0x008C), W(0x008E) }); })
/* These two take several frames: the NMI handler counts $0200 meanwhile */
TEST(0x81ED87, sheets_load, "0080-00CF,0200", { sheets_load(); })
TEST(0x81EC81, stage_objects_load, "0080-00CF,0200", { stage_objects_load(); })
