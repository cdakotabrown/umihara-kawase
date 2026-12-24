/* Collision for small things: a 12x12 pixel box, and single points. See docs/smallbody.md.
 * (The 14x28 box the girl and most enemies use is body_move in c/terrain.c.) */
#ifndef SMALLBODY_H
#define SMALLBODY_H
#include "terrain.h"

/* All return MoveResult bits (terrain.h) */
u16  small_body_move(Body *b);                          /* func_819324 */
u16  small_body_place(Body *b);                         /* func_81930A: the same, and stores slope and slot in b->flags */
bool small_body_blocked(const Body *b);                 /* func_8194FC */
u16  small_body_ground(const Body *b);                  /* func_819636: slope and slot bits of the ground it stands on */
u16  point_move(u16 *x, u16 *y, s16 dx, s16 dy);        /* loc_8197CA */
#endif
