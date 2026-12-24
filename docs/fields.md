# Fields (stages): headers, packed maps, doors

C: `c/fields.c` (header access, unpacking, marker scan, door logic, on plain data). The code that uses the data is spread over other
areas: `$80AF87` loads a map and `$80B01D` reads its markers (docs/scene.md), `$8085C2` chooses the next field (docs/kernel.md),
`$81EC81` loads the graphics of its objects and movers (docs/metasprites.md), and `$828000-$82A7DB` runs its moving parts (docs/movers.md).

## Header
`$025B` is the current field's **id** (internal). `$81F218` holds 64 pointers into bank `$81`, one per id, to records of `$25` bytes.
49 ids have a record of their own; `11 13 15 17-1B 1D-23` all point to field 0's.

| off | size | meaning |
|---|---|---|
| 00 | 3 | packed map, 24-bit pointer |
| 03 | 1 | theme 0-6: tile set `$80AE80 + 8 * theme` (two 24-bit pointers, the second optional), backdrop `$80E45B + 4 * theme` |
| 04 | 1 | the number shown to the player (plain binary). Not the id |
| 05 | 1 | music |
| 06 | 6 | object class of slots 1-6 -> `$0482`. Slot 0 is always class 1, slot 7 class 2 (splash) |
| 0C | 4 x 2 | slots 1-4: weight and limit for random appearance -> `$04A8`, `$04B0`. One more may appear while noise + pressure `$04C0` < limit; it then adds weight to the pressure |
| 14 | 7 | mover class of slots 1-7 -> `$0662` |
| 1B | 2 | water level, pixels from the top of the map. 480 and more is below or at the very bottom of the picture |
| 1D | 2 | routine in bank `$80` run every frame: `$E602` nothing, `$E603` the level rises and falls |
| 1F | 2 | time limit, BCD minutes and seconds -> `$026E` |
| 21 | 4 | id of the field behind door 0-3; `$FF` = the game is finished |

`$809071`, `$809084`, `$809089` read it (the last for any field), `$80909D`/`$8090A2` return the shown number.

## Packed map
LZ with a 16-byte window (`$808F34`). A flag byte covers eight items, highest bit first. 0: a literal byte. 1: a byte `nd`, copy `n+1` bytes
from position `d` after the write position in the ring, i.e. distance `16-d`. `n = 0`: the count is the next byte; if that is 0,
the 16-bit **little-endian** word after it; if that is 0 too, the data ends. The ring starts zeroed.

Every field unpacks to exactly `$3108` bytes:

| size | to | content |
|---|---|---|
| `$1000` | `$7E4100` | 64 x 64 terrain ids, 8 pixels each: a field is 512 x 512 pixels |
| `$2000` | `$7E2000` | 64 x 64 BG1 tilemap words, tile numbers from 0; the loader adds `$3F2 - count` |
| `$108` | `$7E5400` | word: number of BG tiles the field needs; then a bitmap saying which tiles of the theme those are |

So only the used tiles of a theme go to VRAM, packed together at the end of the tile space.

## Terrain ids and markers
An id of 8 or more is `shape << 3 | mover slot` (docs/terrain.md, docs/movers.md). Ids below 8 are free space, and in the packed map
they carry the placements. `$80B01D` reads them once, left to right and top to bottom; except for movers the cell to the right is
the argument:

| cells | meaning | becomes |
|---|---|---|
| `1,0` | ladder | `1,3` |
| `1,n` | door `n-1`; its cell goes to `$04C2 + 2 * door` | `2,3` |
| `2,0` / `3,0` | the girl starts here, facing left / right (exactly one, or the game hangs) | `0,0` |
| `2,k` / `3,k` | an object of slot `k`, facing left / right. In slots 1-4 it adds its weight to the pressure `$04C0` | `3,3` |
| `3,7` | very common, in rows and columns: slot 7's class cannot be placed, so nothing happens. Purpose unknown | `3,3` |
| `4`-`7` | mover marker: calls the register method of slot 4-7's class (slots 1-3 can only be surfaces) | up to the class |

A cell's position in world units (1/64 pixel) is `x = column * 512`, `y = $4000 + row * 512` (`$828000`).

## Doors and the way through the game
Walking into a door stores its number in `$043B` (`$80A7EA` compares the cell with `$04C2..`). When the field is over, `$8085C2` reads
header byte `$21 + door`: `$FF` goes to the ending, anything else is the next field.

* **Boss fields** `08`, `3B`, `3C` have no door in the map and `3D` has only door 1. Mover class 40 creates door 0 when `$0202` bit 1 (boss
  beaten) is set. `3E` has a boss too, but its door is always there.
* **Out of time.** `$0252` starts at 1800 seconds (300 in the short game) and loses 20 with every life. When it is 0 at a door, and the shown
  number is at least 12 or the game is a short one, door 0 is followed from field to field (64 steps at most) and the game continues in
  the last field before the ending. Which one that is depends on the field the door leads to:

| last field | door leads to |
|---|---|
| `2F` (57) | `24 28 29 2D 32 39 3A 3E` |
| `30` (55) | `0C 2A 2E 3C 3F` |
| `26` (35) | `2C 38 3B` |
| `34` (28) | `00-0B 0D-10 12 14 16 1C 25 27 2B 31 33 35-37 3D`, but see below |

Shortest ways to the three endings that have a door leading to them (shown numbers): 0 1 2 10 11 8 14 15 40 **35**; 0 1 2 10 11 12 36 52 **55**;
0 1 2 10 11 12 36 45 50 51 56 **57**.

**Field `34` (shown as 28) is an ending field that no door leads to.** The only way in is running out of time.

## All fields
Doors: `n→next id (column,row of the cell)`. Start: column,row and facing. Objects: `slot:class`, `×n` = placed n times in the map (without it: only
by random appearance, or used by another class); class names in docs/critters.md. Water: `~` = moving. Shown numbers 9, 13, 19, 27, 32,
39, 44, 53 and 54 do not exist.

| id | FIELD | theme | music | time | start | doors: n→id (cell x,y) | objects slot:class×placed | movers slot:class | water |
|---|---|---|---|---|---|---|---|---|---|
| 00 | 0 | 0 | 4 | 5:00 | 4,55 R | 0→**01** (45,7) | 1:4×2 2:7 6:23×5 | 7:4 | 496 |
| 01 | 1 | 0 | 4 | 5:00 | 3,52 R | 0→**02** (60,8) | 1:4 2:5×1 3:9×1 4:11 | 5:6 6:5 7:4 | 496 |
| 02 | 2 | 0 | 4 | 5:00 | 5,55 R | 0→**03** (35,7); 1→**05** (19,7) | 1:4×3 2:3×1 3:7×2 5:47×1 6:22×4 |  | 488 |
| 03 | 3 | 4 | 7 | 4:00 | 3,55 R | 0→**04** (50,3) | 1:13×4 2:33×3 6:22 |  | 496~ |
| 04 | 4 | 4 | 7 | 4:00 | 4,56 R | 0→**27** (4,17) | 1:13×1 2:33×1 5:24×3 6:47×1 | 7:34 | 496~ |
| 05 | 10 | 0 | 4 | 4:00 | 5,59 R | 0→**09** (42,45) | 1:4×2 2:5×1 5:47×1 6:23×7 |  | 496 |
| 06 | 6 | 4 | 7 | 4:00 | 32,56 L | 0→**07** (39,32) | 1:33×2 | 1:41 2:34 6:45 7:44 | 496~ |
| 07 | 7 | 4 | 7 | 6:00 | 4,56 R | 0→**08** (6,19) | 2:19×1 3:21 4:20×3 | 6:45 7:44 | 496~ |
| 08 | 8 | 0 | 4 | 4:00 | 35,45 L | 0→**0A** (boss) | 1:48×1 2:49 3:54 6:47×1 | 7:40 | 488 |
| 09 | 11 | 0 | 4 | 5:00 | 59,56 L | 0→**08** (59,28); 1→**14** (57,5); 2→**0C** (28,22) | 1:4×2 2:5×1 | 6:32 7:33 | 488 |
| 0A | 14 | 4 | 7 | 4:00 | 2,50 R | 0→**0B** (39,4) | 1:13×3 2:8×1 3:10 6:24×5 |  | 488~ |
| 0B | 15 | 1 | 1 | 4:00 | 3,56 R | 0→**37** (46,18); 1→**3B** (10,20) | 1:4×2 2:5×1 | 7:15 | 496 |
| 0C | 12 | 1 | 1 | 5:00 | 18,23 R | 0→**3F** (3,27) | 1:5 2:3×1 | 1:41 6:14 7:15 | 496 |
| 0D | 17 | 1 | 1 | 5:00 | 56,55 L | 0→**0E** (12,5); 1→**1C** (59,4) | 1:4×2 2:3×1 3:15×1 6:23×4 | 1:41 | 496 |
| 0E | 20 | 4 | 7 | 5:00 | 60,16 L | 0→**0F** (48,6) | 1:13 2:33 3:8×1 4:17 | 6:24 | 488~ |
| 0F | 21 | 4 | 7 | 4:00 | 55,49 L | 0→**10** (59,6) | 1:13×2 2:33×1 3:17×4 6:22×5 | 1:41 5:44 6:17 | 488~ |
| 10 | 22 | 2 | 2 | 4:00 | 58,14 L | 0→**33** (50,6); 1→**16** (2,5) | 1:5×1 2:9×1 3:11 5:23×6 | 6:52 7:52 | 500 |
| 12 | 26 | 4 | 7 | 4:00 | 59,8 L | 1→**32** (3,10) | 1:13 2:28×3 3:31 6:22×5 |  | 488~ |
| 14 | 18 | 0 | 4 | 4:00 | 5,55 R | 0→**33** (4,9) | 1:4×2 2:5×1 3:7×2 6:47×1 | 1:41 5:7 6:5 7:4 | 488 |
| 16 | 38 | 0 | 4 | 4:00 | 57,55 L | 0→**36** (57,7) | 1:4 2:5×2 | 4:38 5:38 6:9 7:8 | 488 |
| 1C | 30 | 4 | 7 | 4:00 | 4,57 R | 0→**31** (33,28); 1→**3C** (2,6) | 1:13 6:47×1 | 1:41 6:47 7:46 | 496~ |
| 24 | 45 | 4 | 7 | 5:00 | 43,52 L | 0→**2D** (59,16) | 1:13 2:33 | 6:25 | 488~ |
| 25 | 24 | 2 | 2 | 5:00 | 27,40 L | 0→**3D** (4,11); 1→**2B** (47,11) | 1:4 2:5×1 | 1:42 4:11 5:48 6:16 | 500 |
| 26 | 35 | 2 | 2 | 5:00 | 58,60 L | 0→**END** (4,13) | 1:5×1 | 1:42 6:16 | 500 |
| 27 | 5 | 0 | 4 | 4:00 | 57,56 L | 0→**06** (13,45) | 1:4×1 2:5×1 3:9×1 4:11 6:22×5 |  | 496 |
| 28 | 48 | 5 | 8 | 5:00 | 59,55 L | 0→**3E** (59,12) | 1:13×3 2:19×1 3:21 4:33 5:22×4 6:47×1 |  | 488~ |
| 29 | 47 | 5 | 8 | 5:00 | 3,55 R | 0→**28** (2,35) | 1:13 2:18×2 | 2:41 6:59 7:58 | 488~ |
| 2A | 52 | 6 | 6 | 5:00 | 60,46 L | 0→**30** (9,7) | 1:13×2 3:19×2 4:21 6:47×1 | 2:41 6:56 7:56 | 488~ |
| 2B | 42 | 2 | 2 | 6:00 | 59,56 L | 0→**12** (2,23); 1→**2E** (58,5) | 1:5×2 6:47×3 | 1:42 | 500 |
| 2C | 34 | 6 | 6 | 5:00 | 4,48 R | 0→**26** (52,5) | 2:16×2 3:17 6:47×1 | 2:41 | 488~ |
| 2D | 50 | 6 | 6 | 5:00 | 61,53 L | 0→**3A** (1,7) | 1:13×3 2:6 6:47×1 | 2:41 6:56 7:57 | 488~ |
| 2E | 43 | 0 | 4 | 5:00 | 45,57 L | 1→**3C** (15,3) | 1:4×2 2:9×1 3:11 | 6:4 7:5 | 480 |
| 2F | 57 | 4 | 7 | 5:00 | 3,55 R | 0→**END** (4,8) | 1:13 2:16×4 3:17×3 6:24×5 |  | 496~ |
| 30 | 55 | 6 | 6 | 5:00 | 58,54 L | 0→**END** (13,39) | 1:33×2 2:28×2 3:31 6:22×6 |  | 488~ |
| 31 | 33 | 2 | 2 | 5:00 | 56,60 L | 0→**35** (9,8) | 1:4×1 2:5×2 | 1:42 | 500 |
| 32 | 31 | 2 | 2 | 8:00 | 57,58 L | 0→**39** (53,37) | 1:5 2:9×1 3:11 6:47×1 | 1:41 4:12 5:12 6:12 | 500 |
| 33 | 23 | 2 | 2 | 5:00 | 5,57 R | 0→**25** (60,3) | 1:4×1 2:15×1 | 1:42 | 500 |
| 34 | 28 | 2 | 2 | 4:00 | 59,12 L | 0→**END** (7,6) | 2:5×1 3:9×1 4:11 5:23×4 | 1:42 2:41 3:43 6:51 7:50 | 500 |
| 35 | 37 | 2 | 2 | 4:00 | 5,57 R | 0→**16** (2,26) | 1:4 2:15×2 4:23×5 | 5:12 6:48 7:49 | 500 |
| 36 | 41 | 1 | 1 | 5:00 | 57,57 L | 0→**2B** (2,17) | 1:4 2:5 | 2:41 4:15 5:14 | 496 |
| 37 | 16 | 1 | 1 | 5:00 | 58,12 L | 0→**0D** (16,11) | 1:7 2:5×2 6:47×1 | 2:41 4:15 5:14 6:54 7:55 | 496 |
| 38 | 29 | 1 | 1 | 5:00 | 54,58 L | 0→**2C** (2,12) | 1:15×2 5:23×5 | 6:55 | 496 |
| 39 | 46 | 5 | 8 | 5:00 | 8,55 R | 0→**29** (2,6) | 1:6 2:16×1 3:17 6:47×1 | 4:53 5:53 6:53 | 488~ |
| 3A | 51 | 5 | 8 | 5:00 | 4,55 R | 0→**3E** (60,6) | 1:13×2 2:16×1 3:17×3 6:22×4 | 6:16 | 488~ |
| 3B | 40 | 2 | 2 | 4:00 | 34,49 L | 0→**26** (boss) | 1:48×1 2:49 3:54 | 7:40 | 500 |
| 3C | 49 | 0 | 4 | 6:00 | 3,52 R | 0→**2A** (boss) | 1:59×1 2:60 | 4:40 5:4 6:5 | 496 |
| 3D | 25 | 4 | 7 | 4:00 | 5,55 R | 0→**12** (boss); 1→**38** (60,7) | 1:57×1 2:58 | 6:40 | 496~ |
| 3E | 56 | 5 | 8 | 6:00 | 31,42 R | 0→**2F** (60,42) | 1:55×1 2:56 3:61 | 1:41 | 488~ |
| 3F | 36 | 6 | 6 | 8:00 | 5,56 R | 0→**2A** (31,27); 1→**24** (31,10) | 1:51×4 2:53 3:50×1 4:52 |  | 488~ |

## Checked how
`c/tests/fields.c` unpacks fields and compares with the game's own `$7E2000`/`$7E4100`; the header reader and `cell_to_position` have tests too.
A Python version of the unpacker was run over all 49 fields: each gives exactly `$3108` bytes and exactly one start.
The table and the routes come from that version, not from playing: no run has walked them. `field_scan_layout`, `field_after_door`
and `field_final_from` have no function test (the original does these inside routines that also wait for frames or place objects).
