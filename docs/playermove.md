# The girl's movement, `$8090AF-$809FFF`

C: `c/playermove.c`, state: `Girl` in `c/playermove.h` (`$0400-$043F`). `$809F3F-$80A374` are pose tables for drawing (`docs/scene.md`).
The line's pull, dying and door animations are at `$80A37C-$80AFFF`, terrain collision at `$8189C0-$819000`.

Units: 1/64 pixel, y + `$4000`. Speeds per frame. Work happens on a copy of her first 12 bytes at `$A0`.

## `PlayerUpdate` (`$80972F`), once per frame

1. Leaving (`$043A`) or dying (`$043C`): their own routines, nothing else.
2. Pad copy at `$F8/$FA`; zero while knocked down.
3. On a ladder, on a ledge: their own step. Otherwise ladder/door check, gravity, walk or air steering, jump, then
   line pull, collision, and landing / falling / wall handling.
4. `PlayerFinish`: fell out of the map (y >= `$F800`), deadly ground, splash, store.

| | value (1/64 px per frame) |
|---|---|
| gravity 18, fastest fall 384 | 0.28, 6 px |
| jump | -256 = 4 px; there is no variable height: holding the button does nothing |
| walking | +16 up to 96 (1.5 px); friction 8, twice that when crouching, 1.5x while a catch is swung in |
| slippery ground | +4, friction 1, slides 3 per frame downhill (up to 256) |
| air | +4 towards the speed she took off with (32-96; 96 once she has fallen 15 frames); drag 1 every 4 frames |
| ladder | 64 |
| hard limit | 384 in each axis |

Air steering never slows a swing: above the limit, the pad does nothing in that direction.

**Crouching** (`$0426`, 0-4 on the ground) matters for the line: while crouched, its upward pull is collected in `$042A`
instead of lifting her at once.

**Turn grace** (`$043F`): for 8 frames after left/right is first pressed, adding up or down stops the walk. This allows
a diagonal cast without stepping.

## Ladders and doors
Terrain ids 1 and 2, two tiles wide. Up/Down at a ladder, or Up at a door while on the ground, make her walk to its middle by
herself. Not possible with the line out. On a ladder, sideways lets go, except at the top, where it counts as Up.

## Ledges
Falling (or level) against a wall while pushing towards it, not pressing Down: if the tile in front of her body is solid with
the pixel above it free, and there is room both for her and for standing on top, she grabs it. `$0436` then counts 0-39: Up or towards the
wall raises it, Down or away lowers it; every 8 steps she moves by the table at `$8096AA`. At 40 she stands, below 0 she
drops, and in both cases she cannot grab again for 8 frames. The corner is searched again each frame, so ledges on moving platforms work.

## Being hurt
Being hit does not kill. `PlayerKnockDown` (`$8091D4`) throws her up; `$0434`: the high byte 1 means tumbling and sliding along the
ground (120 frames), then the high byte becomes 0 and she sits dizzy for 96 more. A light hit starts directly in the second
form with 120 frames. `$809241` is the hard form without the throw; it also turns her round. She lets go of the line. 60 frames of safety follow a hit, and are
renewed while she slides.

What kills (`PlayerBeginDeath`, high byte of `$043C` = kind): deadly ground and countdown zero (`$80914E`), being crushed
(`$80917E`, kind 1), leaving the map at the bottom (`$809170`). Dying stops the clock and makes the line let go.

## Surface kinds
The terrain code reports the low 3 bits of the terrain id underfoot; they index three per-field tables that the platform code maintains:
`$0440` y drift (pixels), `$0450` x speed, `$0470` flags: `80` deadly, `40` slippery, `04` slippery only when under water, `08` no
sliding on slopes.

## Quirks kept in the C
- `$809BF2`: on the frame she lands, the register holding the collision result is overwritten with her crouch counter, so a wall or
  ceiling hit on that frame is ignored and she keeps her sideways speed.
- `$809949`: on ground that is slippery only under water, the "no sliding" test looks at the speed just calculated instead of the
  flags, because A was overwritten. The flag therefore has no effect there; bit 3 of the ground speed does.
- `$809AE5`: a test of left/right looks at the acceleration instead of the pad, so she counts as standing whenever her speed is 0.
- Being crushed or falling out of the map enters `PlayerUpdate` again in the same frame, so the death animation starts at once.

## Verification
`tools/functest.py playermove --deps terrain,kernel,scene --scenario attract,play,random,replay --samples 40 --gap 31`: all of WRAM is
compared except scratch (`$80-$CF`, `$F8-$FF`). The captures contain walking, air, landing, ladder, ledge and door frames, but no
knockdown and no deadly ground.

Those, and rare paths of the rest, were compared by `tools/check_playermove.py` with the original code on made-up states (random
terrain, surface flags, speeds and pads), linked with the C of all other areas: at least 800 each of walking, ladders, grabbing and
climbing ledges, and being hurt; 150 or more each of `player_init`, `player_store_pixels`, `player_touch_deadly`, `player_knock_down`,
`player_stun`. All equal. In made-up states every object slot is taken, so a successful splash was not compared here.
