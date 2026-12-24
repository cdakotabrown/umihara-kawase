# Original and Enhanced

The program has two play styles (menu, Game, Play style). **Enhanced** is the normal one; **Original** is as on the console. How they feel to a player
is in [playing.md](playing.md). This is how they are made, and what could still be added.

**The rule: Enhanced does not touch the game's logic.** A recording depends on the field, one flag and the buttons, so any change to movement, enemies or the line
would break it. What `pc/ui_enhanced.c` does to the game is press buttons, choose the pace and load states; what `host.c` and `video.c` do is draw.

| | Original | Enhanced | where |
|---|---|---|---|
| view | 4:3 | wide 16:9, or as chosen; the backdrop stretched over it | `video.c` |
| a button shows | two pictures later | one picture later: 1/60 s sooner | `draw_early`, `host.c` |
| water | flickers in every other frame | steady | `host.c`, `video.c` |
| sprite limit | the console's | none, or as chosen | `video.c` |
| retry, rewind, fast forward | no | yes | `ui_enhanced.c`, `window.c` |
| lost life, door, demonstrations already seen | as they are | after 2/3 of a second at the speed of fast forward; demonstrations are skipped | `enhanced_hurry`, `enhanced_pad` |
| the 30-minute clock, field time, best times | hidden | shown when they matter, always or never | `enhanced_clocks` |
| Start held to skip a field's introduction | pauses the field from the second attempt on, a quirk of the original | does not | `enhanced_pad` |
| saving at each new field and when closing | yes | yes | `enhanced_checkpoint`, `leave` |

- **Original is a mask, not a preset.** A setting it decides has a value for it in `setting_info` (`pc/settings.c`, `LOCKED`), and readers ask `setting_now()`. The
  player's own value stays in `umihara.ini` and counts again in Enhanced.
- It is not `host_parity`, which replays a log of the original for the tests. Original still has no lag frames and loads songs at once.
- An `umihara.ini` from before there were play styles becomes Enhanced and keeps its values. Only `view = original` becomes 16:9: it was the default then,
  written into every file, not a choice.
- Retry is a state in memory, made at the first frame of each attempt. It is only offered if lives, field and clock show that it belongs to the present attempt.

**Checked by** `tools/check_early.py` (pictures, memory and sound) and, in `tools/check_frontend.py`: `retry`, `comes_back`, `styles` (the same buttons leave the same
memory in both), `keeps_line`, `quick_hands`, `displays`.

## Ideas for later
Size: S is small, M medium, L large.
- **Controls** (M): hold or toggle for the line, own buttons for reeling, the right stick casts, quick save on the controller.
- **Rumble** (S) for a bite and a line about to break.
- **Recordings as files** (M): every attempt kept and shared. The battery RAM holds about 6 minutes in all.
- **Practice** (M): start at any of the 49 fields. The original has the code for it, but nothing in its menu leads there.
- **Route map** (M): fields and doors, shown as they are visited.
- **English menus** (S-M): the replay and save menus are in kana; the game's font has A-Z.
- **Assists, off by default** (S): endless lives, no clock, slow motion.
- **The hidden 5-minute game in the menu** (S): today it takes 100 presses of Select on the title.
- **Music packs and picture packs** (M): only the changed files, so that they can be shared.
- **Smooth line at window resolution** (M), **motion between frames at 120/144 Hz** (L, risky: drawing changes game memory).

## Looked at and left out
- Changed physics: late jumps after an edge, a softer line, variable jumps. It would be another game, and recordings would break.
- Shorter door and death code. Going fast does the same without changing what recordings contain.
- Running a frame ahead: she already reacts in the frame that reads the button.
- High-resolution pictures: they need a second renderer.
- Larger battery RAM: `umihara.srm` would no longer fit other emulators.
