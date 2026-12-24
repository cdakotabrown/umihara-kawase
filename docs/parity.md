# Parity: the C against the running game

`tools/pclockstep.py` plays the original in Mesen and the native build with the same input, and compares their memory after every **logic frame**:
the stretch between two waits for the next frame (task 0 enters `YieldFrame`, `$808178`). `tools/check_*.py` and `tools/fuzz/` compare single routines on invented
situations; this compares the whole program in situations that really follow from each other.

```
make -j3 pc PCB=build/parity_bin
tools/pclockstep.py --exe build/parity_bin/umihara_headless --out build/parity_my --scenario all --seeds 1-3 --shots every:200 --reuse
build/parity_bin/umihara_headless baserom/umihara.sfc --parity build/parity_my/play_1.log       # replay one log by hand, a second or two
```

## How it works

1. Mesen runs the ROM with a scenario of `cfg/scenarios.json` (scripted keys, seeded random keys, changes to memory) and `tools/lua/u_lockstep.lua`. The log it
   writes holds everything that comes from outside the main program: the pads as read, the sound CPU's answers (`$2143`), changes the scenario makes
   to memory, and the uploads that happened while the logic was still busy. After each logic frame it holds a hash of `$0000-$1FFF`, and
   every 10th frame also of the rest of WRAM, VRAM, CGRAM, OAM and battery RAM. The header of the Lua file describes every line.
2. The native build replays the log (`pc/parity.c`) and stops at the first hash that differs, or when the program asks the sound CPU more or less often than
   the game did.
3. The tool then finds the first differing frame exactly, dumps both memories there, and lists the bytes with their names and the ROM code that wrote them last.
4. `--shots every:N` compares the picture of every Nth logic frame, all 256x224 pixels.

`--reuse` takes the game's log from an earlier run if neither scenario, seed, length nor probe has changed: after a change in the C only the native side runs.
`PARITY_TRACE=1` prints where a run gets to (field, lives, clock). If the program does not finish in time, SIGTERM makes it print its call stack (Linux): `PARITY HANG`.

### Uploads in mid-logic
The original lags now and then, mostly while it feeds a song to the sound CPU, sometimes in the replay menu. The NMI then interrupts it, and if a finished
frame is pending, uploads it at that point: the queue is emptied, "already uploaded" bits are set. The native build never lags, so in parity mode it repeats
those uploads. The log says where the game was interrupted, and `host_long_work(from, to)` marks the matching place in the C (nothing in a normal build).
The place is only taken if the queue is as long there as it was in the game. An upload whose place is not marked is repeated at the end of that logic frame. If
working memory then differs, the run fails; if only video memory differs, that proves nothing, and the result line counts the check as "not comparable".

One quirk of the original shows up this way and is reproduced: a vblank inside `VramQueueAdd` empties the queue, but the routine then stores the new end behind
the zero, so everything queued until the next vblank is lost.

### Pictures
The game needs time for its logic, the native build does not, so a few pictures differ although state and video memory are the same. They are not excused, but
held against a second picture that the native build draws right after the upload, before its next logic frame (`PARITY_BEFORE`):
- **late**: the sound CPU kept the program waiting until the beam was at a line that the probe logs. Down to it the game's picture must be the one from before (old water
  line and waves). Below it old and new settings are mixed; only that part is not compared.
- **screen off**: right after this frame the program turns the screen off (the probe logs it). Ours is black from the top; the game's must be the one from before down to
  some line, and black below.
Any other difference fails the run and leaves `<folder>/<run>_shots/<frame>_diff.png`.

## Scenarios (`cfg/scenarios.json`)

| names | what happens |
|---|---|
| `random` `play` `play2` `fieldNN` | random keys from the title or from the start of one field |
| `attract` | no keys: title, demos, title |
| `replay` `menus` | the replay menus; `menus` (`MONKEY`) presses keys that make sense on the screen that is up: pause, save, name, title, load |
| `doors` `doors1` `boss` `ending` `timeout` `short` `gameover` `clock` | the way through the game by first or second doors to the staff roll; the clocks; the secret 5-minute game |
| `tour1-7` | the 49 fields, 700 frames each, from where the girl starts |
| `sweep1-7` `bosses` | the same fields, but every 130 frames she is put somewhere else (`SWEEP`), usually near a creature, so that all of the field wakes up |
| `bite1-7` `bitebosses` | as `sweep`, and creatures are put in the way of the flying hook (`BITE`), so that the catching, dizzy and reeling code runs |
| `tear1` `tear5` | as `bite`, and the line is made too short now and then (`TEAR`), so that it snaps |
| `walls_*` | the girl is moved with her line out, which leads it through walls. A hard test for `c/line.c`; two of the three end in a freeze of the original |
| `safe1` `safe2` | the six boss fields for 5000 frames each; creatures do not hurt her (`SAFE`), so the fights go on, and few of them are caught (`BITE`) |
| `files` | keys that save, rename and delete recordings on the replay menu |
| `watch` | saves a recording after a game over, plays it from the title, pauses in it, goes on, stops it (from `checks`) |
| `freeze` | recorded keys without any changes to memory, after which the original freezes in ordinary play (`docs/line.md`) |

If the original freezes, its log ends there; the C must then hang in the next logic frame, and the result says so. (Outside parity mode the program gets out: `docs/line.md`.)

The result lists the fields a run really got to, and a tour that misses one of its fields fails. (Before that check, dying restarted the count of `STAY`, and the
tours saw only half of the fields they name.)

## What is not compared

| WRAM | why |
|---|---|
| `$80-$FF` | scratch of whatever routine runs. Exception: while the replay menu waits in a list, `$D0-$DB` (without `$D6/$D7`) and `$E0/$E1` hold the list and are compared |
| `$0200` | counts NMIs, lag included; only the frame loop's wait reads it |
| `$190C`, `$190E-$191A`, `$191C` | the sound driver's loop variables while it loads a song |
| `$1E00-$1FFF` | the task stacks and saved stack pointers. The C has its own stack |

Also not compared: the sound CPU's memory (`docs/sound.md` has its own check) and timing within a frame.

**Evidence.** With `SCRAMBLE="0-FFFF"` the probe fills all of these except the stacks with random bytes after every pad read, *in the original*. If anything
depended on them, the original would play differently.
- Seed 1 of `tour1`, `bosses`, `ending`, `bite2`, `tear5` and `attract`: the game's log is the same, line for line, for the whole run. So in play nothing depends on them.
- `menus`, `watch`, `files`: the same with `$0200` and the sound driver's bytes scrambled (`menus` and `watch`), but **not** with `$80-$FF`. The replay menu keeps locals there from frame
  to frame, for example the page to call at `$96` (`$82AB2A`), and the original even crashes when that is overwritten. In the C these are C variables, so there is
  nothing at `$96` to compare. What they lead to (`$5400` screen buffer, video memory, battery RAM) is compared. The list and its cursor do have a fixed place in the C too and are compared (`M`).
- The list used to hold `$190C-$191C` as one block. This test showed that `$191B` matters (it is copied into the sample lists, `$1941...`), so it is compared now, as is `$190D`.

`$8C-$8F` are scratch that is seen after all: when a torn-off hook falls off the map, its last picture is made from what other routines left there, and that shows in
`$022C`. The C leaves the same there (`LEFT_POSITION` in `c/metasprites.c`), except in classes that no field uses.

## Results

Every scenario, seeds 1-3: all pass. Each cell: logic frames identical · pictures identical / compared (every 200th logic frame). "freeze": the original itself hangs after
these frames, and the C hangs in the next one. "late", "screen off": see Pictures. In `attract`, `play2`, `files` and `freeze` the keys are fixed or hardly random: their seeds are nearly the same run.

| scenario | video frames | seed 1 | seed 2 | seed 3 |
|---|---|---|---|---|
| `random` | 6000 | 5543 · 27/27 | 5573 · 27/27 | 5825 · 29/29 |
| `attract` | 16000 | 14446 · 71/72 (1 screen off) | 14446 · 71/72 (1 screen off) | 14446 · 71/72 (1 screen off) |
| `play` | 6000 | 5561 · 27/27 | 5564 · 27/27 | 5560 · 26/27 (1 late) |
| `play2` | 6000 | 5627 · 28/28 | 5627 · 28/28 | 5627 · 28/28 |
| `replay` | 6000 | 5568 · 27/27 | 5580 · 27/27 | 5577 · 26/27 (1 late) |
| `field06` | 6000 | 3856 · 19/19 | 4171 · 20/20 | 4123 · 19/20 (1 late) |
| `field08` | 6000 | 4736 · 23/23 | 4724 · 23/23 | 4724 · 23/23 |
| `field10` | 6000 | 5501 · 27/27 | 5376 · 26/26 | 5215 · 26/26 |
| `field24` | 6000 | 4487 · 22/22 | 4621 · 23/23 | 4619 · 23/23 |
| `field30` | 6000 | 4740 · 23/23 | 4827 · 24/24 | 4743 · 23/23 |
| `tour1` | 9000 | 6775 · 33/33 | 6676 · 31/33 (1 late, 1 screen off) | 6667 · 33/33 |
| `tour2` | 9000 | 6848 · 34/34 | 6596 · 32/32 | 6701 · 32/33 (1 late) |
| `tour3` | 9000 | 6566 · 32/32 | 6545 · 32/32 | 6698 · 33/33 |
| `tour4` | 9000 | 6355 · 31/31 | 6672 · 33/33 | 6543 · 32/32 |
| `tour5` | 9000 | 6561 · 32/32 | 6421 · 31/32 (1 late) | 6423 · 32/32 |
| `tour6` | 9000 | 6593 · 32/32 | 6355 · 31/31 | 6484 · 32/32 |
| `tour7` | 9000 | 6793 · 33/33 | 6799 · 32/33 (1 late) | 6782 · 33/33 |
| `doors` | 20000 | 14191 · 70/70 | 14125 · 70/70 | 14044 · 69/70 (1 screen off) |
| `doors1` | 20000 | 12902 · 64/64 | 13023 · 65/65 | 13402 · 65/67 (2 screen off) |
| `boss` | 9000 | 7189 · 35/35 | 7353 · 36/36 | 7345 · 36/36 |
| `ending` | 12000 | 10575 · 52/52 | 10584 · 52/52 | 10570 · 52/52 |
| `timeout` | 20000 | 16274 · 81/81 | 16082 · 80/80 | 16415 · 81/82 (1 late) |
| `gameover` | 6000 | 5487 · 27/27 | 5221 · 26/26 | 5192 · 25/25 |
| `short` | 11000 | 10002 · 50/50 | 9867 · 49/49 | 9995 · 49/49 |
| `menus` | 30000 | 22285 · 110/111 (1 screen off) | 21119 · 103/105 (1 late, 1 screen off) | 22006 · 109/110 (1 late) |
| `clock` | 6000 | 5428 · 27/27 | 5415 · 27/27 | 5419 · 27/27 |
| `walls_doors` | 20000 | 2534 · 12/12 (freeze) | 11171 · 53/55 (freeze, 2 screen off) | 1881 · 9/9 (freeze) |
| `walls_ending` | 12000 | 10251 · 51/51 (freeze) | 10464 · 52/52 | 10533 · 52/52 |
| `walls_timeout` | 20000 | 15593 · 76/77 (1 screen off) | 14444 · 72/72 | 1879 · 9/9 (freeze) |
| `sweep1` | 14500 | 10715 · 53/53 | 10427 · 52/52 | 10755 · 52/53 (1 late) |
| `sweep2` | 14500 | 10275 · 51/51 | 10688 · 52/53 (1 late) | 10535 · 51/52 (1 late) |
| `sweep3` | 14500 | 10719 · 53/53 | 10717 · 53/53 | 10726 · 52/53 (1 late) |
| `sweep4` | 14500 | 10256 · 51/51 | 10702 · 53/53 | 10361 · 50/51 (1 late) |
| `sweep5` | 17000 | 11711 · 58/58 | 11402 · 57/57 | 11915 · 57/59 (2 late) |
| `sweep6` | 17000 | 11879 · 59/59 | 11675 · 58/58 | 12502 · 61/62 (1 late) |
| `sweep7` | 14500 | 10478 · 52/52 | 10496 · 52/52 | 10351 · 50/51 (1 late) |
| `freeze` | 15000 | 12521 · 62/62 (freeze) | 12521 · 62/62 (freeze) | 12521 · 62/62 (freeze) |
| `bosses` | 24000 | 18439 · 92/92 | 19464 · 97/97 | 18878 · 94/94 |
| `bite1` | 14500 | 10443 · 52/52 | 10733 · 53/53 | 10430 · 52/52 |
| `bite2` | 14500 | 10679 · 53/53 | 10562 · 52/52 | 10728 · 53/53 |
| `bite3` | 14500 | 10578 · 52/52 | 10699 · 53/53 | 10717 · 53/53 |
| `bite4` | 14500 | 10648 · 53/53 | 10810 · 54/54 | 10386 · 51/51 |
| `bite5` | 17000 | 11719 · 58/58 | 11882 · 59/59 | 11853 · 59/59 |
| `bite6` | 14500 | 10459 · 52/52 | 10393 · 51/51 | 10384 · 51/51 |
| `bite7` | 14500 | 9845 · 48/49 (freeze, 1 late) | 11238 · 56/56 | 10735 · 53/53 |
| `bitebosses` | 24000 | 17157 · 85/85 (freeze) | 17673 · 88/88 (freeze) | 18715 · 93/93 |
| `tear1` | 14500 | 10690 · 53/53 | 10737 · 53/53 | 10703 · 53/53 |
| `tear5` | 17000 | 11315 · 55/56 (1 late) | 11825 · 59/59 | 11846 · 59/59 |
| `watch` | 6500 | 5517 · 27/27 | 5519 · 27/27 | 5506 · 27/27 |
| `files` | 6000 | 5627 · 28/28 | 5627 · 28/28 | 5627 · 28/28 |
| `safe1` | 23000 | 18233 · 91/91 | 17792 · 88/88 | 18492 · 92/92 |
| `safe2` | 23000 | 18344 · 90/91 (1 screen off) | 18583 · 92/92 | 18273 · 90/91 (1 late) |

156 runs, 1,523,497 logic frames; 7503 of 7538 pictures identical, 22 late, 13 screen off.

The last complete run, on 23 December 2026 with the stage editor, mods and Reel while steering in the program, compared twice as many pictures (every 100th): the same number of
logic frames, all identical; 15,100 of 15,158 pictures identical, 32 late, 26 screen off.

## Bugs this found
In the C:
- after the last miss `StageId` was cleared too (`$8085B8` is an 8-bit write there and a 16-bit one after the ending)
- the original bug that puts task 0 into bank `$00` after a field is cleared with no time left (`$8085F1`: `jsr` to a routine that ends in `rtl`; `in_bank_0` in `c/kernel.h`)
- what `body_move`, `body_blocked`, `point_move`, `body_drift` and the camera leave in `$8C-$8F` (above)
- by the owners of the other files, from these logs: 8-bit multiplications of the line, the stretch in `line_pull_player`, the order in `replay_menu_run`

In the test itself, not in the C: uploads repeated at the wrong place, logs that went on after the end, tours that saw only half of their fields, a scenario that moved the girl with
her line out (the original freezes then).

## What remains
- **Timing** is not compared: how long the original lags, and the part of a late picture below the beam.
- **The sound CPU** is not part of this: the program gets the answers the original got (`docs/sound.md`).
- **Pictures** are compared every 200th or 100th logic frame, not all of them. Video memory is compared every 10th.
- **Not reached by any scenario**: object and mover classes that no field uses, and rare moments of others (an enemy's rubble, a froglet, crumbling floors).
  `docs/coverage.md` lists every C function with the checks that ran it. Those functions are only compared one by one, on invented situations.
- A run proves the paths it takes, no more. The keys are random or scripted; nobody has compared a whole game played by a person.
