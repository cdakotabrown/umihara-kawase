# Sprite sheets and drawing ($81E72A-$81F217)

C: `c/metasprites.c`.

## Sheet format (ROM)
`palette bytes, 16x16 bytes, 8x8 bytes` (3 words), then those three parts, then the frame list:
`count`, then per frame `offset from the list's start, pieces` (2 words), then the pieces: `dx, dy, attr` (3 words).
attr is an OAM word whose bit 13 means "16x16". 16x16 tiles are stored as 4 consecutive tiles (top left, top right, bottom left,
bottom right) and numbered in steps of 4. In piece counts bit 15 = draw in front. Pictures face left.

## Slots
16 slots per stage: 0-7 objects, 8-15 movers (bank `$82`, table `$82A75B`, sheet pointer at descriptor + `$0A`).
Slot 0 is always class 1 (common effects: smoke, dizzy stars), slot 7 class 2 (splash), 1-6 come from stage header + 6;
mover slots 9-15 from header + `$14`.

| RAM | |
|---|---|
| `$0480-$048F`, `$0490-$049F` | object class numbers and their descriptors |
| `$0660-$066F`, `$0670-$067F` | the same for movers |
| `$7E5460` (32) | class number per slot, bit 15 = mover |
| `$7E5400`, `$7E5420`, `$7E5440` (32 each) | palette << 9, first 16x16 tile, first 8x8 tile |
| `$7E8000` (32) | frame table pointer per slot |
| `$7E8020-` | frame tables: per frame two `pieces, count` entries (as stored, mirrored), then the translated pieces. All pointers are offsets from `$7E8000` |

## Loading (`stage_objects_load`, `$81EC81`)
1. Clear OBJ palettes and VRAM `$0000-$05FF`, copy the girl's palette, set the water level (header + `$1B`).
2. Fill the class tables. `sheets_load` (`$81ED87`): for all slots colours + 16x16 tiles from VRAM `$0600`, then 8x8 tiles, then frames.
   - Colours: identical palettes are shared. The descriptor's palette byte picks rows of a multi-palette sheet (class 28 pink and 32 purple anemones).
   - 16x16 tiles go 8 to a double row; the 8x8 tiles fill the unfinished double row (upper half, then lower), then go on below.
   - Movers with the same sheet share tiles, and frames too if the palette is the same (compared as byte against word: descriptor byte
     `$0E` must be 0 as well). The sharing is looked up again in each of the three passes, so that the 8x8 tile number is right.
   - Object slots 1-7 get mirrored copies of all pieces; slot 0 and movers use one picture for both directions.
   - Too many colours or frame data past `$7EAFFD` hang the game (asserts).

## Drawing
`objects_draw` (`$81E72A`): the girl's dizzy stars, then the 12 objects. `critters_draw` (`$81E770`): the pool at `$0A00`.
- Object: `$18` = stun time: frame 0, circling stars at descriptor + `$12` (0 or positive = none, 1 = ignores stun), blinking during the last 64 frames.
  Else frame `$1D` + 1; `$1D` bit 7 = shown every other frame.
- Two OAM lists: `$027C` counts up, `$027E` down. The PPU's priority start is set to `$027E`, so the second list covers the first.
- Critters and stars use a one-piece version (`$81EAFE`): their frames must have exactly one piece.
- **Bug**: with OAM full, both routines leave by `rts` although called by `jsl`: the stack would be off by one and the game would crash.

## How it was checked
`c/tests/metasprites.c`: every line of `c/metasprites.c` ran and matched the game's WRAM, on samples chosen so that pieces are on
screen and with stages whose movers share sheets (16, 20, 22, 52). Stun and flicker were poked into objects. **What goes to VRAM is not
checked** (the harness ignores PPU registers): only the tile counters and pointers are. The OAM-full path was never reached.
