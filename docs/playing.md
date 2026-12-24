# Umihara Kawase on the PC: player's manual

## First start
Start the program and give it your own **Umihara Kawase (Japan)** ROM, a `.sfc` or `.smc` file of 1 MiB (512 bytes more is fine too).
Any of these will do:
- drop the file on the window;
- "Choose a file..." (on Linux this needs `zenity` or `kdialog`; without them, drop the file);
- put the file next to the program, under any name, before starting it;
- `umihara path/to/rom.sfc` on the command line.

The program writes the game's pictures, stages and sounds as ordinary files into the folder `assets`, and never asks for the ROM again. A ROM inside a ZIP must be unpacked first.

## Playing
Reach the door of each field. Cast the line with a direction held; the hook sticks in walls and creatures. While you hang, up lets the line out
and down pulls it in, as long as you hold neither left nor right (see "Reel while steering" below). A hooked creature gets dizzy; reel it in and it goes into the rucksack.

| | keys | controller (by position) |
|---|---|---|
| walk, aim | arrows | direction pad, left stick |
| jump | Z, S or W | lower or upper button (Xbox A, Y) |
| cast, let go | X, A or D | left or right button (Xbox X, B) |
| pause | Enter | Start |
| keep a recording (while paused) | right Shift or Backspace | Select / Back |
| look to the left, right (hold) | Q, E | shoulder buttons |

| the program | keys | controller |
|---|---|---|
| menu | Esc | Guide, or hold Select and Start together for half a second |
| help | F1 | |
| quick save / quick load | F5 / F7 | |
| rewind (hold) | R | left trigger |
| fast forward (hold) | Tab | right trigger |
| retry this field | F2 | pressing the right stick |
| freeze, then frame by frame | P or Pause, then N | |
| screenshot (PNG, the console's own pixels) | F12 | |
| fullscreen | F11 or Alt+Enter | |
| reset (it asks first) | F9 | |

All of these can be changed in the menu under Controls. Esc always opens the menu; only while you try out a stage it goes back to the editor. Letters mean places on an American keyboard; the menu shows
what is printed on yours.

**Enhanced and Original** (menu, Game, Play style). The rules, the physics and the enemies are the same in both, so recordings play in both. The one exception is off until
you choose it: **Reel while steering** (Enhanced; menu, Game) lets up and down work the line while you also hold left or right, which makes swings easier than
the game meant them to be. A recording remembers it, so it plays right with the option on or off; only a real console or an emulator would play it differently.
- **Enhanced**, the normal one: a wide view, steady water, each picture one frame sooner after a button, retry, rewind, fast forward, the clocks.
- **Original**: as on the console. The 4:3 view, its sprite limit and its flickering water, and none of the aids. Settings that Original decides
  are grey in the menu; your own values come back when you return to Enhanced. Saved states, scaling, volumes and keys work in both.

**Retry**: back to the beginning of the attempt, with the lives, score and clock you had then. Rewinding takes a retry back.

**The clocks**: the game gives you 30 minutes in all but never shows them. Once they are used up, doors from field 12 on lead to the last
field, and each lost life costs 20 seconds. The line at the top shows them, the time in this field and your best for it: in the first seconds, in a pause and in
the last minute, or always, or never (Game, Show the clocks). An attempt in which you rewound or loaded a state does not count as a best time.

**The line stays in your hand**: after the menu, a rewind, a loaded state or another window, the game waits until you hold the line button again if she was
hanging on it. Jump goes on without.

**Two players**: the game is for one. The second controller, and keys you give to player 2, do the same as player 1's, for taking turns.
Controls, "Player 2 plays too" switches that off.

**In the menu**: arrows and Enter, a controller, or the mouse with its wheel. Esc or the right mouse button goes back, Page Up and Page Down go
faster (shoulder buttons), Delete (upper button) removes a saved state or a binding. If the controller you play with is unplugged or runs
empty, the menu opens by itself; plug it in again at any time.

| page | what is there |
|---|---|
| Save state, Load state | see "States" below |
| Video | fullscreen, window size, scaling, pixel shape, view width, place of score and time in a wide view, steady water, the console's sprite limit, waiting for the display |
| Sound | volume, music, effects, sample playback, sound delay, sound test |
| Controls | keys and buttons for each player, player 2 plays too, left stick, its dead zone, back to normal |
| Game | play style, saving by itself, the clocks, rewind on or off, fast forward speed (2 to 10 times), pause in the background, rumble (off at first; for a catch and a lost life), reel while steering (off at first) |
| Extras | sound test, stage editor, mods, your folder, about |
| Help | the most useful keys as they are set now |

**Wider picture**: Video, View width shows more of the field to the left and right: 16:10, 16:9, or whatever fits the window. "4:3" is what the
console showed.

**Stage editor**: Extras, Stage editor. Build stages with the mouse, or change those of the game; drop Umihara anywhere and play from there. [editor.md](editor.md)

**Mods**: the game is made of ordinary files, in `assets/`: PNG pictures, WAV sounds, stages, texts. To change something, copy the file into a folder of
your own in `mods/`, under the same name, and change the copy: `mods/Red girl/graphics/girl.png`. It counts at the next start, or at once with Extras, Mods, "Read the files again".
There you also turn mods on and off. What each file is: [assets.md](assets.md).

**States**: a quick save, six slots and "Before loading". Every load first keeps the moment you leave there, so pressing F7 by mistake
costs nothing. Rewinding reaches back up to five minutes.

**By itself** the program saves at the beginning of each new field and keeps the last three. It also saves when you close it in the middle of a game: the next start
offers to go on there. All of these are under Load state. Game, Save by itself switches it off.

A state holds the game's own list of attempts not yet kept (BUFFER in its replay menu), so loading, retrying and rewinding bring back the list as it was
then. Recordings you have kept with Select stay.

If the game's own logic should ever hang, the program goes back about a second and plays on, or starts over if rewind is off. It says so at the
bottom of the picture.

## Your files
They are next to the program if that folder is writable, otherwise in your user folder (`%APPDATA%\umihara`, `~/.local/share/umihara`,
`~/Library/Application Support/umihara`). Menu, Extras shows the folder. `--folder PATH` or the environment variable `UMIHARA_FOLDER` chooses another one.

| | |
|---|---|
| `assets/` | the game's pictures, music and stages, taken from your ROM. Copy it together with the program to move to another computer. Deleted, it is made again from the ROM |
| `mods/`, `umihara.mods` | your changes, a folder for each mod, and which of them are on. `mods/My stages` is what the stage editor saved |
| `unsaved stage.tmj` | what was open in the stage editor when the program was closed; it is offered again there |
| `umihara.pak` | from older versions; not needed once `assets/` is there |
| `umihara.srm` | the cartridge's battery memory: recordings, written within two seconds. `.bak` is the copy from the last start, used if the file is missing or damaged; a damaged one is kept as `.damaged` |
| `umihara.srm.before-load`, `-2`... | your recordings from before a saved state or rewinding brought older ones back. That only happens in the replay menu and while a recording plays. To use one, close the game and rename it to `umihara.srm` |
| `umihara.ini` | settings. A file that is no text is put aside as `umihara.ini.damaged` |
| `states/` | saved states, with a small picture each |
| `umihara.times` | your best time for each field and door, as text: field (hexadecimal), door, frames of 1/60 second |
| `screenshots/` | F12 |
| `gamecontrollerdb.txt` | optional, yours: descriptions of controllers SDL does not know, from <https://github.com/mdqinc/SDL_GameControllerDB> |

Each file is first written whole under another name (`.new`) and then takes the old one's place, so a crash, a power cut or a full disk
leaves the old file or the new one, never half of one. A `.new` file lying about is the rest of such a moment and can be deleted.

## umihara.ini
The menu writes it. You may edit it while the game is closed: `name = value`, `#` starts a comment, and each line says what it takes. Comments and
names the program does not know are kept. A value it cannot use is reported at the start and the normal value counts. Keys have SDL's names
(`Left Shift`, `Keypad 8`, `F5`; `Comma`, `Semicolon`, `Hash` and `Equals` for those characters), buttons SDL's (`a` lower, `b` right, `x` left, `y` upper, `dpup`,
`lefttrigger`, `-righty`...). Up to three keys and two buttons each, separated by commas.

## If something is wrong
- **Crackling sound**: Sound, Sound delay: Safe.
- **The buttons feel late**: Video, Wait for the display: off; Sound delay: Low.
- **Controller not recognised**: put `gamecontrollerdb.txt` next to the program (see above).
- **Pixels of uneven size**: Scaling "Whole steps" with Pixel shape "Square".
- **"Nothing can be saved"**: move the program to a folder of your own.

## Command line
```
umihara [ROM] [--fullscreen] [--folder PATH]
umihara --import ROM PAK          put what is needed of the ROM into one file, for tests and tools
umihara --export PAK FOLDER       write pictures, sounds and maps as ordinary files
umihara --build FOLDER PAK        make a pak from an edited export
```
