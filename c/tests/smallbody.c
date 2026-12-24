#include "test.h"
#include "../smallbody.h"
/* Ignored: direct page $80-$9F and $C0-$EF, where the original keeps its intermediate results. */
#define SCRATCH "0080-009F,00C0-00EF"
#define WORK RAM_AT(Body, BODY_WORK)
TEST(0x819324, small_body_move, SCRATCH, { r->a = small_body_move(WORK); r->check = CHECK_A; })
TEST(0x81930A, small_body_place, SCRATCH, { r->a = small_body_place(WORK); r->check = CHECK_A; })
TEST(0x8194FC, small_body_blocked, SCRATCH, { r->p = small_body_blocked(WORK) ? 0 : 2; r->check = CHECK_Z; })
TEST(0x819636, small_body_ground, SCRATCH, { r->a = small_body_ground(WORK); r->check = CHECK_A; })
TEST(0x8197CA, point_move, "0080-008B,0090-009F,00C0-00EF", { r->a = point_move(&WORK->x, &WORK->y, WORK->vx, WORK->vy); r->check = CHECK_A; })
