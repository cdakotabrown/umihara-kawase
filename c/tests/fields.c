#include "test.h"
#include "../fields.h"
TEST(0x828000, cell_to_position, "", { cell_to_position(r->y, &RAM16(0x80), &RAM16(0x82)); })
/* 1D mapping: the routine must return the header byte pair X of the current field */
TEST(0x809084, field_header, "", {
    const u8 *h = (const u8 *)field_header(RAM8(0x025B)); r->a = h[r->x] | h[r->x + 1] << 8; r->check = CHECK_A; })
/* The loader ($80AF87) takes longer than a frame, so its result is checked at the next routine that runs after it,
 * $8090AF (player set-up; it only touches low RAM, hence the ignored range): unpack the field ourselves and store
 * it over the game's. Left alone: marker cells (id < 8), which $80B03A and the movers have already consumed. */
TEST(0x8090AF, field_unpack, "0000-1FFF", {
    if (RAM16(r->s + 1) != 0x873A) return;       /* called by the tutorial scene ($82CB0E), which builds its own map */
    static u8 out[FIELD_UNPACKED_SIZE + 0x1000];
    const FieldHeader *h = field_header(RAM8(0x025B));
    field_unpack(h->map[0] | h->map[1] << 8 | h->map[2] << 16, out);
    for (int c = 0; c < 0x1000; c++) if (out[c] >= 8) wram[0x4100 + c] = out[c];
    u16 tile_base = 0x03F2 - *(u16 *)(out + 0x3000);
    for (int i = 0; i < 0x1000; i++) RAM16(0x2000 + i * 2) = ((u16 *)(out + 0x1000))[i] + tile_base; })
