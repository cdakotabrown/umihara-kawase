#include "test.h"
#include "../scene.h"
/* $80-$9F and $C0-$DF are direct page scratch of the drawing, camera and map code; the C keeps it in locals.
 * $A0-$AB (the body in motion) is always compared. */
#define SCRATCH "0080-009F,00C0-00DF"
TEST(0x80A37C, line_pull_player, SCRATCH, { line_pull_player(); })
TEST(0x80A4E1, player_draw, SCRATCH, { player_draw(); })
TEST(0x80A7EA, exit_begin, SCRATCH, { exit_begin(RAM16(0x84)); })
TEST(0x80A84B, exit_tick, SCRATCH, { exit_tick(); })
TEST(0x80A7B1, exit_clear_door, SCRATCH, { exit_clear_door(); })
TEST(0x80AA00, death_tick, SCRATCH, { death_tick(); })
TEST(0x80ACAE, squash_picture, SCRATCH, { squash_picture(r->a, r->y); })
/* loading takes about 130 frames, during which the NMI counts on in $0200: capture with --nmi 80FFFD --scenario attract */
TEST(0x80AF87, field_load, "0080-009F,00C0-00DF,0200", { field_load(); })
TEST(0x80B15B, map_extend_edges, SCRATCH, { map_extend_edges(); })
TEST(0x80B1EB, map_draw_screen, SCRATCH, { map_draw_screen(); })
TEST(0x80B25B, camera_update, SCRATCH, { camera_update(); })
TEST(0x80B5ED, line_draw_enable, "", { line_draw_enable(); })
TEST(0x80B604, line_draw, SCRATCH, { line_draw(); })
TEST(0x80B86E, line_raster, SCRATCH, { line_raster(RAM16(0x88), RAM16(0x8A), RAM16(0x8C), RAM16(0x8E), RAM8(0xCC), RAM8(0xD8)); })
TEST(0x80BE73, line_reset, "", { line_reset(); })
/* tracing the line also uses the rest of the page, $F8-$FF included: her pad copy, which is set anew every frame */
TEST(0x80BEA2, line_frame, "0080-009F,00C0-00FF", { line_frame(); })
TEST(0x80BFBB, line_check_cut, SCRATCH, { r->p = line_check_cut(); r->check = CHECK_C; })
