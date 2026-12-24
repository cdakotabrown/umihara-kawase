# Objects: enemies, bosses and what they throw ($819A88-$81CF65)

C: `c/objects.c` (pool, hook, reeling in, spawning), `c/enemies.c` (behaviours), `c/smallbody.c` (docs/smallbody.md). Placing from
the map (`$81CF66-$81D168`) is in `c/placements.c`, drawing in docs/metasprites.md, thrown eggs and balls in docs/critters.md.
Stage numbers are the 0-based numbers of `$025B`. Class numbers are decimal.

## The object (12 of `$2A` bytes at `$0800`, `Object` in `c/objects.h`)
| off | name | meaning |
|---|---|---|
| 00 | flags | `8000` live, `4000` anchored: cannot be put in the rucksack, `2000` harmless, `1000` hook passes through, `0800` frozen, `07C0` slope and slot of the ground, `0002` grounded, `0001` faces left |
| 02 | foot_gap | from `body_move` |
| 04-0A | x, y, vx, vy | 1/64 pixel; y + `$4000` |
| 0C, 0E | px, py | whole pixels |
| 10, 12, 28 | half_w, half_h, hit_dy | hit box, pixels |
| 18 | hooked | 0 free, > 0 dizzy for that many frames, < 0 on the hook: counts from -1 to -16 and stays |
| 1A | class | record in bank `$81` |
| 1C | frame | picture << 8 + fraction; bit 15 = flicker |
| 1E | slot | 0-7: which of the field's enemies: sprite sheet and population count |
| 20-26 | state, timer, aux, aux2 | per class |

While an object runs, `$90` points to it and its first 12 bytes are a **working copy at `$A0-$AB`**, written back afterwards.

## Class record (`$1E` bytes; 64 pointers at `$81D3E9`; `ObjectClass` in `c/objects.h`)
| off | meaning | usual value |
|---|---|---|
| 00 | update, while free | |
| 02 | appear: find a place for one that appears at random (carry = failed) | `$81D46A` = never |
| 04 | mover (rtl) | `$818B6C` tall box, `$81930A` small box, `$819748` point, `$81972B` through everything |
| 06 | update while dizzy | `$819C70` lies about, `$819C5C` recovers at once |
| 08, 0B | sprite sheet, palette | |
| 0C, 0D | where the hook may sit, pixels from the centre | |
| 0E | added to the line's stretch: the higher, the easier to pull and the faster to reel in | |
| 10 | points (BCD), negative = extra life | |
| 12 | height of the dizzy stars; 0-1 = none, no sound | |
| 14 | create from a map marker (rtl) | |
| 16 | birth as another object's child (carry = failed) | `$81CD0E` at the parent |
| 18, 19 | half height, half width | |
| 1A | update on the hook | `$819DAA` pulled |
| 1C | the girl touches it | see below |

Classes 0-2 and 54 stop after 02; 22-24, 30, 31 exist only for their graphics (and 14 for minnows and butterflies): the
records after them overlap the rest.

**Touching**: `$819B9E` costs a life; `$819BA4` knocks her over; `$819BAD` the same, speed `$8070` (bit 15: probably harder);
`$819BB6` knocks her over and bursts. She is pushed the way the thing moves relative to her. A dizzy or hooked one without
the anchored flag is **caught** instead (`$819BD7`).

## A frame (`object_pool_update`, `$819AA0`)
For each live object: copy to `$A0`; run dizzy / hook / update; if the live bit is gone, remove it; copy back; y >= `$F800` (below
the field) removes it too; then the hit test. Dizzy ones are not tested; hooked ones only while the line is straight (`$0600` = `$10`).

## Hook, catch, score
- On the bite `line.c` sets `hooked` = -1. After 15 frames there is the dizzy sound (not for anchored ones).
- `object_pulled`: pull = stretch of the line beyond its rest length + class weight, 0-54 pixels; half of it, in 1/64 pixel per
  frame, goes along the piece of line next to the hook. Then friction, gravity, terrain. `$060E` tells the line how freely
  the catch follows (`$800` = fully), from how far it really moved.
- When the hook comes off, `hooked` becomes positive: dizzy for that long.
- **Caught**: `$0614` starts at `$200` and is the angle of a half circle of 16 pixels over her head into the rucksack.
  At 0: points (`score_add`) or, for a negative score, a life and `$0204` bit 0 (that field's life is gone for good).
- Rooted ones (blind, octopuses, anemones) first carry on as before. A stretch of 30 / 27 / 25 pixels tears them off
  (sound `$10`); only then can they be caught.

## Random appearances (`spawn_update`, `$81CBD0`)
Slots 1-4 each have a weight and a limit in the field header (`$04A8`, `$04B0`). `$04C0` (**pressure**) is the sum of the weights of everything
alive. A slot sends one when *slow noise (0-255, different per slot) + pressure < limit*, at least 60 frames after its last one.
At the start the slots wait 60, 90, 120 and 150 frames.
- Place (`$81CD23`): a random tile within 128 pixels of her x and of her **average height over 64 frames**, then up to 10 tiles
  up or down towards her height to a floor with an empty tile above. Fails within 48 pixels of her (both directions).
- What appears is a puff of smoke (class 0) carrying the slot number; 40 frames later it turns into the enemy, unless she
  is within 32 pixels.
- Most walkers leave again: `state` = how many more times they turn round (1 or 2) before going up in smoke; those from the map
  stay for ever.
- Quirk: something that dies in the puff or flies off the field releases its weight twice, so slightly more follow.

## The classes
"Stages": where the field headers name it. Names are ours, from the pictures; *probably* where unsure.

| class | what | behaviour | stages |
|---|---|---|---|
| 0, 1 | puff of smoke | above | all |
| 2 | splash | 24 frames on the water surface | all |
| 3 | bamboo blind | hangs; every 5-9 s an enemy of the slot before its own slides down behind it. Can be torn down | 2 12 13 |
| 4 | goldfish on legs | walks, turns at walls and edges. Touching it costs a life, as with most below | 0 1 2 5 9 11 13 20 22 37 39 46 49 51 53 54 |
| 13 | blue fish on legs | same code | 3 4 10 14 15 18 28 36 40 41 42 45 47 58 |
| 5 | eel on legs | walks; facing her within 48 pixels of height it stops and spits a tumbling egg forwards | 1 5 9 11 12 16 20 22 37 38 39 43 49 50 52 54 55 |
| 15 | trout walking on its head | same, with its back to her: three eggs from the tail | 13 51 53 56 |
| 16 | shark | same, throws one of class 17 | 44 47 57 58 |
| 6 | scallop | opens and shuts, the faster the nearer she is; then flaps after her, 11 flaps (two count for one at full speed) | 45 57 |
| 7, 33 | snail, dark snail | crawls round blocks; random ones vanish after five times round | 0 2 20 55; 3 4 6 14 15 36 40 48 |
| 8 | bucket | every 5.4 s shakes and throws three flying fish; may hang at the field's side | 10 |
| 9 | bucket | every 6 s throws three frogs if she is near | 1 16 39 46 50 52 |
| 10 | flying fish | bounces off the bottom of the field, through the terrain | 10 |
| 11 | frog (probably; never seen close) | wriggles for a second after landing, then crawls until its second wall | as 9 |
| 17 | thin pale fish | hides under a ceiling, blinking; drops when she passes within 8 pixels below. Then as 11 | 14 15 44 47 57 58 |
| 12 | pufferfish | floats along floors, ceilings and shafts | **unused** |
| 18 | flat silver fish | lies gasping; flops about when she comes near | 41 |
| 19 | octopus | three squirts of ink about 160 frames apart, then walks for 2 s. Squirts at once when hooked | 7 40 42 |
| 20 | octopus on a wall | same, up and down | 7 |
| 34 | octopus squirting upwards | same | **unused** |
| 21, 53 | ink, large ink | sticks to her: stunned for 2 s | with 19, 20; 63 |
| 28 | sea anemone | sways, aims (64 directions, a quarter circle upwards), shoots a fireball; waits less when she is near | 18 48 |
| 29, 32 | on a wall; purple, shoots stones | same | **unused** |
| 35 | charged fish, probably a catfish | hops after her, discharges two electric balls; sends one down the line if hooked meanwhile | **unused** |
| 47 | pink creature | stands there; **an extra life** when caught | 2 4 5 8 20 28 40 42-45 50 55 57 |

### Bosses
`$0202` bit 1 (set by the tadpole and the schools) clears the field. Fights start when she stands on ground of slot 7.

- **Giant tadpole** (48, stage 8), throws froglets (49), splash 54. Falls in, spits a froglet every 32 frames from the right side, hops
  left, walks back. Each round it is faster and spits longer; after **six rounds** it leaps away and the field is cleared. It cannot be hurt:
  the player only has to survive. Froglets swim, leap and hop.
- **School of beakfish** (57 leader, 58 fish, stage 61) and **of sea bass** (59, 60, stage 60). The leader is invisible and sends waves; the next one starts when all
  of the last are gone, and an empty entry ends the fight. Lists `$81C677`: 57 = 6 in a chain, 7 in formation; 59 = 6 in a chain, 7 in formation, 8 in a turning
  formation. In a chain each follows the tail of the one before; catch one and the rest carry on after her. In formation they
  sit on a ring round the leader, which homes in on her; below three they break up. A dizzy one recovers early and then swims alone.
- **Giant crab** (55, stage 62), bubbles 56, rubble 61. Goes to and fro between the halves. Left half: walks to a set spot, stamps and **breaks the floor
  there** (removing map tiles). Right half: goes where she is and blows bubbles that drift, then make for where she was; one in four holds
  a frog. State bits 8-11 count rounds down from 15: rounds 15-10 break one hole each (`$81C016`), walking faster each time; after that
  it goes for her on the left as well and breaks nothing.
- **Giant seahorse** (50, stage 63): swims to and fro, one large blot of ink aimed at her, then three baby seahorses (52) that home in on her in
  eight dashes. Seahorses 51 only bob up and down and squirt ink when hooked: they are there to swing from.

**The crab and the giant seahorse cannot be beaten.** The hook passes through them (flag `1000`, set when they are placed, never cleared
in this range), they have no hit points and never set the cleared bit. Their fields have exit doors (62: map cell 60,42; 63: 31,27 and
31,10), so they are obstacles on the way there. Fields 8 and 60 have no door: only the cleared bit ends them. Field 61 has both.
The scores in the crab's and seahorse's records (5730, 7663) are therefore probably never given.

## Quirks kept in the C
- `$81B1C0`: an octopus that bumps into a wall while walking uses `$94` as "which velocity", but the mover has overwritten it
  with its map offset. Its speed stays, and **a word of RAM at `$A8` + map offset is cleared**: with rows 9-13 that is the girl's record.
- `$81AF01`: when a flatfish loses patience it never counts as standing in that frame (register reuse).
- `$81BA97`: a froglet coming up slows direct page `$08` instead of its own speed (`$A8`).
- `$81B554`: shots of anemones start 8 pixels too low, the offset is read one byte too early.
- `$81A721`: a snail's first landing also loads part of its count of rounds from the next table entry.
- `$81C5D9`: the frog from a bubble does not wait for the pop (branch the wrong way round).
- `$81C7FF`: new fish of a chain head for her, not for the one in front (stale flags).
- `$81C951`: a formation that breaks up reads its new heading from address `$0024`.
- `$81CF01`: placing with a full pool hangs the game.

## Checking
`c/tests/objects_capture.py` makes captures for these areas on **forced stages**: it writes the stage number at `$81EC81`, keeps the girl invulnerable
and, on request, claims that she stands on the boss's ground (`+trigger`) or that an object is hooked or dizzy (`+hook`). All of
that happens before the captured routine starts. Then `functest.py objects|enemies|smallbody` as usual (`--deps
terrain,smallbody,kernel,critters,hud,movers,playermove,placements` plus the other one of objects/enemies).

NODATA: `splash_update`; the unused classes 12, 29, 32, 34, 35; scallop; froglets and big splash; rubble; bubbles on the hook; and some dizzy handlers.
Crab and tadpole captures cover only the start of the fight. These were only compared with the ROM's code in a small 65816 interpreter
on made-up states (thousands per routine). Run it with
`tools/fuzz/run.sh`: slots come from real stage headers. What differs, and cannot in the game: an enemy created with the "puff" birth
(`object_be_born`, handler `$CDF0`) takes its slot from whatever is left in scratch `$82` (called directly with any slot, as `run.sh` does for
`object_create_child`, that shows up often), but nothing in the 64 fields throws one (`check_leftovers.py birth_slots`); a tadpole whose round
(`+$22`) is not 0, 2, 4 ... 12, the only values it takes (`$81CF3D`, `$81B9AD`); a crab whose state's low byte is `$FF` (it counts to 5).
The touch handlers (`$819B9E-$819BC1`, `$81B287`, `$81C499`) have no test of their own.
