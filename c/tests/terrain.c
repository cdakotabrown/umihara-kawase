#include "test.h"
#include "../terrain.h"

#define ZERO_IF(cond) (r->p = (cond) ? 2 : 0)
TEST(0x81D346, random_next, "", { r->a = random_next(); r->check = CHECK_A; })

/* X comes back as the id (with the next tile's in the high byte, not compared) and Y as the row in the tile */
TEST(0x818858, terrain_solid_at, "", {
    TerrainPoint t = terrain_probe(r->x, r->y);
    ZERO_IF(!terrain_solid_at(r->x, r->y)); r->y = t.row; r->check = CHECK_Z | CHECK_Y; })
TEST(0x818800, terrain_solid_at_keep_xy, "", { ZERO_IF(!terrain_solid_at(r->x, r->y)); r->check = CHECK_Z; })
TEST(0x8188A6, terrain_id_at, "", { r->a = terrain_id_at(r->x, r->y); r->check = CHECK_A; })
TEST(0x8188CF, terrain_probe_sub, "", {
    TerrainPoint t = terrain_probe_sub(r->x, r->y);
    ZERO_IF(!t.solid); r->x = t.id; r->y = t.row; r->check = CHECK_Z | CHECK_X | CHECK_Y; })
TEST(0x818924, terrain_row_solid, "0080-0081", {      /* $80: scratch */
    r->a = terrain_row_solid(r->x, r->y); r->check = CHECK_A; })
TEST(0x81906F, terrain_rows_across, "0082-0083", {    /* $82: scratch */
    r->a = terrain_rows_across(r->x, RAM16(r->d + 0x80)); ZERO_IF(!r->a); r->check = CHECK_A | CHECK_Z; })

/* scratch: $80-$95 working variables, $C0-$CF tile row, masks, result and velocity copies */
#define BODY_SCRATCH "0080-008B,0090-0093,00C0-00CF"          /* $8C-$8F: line_draw can find them */
#define WORK_BODY RAM_AT(Body, r->d + BODY_WORK)
TEST(0x8189C0, body_blocked, BODY_SCRATCH, {
    r->a = body_blocked(WORK_BODY) ? 0xFFFF : 0; ZERO_IF(!r->a); r->check = CHECK_A | CHECK_Z; })
TEST(0x818B82, body_move, BODY_SCRATCH, { r->a = body_move(WORK_BODY); r->check = CHECK_A; })
TEST(0x818B6C, body_place, BODY_SCRATCH, { r->a = body_place(WORK_BODY); r->check = CHECK_A; })

/* the two tile fetchers of the line tracer: the id at $80 and the masks at $F8, or one mask at $81 */
TEST(0x80E29E, line_tile_columns, "0081", {           /* $81: whatever was in A's high byte */
    u8 id = terrain_id_for_line(RAM16(0x82)); RAM8(0x80) = id;
    for (int i = 0; i < 8; i++) RAM8(0xF8 + i) = rom8(0x819908 + (id & 0xF8) + i); })
TEST(0x80E300, line_tile_column, "", {
    RAM8(0x81) = rom8(0x819908 + (terrain_id_for_line(RAM16(0x82)) & 0xF8) + RAM8(0x80)); })
