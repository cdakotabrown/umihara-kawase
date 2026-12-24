#include "test.h"
#include "../critters.h"
#include "../kernel.h"
/* needs --deps terrain,smallbody,playermove,kernel (and objects for a splash) */

/* $80-$AF are the task's scratch variables; the C versions keep theirs in locals. $1A04-$1A07: the sound request depends
 * on an APU port the test cannot see. */
#define DP "0080-00AF"
#define SFX DP ",1A04-1A07"
#define CLASS_TEST(addr, fn) TEST(addr, fn, SFX, { fn(RAM_AT(Critter, RAM16(0x0090))); })

TEST(0x81DA2E, critters_update, SFX, { critters_update(); })
TEST(0x81D998, critters_reset, "", { critters_reset(); })
TEST(0x81D9AD, critter_new, DP, {
    Critter *c = critter_new(r->y, RAM16(0x0080)); r->x = (u8 *)c - wram; r->p = !c; r->check = CHECK_C | (c ? CHECK_X : 0); })
TEST(0x81D9DF, critter_new_from, DP, {
    Critter *c = critter_new_from(r->y, RAM16(0x0090)); r->x = (u8 *)c - wram; r->p = !c; r->check = CHECK_C | (c ? CHECK_X : 0); })
TEST(0x81D9C6, critter_slot_free, "", { r->p = !critter_slot_free(); r->check = CHECK_C; })
#define PLACE(addr, fn) TEST(addr, fn, DP, { fn(RAM16(0x0080) & 1, RAM16(0x0082), RAM16(0x0084)); })
PLACE(0x81D169, minnow_place)
PLACE(0x81D179, butterfly_place)
CLASS_TEST(0x81DA83, egg_spinning_update)
CLASS_TEST(0x81DA6D, egg_update)
CLASS_TEST(0x81DBD3, minnow_update)
CLASS_TEST(0x81DD6D, butterfly_update)
CLASS_TEST(0x81E2EB, stone_update)
CLASS_TEST(0x81E311, fireball_update)
CLASS_TEST(0x81E6A3, electric_ball_update)
TEST(0x81D397, splash_cooldown_reset, "", { splash_cooldown_reset(); })
TEST(0x81D39D, splash_cooldown_tick, "", { splash_cooldown_tick(); })
TEST(0x81D1EF, splash_init, "", { splash_init(RAM16(0x0092), RAM16(0x00A4)); r->p = 0; r->check = CHECK_C; })
TEST(0x81D270, noise_reset, "", { noise_reset(); })
TEST(0x81D298, noise_step, "", { noise_step(); })
TEST(0x81D2C3, slow_noise, "", { r->a = slow_noise(r->a); r->check = CHECK_A; })
TEST(0x81D361, random2_next, "", { r->a = random2_next(); r->check = CHECK_A; })
TEST(0x81D209, girl_distance, DP, { r->a = girl_distance(RAM16(0x00A4), RAM16(0x00A6)); r->check = CHECK_A; })
TEST(0x81D246, girl_distance_rough, DP, { r->a = girl_distance_rough(RAM16(0x00A4), RAM16(0x00A6)); r->check = CHECK_A; })
/* the spawn itself needs c/objects.c */
TEST(0x81D3A8, splash_check, SFX, { splash_check(RAM16(0x0090), RAM16(0x00A4), RAM16(0x00A6)); })
