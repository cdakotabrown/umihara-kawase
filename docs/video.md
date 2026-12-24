# The renderer: `pc/video.c`, `c/view.h`

`pc/video.c` draws the picture from the PPU's memory and registers, which `pc/host.c` keeps. At `view_width` 256 the picture is the
console's, pixel for pixel. At a greater even width, up to 432, it shows more of the field. The width is a matter of drawing only:
nothing in `c/` reads it, and the memory after any play is the same at every width.

| | |
|---|---|
| `view_width` | 256 ... `VIEW_MAX` (432), even. Change it between two pictures; `host_draw()` then redraws the present one |
| `video_width_for(screen, pixel)` | the width that fills a screen of that shape |
| `video_sprite_limit` | the console's 32 sprites and 34 tiles per line. Off by default, always on in parity mode, only at width 256 |
| `video_hud_edges` | wide: status text near the edges (default), or in the middle 256 pixels |
| `video_stretch_backdrop` | wide fields: the backdrop over the whole width (the Enhanced style), or in the middle with its mirror image beside it |
| `video_half_waves` | the waves on the water half transparent; `host.c` sets it for steady water |
| `video_vblank()` | `host.c` calls it before `nmi_handler()`: the sprite list goes with the sprite table being uploaded |

Widths at 224 lines (a 4:3 television stretches the 256 pixels by 7:6):

| screen | square pixels | 7:6 pixels |
|---|---|---|
| 16:10 | 358 | 308 |
| 16:9 | 398 | 342 |

## What the game uses of the PPU
Found by recording every register value on every line that is drawn, over all fields and screens:
- mode 1 only (`$2105` = `$01` or `$29`). BG1 8x8 tiles in a 64x32 map, BG2 16x16 tiles, BG3 4 colours, mostly in front of everything
- sprites 8x8 and 16x16 (`$2101` = 0), the priority order starting at any sprite (`$2102/3`)
- HDMA channels 5-7, direct tables: BG2 scroll, layers on and off, BG3 scroll. The water line interrupt changes the brightness
- colour maths on the game over screen only: sprites from the sub screen added to BG2
- never: windows, mosaic, other modes, other sprite sizes, interlace. `video.c` does not have them

## A wide picture
A field is 512 pixels wide, and the whole width is always in VRAM (BG1's map is 64 tiles wide). Enemies, platforms and creatures move
wherever they are: nothing in the game wakes up or stops by its distance from the screen. The one thing that looks at the camera is the
redrawing of map rows, which is about up and down only. So all there is to do is to draw more.

`origin` is where the original picture lies in the wide one: in the middle, except near a field's left or right edge, where the view
stops at the edge while the game's camera goes on to its own limit. Beyond the field nothing is ever shown.

| screen | wide |
|---|---|
| field, its introduction, demos and replays, pause | more of the field; text in the middle ("PAUSE", "FIELD n", menus) stays there |
| status text | SC and score near the left edge; lives, time and high score near the right one, as far from it as in the original |
| waves and dimming under water | the whole width; the waves keep their place in the field |
| backdrop | does not scroll and is 256 pixels wide: stretched over the whole width (`video_stretch_backdrop`, which the player's wide view always has), or in the middle with its mirror image at both sides |
| title, game over, replay menu | in the middle; the wallpaper goes on at the sides in the same way |
| technique demonstrations, logo | in the middle; black or the logo's plain ground at the sides |
| ending | the field in full width, the staff roll's letters in the middle |

The status text at mid-height is the original's: the ROM's HDMA table puts score and clock on lines 72-79 and the high score on lines
144-151, and the ROM in Mesen shows them there.

**One frame sooner** (`host_early`, `draw_early` in `host.c`). On the console a frame's work reaches the video memory at the next vblank and is seen in the
picture after it. In a field it is known what happens between the two: the vblank's uploads, then `water_line_set`. So both are done at once, the picture is
drawn, and the whole machine is put back. It is the same picture the console shows one frame later; `tools/check_early.py` compares them all, and the
game's memory and sound with it. Elsewhere (menus, fades, loading) the usual picture is shown. Sound effects therefore come one frame after their picture.

**Steady water** (`host_steady_water`, only together with the above). The console shows the waves in every other frame and dims the water to 8/15 in those and to
10/15 in the others. Steady: 9/15 and half transparent waves in all of them.

**Sprites off the original screen** are not in the sprite table: the game leaves them out, or parks them, and an x of 9 bits could not
say where they are. The drawing code (`put_sprite` in `c/metasprites.c`; the girl, line and hook in `c/scene.c`) therefore also tells
`c/view.c`:
- `view_piece`: a piece that got no table entry, with the entry it would have come before. That keeps the order of overlapping sprites
- `view_slot`: the real place of sprites 0-23 (line, girl), which always have an entry. It counts only while the entry still has the
  position it had then. Code that hides such a sprite by itself must call it too (the replay menu does): parked and hidden look the same

Both keep 176 pixels on either side, enough for 432 wide at a field's edge, whatever the width is now. At most 61 of the 192 places were used in the
checks. `View` has no pointers and is part of save states. In the test programs (no `UMIHARA_PROGRAM`) the functions are empty.

`enum ViewKind` (what kind of screen it is) follows from `game_flags` and `stage_flags` at vblank; the game over screen is known by its sub screen.

## Checking: `python3 tools/check_video.py`
Builds the game with two renderers, `pc/snes/ppu.c` (a plain renderer, compared with Mesen) and this one, and plays with invented input
(`tools/video_compare.c`). For every picture at 256, and every third one wide:
1. at 256, all pixels are the reference's, with the sprite limit on
2. in a wide picture, the original part is the original's. For screens made for 256 pixels: everything. In a field: field and sprites, and
   the backdrop while the camera is not near an edge (then the two lie differently on purpose)
3. beyond it, field and sprites are what the original shows with its camera there: the game's drawing routines are run again for a camera at either
   end of the wide picture. The same is done for the wide pictures at the field's left and right edge, wherever the game is: there the girl and
   her line are often far off the original screen. Not covered: a hook that has come off, the staff roll's letters, the girl in the one
   place where the original never shows her (half across the right edge it leaves her out as a whole; the wide picture draws her)
4. the same play at 256, 342, 398 and 432 leaves the same memory: all of WRAM, VRAM, CGRAM, OAM and battery RAM, hashed every logic frame.
   Nothing is left out

`--only fields|scenes|logic`, `--scene`, `--fields`, `--seeds` and `--frames` choose what is run, `--part i/n` takes every n-th run of it. Parts can run
side by side; the first builds, the others wait. Fields in 8 parts, scenes in 4 and logic in 4 take less than a minute each.

Deliberate mistakes in the renderer (backdrop or line a pixel off, sprites beyond the edge missing or in the wrong order, a wrong map column) are all found.

Result, widths 342, 398 and 432, all 49 fields and all scenes:

| | compared | wrong |
|---|---|---|
| pictures at 256 | 611,000 | 0 |
| middles of wide pictures | 203,645 | 0 |
| sides of wide pictures | 566,160 | 0 |
| plays with the same memory at 256, 342, 398, 432 | 26 | 0 |

A picture takes 0.3 ms at 256, 0.5 ms at 398 and at 432 (processor time, on a busy machine).

## Known flaws
- Without `video_stretch_backdrop` the mirrored backdrop is easy to spot in some pictures, most of all the waterfall.
- Without `host_steady_water` (the Original style, or switched off) the water flickers at 30 Hz, as on the console.
