/* Scratch: the original keeps temporaries at $0080-$009F (direct page) */
#include "test.h"
#include "../replay.h"
#define SCRATCH "0080-009F"
#define FLAG_C(v) (r->p = (v) ? 1 : 0, r->check = CHECK_C)
__attribute__((weak)) u16 random2_next(void) { return 0; }       /* only attract_pick uses it, see tools/check_replay.py */
TEST(0x82C3BD, ring_reset, "", { ring_reset(); })
TEST(0x82C4A1, ring_drop_oldest, SCRATCH, { FLAG_C(ring_drop_oldest()); })
TEST(0x82C4D9, ring_start_take, SCRATCH, { ring_start_take(r->x); })
TEST(0x82C43E, take_begin, SCRATCH, { take_begin(); })
TEST(0x82C5BC, take_begin_recording, SCRATCH, { take_begin_recording(); })
TEST(0x82C51F, take_cleared, SCRATCH, { take_cleared(); })
TEST(0x82C53D, take_missed, SCRATCH, { take_missed(); })
TEST(0x82C57A, take_mark_new_game, SCRATCH, { take_mark_new_game(); })
TEST(0x82C334, take_count, SCRATCH, { take_count(); })
TEST(0x82C7D1, field_title_hide, SCRATCH, { field_title_hide(); })
TEST(0x82C7E3, field_title_show, SCRATCH, { field_title_show(); })
TEST(0x82C768, camera_target, SCRATCH, { u16 x; u16 y; camera_target(&x, &y); r->a = y; r->check = CHECK_A; })
TEST(0x82C9E5, camera_pan_step, SCRATCH, { camera_pan_step(); })
TEST(0x82CA7E, camera_to_scroll, SCRATCH, { camera_to_scroll(); })
TEST(0x82CD66, demo_pad, SCRATCH, { demo_pad(); })
