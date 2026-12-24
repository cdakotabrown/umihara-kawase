# Recordings, battery RAM and full-screen scenes: `$82C155-$82FFFF`

C: `c/replay.c`. Tools: `tools/replay_dump.py` prints recordings as button timelines, `tools/check_replay.py` compares the
C with the ROM. The recorder itself (`$808B34`, once per frame) is `input_step` in `c/kernel.c`; the menus that save, play
and delete are at `$82AB17-$82C154` (`$82C000-$82C154`: their dialog texts).

The game records every attempt at a field, always. The pause and title menus list the latest attempts, play them, and copy
them to battery RAM. Attract mode plays the same format from ROM.

## A recording

A `what` word, then runs of equal input.

| `what` | |
|---|---|
| low byte | field index (not the number on screen, which is byte 4 of the field's header) |
| `$1000` | the field's 1-up had already been taken when the attempt began, so it must not appear |
| `$2000` | unfinished or cut short: ends with an end mark |
| `$4000` | cleared through a door. With neither bit: missed |
| `$8000` | no recording: a new game began here (a dividing line in the menu) |

Run = `frames << 8 | buttons`, 1-255 frames; longer input takes several runs. Buttons, bit 7 down: **B, A, (X), L, up, down,
left, right**. The frame loop has already merged X into B and Y into A. R, Select and Start are not recorded; playback drops
bit 5 (X). The PC program uses this bit for Reel while steering ([ENHANCED.md](ENHANCED.md)).

- The first run is always `$00FF`, no frames: the recorder needs something the first real input differs from. Playback
  starts *on* it with one frame left, so it moves on at once.
- `$00FF` later is the end mark. In playback it ends the field (`$0202` bit 15). Only unfinished recordings need it: the
  others end by themselves, when the player gets through the door or loses.
- The three ROM recordings have no end mark either. Their last run has count 0, which playback takes as 65536 frames.

**Why it replays exactly**: a field's random numbers (`$023C`) are seeded with the field index when it starts (`$81D270`),
so the field, the 1-up flag and the buttons determine everything. Cosmetic choices use a second generator
(`$81D361`, `$023E`) to keep out of the way.

## The ring, `$7EB000`, 2 KiB

`$7EAFFC` = oldest take, `$7EAFFE` = current take, `$0262` = the run being recorded, negative if none. All offsets
into the ring, even, wrapping at `$800`. A take:

| offset | |
|---|---|
| 0 | the take before it, `$FFFF` = oldest |
| 2 | the take after it. While recording: `$8000` + current run. `$FFFF` = nothing here yet |
| 4 | `what`, then the runs |

There is always a current take at the end, empty between attempts. When the write position reaches the oldest take, that
one is dropped (`RingDropOldest`). If the current take is the only one left, recording stops, and at the end of the attempt
the whole ring is reset: an attempt with more than about 1000 changes of input is lost, and everything before it.

| routine | |
|---|---|
| `RingReset` `$82C3BD` | at boot |
| `TakeMarkNewGame` `$82C57A` | at a new game |
| `TakeBeginRecording` `$82C5BC` | start of an attempt (`TakeBegin` + first run) |
| `TakeCleared` / `TakeMissed` `$82C51F` / `$82C53D` | end of an attempt |
| `TakeCount`, `TakeFind` `$82C334`, `$82C366` | for the menu |

Left over, never called: `$82C155` checks that the ring's links make sense, and `$82C3D6` closes a take that was
interrupted. Boot recognises a reset with intact RAM (`$0208`) and then keeps the ring's memory, so recordings
were probably meant to survive the reset button; but both paths call `RingReset`.
Bug: `TakeCount` calls the far routine `RingReset` with a near call if it finds more than 511 takes. That would crash,
but takes that many cannot fit.

## Battery RAM, `$700000`, 2 KiB

| offset | |
|---|---|
| 0-6 | signature: 4 bytes and `V3.` (`$82C308`) |
| 7 | `0` = clean, `w` = being written |
| 8 | balance: makes all 1024 words add up to 0 |
| `$A` | first replay, 0 = none |
| `$C` | replays, packed |

A replay: `u16 next` (0 = last), `u16 size` including this head, `u8 name[8]` (menu character set, 7 bits), then `what` and the
runs. Only replays are stored: no scores, no progress.

- `SramOpen` `$82C1E5`, called before every use. If the state is "being written", the power went during a write: the
  contents are trusted and summed again. A wrong signature, sum or chain formats everything. If the sum is wrong even then,
  there is no battery RAM.
- `SramSave` `$82C5FE` appends. What does not fit is cut off and marked `$2000`, provided 24 bytes are free;
  otherwise it refuses. With a negative source it only answers whether it would fit.
- `SramDelete` `$82C6DB` moves the later replays down.
- Replays are counted from the newest (`SramFind` `$82C73E`).

`tools/replay_dump.py --srm file.srm` lists such a file.

## Attract mode

`AttractPick` `$82AA9A` chooses evenly among the three ROM recordings and *all saved replays*, so one's own runs turn up in
attract mode.

| | field index | shown as | length |
|---|---|---|---|
| `$8DFF4F` | 0 | FIELD 0 | 30 s |
| `$9C9BB6` | 3 | FIELD 3 | 60 s |
| `$95FFB0` | 39 | FIELD 5 | 14 s |

## Screens

**`FieldIntro` `$82C838`**: "FIELD n" blinks (16 frames on, 16 off) for 128 frames while the camera moves in a straight
line from where the map was loaded to the player, 6 pixels a frame. Start, A or B skip it. If the camera is
not there by then, the screen goes black and the rest is done at full speed.

**`TutorialShow` `$82CAA4`**: before field indices 0, 1, 2, 3, 4, 39 and 5 a scripted girl shows a technique on a
black screen with a few blocks. It is the real game on a made-up map. Table `$82CD95`; a script is
- spans of 16x16 blocks `{ u8 column, row, count }`, in 8-pixel tiles, until a word with bit 15,
- that word (the girl's state), her x and y in pixels, x and y of a fish or 0, minus the length in frames,
- runs as above, `{ u8 buttons, frames }`. Here bit 5 works.

**`EndingFade` `$82CF8C`, `StaffRoll...` `$82CFE0-$82D995`**: the staff roll moves half a pixel per frame and is made of
sprites. Lines (`$82D4CA`): `{ u16 pixels to the line above, text }`; text: glyph numbers, `$8000 | n` = move n pixels
(15 bits, signed), 0 = end. Glyphs from `$80` are 16x16 (`$958000`), others 8x8 (`$9B8CAA`); 0-2 are voicing marks placed on
the glyph before. 96 tile slots (`$1000`) act as a cache: each frame marks the slots in use and uploads only new glyphs. At
pixel `$D00` the music fades and the colours dim; at `$D78` the ending is over.

**`LogoScreen` `$82D9BD`**: the publisher's logo, 4 seconds. Its palette is stored inverted.

**`GameOverScreen` `$82DC3A`**: song 3, 9 seconds. Quirk: one tile upload runs past the end of bank `$86` and copies
126 bytes of low RAM.

After the game over palette (`$82E1EF`) come about 150 bytes nothing refers to, then filler to the end of the bank.

## Tests

`tools/functest.py replay --deps kernel` compares single calls in real play; many routines have only 1-4 samples.
`tools/check_replay.py` runs ROM code in a small 65816 interpreter (`tools/rom_exec.py`) next to the C on invented
situations, and compares WRAM, battery RAM and results: `ring`, `long_take`, `sram` (saving, deleting, damage, interrupted
writes, attract mode's choice and playback), `camera`, `demos` (all seven), `staff_roll`, `fade_and_game_over`. For the whole
screens (`screens`: intro, tutorial, game over, logo) everything they call is replaced by stubs, and the order of calls, all
register writes and WRAM are compared. Not checked: whether stubs get the right arguments. Battery RAM was
never tested in the emulator; the interpreter is our own, so it could share a misunderstanding with the C.
