# The game's assets: ordinary files, and mods

The player gives the program their own ROM once. It writes the game's pictures, stages, sounds and texts as ordinary files into `assets/`, and from
then on reads those at every start. Nothing has to be packed: change a file, and it counts at the next start, or at once with menu, Extras, Mods, "Read the files again".
The C keeps reading from `rom[]` at the original's addresses; only the parts that are data are filled, and the rest stays 0.
Everything in `assets/` comes from the player's ROM: it is not for git and not for passing on.

## Mods
A mod is a folder in `mods/` with only the files that it changes, under the same names as in `assets/`:

    mods/Night garden/themes/theme0.json
    mods/Night garden/stages/02.tmj

It is laid over `assets/`, which stays as it is. A new folder is on at once; menu, Extras, Mods turns mods on and off. `umihara.mods` keeps the list, one line each,
`+` on and `-` off; a mod further down wins over those above it. A mod with a mistake is switched off, and the program says which file is wrong and why.
What the stage editor saves is a mod, too: `mods/My stages` ([editor.md](editor.md)).

The game has room for 14 more stages: `stages/XX.tmj` with a number that `assets/stages/` does not have (`stage_spare` in `pc/assets.c`). A door of another stage has to lead there.

A mod that contains the game's pictures or sounds, changed or not, contains its makers' work. Pass on only what you made yourself.

## The pak
Older versions kept everything in one file, `umihara.pak`. If there is one and no `assets/`, it is unpacked once and not needed after that. The tests and tools still use it:

    umihara --import ROM PAK          umihara_headless takes the same three
    umihara --export PAK FOLDER       the same files as in assets/
    umihara --build FOLDER PAK

| File | |
|---|---|
| `cfg/assets.txt` | the catalogue: address, size, kind, name, parameters. No contents. Written by `tools/find_assets.py` |
| `pc/assets_table.h` | the same for the program, with a checksum of what may not be edited. Written by the same tool, kept in the tree: a build needs no ROM |
| `pc/assets.c` | catalogue, checks, pak, import, load |
| `pc/assets_folder.c`, `assets_sound.c` | the folder: writing it, reading it with the mods over it (`assets_load_folder`), single stages (`pc/stage.h`) |
| `pc/ui_mods.c` | which mods there are and which are on; the first unpacking |
| `pc/assets_files.c` | PNG, WAV, JSON, zlib, SHA-1, files |
| `tools/check_assets.py`, `tools/assets_watch.c` | tests |

## Import
The ROM must have 1,048,576 bytes, or 512 more with a copier's header, and the SHA-1 `c4da5c1aaf998f0c7114adff0436246728a2139e`. Anything else is
refused with a sentence that says why. The pak is written under a temporary name and then renamed.

## The format of the pak
All numbers little-endian. Not compressed (919,321 bytes when unedited; most of it is packed by the game itself already).

| Offset | |
|---|---|
| 0 | `UMIPAK\r\n` |
| 8 | u32 version, 1 |
| 12 | u32 R, number of ranges |
| 16 | u32 A, number of far angles, 4784 |
| 20 | u32 D, size of the data |
| 24 | u32 0 |
| 28 | R times { u32 offset in the ROM, u32 size }, rising, never touching |
| | A times { u16 index, u8 angle }, rising |
| | 336 bytes: the other lists of "far bytes", in the order of `loose_list` |
| | D bytes: the contents of the ranges, one after the other |
| | SHA-1 of everything before |

A pak is checked completely before a byte of it is used: lengths, order, checksum, and then what the game relies on without checking (`image_check`):
maps, tile sets and sprites unpack to the right size, every stage has one start and stays within the limits for tiles, colours and sprite pieces, songs fit
into sound RAM, recordings end. Tables that steer the program must be the original's, by checksum. So a pak from a stranger cannot do more
than look strange. If a check fails, `rom[]` is left as it was.

## What is in it
| Kind | Entries | Bytes | |
|---|---|---|---|
| `gfx` | 22 | 268,352 | uncompressed tiles: girl, rod, hook, font, backdrops, title, logo, staff roll |
| `tileset` | 12 | 240,509 | the scenery's tiles and colours, packed; two parts for each of 6 sets |
| `map` | 49 | 188,031 | the stages, packed |
| `sheet` | 56 | 128,072 | creatures and movers: colours, tiles, frames made of pieces |
| `sound` | 1 | 61,675 | 10 songs, the effects, 28 samples |
| `table` | 134 | 8,262 | everything the C looks up |
| `record` | 106 | 2,112 | creatures and movers: size, weight, score, speeds |
| `field` | 49 | 1,813 | stage headers |
| `cells`, `menutext`, `staffroll` | 19 | 3,565 | texts and screens |
| `replay` | 3 | 550 | the recordings the title shows |
| `palette` | 9 | 288 | colours that belong to no sheet or tile set |
| `tutorial`, `fieldlist`, `themes`, `backdrops`, `waveinfo`, `replaylist` | 11 | 532 | lists of addresses, and the lessons |
| `far` | 6 | 5,120 | single bytes of the program that the game reads as data, see below |
| `blank` | 2 | 5,473 | the sound CPU's program: `c/sound.c` sends it, nothing runs it. **Not in the pak**: these read as 0 |

No range of the pak holds code of either CPU (`check_assets.py code` compares with `build/disasm.json`).

## Far bytes
The original reads some tables past their end, into its own program, and play depends on what it finds. Each byte that can be reached is kept, as
"index -> value", and nothing else.

**`maths/far_angles`** (4784). `$808D00` finds the angle of a vector in the table at `$808E05`, by `short side * 256 / long side`. It divides by the
low 8 bits of the long side only, so for a vector of 256 pixels or more the index is

    index = (u16)(short << 8 | short >> 8) / (long & 255)          65535 if long & 255 is 0

and can be anything. Enemies that aim from further away than that do it all the time, and so it steers them. How the set was made:
1. Which vectors there can be. Positions are 16-bit numbers in 1/64 pixel. The girl's pixel position is therefore 0 to 1023. A creature's, a thrown thing's
   and a mover's is taken from -256 to 767. So the sides are at most 1023 + 256 = 1279 and, with the 14 to 38 pixels that some callers add, 1293. The fishing line's pieces are
   much shorter. The set is made for **every** pair of sides up to 1344 (`FAR_LIMIT`), 51 pixels more.
2. All pairs `short <= long`, `long` = 256 to 1344, go through the formula above.
3. Left out are indices up to 256 (the real table), those that lead to RAM or the registers (`$81:0000-$7FFF`; not ROM), and those that fall
   into something that is in the catalogue anyway.

`find_assets.py` and `far_indices` in `pc/assets.c` both compute it; the import checks that they agree. If an index outside the set is ever asked for,
the program uses the correct angle of that vector (`arctangent` in `c/game.h`), and the test build stops.

**The five lists**, whose ranges follow from the width of the index:

| Name | Bytes | |
|---|---|---|
| `maths/far_secants` | 127 | lengths of vectors over 255 pixels: a table of 129 with an 8-bit index |
| `player/far_sprawl1`, `far_sprawl2` | 4, 77 | speed while dying, by pose: falling out of the map, she can have any pose. Every second byte |
| `line/far_shape_rows`, `terrain/far_shape_rows` | 64, 64 | terrain ids stop at `$BF`, but outside the map other memory is read as terrain, with ids up to `$FF` |

## The folder
Building needs only the folder. An export that is not edited builds the identical pak. Whatever does not fit is refused with the file's name and the reason.

| Files | Edit? | |
|---|---|---|
| `graphics/*.png` | yes | girl, rod, font, backdrops, title... |
| `themes/themeN.png`, `.json` | yes | the scenery's 2048 tiles; its 15 palettes |
| `sprites/NAME.png`, `.json` | yes | tiles; palettes and the frames, as pieces with place, tile, palette and mirroring |
| `sprites/NAME_frames.png` | no, to look at | the frames put together |
| `stages/XX.tmj` | yes | a map for the editor [Tiled](https://www.mapeditor.org) |
| `stages/XX.png`, `stages/tiles/` | no, to look at | the whole stage; what Tiled shows |
| `sound/sampleNN.wav`, `samples.json` | yes | the instruments; envelope and pitch |
| `sound/songNN.json`, `effects.json` | yes, as numbers | see below |
| `palettes.json`, `objects.json`, `texts.json`, `replays.json` | yes | see below |
| `fixed.json` | no | tables that belong to the program, the lessons, far bytes. Must be there, unchanged |

**Pictures.** Keep the size. Pixels keep their colour *number* if the PNG still has a palette with as many colours as before. A program that saves without
a palette works, too: then each 8x8 tile must keep to the colours of one of its palettes. Colour 0 of each 16 is transparent. New colours go into the `.json` files
(`"#rrggbb"`; the console has 32 steps of each), not into the picture. The first row of `waves1.png` must stay empty: a recording ends in it.

**Stages.** Layers `back` and `front` are the scenery (`front` hides the girl; one of the two for each cell), in 8x8 tiles; the tile set decides the colours. `terrain`
is what is solid; `stages/tiles/terrain.png` shows its shapes. Its numbers 1 to 7 are markers: 4-7 a mover; 1-3 begin a pair with the number to the right of them (doors, ladders, creatures, where
the girl starts). The layer `for reading only` tells what each marker means now, and is not read back. Properties: `theme`, `music` (1-10; 9 and 10 are silence), `time`, `water_level`,
`creature1-6` and `mover1-7` (numbers of classes, as in the comments of `cfg/assets.txt`), `weight`/`limit` (how often a creature comes), `door0-3` (a stage, or `END`), `palettes`.
Save as JSON with the tile layer format CSV and embedded tile sets. Limits: one start, each door once, 7 palettes for the girl and all creatures and
movers together (equal ones count once: the minnow and both butterflies have the girl's colours, so new colours for her belong into `palettes.json` **and** into
`sprites/minnow.json`, `butterfly_red.json` and `butterfly_blue.json`, or some stages have one too many), about 1000 different tiles with those of the creatures.

**Sound.** WAV, 8 or 16 bits, stereo is mixed down; the loop is the one of the `smpl` chunk; with a loop, its start and the length must be multiples of 16. An unedited sample
keeps the original's compressed bytes (chunk `brr `); a changed one is packed anew, with a small loss as on the console. All
samples of a song and of the effects share sound RAM. A song is the list `bytes`, with the driver's commands (`docs/sound.md`); `for_reading_only` shows them as events. There is no MIDI.

**Numbers.** `objects.json`: sizes, weights, scores, speeds; numbers written `"$1234"` are addresses in the program and must stay, except `score`. `texts.json`: tile numbers; the length of a text, and its codes, stay.
`replays.json`: buttons and frames; a recording that no longer fits its stage just goes wrong.

**Bigger than before.** What grows when packed moves to free space, and what points to it follows. If there is no room left, the build says so.

**Creatures and movers in other stages.** Every class works in any stage that has room for its tiles, also those that the game itself never uses (all were tried). But
each mover takes some of the game's memory: a hundred bridges or falling floors in one stage overrun it, and then odd things happen in the game.

**A side effect.** `slope_misread` in `c/line.c` repeats a bug of the original that reads picture data as numbers (near `$90:C260` and `$8C:A120`), so other art there can change a rare quirk of the line.

## Tests
`python3 tools/check_assets.py` does everything; its head says what the parts do, and how to run them side by side (`--build-only`, then `--no-build --part i/n`).
It runs the game with a test player (`tools/assets_watch.c`) in a build that sees **every** read of `rom[]`, also through pointers, and stops at one outside the catalogue.
A new table in the C therefore needs a line in `tools/find_assets.py`, or `static` and `runs` fail.
