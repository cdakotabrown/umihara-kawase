# Status text, water, backdrop, pause, title: `$80E3A9-$80F035`

C: `c/hud.c`. The rest of the bank up to the vectors (`$80F036-$80FFA0`) is fill bytes.

## BG3 text

`HudTilesLoad` copies 24 glyphs (P A U E ... 0-9 : ... H I S C) from the font at `$9BC203` to tiles `$88-$9F`; digits are
`$90-$99`. Text rows are drawn into images at `$0300-$0327`, which the NMI (or the VRAM queue, for lives) uploads.

BG3's tilemap is not where it is seen: HDMA gives it a different scroll and switches it on only on certain scanlines.

| scanlines | content |
|---|---|
| `$40-$4F` | SC, score, clock; lives |
| `$70-$77` | PAUSE |
| `$90-$97` | HI, high score |
| 8 lines above the water | waves |

HDMA channels: 5 = backdrop scroll (`$80E568`), 6 = layers on (`$0B80`), 7 = BG3 scroll (`$0B98`). `$80E573-$80E5A2` holds
older versions of these tables that nothing uses.

- **Score**: 3 BCD bytes, `ScoreAdd` stops at 999999 and updates the high score at once. Points in a demo are 0.
- **Lives**: BCD; 1-4 as icons, more as icon and number. Quirk: a life more at 99 gives 0.
- **Clock** (`$026E`, minutes and seconds in BCD, from the field's header): each second also counts down `TimeLeft`, the
  time for the whole game. The colon blinks, at 30 seconds the colour changes, there is a warning at 31 and 21 and a tick
  during the last 11 seconds. Below 0:00 the girl loses a life. `StageFlags` bit 10 stops it.

## Backdrop

A 256x224 picture in 16 greys, 896 tiles, one of 6 by the field's theme. Its tilemap uses 16x16 cells and holds the upper half of the
picture on the left and the lower half on the right; HDMA jumps over at scanline 112. That saves half a tilemap.

## Water

`WaterLevel` is in pixels from the field's top. `WaterUpdate` runs the routine named at +`$1D` of the field's header:

| | |
|---|---|
| `$E602` still | |
| `$E603` tide | level = rest level + 16 pixels * sine, 128 frames per swing; the waves drift 1 pixel per frame |
| `$E5F1` current | drifts 1 pixel every 4 frames. In no field's header |

`WaterY` / `WaterYBefore` are the level in body units; objects compare against them for splashes. `WaterSpeedX` would push the
girl on surfaces with flag `$04`, which do not exist (`docs/terrain.md`).

**The transparency** is only flicker (the game never turns colour math on): from the surface down a scanline
interrupt sets the brightness to 8 on even frames and 10 on odd ones, and the waves are only shown on even frames.

Wave pictures: per theme a pointer, number of pictures and speed at `$80E6E6` (4 pictures at 12.8 frames, or 6 at 8 frames); one
picture (4 tiles) is queued for upload whenever it changes.

## Pause

`PauseCheck`, on a new Start press: half volume, "PAUSE", then `PauseFrame` until Start is released and pressed again. Not while going
through a door (`$0224` is not 12). Select while paused opens the "save replay" menu, or in a replay the replay menu. In
a demo, Start ends it.

## Title screen

`TitleScreen`: 25 seconds, extended to at least 5 by any cursor movement. Start / Replay / Stereo-Monaural (`$1A00` bit 14). Returns the
choice, or -1 for the demo.

**Secret**: press Select exactly 100 times (it also moves the cursor), leave the cursor on START and press Start. "(5 MIN.)"
appears behind START at the 100th press and goes again at the 101st. The result has bit 15 set, which starts the short game
(`GAME_SHORT` in `c/kernel.h`): 5 minutes in total.

Leftovers: `TitleDraw` sets BG4's scroll, which mode 1 does not have, and probably draws nothing with its 4 bits per pixel copy of
the font. It also writes `$4000` to VRAM data instead of the address register, which goes unnoticed because the address is `$4000` already.

## How it was checked

`python3 tools/functest.py hud --deps kernel,critters,playermove,terrain`. In addition an offline 65816
interpreter ran the ROM routines on random states, and the C agreed on RAM and on the exact sequence of register writes. Routines
that wait for frames (`TitleScreen`, `PauseFrame`, `PauseCheck` with an actual pause, `BackdropLoad`) can only be compared that way: there
the frame wait and the calls into other areas were replaced by stand-ins on both sides, with random pads and the order of calls compared.
Those runs include every result of `TitleScreen` except a short game with the replay choice: timeout, start, replays, and 100 x Select.
Pad scripts that kept the title alive past the interpreter's instruction limit were skipped.
