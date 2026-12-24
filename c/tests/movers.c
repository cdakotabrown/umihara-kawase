#include "test.h"
#include "../movers.h"
#include "../metasprites.h"
/* Stand-ins for c/metasprites.c, used when it is not linked: pointers are offsets from $7E8000 */
static void put_piece(u16 piece, bool from_end, s16 x, s16 y) {
    const u16 *p = &RAM16(0x8000 + piece);
    u16 sx = x + p[0], sy = y + p[1];
    if (RAM16(0x027C) >= RAM16(0x027E) || (sy >= 0xE0 && sy < 0xFFE0) || (sx >= 0x100 && sx < 0xFFE0)) return;
    u16 at = from_end ? RAM16(0x027E) -= 4 : (RAM16(0x027C) += 4) - 4;
    RAM8(0x1BE0 + at) = sx; RAM8(0x1BE1 + at) = sy; RAM16(0x1BE2 + at) = p[2] | 0x2000;
    int shift = at / 4 % 4 * 2;
    RAM8(0x1DE0 + at / 16) = (RAM8(0x1DE0 + at / 16) & ~(3 << shift)) | ((sx >> 15) | (p[2] & 0x2000 ? 2 : 0)) << shift;
}
__attribute__((weak)) void draw_pieces(u16 pieces, u16 count, s16 x, s16 y) {
    for (int n = count & 0x7FFF; n; n--, pieces += 6) put_piece(pieces, count & 0x8000, x, y);
}
__attribute__((weak)) void draw_piece(u16 piece, u16 count, s16 x, s16 y) { put_piece(piece, count & 0x8000, x, y); }

/* $80-$9F and $C0-$DF are scratch of the movers and of the terrain and drawing code they call, $A0-$AB the body that
 * the squash test runs through the terrain code */
#define SCRATCH "0080-00AB,00C0-00DF"
TEST(0x8280C5, movers_update, SCRATCH, { movers_update(); })
TEST(0x828132, movers_draw, SCRATCH, { movers_draw(); })
TEST(0x828037, movers_init, SCRATCH, { movers_init(); })
TEST(0x828097, movers_place, SCRATCH, { movers_place(); })
/* called with X = descriptor, Y = map cell */
TEST(0x828593, movers_register, SCRATCH, {
    int slot = ((RAM8(0x4100 + r->y) - 1) & 7) + 1; movers_register(slot, r->y); })
TEST(0x8280F3, surface_shift_update, SCRATCH, { surface_shift_update(); })
TEST(0x8283FF, redraw_cells, SCRATCH, { redraw_cells(r->x, RAM16(0x82), RAM16(0x84), RAM16(0x86)); })
TEST(0x82821F, line_pull_on, SCRATCH, { r->a = line_pull_on(RAM16(0x92) / 2); r->check = CHECK_A; })
