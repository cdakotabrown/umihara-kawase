#include "test.h"
#include "../objects.h"
/* Ignored: direct page $80-$8F, $94-$9F and $C0-$EF: intermediate results of the original. */
#define SCRATCH "0080-008F,0094-009F,00C0-00EF"
#define WORK RAM_AT(Body, BODY_WORK)
#define SELF object_at(object_current)
#define GIVE_A(v) do { r->a = (v); r->check = CHECK_A; } while (0)
#define FAILED(v) do { r->p = (v) ? 1 : 0; r->check = CHECK_C; } while (0)      /* carry */

TEST(0x819A88, object_pool_clear, "", { object_pool_clear(); })
/* these two also $92 (object_new): schools of fish use it as a pointer */
TEST(0x819AA0, object_pool_update, "0080-008F,0092-009F,00C0-00EF", { object_pool_update(); })
TEST(0x819AC3, object_update, "0080-008F,0092-009F,00C0-00EF", { object_update(SELF); })
TEST(0x819BF7, object_remove, SCRATCH, { object_remove(SELF); })
TEST(0x819C22, object_release_slot, "", { object_release_slot(r->a); })
TEST(0x81A0A7, object_to_puff, "", { object_to_puff(SELF, WORK); })
TEST(0x819D45, object_dizzy_sound, "", { object_dizzy_sound(object_at(r->x)); })
TEST(0x819C9E, object_reel_in, SCRATCH, { object_reel_in(SELF, WORK); })
TEST(0x819DAA, object_pulled, SCRATCH, { object_pulled(SELF, WORK); })
TEST(0x819C70, object_dizzy, SCRATCH, { object_dizzy(SELF, WORK); })
TEST(0x819F12, object_friction, SCRATCH, { object_friction(WORK); })
TEST(0x819F90, object_gravity, "", { object_gravity(WORK); })
TEST(0x819FA6, object_wall_gravity, "", { object_wall_gravity(WORK); })
TEST(0x819FCD, object_drift, "", { object_drift(WORK); })
TEST(0x819FDE, object_fall, SCRATCH, { r->y = object_fall(SELF, WORK); r->check = CHECK_Y; })
TEST(0x819FF3, object_step, SCRATCH, { r->y = object_step(SELF, WORK); r->check = CHECK_Y; })
TEST(0x81A018, object_stop_at, "", { object_stop_at(WORK, r->y); })
TEST(0x81972B, body_drift, SCRATCH, { GIVE_A(body_drift(SELF, WORK)); })
TEST(0x819748, body_move_as_point, SCRATCH, { GIVE_A(body_move_as_point(SELF, WORK)); })
TEST(0x81A033, puff_update, SCRATCH, { puff_update(SELF, WORK); })
TEST(0x81A0D0, splash_update, "", { splash_update(SELF, WORK); })
TEST(0x81CB6D, spawn_reset, "", { spawn_reset(); })
TEST(0x81CBD0, spawn_update, SCRATCH, { spawn_update(); })
TEST(0x81CD23, spawn_find_place, SCRATCH, { u16 x; u16 y; FAILED(!spawn_find_place(&x, &y)); })
TEST(0x81CC76, object_create, SCRATCH, { FAILED(!object_create(r->a, RAM16(0x0082))); })
TEST(0x81CC8A, object_create_child, SCRATCH, { FAILED(!object_create_child(r->a, WORK)); })
TEST(0x81CEFD, object_place_common, SCRATCH, { object_place_common(RAM16(0x0080) & 1, RAM16(0x0082), RAM16(0x0084)); })
