# Terrain: `$818800-$819301`, `$80DF17-$80E31F`

C: `c/terrain.c` (the line tracer: `line_clear` in `c/line.c`). How maps are packed and what the markers' neighbours
mean: `c/fields.h`. What the numbered surfaces do each frame: `c/movers.c`.

## The map: `TerrainMap`, `$7E4000`

64 tiles per row, 8x8 pixels, one byte each. The field (64x64 tiles, 512x512 pixels) starts at the **fifth** row,
`$7E4100`. Four rows above and four below continue the shapes of its first and last rows (`$80B15B`, tables
`$80B1AB`/`$80B1CB`), so nothing at the edges needs a special case. Sideways there is no border: bodies are kept inside by
`BodyMove`, point lookups wrap around.

Coordinates:
- pixels, y 0 = top of the field (`TerrainSolidAt`, `TerrainIdAt`, the fishing line);
- "body" units, 1/64 pixel, with `$4000` added to y (everything that moves).

## Terrain ids

`id = shape << 3 | low bits`

**Shape 0** is free space, and the low bits are a marker: 1 ladder, 2 door (each is two tiles wide; 3 fills the right half
and used-up markers). 4-7 are left over from the packed map.

**Any other shape** is solid somewhere, and the low bits are the *slot*: 0 = plain ground, 1-7 = one of the field's seven
mover slots.

| shape | id | solid part |
|---|---|---|
| 1-7 | `$08-$38` | floor: the bottom n rows |
| 8 | `$40` | everything |
| 9-15 | `$48-$78` | ceiling: the top 16-n rows |
| 16, 17 | `$80 $88` | floor rising to the right, lower and upper half |
| 18, 19 | `$90 $98` | floor falling to the right, upper and lower half |
| 20, 21 | `$A0 $A8` | ceiling coming down to the right, edge in the upper, then lower half |
| 22, 23 | `$B0 $B8` | ceiling going up to the right, lower, then upper half |
| 24-31 | | not valid: the tables end at 24, and no field uses them |

All slopes are 1 pixel per 2 across, so a slope is two tiles long per tile of height. In the 64 packed maps nearly all solid
cells are full blocks and slopes; partial heights are mostly written by movers (lifts, planks) as they move pixel by pixel.

The masks are stored twice, 8 bytes per shape: `ShapeColumns` `$819908` (bit 0 = top) and right behind it `ShapeRows`
`$8199C8` (bit 7 = left).

## Slots: what makes a surface special

There is no "ice tile". An id only names a slot, and the mover class the field's header puts in that slot fills these
tables. Per slot:

| address | |
|---|---|
| `$0440` | pixels moved down this frame |
| `$0450` | sideways speed, 1/64 pixel per frame: conveyors carry the girl with it |
| `$0460` | the same as whole pixels this frame |
| `$0470` | flags |

Flags: `$80` deadly to stand on (spikes), `$40` slippery (acceleration 4 instead of 16, friction 1 instead of 8, slopes pull
downhill), `$20` hooks do not stick, `$08` no pulling downhill, `$04` slippery only below the water surface, where the water's
current is added too.

Found by running every class's start routine in an emulator (values after start):

| class | surface |
|---|---|
| 1-4, 5, 6 | conveyors: +32, -32, +64 (half a pixel or one pixel per frame) |
| 7 | conveyor with spikes: +32, `$80` |
| 41 | spikes, `$80` (also class 57) |
| 42 | ice, `$60`: slippery **and** hook-proof. Fields 37, 38, 43, 49, 51, 52 |
| 43 | `$A0`: spikes that refuse the hook. Field 52 |

`$04` and `$08` are set by no class: together with `WaterCurrent`, which no field names, they look like a dropped idea of
rivers. Ladders are markers, not surfaces.

If the feet touch several slots, the **highest number wins**. Plain ground is 0, so one pixel of spikes under a sole is
enough, unless a higher slot is under the other foot.

## A body

`$A0-$AB` in direct page hold a working copy of the first 12 bytes of the girl (`$0400`) or an object:

| | |
|---|---|
| `$A0` | flags. Bits 6-10 are ours: bit 6 on a slope falling to the right, bit 7 rising to the right, 8-10 slot underfoot |
| `$A2` | foot gap: how far (1/64 pixel) the picture sinks below the box |
| `$A4 $A6` | x, y of the centre |
| `$A8 $AA` | velocity, 1/64 pixel per frame |

The box is **14 pixels wide and 28 high**. While standing, its lowest row overlaps the ground by one pixel.

### `BodyMove` (`$818B82`)

Applies the velocity once (no sub-steps; callers limit it to 6 pixels per frame) and settles the box:

1. **Sides**: the left edge is clamped to 0-498 (result bits `$2000`/`$1000`).
2. **Head**: if the top row, or either upper corner one tile further down, is solid, move down below it (`$4000`).
3. **Feet**: search down from the third tile row of the box for the first solid row in its 14 columns. If that is inside
   the box, lift it so that one row overlaps (`$8000`). Fail if the head now hits something.
4. How far 2 and 3 may move it: 2 pixels down, under 3 pixels up, plus half of the sideways movement. That half is exactly a slope's
   share, so **slopes are never treated specially: they are small steps**, and any step up to 2 pixels is walked over.
5. If it cannot fit, **push it sideways**: to the tile boundary left or right of it, provided that is at most about 2 pixels
   beyond where it came from. Both possible: against the velocity. Then start again from step 2 with the original y.
   This is all there is to walls.
6. Neither side: **crushed** (bit 0), position unchanged. The girl dies.

The result also has the slot (bits 8-10) and the slope (bits 6-7). A slope counts only if the other half of the box does not
stand on something level or opposite. Velocity is never changed; callers look at the bits.

**Foot gap**: on a slope one corner of the box carries it, and the middle hangs up to 3 pixels above the ground. `BodyMove` measures
that and lowers y by it, so the girl is drawn on the slope and not floating. In the air it is 1 pixel. The next `BodyMove`
subtracts it again. With a gap under 2 pixels the slope bits are dropped.

### Others

| routine | |
|---|---|
| `BodyPlace` `$818B6C` | `BodyMove`, then the slope and slot bits go to `$A0`. For placing something new |
| `BodyBlocked` `$8189C0` | box test only. Before letting go of a ladder or grabbing a ledge |
| `TerrainRowsAcross` `$81906F` | for a row of tiles: which of its 8 pixel rows are solid somewhere in the box's width |
| `TerrainSolidAt` `$818858` | one pixel. Returns the id too (X), which is how callers find the slot |
| `TerrainSolidAtKeepXY` `$818800` | the same, X and Y preserved |
| `TerrainIdAt` `$8188A6` | id only |
| `TerrainProbeSub` `$8188CF` | one pixel in body units |
| `TerrainRowSolid` `$818924` | 14 pixels in a row, body units. Only used by a door/death animation path we never triggered |

## The line tracer, `$80DDE9-$80E283`

Bresenham from one point to another, returning the first solid pixel in `$C0/$C2` with carry set. The fishing line is
nothing but this test plus a list of corners (`docs/line.md`). It keeps the current tile's eight column masks at `$F8-$FF`, so that the
direct page index *is* the pixel column (`bit $00,x`), and has separate loops for right/left x down/up x flat/steep, two for
horizontal and two for vertical. The vertical ones test whole tiles with one mask each.

`LineLoadTile` (`$80E29E`) and `LineLoadColumn` (`$80E300`) fetch those masks. The tile number is `row * 64 + column` with a signed row;
rows outside the field use the copied edges.

## Quirks kept in the C

- `BodyMove`, pushed down by a ceiling: a 16-bit table read adds 1/64 pixel for most masks.
- `BodyFeetSpans` (`$818DB5`) ends in `$1F` instead of `$F8`: with the box starting on a tile's last column, its three
  leftmost pixels on the third tile are ignored when deciding slot and slope, and three pixels outside the box count.
- `BodyBlocked` above the field's top reads `$7F4000` instead of the rows above the map.
- `LineRowMasksUp` has `$37 $73` for `$3F $7F`: a line going straight up from row 5 or 6 of a tile overlooks one or two
  rows of that tile.
- `TerrainSolidAt` looks at pixel row -1 for everything above the field.

## How it was checked

`tools/functest.py terrain`: every routine except `TerrainRowSolid` against captures from the running game. The captures contain few slopes
and no ice, so in addition an offline 65816 interpreter (itself checked against the captures) ran the ROM routines on
thousands of random maps, slopes, positions and speeds. The C agreed on every returned value and body field, `TerrainRowSolid` and all branches of `BodyMove` included.
