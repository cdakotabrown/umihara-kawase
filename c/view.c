/* See view.h. */
#include "view.h"
#ifdef UMIHARA_PROGRAM
#include "kernel.h"

View view;

void view_begin(void) { view.drawn.pieces = 0; }

void view_piece(s16 x, s16 y, u16 attr, bool big, int before, bool in_front) {
    if (view.drawn.pieces >= VIEW_PIECES || x < -VIEW_REACH - 16 || x >= 256 + VIEW_REACH) return;
    view.drawn.piece[view.drawn.pieces++] = (ViewPiece){ x, attr, y, big, before, in_front };
}

void view_slot(int n, s16 x, u16 y) {
    bool visible = y < 0xE0 || y >= 0xFFE0;
    x = ((x + 512) & 1023) - 512;                     /* the girl's pixel position has 10 bits: left of the field it wraps */
    view.drawn.slot[n] = (ViewSlot){ x, y, *(u16 *)&oam_shadow[n], visible };
}
#endif
