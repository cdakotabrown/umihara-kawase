# Original and Enhanced

The program has two play styles (menu, Game, Play style). **Enhanced** is the normal one; **Original** is as on the console. How they feel to a player
is in [playing.md](playing.md). This is how they are made, and what could still be added.

**The rule: Enhanced does not touch the game's logic.** A recording depends on the field, one flag and the buttons, so any change to movement, enemies or the line
would break it. What `pc/ui_enhanced.c` does to the game is hold back a button and load states; what `host.c` and `video.c` do is draw.
One option goes further, and is off until the player chooses it: Reel while steering, below.

| | Original | Enhanced | where |
|---|---|---|---|
| view | 4:3 | wide 16:9, or as chosen; the backdrop stretched over it | `video.c` |
| a button shows | two pictures later | one picture later: 1/60 s sooner | `draw_early`, `host.c` |
| water | flickers in every other frame | steady | `host.c`, `video.c` |
| sprite limit | the console's | none, or as chosen | `video.c` |
| retry, rewind, fast forward | no | yes | `ui_enhanced.c`, `window.c` |
| the 30-minute clock, field time, best times | hidden | shown when they matter, always or never | `enhanced_clocks` |
| Start held to skip a field's introduction | pauses the field from the second attempt on, a quirk of the original | does not | `enhanced_pad` |
| reeling while left or right is held | no | if chosen, see below | `enhanced_pad`, `reel` |

- Both save at each new field and when the program is closed (`enhanced_checkpoint`, `leave`).
- **Original is a mask, not a preset.** A setting it decides has a value for it in `setting_info` (`pc/settings.c`, `LOCKED`), and readers ask `setting_now()`. The
  player's own value stays in `umihara.ini` and counts again in Enhanced.
- It is not `host_parity`, which replays a log of the original for the tests. Original still has no lag frames and loads songs at once.
- An `umihara.ini` from before there were play styles becomes Enhanced and keeps its values. Only `view = original` becomes 16:9: it was the default then,
  written into every file, not a choice.
- Retry is a state in memory, made at the first frame of each attempt. It is only offered if lives, field and clock show that it belongs to the present attempt.

**Checked by** `tools/check_early.py` (pictures, memory and sound) and, in `tools/check_frontend.py`: `retry`, `comes_back`, `styles` (the same buttons leave the same
memory in both), `keeps_line`, `quick_hands`, `displays`.

## Reel while steering
The original reels only while up or down is held alone (`reel` in `c/line.c`); left or right with it stops the line. With `reel_while_steering = on` a side held too
does not count. This changes what a button does, so a recording has to know it. `enhanced_pad` marks the pad with `PAD_REEL` (`c/game.h`), one of the four low bits
that a console's pad always has at 0, only while up or down is held together with a side. The recorder keeps the mark in bit 5 of the buttons, which the original
writes as 0 and ignores when it plays. So:
- every frame of a recording carries what it was played with, whatever the option is when it is watched, and recordings from a console or the ROM never have it;
- runs in the stage editor, saved states and rewinding hold the pad itself, and with it the mark;
- a console or another emulator ignores bit 5: there a recording made with it plays, but goes another way at the first such frame.

Checked by `reel_steers` in `tools/check_frontend.py`, and by the comparison with the original, whose pads never have the mark.

## Ideas for later
Size: S is small, M medium, L large.
- **Controls** (M): hold or toggle for the line, own buttons for reeling (which could use `PAD_REEL`), the right stick casts, quick save on the controller.
- **More rumble** (S): for a bite and for a line about to break. So far a catch and a lost life have it, if it is switched on.
- **Recordings as files** (M): every attempt kept and shared. The battery RAM holds about 6 minutes in all.
- **Practice** (S): start at any of the 49 fields from the menu. The stage editor can already play each of them, but its pages are made for building.
- **Route map** (M): fields and doors, shown as they are visited.
- **English menus** (S-M): the replay and save menus are in kana; the game's font has A-Z.
- **Assists, off by default** (S): endless lives, no clock, slow motion.
- **The hidden 5-minute game in the menu** (S): today it takes 100 presses of Select on the title.
- **Smooth line at window resolution** (M), **motion between frames at 120/144 Hz** (L, risky: drawing changes game memory).

## Looked at and left out
- Changed physics: late jumps after an edge, a softer line, variable jumps. It would be another game, and recordings would break.
- Shorter waits after a lost life or at a door. It was built, by running faster there, and taken out again: the music stopped each time.
- Showing each picture 2 or 4 times to follow a display of 120 or 240 Hz: on a real one of 239 Hz pictures came late and were left out.
- Running a frame ahead: she already reacts in the frame that reads the button.
- High-resolution pictures: they need a second renderer.
- Larger battery RAM: `umihara.srm` would no longer fit other emulators.
