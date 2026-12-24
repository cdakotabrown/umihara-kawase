# Movers: lifts, conveyors, pillars, bridges and special ground ($828000-$82A7DB)

C: `c/movers.c`. Tests: `c/tests/movers.c` (captured play), `tools/check_movers.py` (the ROM's own code on invented situations).

## The idea
A terrain id is `shape << 3 | slot`. Slot 0 is plain ground; slots 1-7 are the seven **movers** of a field, named by class in its header.
Moving ground is made by rewriting terrain ids whenever a platform crosses a pixel: shapes exist for a cell filled to every height
from 1 to 8 pixels, so a platform is a partial row, solid rows, and a partial row. The collision code knows nothing of movers. It reports the slot
it hit, and whoever stands there adds that slot's movement:

| address | per slot | meaning |
|---|---|---|
| `$0440` | word | pixels the surface moved down this frame |
| `$0450` | word | conveyor speed, 1/64 pixel per frame |
| `$0460` | word | the same in whole pixels this frame (`$8280F3`), for the hook and objects; stays 0 on slippery ground |
| `$0470` | byte | `$80` deadly to stand on, `$40` slippery, `$20` the hook does not hold, `$08` no sliding on slopes, `$04` slippery only under water, `$01` cuts the line |
| `$0478` | byte | fraction for `$0460` |

Bridges and waves have parts that rise while others sink. They use **two** slots: their own for sinking and the next for rising parts, and
hang the game if the next one is taken (`$828584`).

## Classes and methods
`$82A75B` maps a class number (0-63) to a descriptor, stored in `$0670 + 2 * slot`:

| off | routine | called from | when |
|---|---|---|---|
| 00 | update | `$8280C5`, X = `$90` = state, `$92` = 2 * slot | every frame before the girl moves |
| 02 | init | `$828037`, `$90` = slot, `$92` = 2 * slot, `$94` = state | before the map is unpacked |
| 04 | place | `$828097`, same | after the markers were read |
| 06 | register | `$828593`, X = descriptor, Y = cell | once per marker of its slot |
| 08 | draw | `$828132`, like update | every frame |
| 0A | sprite sheet (24 bits), 0D palette, 0E first picture | | |

All run with D = 0, DBR = `$82`, M/X = 16 bit and return with `rts`. `$82A7DB` is the empty method.

| class | what | used in field ids |
|---|---|---|
| 0-4, 13, 18-23, 26, 27, 37, 60-63 | conveyor to the right, half a pixel per frame; also rotates colours 113-116, which draws the belt | 4: many |
| 5, 6 | conveyor left; right at double speed | `01 14 2E 3C`; `01` |
| 7 | conveyor with spikes | `14` |
| 8/9, 54/55, 58/59, 48/49, 44/45, 38/39 | **loop lift** up/down: platforms 4 cells wide in an endless chain, half a pixel per frame (58/59: 5/8), 96, 128, 160, 128, 128, 384 pixels apart | `16`, `37 38`, `29`, `25 35`, `06 07 0F`, `16` (39: none) |
| 46/47, 50/51 | the same, deadly | `1C`, `34` |
| 32, 33, 52, 53, 56 | **counterweight lift**: rises by itself, sinks under a load | `09`, `10`, `39`, `2A 2D` |
| 57 | the same, deadly | `2D` |
| 10 | the same, stays where it is | none |
| 11 | a hanging block 7 cells high that sinks by itself and can be pulled up | `25` |
| 12 | **shutter**: rises when the girl has stood beside it for 16 frames, falls 16 frames after she left | `32 35` |
| 14, 15 | **pillar** from the ceiling / from the floor, 1 pixel per frame, rests 16 frames at both ends | `0C 36 37`, `0B 0C 36 37` |
| 16, 17 | **wave**: a row of blocks of which half exist at any time; they rise out of the ground and sink back in a travelling wave. 17 hangs upside down | `25 26 3A`, `0F` |
| 24 | **hanging bridge** | `0E` |
| 25 | the same, breaks | `24` |
| 28, 29 | floor that falls as a whole 30 frames after it was touched | none |
| 30, 31 | the same, block by block | none |
| 34 | slippery under water, no sliding | `04 06` |
| 35 + 36 | columns that grow along a path (35 reads the path, 36 in the next slot moves the columns) | none |
| 40 | the **door of a boss field**: appears when the boss is beaten (`$0202` bit 1) | `08 3B 3C 3D` |
| 41 / 42 / 43 | spikes / ice without hold for the hook / both deadly and without hold | many / `25 26 2B 31 33 34` / `34` |

29 and 31 show the floor as map tiles until it is touched, 28 and 30 as sprites all the time.

## State, `$0700 + $20 * (slot - 1)`
A mover can stand in up to six places at once, all in step.

* **Lifts, pillars, doors**: `+0` speed (1/256 pixel per frame), `+2` distance between platforms, or shaft height * 8, `+4` fraction, `+5` frames
  to wait, `+6` position in pixels, `+8` six pairs of cell and height (64 per row). Shutter: `+4` is the 16-frame timer and the second word of a pair
  says which side opens it (1 right, 2 left).
* **Waves**: `+0` speed, `+2` phase step per block, `+4` wavelength, `+6` address of nine 2-tile pictures, `+8` six pairs of block count and offset of a
  row record in `$7E5800` (`cell, step, phase`, then the tiles to upload). `$06FE` = bytes used, `$800` at most.
* **Bridges and falling floors**: `+8` six addresses of records in the pool `$0680-$06FC` (`$06FC` = bytes used, at most `$7C`):
  `cell, planks (byte), side of break (byte), contact`, then per 16-pixel plank `y (1/8 pixel), speed`.
  A broken bridge replaces those by `x, y, vx + picture << 12, vy`, which is why breakable ones reserve twice the memory.

All limits hang the game when exceeded (`bcs *`): these are checks for the field designers.

## Markers
The mover's place in the map is a cell with the id 4-7 (its slot):
* Lift, pillar, shutter, door: a **column** as high as the shaft. The shafts of one mover must be equally high, except for loop lifts.
* A second marker directly right of the column: where the first platform starts (loop lifts); that the shaft opens from this side
  (shutters; left works too); a delay of 8 frames per row and the opposite direction (pillars).
* Wave, bridge, floor: a **row**. An odd length makes a wave run to the right. The tilemap under a wave holds its artwork: the background block, then
  eight stages of a block rising. The game copies them to `$0680` and paints the row over with background.
* Conveyors, spikes and ice need no marker: their terrain ids already have the slot number.

## How they move
**Counterweight lifts** (`$828B72`). Each frame the speed changes by
* `8 + half her vertical speed` when the girl stands on it or climbs onto it;
* the pull of the line on every node hooked into or bent around it: `sin(direction) * tension`, tension = stretch - 4 pixels, limited to 32 (`$82821F`);
* the pull of the line on the girl standing on it (`$828309`);
* 2 towards the resting speed (-1/4, 0 or +3/8 pixel per frame).
It is limited to half a pixel per frame. If the girl is squashed afterwards (`$828B3B` runs her through the terrain code with speed 0) the
lift goes back and stops.

**Bridges** (`$829391`). Planks are masses between their two neighbours: `v += left + right - 2y`, damped every other frame, at most 2 pixels of difference between
neighbours. The girl adds `$20` to the plank under her, a hook its pull, an object `$20 - descriptor[$0E]`. When she jumps off, the plank gets her
speed and swings. Class 25 tears when she lands with more than 2 pixels per frame or pulls with more than `$24`: 20 frames later
(`$829725`) the planks become two chains hanging from the banks (`$8297D9`), each plank kept 16 pixels from its neighbour. A flying hook can catch
them; then `$060C` = `$8000 | address of the plank`.

## Quirks and bugs of the original (kept in the C)
* `$82924E` wants to take the slot number out of a wave's cells in frames without movement, but reads the cell from low RAM instead of `$7E5800`.
  The blocks keep their drift, and some other row of the map is stripped instead.
* `$828B3B` should do nothing if the lift did not move, but compares its position with the girl's flags.
* The shutter erases itself at its *new* position (`$828E0E` stores it before calling the eraser), leaving a sliver of terrain in the row it came from.
* It also starts a frame late if its sound was accepted: A's high byte is then `$80`, and the timer comparison is 16 bits wide.
* Until a bridge first moves, only the left cell of each plank has its slot number.
* Loose planks take 8 bytes each, but the pool gave the bridge 4 per plank (`$82837D`): a second bridge behind it would be overwritten. The only
  field with a breakable bridge (`24`) has one.
* When she jumps off a bridge in the frame in which the hook pulls it with more than `$24`, the plank's number still has the flag `$1000`
  (`$8293B0`), and her speed is written `$1000` bytes behind the bridge's record instead of into the plank.
* The hook on a broken bridge's last plank does not pull it (`$8297D9` compares with a number one too high).

## Dead code
`$828EF0-$828F5A` (pillars drawn with map tiles; needs a height other than `$FFFF`), `$828C76`, `$82A4B5`.

## Tests
`python3 tools/functest.py movers --deps kernel,terrain,fields,metasprites` (without `metasprites` the test file uses a stand-in
for the sprite routine). The captures for `$8280C5` and the others were made with `$25B` forced to chosen
fields, so that every class a field uses is covered: `--recapture` replaces them by ordinary play, which sees fewer.
`tools/check_movers.py` runs all ported classes, used or not, through their whole life with the girl, the line and objects in random places.

**Classes 35 and 36** (`$829E62-$82A381`, `c/pathmovers.c`) are used by no field and probably were never finished: 35 follows markers up to a
branching path of up to eight sources and starts a column at each corner every 48 frames; 36 lets up to eight columns grow by 1 pixel per
frame, up or down, until they meet something or are 8 rows long. It uploads tiles from `$7E5800`, where 35 keeps its path. They could be
compared on invented maps only (`tools/check_movers.py 35`; some of those maps hang the original, which checks for mistakes in them).

What every routine has been compared with: docs/coverage.md.
