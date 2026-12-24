# Critters: the small things ($81D000-$81E729)

C: `c/critters.c` (pool, minnows, butterflies, projectiles, splash, noise), `c/placements.c` (objects placed by the map).
Drawing and graphics loading ($81E72A-$81F217) are in `docs/metasprites.md`; the stage headers at `$81F218` in `docs/fields.md`.

Fish and other enemies are "objects" at `$0800` (12 x `$2A` bytes). Next to them there is a second, simpler pool for
small things the player cannot catch: **12 critters of `$20` bytes at `$0A00`**. None of them ever reacts to the hook.

## Units
Positions are 1/64 pixel in unsigned words: x 0-`$7FFF` = 512 pixels, `$FC00-$FFFF` and `$8000-$83FF` are 16-pixel margins
left and right (the world wraps around over 544 pixels). y `$4000` = top edge of the map, a map cell (8 pixels) = `$200`.
Velocities are 1/64 pixel per frame.

## Critter (bank 0, `$0A00 + $20 * n`)
| off | name | meaning |
|---|---|---|
| 00 | flags | bit 15 live (the update runs for any non-zero value), bit 13 harmless, bits 0-2 sprite sheet slot |
| 04, 06 | x, y | |
| 08, 0A | vx, vy | butterflies keep vy in 1/1024 pixel |
| 0C, 0E | px, py | whole pixels, written every frame |
| 10, 12 | half_w, half_h | hit box |
| 16 | class | class record in bank `$81` |
| 18 | frame | 8.8 frame number, bit 15 = mirrored picture |
| 1A, 1C, 1E | state, timer, aux | per class |

02 is cleared, 14 never touched, and 18 is *not* reset when a slot is reused.

**Class record**, 6 bytes: `update routine, initial flags, half height, half width`. The update runs as
`jsr ($0000,x)` with X = the record, D = 0, DBR = `$81`, M/X = 16 bit and `$90` = the critter.

| record | update | what | who makes it |
|---|---|---|---|
| `$D96E` | `$81DA83` | egg, tumbling (frames 8-10) | object class 5 (the eel-like fish), table at `$81A29E` |
| `$D974` | `$81DA6D` | egg (frame 8) | object class 15 (salmon-like, table `$81A283`); class 16 (shark, table `$81A1F3`) names it too, but its sheet has no frame 8; it throws class 17 instead (docs/objects.md) |
| `$D97A` | `$81DBD3` | minnow | map marker of class 22 |
| `$D980` | `$81DD6D` | butterfly | map markers of classes 23 (red) and 24 (blue) |
| `$D986` | `$81E2EB` | stone | anemone class 32. **No stage uses it** |
| `$D98C` | `$81E311` | fireball | anemone classes 28, 29. Only 28 is used: stages 18 and 48 |
| `$D992` | `$81E6A3` | electric ball | catfish, class 35. **No stage uses it** |

"Egg" is our word: the pictures are small round blobs; roe would fit the salmon.
Shots take the sprite slot of their maker (`critter_new_from`), except stone and fireball, which use the next slot: the
stage header has to list the ammunition class right after the anemone (`1C 1F`).

Every update ends in `finish` (`$81DAF9`): compute px/py, die at y >= `$F800`, and unless harmless test against the girl's
box (`$040C-$0412`, centre and half sizes). A hit calls `player_knock_down` (`$8091D4`: knocked back at 1.5 pixels per frame, dizzy)
in the direction the shot was flying, and uses the shot up.

## Minnow (`$81DBD3`)
Scenery that lives under the surface. state bits 0-1, bit 15 = faces left:
- 0 idle: drag stops it, tail wiggles, 90-601 frames, then a random state (0 again included)
- 1 turn: 30 frames, flips direction, frames 2/3 are the fish from the front
- 2 dart: 1-4 dashes of 20 frames in random directions, 1 pixel per frame
- 3 swim: 40-103 frames ahead at 1 pixel per frame, drifting up (5 in 8) or down
1, 2 and 3 return to 0. It bounces between the surface + 4 pixels and y = `$C400`, and is carried by the tide at half its speed.

## Butterfly (`$81DD6D`, table `$81DD7B`; entries 5-7 repeat entry 0)
state: bits 0-2 mode, 4-5 perch on the girl, 6 on/going to the girl, 7 second set of resting pictures (when the perch's BG
tile has priority), 8-10 home cell id, 15 faces left.

    0 resting --timer (240-1263 frames) or the girl moves--> 1
    1 flutter --timer--> 2 (3 in 4) or 3 (1 in 4)          climbs or sinks at a random speed
    2 glide   --timer--> 1                                  sinks
    3 turn    --speed reached--> 2                          brakes and flies the other way
    1, 2 --a perch 38 pixels ahead--> 4
    4 landing --there--> 0; missed after 40 frames, taken, or a 1 in 4 whim--> 1

**Perches.** The map cell a butterfly was placed in *is* its perch: while free, the terrain map holds the butterfly's
sprite slot number there (1-6, ids below 8 have no shape); while occupied, 0. Butterflies find any cell with their own number.
**The girl is a perch too**: when she stands still (`$0400 & $9806 == $8002`, body picture 0) one of four points on her
(`$81E2B7`: head, front, back of the head, out along the rod) is tried; `$025C` has a bit per occupied point. As soon as she moves they fly off.
Landing solves for the vertical acceleration that covers the distance in 40 frames and gives up if it exceeds `$30`.
They never go below 32 pixels above the water.

## Shots
- **Eggs** fall (1/4 pixel/frame², at most 4 pixels/frame) and bounce; break on a wall, or on landing after 10 frames at full speed.
- **Stone** falls through terrain.
- **Fireball**: flies (state 0), burns 15 frames where it hits (state `$01xx-$0Fxx`), then becomes *two* **sparks** crawling
  opposite ways along the terrain's outline for 360 frames, one pixel per frame (state bit 15; bits 0-1 direction, bit 2 turning side).
- **Electric ball**: lives `aux` frames in the air, becomes one spark on contact.
- **Sparks and the fishing line**: if a spark reaches the exact pixel where the line bends around terrain (point flags bit 15
  at `$0508+16n`, pixel at `$050C/$050E`) or where the hook holds terrain (`$0608` >= `$C000`), it waits 80 frames and then runs along
  the line at 1 pixel per frame (state bit 14, timer = distance from the hook) and shocks the girl when within 12 pixels of
  the rod. If the hook comes loose it moves 8 pixels per frame *towards the hook end*; if the line is gone it dies.
  Quirk: the interpolation product overflows 16 bits on straight pieces longer than about 180 pixels, so the spark jumps there.

## Splash (`$81D1EF`, `$81D397-$81D3E8`)
`splash_check` runs for the girl and the hook before a new position is stored: side of the *old* surface (`$0BBE`) against side of
the *new* one (`$0BBC`). If they differ it makes object slot 7, class 2 (fixed for every stage), with sound `$0B`, at most once per
10 frames (`$0BC8`). Class 54 (the giant tadpole's stages 8 and 59) uses the same init for a big splash.

## Slow noise (`$81D270-$81D345`)
`noise_reset` seeds the random generator with the **stage number** at every stage start, which makes a stage deterministic: replays
rely on it. It also fills four phases `$04B8-$04BE` that advance at fixed speeds. `slow_noise(offset)` runs three nested sines
(depth `$7F`, `$60`, `$38`) into a triangle wave: 0-255, wandering smoothly. The object spawner (`$81CBBF`) uses it to decide when and where
fish appear. `$81D361` is the same generator as `random_next` with its own state (`$023E`) for menus.

## Placing objects from the map (`$81CF66-$81D1BF`)
Class descriptors: table `$81D3E9` (64 words), records of `$1E` bytes. Offset `$14` is the placing routine, called by the map loader
(`$80B107`) with `$80` = `$8000`|faces left, `$82` = map cell, `$84` = slot, DBR `$81`, return by `rtl`.
`$81D469` = `rtl` (cannot be placed), `$81D46A` = `sec / rts` (cannot be spawned). See `c/placements.c` for all of them.

What the classes look like in their rendered sheets (names are ours; `docs/objects.md` tells what each does): 0/1 common effects, 2 splash, 3 blind, 4 goldfish, 5 eel-like fish, 6 scallop,
7/33 snail, 8/9 bucket, 10 flying fish, 11 small fish, 12 blowfish, 13 sea bream-like fish, 15 salmon-like fish, 16 shark, 17 tiny fish,
18 flat fish, 19/34 octopus, 20 octopus on a wall, 21 ink, 22 minnow, 23/24 butterflies, 28/32 anemone, 29 anemone on a wall, 30 stone,
31 fireball, 35 catfish, 47 extra life, 48 giant tadpole, 49 frog, 50 giant seahorse, 51/52 seahorses, 53 ink, 54 big splash, 55 giant crab,
56 small crab, 57/59 invisible spawner, 58/60 flat fish, 61 blocks.
**Defined but in no stage header**: 12 (blowfish), 29, 30, 32, 34, 35 (catfish).

## How it was checked
`c/tests/critters.c` against captures of the real routines: every line of `c/critters.c` except the pool-full return of
`critter_new_from` has run and matched, including every change of state above.
- Stones, eggs and electric balls, and most sparks on the line, came from **critters we injected** into the pool; so did the
  butterflies used for the girl's perches. The routines' behaviour is therefore confirmed, but not that eggs etc. look
  or start like that in play. We saw fireballs (stage 18), minnows and butterflies occur by themselves.
- Placing routines not run: scallop (`$81CFC3`: not called in stages 45 and 57, the only ones listing class 6), and blowfish, wall
  anemone, catfish (no stage has them). Their C is by reading only. So is the bucket at the map's edge: the one we captured hangs elsewhere.
