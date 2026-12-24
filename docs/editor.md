# The stage editor

Menu (Esc), Extras, Stage editor. The game waits meanwhile, exactly where you left it.

## Building
| | |
|---|---|
| **Blocks** | choose one and drag a box. Begin inside a block of the same kind to make that one larger; edges and corners are drawn by themselves. "Slope" and "Ceiling": drag from one end to the other. "Walls behind her" are scenery |
| **Scenery** | trees, grass, rocks: drag them into the stage. She can stand on rocks |
| **Things** | doors, ladders and creatures. What walks is put on the floor below, what hangs under the ceiling above |
| **Moving** | belts, spikes and ice are painted over blocks; for lifts and pillars drag a column, for bridges a row |
| **Stage** | number, music, time, water, where the doors lead, which creatures come by themselves |

**Select** moves things and pieces: drag a thing; pull a ladder or a lift by its end to make it longer; drag over an empty place to mark a piece, then drag, copy or delete it. The line of the water can be dragged too.

| | |
|---|---|
| right mouse button | erase, whatever tool is chosen |
| wheel; middle button, or Space and drag; arrows | zoom; move the view |
| Ctrl+Z, Ctrl+Y | undo, redo |
| Ctrl+C, Ctrl+X, Ctrl+V, Ctrl+A, Delete | the marked piece |
| R | turn her or a creature round |
| V, E, B, 1 to 5, F | select, erase, blocks, the five lists, the whole stage |
| Ctrl+S, Ctrl+O, Esc | save, the stages, back |

## Trying it out
- **Play** (F5): from the beginning of the stage.
- **Drag Umihara** from the top bar to any place: she plays from there. The stage itself stays as it is.
- Esc brings you back. Her way is drawn into the stage, with a mark where it ended. Rewinding works as in the game.
- **Watch** (F6): she does your last run once more, button by button. Saved with the stage, a run from its beginning stays with it, so that others can watch how it is done.

## Saving
Save writes `mods/My stages/stages/XX.tmj`, and the game has the stage as soon as you leave the editor. The files of the game itself are never changed: "Back to the original" (Stage) deletes yours.
Stages, "Begin a new one" makes a stage of your own; there is room for 14. A door has to lead to it: open the stage before it and choose the new one under "Where the doors lead".
The files are maps for [Tiled](https://www.mapeditor.org) too ([assets.md](assets.md)). If the program is closed with unsaved work, that is there again the next time.

## Limits, all from the original
64 x 64 cells of 8 pixels; about 900 different tiles and 6 sets of colours (the line at the bottom counts them); four kinds of enemies, and some, like the shark, bring a second kind along;
four kinds of lifts and pillars, six of each; four doors; one theme for each stage. Where something does not fit, the bottom line says why. A stage that the game could not play cannot be saved.

## How it is made
| | |
|---|---|
| `pc/stage.h`, `pc/assets_folder.c` | a stage as a document (`StageDoc`), read from and written to the files; its pictures |
| `pc/stageart.c` | learns from the game's own stages how blocks, slopes, belts and doors of a theme are drawn. Nothing of it is in the source: it needs the player's files |
| `pc/stageedit.c` | every change to the document, and undo. Knows nothing of windows |
| `pc/ui_editor.c` | the window |
| `host_field_alone` (`c/kernel.c`) | the game plays one stage by itself, and says when the attempt is over |

While a stage is tried out, the player's game is a saved state in memory, and its recordings are kept apart; neither is written to a file until it is back. A run is the buttons of each frame, which is enough: the game does the same again.

`stage_spoilt_pair` (`pc/assets.c`) keeps one trap away that the original stages never walk into: a pillar or lift too close to a creature would take a part of its mark, what is left means "she starts here", and the game would hang.

Tests: `tools/check_editor.py` (random work, all of it undone and redone, written and read; the stages that come of it played; every stage of the game the same after rewriting) and the group `editor` of `tools/check_frontend.py` (the window, with a scripted mouse).
