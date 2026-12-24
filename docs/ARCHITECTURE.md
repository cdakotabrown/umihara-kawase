# Architecture

The game is readable C working on a copy of the console's memory. No Super Famicom processor is emulated. The player's ROM is read once,
and every start after that uses the ordinary files in `assets/`, with the player's mods laid over them.

![Buttons go from the window to the host, which runs one frame of the game's logic; the logic changes the memory, the renderer draws the memory, and picture and sound go back to the window. The ROM is read once and written out as ordinary files.](architecture.svg)

Follow the pink line: buttons go in at the top, the logic changes the memory, and the picture and sound come back to the window. That loop runs
60.1 times a second. Dashed grey steps are the hand-back to the host, loading, and saving.

## What happens in one frame

The host (`pc/host.c`) does the same steps in the same order every time. A button press shows in the picture after next, as on
the console; the Enhanced style draws the finished frame at once, one picture sooner ([ENHANCED.md](ENHANCED.md)).

1. **Safe moment.** Menu, saving, loading and rewinding happen only here.
2. **Draw.** The renderer turns the memory into a picture.
3. **Show and wait.** The window shows it and keeps the pace by its own clock.
4. **Read the pads**, as late as possible.
5. **Vertical blank.** The game copies new tiles, sprites and colours to video memory.
6. **Game logic.** Girl, line, enemies, platforms and camera move one step.

## How it is compared with the original

The same key presses go into the port and into the real game running in the Mesen emulator, and their memory is compared after every frame of
logic: 1,523,497 frames in 52 scenarios, three runs each, all identical. Of 15,158 pictures 15,100 are identical; the other 58 differ only in when
the original drew them. 99.1 % of the original's decoded instructions ran inside a comparison that passed. What is not compared, and why:
[parity.md](parity.md) and [coverage.md](coverage.md).

## Where each part lives

| part | files | more |
|---|---|---|
| Frame loop, stage flow | [`c/kernel.c`](../c/kernel.c) | [`docs/kernel.md`](kernel.md) |
| Girl and fishing line | [`c/playermove.c`](../c/playermove.c), [`c/line.c`](../c/line.c) | [`docs/playermove.md`](playermove.md), [`docs/line.md`](line.md) |
| Enemies, small creatures | [`c/objects.c`](../c/objects.c), [`c/enemies.c`](../c/enemies.c), [`c/critters.c`](../c/critters.c), [`c/smallbody.c`](../c/smallbody.c) | [`docs/objects.md`](objects.md), [`docs/critters.md`](critters.md), [`docs/smallbody.md`](smallbody.md) |
| Terrain, moving platforms | [`c/terrain.c`](../c/terrain.c), [`c/movers.c`](../c/movers.c) | [`docs/terrain.md`](terrain.md), [`docs/movers.md`](movers.md) |
| Fields, camera, doors, drawing sprites | [`c/fields.c`](../c/fields.c), [`c/scene.c`](../c/scene.c), [`c/metasprites.c`](../c/metasprites.c) | [`docs/fields.md`](fields.md), [`docs/scene.md`](scene.md), [`docs/metasprites.md`](metasprites.md) |
| Title, status, replays | [`c/hud.c`](../c/hud.c), [`c/replay.c`](../c/replay.c), [`c/replaymenu.c`](../c/replaymenu.c) | [`docs/hud.md`](hud.md), [`docs/replay.md`](replay.md), [`docs/replaymenu.md`](replaymenu.md) |
| Host | [`pc/host.c`](../pc/host.c), [`pc/coro.c`](../pc/coro.c) | [`docs/state.md`](state.md) |
| Save states and rewind | [`pc/state.c`](../pc/state.c) | [`docs/state.md`](state.md) |
| Renderer | [`pc/video.c`](../pc/video.c) | [`docs/video.md`](video.md) |
| Sound | [`c/sound.c`](../c/sound.c), [`c/spcdriver.c`](../c/spcdriver.c), [`pc/native_sound.c`](../pc/native_sound.c) | [`docs/sound.md`](sound.md) |
| Window, menu, controls | [`pc/window.c`](../pc/window.c), [`pc/menu.c`](../pc/menu.c), [`pc/settings.c`](../pc/settings.c), `pc/ui_*.c` | [`docs/playing.md`](playing.md) |
| Enhanced: retry, clocks, best times | [`pc/ui_enhanced.c`](../pc/ui_enhanced.c) | [`docs/ENHANCED.md`](ENHANCED.md) |
| Stage editor | [`pc/ui_editor.c`](../pc/ui_editor.c), `pc/stageedit.c`, `pc/stageart.c` | [`docs/editor.md`](editor.md) |
| Assets as files, mods | [`pc/assets.c`](../pc/assets.c), `pc/assets_*.c`, [`pc/ui_mods.c`](../pc/ui_mods.c) | [`docs/assets.md`](assets.md) |
