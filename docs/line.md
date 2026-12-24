# The fishing line (`$80BFDC-$80E258`)

C: `c/line.c`, `c/line.h` (`Line` = `$0500-$0631`). Everything the elastic line does once it is out: flying, hooking, reeling,
bending around terrain, being carried by platforms, snapping, coming back. The cast itself and the per-frame entry
(`$80BEA2`, which jumps to `$80C21A`) lie before this range, the pull on the girl is `$80A37C`, drawing is `$80B604`,
hooked creatures are `$819B3E-$819EDC`.

## The idea
The line is a **chain of straight segments between nodes**, not a rope simulation. Node 0 is the hook, node 1 its eye (12 pixels
behind the hook, the "shank"), then one or two nodes per terrain corner the line is bent around, and last the girl. Each frame
(`line_update`, `$80C84B`) the ends move, then every segment is traced pixel by pixel. A segment that hits terrain gets a new
corner node; a corner whose bend has opened is removed. The line has no mass and does not sag. Elasticity is one
number: `length - rest length` = stretch, which pulls the girl and snaps the line.

## Numbers
| what | value |
|---|---|
| flight speed | 4 pixels per frame; diagonally 2 or 3 steps, 2.83 on average (`$D4`/256 accumulator) |
| longest cast, longest rest length | 104 pixels (`$68`) |
| coming back | 8 pixels per frame along the line |
| reeling | up = longer, down = shorter, held alone (in Enhanced, if chosen, also together with left or right: `PAD_REEL`, `c/game.h`); starts in the 6th frame with 1 pixel, then 2 per frame |
| reeling in is refused | when stretch would exceed 24 pixels; from 9 to 24 it is 1 pixel per frame slower on the ground |
| pull on the girl (`$80A37C`) | stretch / 32 pixels per frame^2, at most 30/32 (stretch 30) |
| snapping | each frame adds stretch - 60 to `strain`; at 64 it snaps. Stretch below 60 resets it |
| hook turning | attached: 12/256 turn per frame towards the line; trailing: 32/256 |
| torn-off hook | starts at 4 pixels per frame along the line, gravity 5/16 pixel per frame^2, at most 6 |
| segments | 14 at most; more, or 64 retries, and the line vanishes |
| creature that gets away | stunned for 120 frames |

## States (`LineFlags` bits 13-15), `$80C21A`
- **Flying** (`$A000`, `$80C235`). Each step tests one pixel. Solid terrain hooks (`$80C3C9`), unless its slot has flag `$20`
  (hook slips, comes back). After the steps the nearest of 12 creatures (|dx| + |dy|, stunned ones count as farther) is
  hooked if the hook is inside its box (`$80C446`). Releasing the button, `LINE_FORBIDDEN` or 104 pixels end the flight.
- **Hooked** (`$C000`, `$80C4E6`). Lasts while the button is held. The hook sticks to a pixel, a creature (`LineTarget`), or a set
  piece in bank `$82` (`LineTarget` bit 15). Then reeling, tracing, the snap test.
- **Coming back** (`$8000`, `$80C0D7`). The eye moves along the line and the hook trails behind. A corner it reaches is
  dropped. If the button is **still held from the cast** (the line reached its full length), the hook **catches the corner** it
  reaches (`$80BFDC`). Not on a ladder.
- `$1000` = pressed again; `$0800` = the hook is torn off and falls (`$80C76A`, own data at `$0622`).

## Tracing a frame, `$80C84B`
1. `$80D391` **carry**: the hook's platform slot moves it (`$0440` = pixels down, `$0460` = conveyor pixels). If the surface moved away it is
   looked for one pixel up and down, else the hook lets go. Conveyors take it around corners. Then each corner node moves
   with its platform, is pushed out of terrain that moved into it, and is dropped if its corner pixel is gone, leaving a hint which
   way the line went round. Last, the hook turns (`$80DB23` attached, `$80DA15` coming back); a hook squeezed between two different
   platforms is torn off (`LINE_CUT`).
2. For each segment: `$80DDE9` (Bresenham). On a hit, `$80CC20` finds the corner: the hit pixel's side of the segment *as it was last
   frame* tells which way the line turned; from there it walks along the surface to its end.
3. **Pairs.** A corner is one solid pixel and the node lies beside it. Once the line swings past the corner's 45 degree diagonal it
   touches the pixel's other side too, so the node becomes two (`$80CB06`), and one again on the way back (`$80CAF0`).
4. `$80C94B`: a node goes when the cross product of its two segments changes sign.
5. Lengths (`max + table`, `$808C30`), sum, positions saved as "last frame".

If a step fails, the original reloads the stack pointer saved in `$96` and returns from `$80BEA2` (`$80BE93`): the line just vanishes. In C
`line_update` returns false.

## Jump tables
| table | index | entries |
|---|---|---|
| `$80CB4B` past the diagonal? | node flags bits 12-13, +4 if node is left of / above the pixel | 0,7 `$CB64` dy < dx; 1,2 `$CB77` dx + dy < 0; 3,4 `$CB5B` dx < dy; 5,6 `$CB6D` dx + dy > 0 |
| `$80CC99` walk to the corner | from turn and direction (`$80D186`) | 0 `$CCDB` right end of an underside; 1 `$CD45` right end of a top; 2 `$CDCF`, 3 `$CE36` the left ends |
| `$80D0A7` which side of the pixel first | same | 0 `$D0AF`, 1 `$D0B9`, 2 `$D0C2`, 3 `$D0CB`: the same diagonal test per corner |
| `$80D5A3` conveyor | side the hook sticks to / 2 | 0 `$D5AB` wall on the right (up), 1 `$D5BF` floor (right), 2 `$D5D0` wall on the left (down), 3 `$D5E1` ceiling (left) |
| `$80DE57` line test | dx < 0, + 2 if dy < 0 | 0 `$DE79`, 1 `$DF17`, 2 `$DFB4`, 3 `$E052`; dx = 0 goes to `$E0FF`/`$E18A`, dy = 0 to `$E208`/`$E231` |

## Other routines
`$80C829` empty line; `$80C667` scale a vector to a new length; `$80C6FE` tear the hook off; `$80CBC9` insert a node; `$80CC61` retry the corner
search from a corner; `$80CE86`/`$80CF0D` follow a 1:2 slope; `$80D19E`/`$80DD35` side of last frame's segment / shank;
`$80D2FF` does the hook fit at an angle. The full list is in `cfg/labels.d/line.txt`.

## Data
`$80BE33` 8 directions (x, y); `$80D116`/`$80D136` last solid row of each terrain shape from below / above (`$80`+ = look at the next tile);
`$80D156-$80D185` node offsets per corner; `$80D186` corner per sector; `$80D196` sectors in clockwise order; `$80D23F` terrain row masks
(same as `$8199C8`); `$80DC35` circle of radius 12, 64 points; `$80D37D` pixels tested next to the eye.
Platform slot flags used here: `$20` no hook. `$01` "cuts the line" is implemented (`$80CB82`) but nothing in the ROM sets it.

## Bugs in the game
- **Slope end crash.** `$80CCCA` and `$80CDBE` are `lda #$FFFF / rts` assembled for a 16-bit A but reached with an 8-bit one. The CPU then runs
  the following bytes shifted: on left ends a `BRK`, on right ends a stale return address or garbage. It happens when the line
  bends around a slope that runs into a level surface. Seen by running the ROM's code on made-up maps; never on the two stage maps tried.
- **Freeze on the next cast.** Coming back with the button still held, when 8 or 9 pixels are left and there is still a corner: `$80C19E`
  drops the last node but leaves bit 15 set in the eye's flags (`$0519`). The next cast takes the eye for a corner,
  removes it, and `$80CAB1` runs through all of bank 0. Setting that flag by hand in Mesen freezes the game at the next cast.
  Reaching it without help has not been seen.
- **Freezes** (next section): adding and removing the same corner can alternate forever (the retry counter `$062E` does not count it).
- `$80E17F` has `$37 $73` for `$3F $7F`: straight up, a segment can miss a pixel or two in its first tile.
- `$80CEED`/`$80CF74` look up a platform slot as if it were a shape; `$80D837` sets hint bit `$10` where `$20` is tested; a trailing hook 96-127/256 off turns
  the long way round (`$80DAF0`); on a diagonal surface the conveyor step reads a leftover (`$80D539`), so it always goes one way.
- `$80C602` tests `LINE_CUT` right after `$80BFBB` cleared it, so the "flung off" variant `$80C6DD` never runs.

- At the map's sides (a node beside a corner in the first or last column is at x = -1 or 512) the line test leaves one side and comes in again on the
  other, up to four tile rows off: only the low byte of the tile's number is stepped. The C does the same, in the same order of steps.
- Beyond 255 pixels the arithmetic wraps, and the C follows it: lengths (`$808C30`), the line test (`$80DDE9`; a vertical line is counted from
  the tile's edge, a steep one 256 pixels wide moves sideways at every step), and the bend test (`$80C976`), which writes both
  8-bit factors at once so that the high byte of one length lands in the other factor.

## Freezes
**The original freezes in ordinary play**: fall off the bottom of the map and throw the line on the way down, below row 512. There the terrain
test repeats the map's last row, the line can be more than 255 pixels long, and its corners come out wrong. Shown with recorded input
(`build/hang_keys.txt`, field 0) in Mesen: the real game stands still for 118 video frames in logic frame 12504 and never finishes 12522; the C is
identical up to there. Moving the girl across the map while the line is out (the `walls_*` scenarios of `pclockstep.py`) does it too.
Where it goes round:

| loop | why it does not end |
|---|---|
| the segments, `$80C88C-$80CA94` | a corner is removed and found again |
| eye pushed out of terrain, `$80DA41` | below the map: up to 32,768 pixels, until the coordinate wraps (the 2 seconds above); sideways in a solid row: for ever |
| hook pushed out, `$80D3B5` | the same |
| eye swings to a free angle, `$80DB23` | none of the 64 fits |
| walk along a surface or slope, `$80CC99`, `$80CE86` | a surface without end; not seen |

**Way out in the PC game.** Each of these loops asks `endless()` at every turn. When a frame has taken `LINE_MOST_TURNS` = 4000, tracing gives up and the
line vanishes, just as when the original finds no way (`$80BE93`). With `host_parity` it never does, and the C freezes where
the original does. The count starts again in every frame and is not part of the game's memory, so the same input gives the same game: saved states,
rewind and recordings stay valid. How far play is from the limit, in 2.5 million frames of random play in all fields and in the
logs of `pclockstep.py` without `walls_*`: above the map 16 turns a frame at most in random play and below 64 in the logs, below the map 252, or about 32,000
(the push until the coordinate wraps).
Nothing can be pushed 4000 pixels inside a map of 512.

## Checking
`functest.py line` compares with captures from play. Most branches here (slopes, platforms, snapping) are rare there, so the C was also run
against a small 65816 interpreter executing the ROM's own code, frame by frame, on two stage maps, made-up maps and maps changed under the line.
That is `tools/fuzz/line.c` (`tools/fuzz/run.sh`), which also lets her fall below the map (mode 8) and carries her off anywhere (mode 9), and runs every
state that freezes the original again without `host_parity`, where the C must come back.
Differences remain only where the original corrupts memory or crashes, and in the angle of a hook that is crushed by a platform when it is cast below the
map: it depends on what another routine left in `$86` (`$80D2FF`), for which the C takes 0.
After a slope end crash the C gives the line up instead.
