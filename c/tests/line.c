/* $80-$FF of direct page is scratch for these routines (the original keeps its temporaries there), so it is excluded
 * everywhere; results that callers read from it are compared by the bodies. */
#include "test.h"
#include "../line.h"
#define SCRATCH "0080-00FF"
#define DP(a) RAMS16(a)

TEST(0x80C829, line_init, SCRATCH, { line_init(); })
/* one whole frame of the line; entered by a jump, so it returns to the caller of $80BEA2 */
TEST(0x80C21A, line_state, SCRATCH, { line_state(); })
/* $86 = bearing of the eye while the hook comes back (bit 15: none); otherwise a leftover without meaning */
TEST(0x80C84B, line_update, SCRATCH, { line_update(DP(0x86)); })
TEST(0x80C667, scale_to_length, SCRATCH, { r->a = scale_to_length(r->a, RAM16(0x051A), RAM16(0x8E)); r->check = CHECK_A; })
TEST(0x80DDE9, line_clear, SCRATCH, {
    Point hit;
    bool clear = line_clear((Point){ DP(0x88), DP(0x8A) }, (Point){ DP(0x8C), DP(0x8E) }, &hit);
    r->p = !clear; r->check = CHECK_C;
})
TEST(0x80C76A, loose_hook_update, SCRATCH, { LoosePose p; loose_hook_update(&p); })
TEST(0x80C6FE, loose_hook_tear, SCRATCH, { loose_hook_tear(); })
TEST(0x80C6DD, loose_hook_fling, SCRATCH, { loose_hook_fling(); })
