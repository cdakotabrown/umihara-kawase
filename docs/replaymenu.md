# The replay menu ($82AA9A-$82C154)

C: `c/replaymenu.c` (windows, text, lists, first page). Recordings and battery RAM ($82C155 and up, also used from here): docs/replay.md.
All code runs with DBR = `$82`, D = 0, M/X = 16 bit unless it says `sep`.

## Entering and leaving
| entry | first page | called when |
|---|---|---|
| `$82AB1E` | `$82AD77`: EXIT, REPLAY, SAVE, RENAME, DELETE | REPLAY on the title screen |
| `$82AB25` | `$82AD5B`: EXIT, SAVE, RENAME, DELETE | pausing in the game |
| `$82AB17` | `$82AD8A`: stop or go on | pausing a replay |

The common part (`$82AB2A`) hides 19 sprites, darkens all palettes but the second row by half, loads the font to BG3 (`$82AC..`), and
calls the page through `($96)`. If the battery RAM does not check out (`$82C1E5`), a message is all there is. Afterwards the tiles, HDMA and
palettes are put back. The answer is `$7E560C`: 0 = nothing, bit 15 = play the recording at `$0262/$0264` (the rest is its field and flags), `$FFFF` = stop.

`$82AA9A` is not part of the menu: it picks the recording for attract mode (docs/replay.md).

## Screens and frames
A menu screen is 16 x 8 tiles, edited in `$7E5400` and uploaded whole every frame (`$82ADDF`, to VRAM `$0308 + 32 * row`). `$7E5500` is the next screen;
as it follows directly, text with offsets from `$100` goes there. Transitions uncover it:

| routine | what |
|---|---|
| `$82AD8F` | one frame: upload, wait, repeat the d-pad (first after 30 frames, then every 3) |
| `$82ADD3` | newly pressed keys, `~$0276 & $0240` |
| `$82AE4F` | box: A = offset, X = columns << 8 or rows, Y = attribute. Tiles `$88-$8F` |
| `$82AEF6` | clear the next screen |
| `$82AF07` / `$82B03E` | box grows from its middle / shrinks to its middle, one tile per side and frame |
| `$82B113` / `$82B167` | next screen slides in from below / appears from the top while the old one is pushed down |

## Text (`$82B1A2`: Y = string, X = offset; attribute in `$80`)
| code | meaning |
|---|---|
| `00-7F` | character: tile `c`, or `c + $30` from `$60` on. `01` skips a position |
| `80-87` | number in `$E0 + 2 * (c & 7)`, 4 places (`$82B275`) |
| `88-8F` | the same, 2 places, left-justified (`$82B2C0`) |
| `90-97` | string *at* `$E0 + 2 * (c & 7)` (file names) |
| `98-9F` | string the word there *points* to |
| `A0-FC` | bits 0-1 palette (4-7), bit 2 mirrored |
| `FD` | next row, first column |
| `FE xx` | go to position `xx` (tiles) |
| `FF` | end, or back from a nested string |

## Messages and lists
**Message** (`$82B303` with keys `$A080`, `$82B30B` with `$A081`, `$82B2FB` with `$B001`): Y = offset, size, attribute (words), then the text. Shows the box with a blinking cursor
until one of the keys is pressed, redraws the page through `($90)`, closes the box, returns the key.

**List** (`$82B3F8`; `$82B3EA` for the usual 5 rows at `$42`): `$D0` cursor, `$D2` first row shown, `$D4` count, `$D8` offset, `$DA` rows, `$DC` non-zero = no "more"
marks. `($92)`/`($94)` = routine that turns index A into a string Y. Returns the index in Y, or -1 for B/Select. The pages keep cursor and top
as one word in `$7E5600-$7E5604`.

## Pages and commands
| address | what |
|---|---|
| `$82B53D` / `$82B5A7` | first page: draw / run. `$7E560A` = number of lines, bit 15 with REPLAY. Commands: `$82B5E4[1-4]` = replay, save, rename, delete; `$82B5DE[1-3]` = save, rename, delete |
| `$82B675` / `$82B704` / `$82B71E` | recent attempts from the ring at `$7EB000`: draw / show / choose. Line 0 goes back; a line is field, bytes and an icon by theme and result |
| `$82B730` / `$82B7D2` / `$82B7EC` | the same for saved files; line 1 switches between showing sizes and field numbers |
| `$82B84A` / `$82B8E4` / `$82B8F3` | name entry: a grid of 14 x 8 characters (kana, ABC) scrolling in 5 rows, name of 8 characters at `$7E5700` |
| `$82BA76` | REPLAY: pick a recent or a saved recording, set `$0262/$0264`, answer in `$7E560C` |
| `$82BB1D` | SAVE: pick a recent one, name it, write it; if it does not fit it can be cut short |
| `$82BC35` | RENAME |
| `$82BD12` | DELETE, after a question |
| `$82BD90-$82C154` | strings |

## Tests
`tools/check_movers.py menu` runs every ported routine against the ROM's own code with random keys and compares memory at every frame (the four
commands are stubs on both sides). `python3 tools/functest.py replaymenu --deps kernel --scenario replay --frames 2500 --gap 13` tests those that do not wait for
frames on captured play; `text_number4` has no captured data, because no run had a recording to list.

The four commands, the pages for recordings and names and the common entry `$82AB2A` are compared by `tools/check_menu.py`, frame by frame with
random keys. Which routine is compared by what: docs/coverage.md.
