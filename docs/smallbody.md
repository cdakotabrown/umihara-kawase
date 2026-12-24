# Small bodies ($819302-$819A87)

C: `c/smallbody.c`. The girl and most enemies use the 14 x 28 pixel box of `body_move` (docs/terrain.md). This file has the
two smaller shapes. All work on a body at `$A0` (`Body` in `c/terrain.h`) and return the same `MOVE_` bits.

| address | C | what |
|---|---|---|
| `$819324` | `small_body_move` | move a 12 x 12 box by its velocity |
| `$81930A` | `small_body_place` | the same, and store slope and slot of the ground in the flags |
| `$8194FC` | `small_body_blocked` | is the box in something where it is (Z = free) |
| `$81950E` | `overlap` | which pixel rows of the 2-3 tile rows it touches are solid, looking at every second column |
| `$819636` | `small_body_ground` | highest slot and all slope bits under its bottom row |
| `$8197CA` | `point_move` | move a single point (eggs, minnows, ink, frogs) |
| `$81972B`, `$819748` | `body_drift`, `body_move_as_point` in `c/objects.c` | movers for objects: through everything / as a point. On the hook both move the *hook's tip* as the point, so the hook never enters the terrain |

**The box**: after the move it is pushed out up or down, whichever is shorter. If that takes more than twice the sideways
speed (steeper than 63 degrees) it was a wall: the box goes back to the tile boundary and tries again. If that
is further back than it came from, it is crushed. **The point** goes above or below the solid thing if that is nearer than its
sideways speed, else to the wall's side.

Tables: `$819908` solid rows per column of each terrain shape, `$8199C8` solid columns per row, `$81970B` slope bits per shape,
`$819626`/`$81962E` and `$8196FA`/`$819702` partial masks, `$8190E2`/`$8191E2` lowest / highest set bit (docs/terrain.md).

Quirk: beyond the left and right edges of the field everything is solid, but the pixel row is computed from the high byte of
the *column* there (8-bit load after the mode switch), so the box is pushed by the wrong amount.
