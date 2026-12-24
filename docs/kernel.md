# Kernel, `$808000-$809FFF` part 1 (`$808000-$8090AE`)

Boot, tasks, vblank uploads, input and its recorder, sound requests, maths, data helpers, and the flow of the whole
game. C: `c/kernel.c`. The rest of the range is the girl's movement: `docs/playermove.md`.

## Frames and tasks

`FrameLoop` (`$8080E8`) runs once per video frame: wait for the NMI, wait for the pads, read them, send one sound
request, then resume each of four tasks in turn. A task runs until it calls `YieldFrame` (`$808178`).

| what | where |
|---|---|
| saved stack pointers | `$1F00-$1F07`; `$1F10` = slot of the running task, `$1F12` = the kernel's own stack |
| task stacks | 64 bytes apart, starting at `$1E38, $1E78, $1EB8, $1EF8` and growing down (task 0 has more room, down to the end of the sprites) |
| saved per task | P, D, DBR and the return address (6 bytes) + S. A, X, Y are lost |

**Only task 0 is used.** Tasks 1-3 start on `for (;;) YieldFrame();` and no code in the ROM writes their slots, so the
"tasks" amount to a main program that can wait for a frame from any depth.

### NMI (`$8081AC`)

`NmiFlags` (`$0201`) decides:
- bit 7, *frame ready*: upload everything below, set scroll, sprite priority, HDMA and full brightness. The stage loop sets
  it just before yielding and clears it right after, so a lagging frame is never shown half done.
- bit 6, *keep alive* (during play): without bit 7, still restore brightness and re-arm the water line IRQ.
- bit 4: also upload the score, high score and countdown texts (`$0300-$031F`).

Upload order: OAM (DMA 1), the VRAM queue, the girl's body, arm, hook tiles, the line's tiles, texts, palette.

| variable | source | VRAM (words) |
|---|---|---|
| `BodyTiles $0226` | `$8F:(8000 + v)`, 4 rows of 3 tiles; `$7FFF` = `$7E6000` (the squashed girl) | `$0010 $0110 $0210 $0310` |
| `ArmTiles $0228` | `$99:(D049 + v)`, 2 rows of 2 | `$0400 $0500` |
| `HookTiles $022A` | `$9B:(D9AF + v)`, 2 rows of 2 | `$0420 $0520` |
| `HookTiles2 $022C` | `$9B:(D9AF + v)`, 1 tile | `$0100` |
| `LineTilesEnd $0220/$0222` | `$7E1000`, the line drawn in software, 16 bytes (planes 0-1) per tile | `$0040...`, `$0240...` |

Bit 15 of a tile variable means "already uploaded": drawing code writes the offset without it.

VRAM queue at `$0280`: 7-byte entries `size.w, VRAM word address.w, source.w, bank.b`, ended by size 0, at most 16;
further requests are dropped silently. `VramQueueAdd`: A = source, X = VRAM, Y = size, bank pushed by the caller.

### Water line IRQ (`$808433`)
Fires at the scanline of the water surface and lowers the brightness to `$0BC0` (8 on even frames, 10 on odd ones),
so everything below is dimmed. `$80E65C` sets the line each frame; 262 = never.

## Game flow (`MainTask`, `$8084DF`, task 0)

```
logo -> title -+- "start" ------> NewGame(field 0)
               +- "replays" ----> ReplayMenu -> watch one / start a game at that field / back
               +- 25 s idle ----> PlayDemo (attract) -> title
NewGame: 10 lives, 30 minutes
  field: tutorial (fields listed at $82CD95) -> attempt -> PlayStage
         died:    life - 1, clock - 20 s, same field again; at 0 lives -> game over
         door n:  next field = header byte $21 + n; $FF -> ending
```

- **Lives** `$025A` are BCD and start at `$10`; the game ends when a miss happens at 0, so there are 11 attempts.
- **The clock** `$0252` counts the whole game in seconds (`$80E990`), not counting pauses, deaths or door animations,
  minus 20 per miss. It never ends the game by itself. When it is 0 and the girl leaves a field whose *number* (after
  the door is taken) is 12 or more, `$8085EF` follows first doors to the end and she lands directly in **the last
  field of that route** (28 on the route of first doors; the four fields that lead to the ending are 28, 35, 55 and 57).
  This is the game's half-hour limit.
- **Short game**: pressing Select 100 times on the title (`$80EF54`) starts a game with a 5 minute clock and no "field
  12 or more" condition.
- **Field ids are not field numbers.** `$025B` is an internal id; the number shown is header byte 4.
- `GameFlags` bit 0 means the 1-up of the current field was already taken. It survives a miss, is cleared on entering
  a new field, and is stored in recordings so that playback matches.
- The two endless loops at `$808744/$808749` are leftover assertions: object and map tiles overlapping in VRAM.

`PlayStage` (`$8086FC`) loads the field and runs this each frame, in this order: yield; water line; pause;
input (recorder); platforms; **girl**; camera; enemies (spawn); hookable objects; small creatures; line; then drawing: girl,
objects, creatures, platforms; line drawing; countdown; water; noises. It ends when `StageFlags` bit 15 is set, by
death, a door, the end of a recording, or Start during a demo.

In the C the loops of these screens are functions of their own (`stage_run`, `title_run`, `pause_run`, `ending_run`) and `task_resume()` can enter the flow at
them; the original has no such thing. It is how saved states get their stack back: `docs/state.md`.

## Input

`read_pads`: **X counts as B (jump) and Y as A (cast)**; bit 0 = pad connected. `$0240/$0242` held, `$0244/$0246` new presses,
`$024C/$024E` the real pads even in playback. Every attempt is recorded, frame by frame, in the ring at `$7EB000`
(2 KiB); `docs/replay.md` has the format and what is done with it. Here: `InputStep` packs up/down/left/right, B, A and L into
a byte and extends the current run, evicting old attempts when the ring is full; if the current attempt alone fills it,
recording stops. In playback the same variables hold a 24-bit pointer.

When playback runs out, the live pad shows through for that one frame.

Two things in the C are not the original's: `PAD_REEL`, a mark on the pad that recordings keep in bit 5 ([ENHANCED.md](ENHANCED.md)), and `play_alone`, which plays one field again
and again for the stage editor ([editor.md](editor.md)).

## Sound requests

`SoundEffect` (`$808968`) keeps one request per frame in `$1A06`; the frame loop sends it. Priorities are at
`$8089A9` (one byte per effect), the driver's effect numbers at `$8089C9`. A request loses against a more important one that is
pending or still sounding (`$2143` bit 0). `$1A` = silence with top priority, used when a field ends; `$1B` = silence, only if
the last effect was the dizzy sound (8). `MusicStartSong` (`$808907`) blocks while the old song fades (`$2143` bit 2).
Commands and driver: `docs/sound.md`.

## Maths

- Angles: 1024 per turn, 0 = right, 256 = down. `AngleOf(X = dx, Y = dy)`: one division, 257-byte arctangent table at `$808E05`.
  Both sides must be below 256.
- `VectorLength(X, Y)`: longer side + longer side * table[short/long] / 256, table at `$808C7C` (129 bytes).
- `Sine`: `$818000`, 1024 words, 512 = 1.0. `SineCosine` returns Y = sine, X = cosine.

## Data helpers

- `StageWord(X)` (`$809084`) = word at offset X of the current field's 37-byte header (`$81:[$81F218 + 2 * id]`). Layout: `c/fields.h`.
  From here: `$00` map pointer, `$03` theme, `$04` number, `$05` song, `$21-$24` next field per door. `$1D` is the *address
  of a routine* in bank `$80` for the water's motion (`$80E5D8` jumps there).
- `Unpack` (`$808F34`): LZ with a 16-byte window; format in the comment in `c/kernel.c`. Output is redirected by a callback at `[$83]`
  whenever `$86` bytes are done: a map stream fills `$7E4100` (4096 terrain ids), `$7E2000` (4096 map words) and
  `$7E5400` (264 bytes).
- `CallNearBank80` (`$808A04`): lets other banks call bank `$80` routines that end in `rts`. Y = routine - 1. To find such calls,
  search for `ldy #` with the address minus one.
- Unused: `$8089FB` (is the music fading?), `$808ACF` (direct copy to VRAM).

## Sprites

`SpritesBegin/End`: sprites 0-23 belong to the line and the girl. The rest are allocated from both ends, `$027C` up from 24 and `$027E`
down from 127; the unused middle is hidden. `SpritesEnd` starts the PPU's priority order at `$027E`, so sprites
allocated from the top cover all others, the most recent one foremost.

## Verification

`tools/functest.py kernel --deps replay`, all of WRAM compared. `recording_close`, `stage_word_of`, `sine`, `stage_number_of` are not (or rarely)
reached by the captures. They, the recorder with full rings, the maths and the sound priorities were also compared with
`tools/check_playermove.py` (it covers both files) with the original on random states: 200-300 cases each, all equal. `Unpack` was checked on all 64
field ids (output exactly fills the three buffers) and against live WRAM: the map words of fields 0 and 39 match.

Written but **not testable** by a function test, because they yield or only talk to hardware: `boot`, `frame_loop`,
`main_task`, `play_game`, `play_stage`, `play_ending`, `play_demo`, `replay_menu`, `video_reset`, `nmi_handler`, `water_line_irq`, `read_pads`,
`ppu_init`, `screen_*`, `oam_upload`, `palette_upload`, `music_start_song`, `music_silence`.
