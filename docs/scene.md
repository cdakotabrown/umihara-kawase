# Scene: camera, drawing the girl and her line, doors, dying, loading a field ($80A37C-$80BFDB)

This range is not the movement or the rope physics: those are `playermove` ($8090AF-$809F3E) and `line`
($80BFDC-$80E258). It is what surrounds them, called from the stage loop (`play_stage`, $80877B) in this order:

| call | routine | what |
|---|---|---|
| $80879F | `player_update` (playermove) | jumps to `exit_tick` / `death_tick` when she is leaving / dead, else calls `line_pull_player` |
| $8087A2 | `camera_update` | scroll position |
| $8087B1 | `line_frame` | cast button, casting; then `line_state` (line) while a line is out |
| $8087B7 | `player_draw` | girl and rod sprites |
| $8087C9 | `line_draw` | line and hook sprites |
| $8087E9 | `exit_clear_door` | once, after the loop |

Before the loop, `play_stage` calls `line_draw_enable`, `line_reset`, `field_load`, `map_draw_screen`.
The replay/pause screen loop at $80EB47 runs only camera, girl and line drawing.

C: `c/scene.c`. Positions are 1/64 pixel unless "pixels" is written; y has $4000 added.

## Routines

| address | C name | |
|---|---|---|
| $80A37C | `line_pull_player` | spring force of the hooked line on her velocity |
| $80A457 | (`draw_fluttering`) | part of `player_draw`: the single sprite after death |
| $80A4E1 | `player_draw` | choose rod angle and pictures, write sprites 16-22 |
| $80A7B1 | `exit_clear_door` | put the door's own tiles back, hide her |
| $80A7EA | `exit_begin` | entered a door (jumped to from $809285) |
| $80A84B | `exit_tick` | one frame of the 192-frame door scene |
| $80A907 | (`show_animated_door`) | point the door's 3x4 cells at the animated tiles |
| $80A946 | (`exit_picture_tile`) | map index of the door's top left cell |
| $80A958 | (`save_door_picture`) | copy those 12 cells to $7EB800 |
| $80AA00 | `death_tick` | dispatch on the kind of death |
| $80AA32 / $80AAD0 | (`death_flutter` / `death_start_flutter`) | the leaf-like fall |
| $80AB07 | (`player_update_pixels`) | $0404/$0406 -> $040C/$040E |
| $80AB26 | (`death_fall`) | her body falls and lies |
| $80AC0A | (`death_squash`) | crushed between moving blocks |
| $80AC84 | (`free_pixels`) | room above or below her feet |
| $80ACAE | `squash_picture` | squeeze her picture vertically, widen it |
| $80AEBE, $80AED3, $80AEE8, $80AF38 | (`sink_*`) | callbacks of the unpacker during loading |
| $80AF87 | `field_load` | unpack map, tiles, palettes; place everything |
| $80B01D | `field_scan_markers` | second half of the above: terrain ids 1-7 are markers |
| $80B08A | (`marker_door`) | via `jsr ($B082,x)`, id 1 |
| $80B0B7, $80B0D0 | (`marker_start_or_enemy`) | ids 2 (faces left), 3 (faces right) |
| $80B15B | `map_extend_edges` | four rows above and below the map |
| $80B1EB | `map_draw_screen` | whole tilemap to VRAM, screen off |
| $80B25B | `camera_update` | |
| $80B5ED | `line_draw_enable` | allow 12 line sprites |
| $80B604 | `line_draw` | walk the nodes, draw each piece, hook, upload size |
| $80B86E | `line_raster` | one straight piece; four Bresenham loops through `tbl_80B8C4` plus three special cases |
| $80B8D9, $80B944 | (in `line_raster`) | length and colour of the first / next stripe |
| $80BC8A, $80BCB7 | (`pen_new_sprite`) | next column / next sprite |
| $80BE73 | `line_reset` | clear the line's state for a new field |
| $80BE93 | (in `line_frame`) | emergency exit: restores the stack pointer saved in $96 and drops the line |
| $80BEA2 | `line_frame` | |
| $80BFBB | `line_check_cut` | line cut by terrain: tear the hook off, sound 3 |

Names in brackets are static in C. The entry $B082 of the dispatch table is unused (id 0 is skipped).

## The line's force on her (`line_pull_player`)

The line is a one-sided damping-free spring: slack does nothing, stretch pulls along its *last straight piece*
(player towards nearest bend), not towards the hook.

- stretch = measured length - rest length, whole pixels
- acceleration = 2/64 pixel/frame^2 per pixel of stretch (sine table amplitude 512, >> 8), capped at 30 pixels of
  stretch, i.e. 60/64 = 0.94 pixel/frame^2. Gravity while dead is 18/64 for comparison.
- hooked to a creature (`line.target` > 0): stretch is replaced by (stretch + stretch * w / 128) / 2 with
  w = (`line.target_weight` + 8) / 16
- standing and walking *against* the pull: 3/8 of that, so she can stretch the line on foot to store energy
- the result is added to the velocity ($A8/$AA) and left in $042C/$042E

The damping comes from her speed limit (384/64 = 6 pixels/frame) and air friction in playermove, not from here. The line
snaps at a stretch over 60 (`line_state`).

## Casting (`line_frame`)

Bit 7 of $0240 is the line button. A press sets `LINE_PRESSED` and stores the whole pad in $0630; it stays valid while the
button is held, so a press while the line is still returning, or while stunned, casts as soon as possible, *in the
direction held at the press*. No cast while on a ladder or ledge, landing a catch ($0614), knocked down with 80 or more
frames left, leaving or dying. Direction: 8 ways from the d-pad through $80BE23, facing direction if none (or an
impossible combination). The hook starts 6 pixels from her centre (4,4 diagonally) with its own angle pointing back.

`$061C` (`cast_anim`) counts frames of a line that is out; once it is back it drops to 3 at most and runs out.

## Drawing the line (`line_draw`, `line_raster`)

There is no hardware line drawing: the line is plotted into up to **12 sprites of 16x16**, each a 64-byte 2bpp picture at
$1000 + 64n (left column 16 rows, then right column), uploaded by the NMI. A sprite's corner is placed exactly on
the pixel where the line enters it, so a new sprite is only needed every 16 pixels of the longer axis. The upload size is
in $0220/$0222; `$0224` limits it (12 normally, 9 while a door is animated).

The line has stripes of two colours, 16 *unstretched* pixels each: `rest length * piece length / measured length`
sixteenths of a stripe go on each piece, so the stripes visibly spread when the line is stretched, and the phase
starts at minus the rest length so the pattern is fixed to the hook, not to the rod.
Coincident node pairs (`NODE_PAIRED`) are skipped but count as length 1.

Limits: error terms, stripe lengths and the pixel countdown are 8 bits. The C does not reproduce the garbage the
original draws when they overflow (a stripe or piece of 256 pixels or more). That needs node lengths that contradict the node
positions, which only the fuzz test's made-up lines had; see Verification.

Hook: sprite 1, 64 angles from 12 pictures plus flips ($80B56D), pivot offsets at $80B46D (x) and $80B4ED (y). Sprite 0 is
an 8x8 at the hook's position with 8 pictures chosen by `line.flags & 7`, the direction or side it is stuck to.

## Drawing the girl (`player_draw`)

`girl.pose` ($0420, even) indexes seven tables of 77 words from $809F3F: body y offset ($809F3F), body picture
($809FD9), rod picture ($80A073, 0 = no rod), hand x ($80A10D), hand y ($80A1A7), rod x ($80A241), rod y ($80A2DB).
The art faces left. Poses: $4A-$68 hanging in 16 directions, $6A-$8E the door scene, $90 squashed, $92... dying.

The rod ($0616, 16 directions, 32 = at rest) turns towards the line's last bend by one step per frame (at once
if within a step), relative to her facing. After 15 frames in the air on a hooked line the *body* takes the pose of the
same angle. While the rest length is changing, the rod jerks one step back every 4 frames.
`line.rod_x/rod_y` ($0618/$061A) are left for `line_draw` and for landing catches.

Sprites: 16 = rod (16x16); 17, 18 = 16x32 body part; 19-22 = 8x32 part: 24x32 in all. Tile words come from
$80A775 (left), $80A789 (right), $80A79D (ladder).

Picture requests ($0226 body, $0228 rod, $022A hook, $022C hook marker): bit 15 = uploaded. Picture $FFFF, used by poses
$8E and $90, means "take it from $7E6000", which is how the squashed picture and the empty one get on screen.

## Leaving (`exit_begin`, `exit_tick`)

$043A = frame + 1, $043B = door 0-3 (from $04C2, the map index of each door). 192 frames: a new door picture every 8
frames from bank $84 (sequence $80A9C0, style offset by the field's theme $80A9F0: only theme 1 has its own),
opening sound at frame 24, closing at 120. Her pose advances every 8 frames; after pose $8E she is gone.
At the end $0202 gets $C000 (cleared + over). The field behind the door is chosen by the main task from $043B.
A door index that is not in $04C2 would leave $FF in $043B; never seen.

## Dying (`death_tick`)

$043C: high byte kind, low byte frames left. Set by playermove ($8091AB and callers).

    0, 3, 4  fall: gravity 18/64, at most 6 pixels/frame, sprawl animation; when the time is up -> flutter
    1        squashed: picture squeezed to the free height, never growing back; under 8 pixels, or if the gap opens -> flutter
    2, 5+    nothing: the stage ends at once
    $FF      flutter, 120 frames, then stage over ($0202 bit 15)

Flutter start: a puff of smoke (object slot 0) at her place, vy = -160/64, +8 per frame until 48/64, then -2 per frame
until negative, then turn round and dive again: the path of a falling leaf. vx = (vy + 32)/64 the way it faces.
What flutters is a 16x16 picture in three tilts ($8E00, $8E80, $8F00 of the rod sheet, $99:5049 + that): a small round
bag with a strap, most likely her rucksack.

Kind 0 with 60 frames is the normal death ($80915D), with 3 frames falling out of the map ($809175). Kind 1, crushed, is set at
$80918A; our runs never reached it. Kinds 2-4 were not found being set anywhere.

## Loading (`field_load`)

Field headers and file format: `docs/fields.md`. What happens here:

1. The packed map (header +0) unpacks into three places: 4096 terrain ids -> $7E4100, 64x64 tilemap words -> $7E2000,
   264 bytes about the tile set -> $7E5400 (+0 number of tiles, +2 bitmap of 2048 tiles, +$102 six palette numbers).
2. Its tiles go at the very top of the BG tile space: first tile `$022E` = $3F2 - count, added to all map words.
3. The theme (header +3) picks a set from $80AE80 (8 bytes each: one or two packed parts). The set starts with 15
   palettes; the six named by the map go to BG palettes 2-7. Then its tiles stream through a 256-byte buffer
   and only those in the bitmap are written to VRAM. So one set serves many fields, each loading only what it uses.
4. `map_extend_edges`: rows -4..-1 and 64..67 repeat the edge rows as completely full or empty tiles.
5. `field_scan_markers`: id 1 door, 2/3 start (or an enemy if the next cell is not 0: 1-7 = enemy slot), 4-7 movers.
   The original deliberately hangs if a door number or the start is doubled, or there is no start.

## Camera (`camera_update`)

`$0218/$021A` exact, `$0214/$0216` cut to pixels, `$0210/$0212` pixels. Range 0-256 x, 0-288 y (map 512x512).
The camera stands still while she is within 16 pixels of the centre (128, 112); beyond, it follows by the excess, at most
5 pixels per frame. L/R (or, paused, the d-pad in both axes) look around: once a button has been held 15 frames the view slides
2 pixels per frame and the still zone grows by as much, up to 80 pixels each side after 47 frames (64 after 39 for y,
only while paused). The counters run back down on release, which brings the camera back smoothly.
The map is exactly as wide as the tilemap, so only one row of 64 cells is queued when y crosses a tile.

## Verification

- Function tests (`c/tests/scene.c`) pass for all 17 routines, on states recorded in Mesen, with these reservations:
  - `death_tick` and `squash_picture`: she never died in recorded play, so the samples come from a run in which a script wrote
    the death state ($043C-$043F, $0420) into RAM during play. The routines ran for real; how they are entered did not.
  - `field_load`, `map_extend_edges`, `map_draw_screen`: one sample each. `field_load` needs `--nmi 80FFFD --scenario attract`,
    because loading spans many NMIs, and excludes the NMI counter $0200.
  - `line_frame` excludes $C0-$FF, `line_check_cut` never saw the line being cut in a sample.
- Differential fuzzing: the original code in a small 65816 interpreter against the C, on altered states. This covers all 64
  fields for `field_load` and the death kinds. It is not part of the repository. What still differs:
  - `line_draw`, 8 of 20000 made-up lines: the 8-bit overflow above. None among the 746 whose lengths fit their nodes.
  - `player_draw` and `line_pull_player`, about 1 in 2000: `angle_of` in `c/kernel.c` differs from $808D00 for some
    vectors with a component of 256 or more. With the original's angles both match on 10000 of 10000.
- Not written as separate C functions: the four branches of `line_raster` are one loop, and $80BE93 is a plain return.
