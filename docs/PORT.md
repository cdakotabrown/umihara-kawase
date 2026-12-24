# The PC port: rules and parts

Umihara Kawase as a **native PC program**. The game's logic is the readable C in `c/`; no 65816 and no SPC700 is emulated. The player gives the program their own ROM
once; it writes everything it needs into ordinary files in `assets/` and never needs the ROM again. How the parts work together: [ARCHITECTURE.md](ARCHITECTURE.md).

## Rules
- No ROM bytes, and nothing extracted from them, in source, docs or git.
- Parity mode (`host_parity`) is exactly the original's behaviour, at 256x224. Everything the port adds is off there.
- `c/` is the original's logic. What the program needs there and the original does not have is marked "Not in the original" and does nothing in the test programs, which are built
  without `UMIHARA_PROGRAM`.
- A change in `c/` must pass `make test`; a larger one `make test-long`.
- Tests write to `build/scratch/`, not to `/tmp`, which can be memory. Mesen runs queue for 6 places on the whole machine (`MESEN_SLOTS`).

## Parts
The headers say what each part offers to the others.

| part | files | documents, checks |
|---|---|---|
| the game's logic | `c/*.c` | one document for each area; `tools/functest.py`, `tools/fuzz/`, `tools/check_*.py` |
| comparison with the original | `pc/parity.*`, `tools/lua/u_lockstep.lua` | [parity.md](parity.md); `tools/pclockstep.py` |
| the machine under it: frames, registers, the game's task | `pc/host.*`, `pc/coro.*` | [state.md](state.md) |
| saved states, rewind | `pc/state.*` | [state.md](state.md); `tools/check_state.py` |
| renderer, wide picture | `pc/video.*`, `c/view.*`, `c/metasprites.c`, the camera in `c/scene.c` | [video.md](video.md); `tools/check_video.py`, `tools/check_early.py` |
| sound driver and mixer | `c/spcdriver.*`, `c/sound.*`, `pc/native_sound.*` | [sound.md](sound.md); `tools/check_spc.py`, `tools/check_mixer.py` |
| the ROM's data, `assets/`, mods | `pc/assets*`, `pc/ui_mods.c`, `cfg/assets.txt` | [assets.md](assets.md); `tools/check_assets.py` |
| window, input, menu, settings | `pc/window.c`, `pc/menu.c`, `pc/settings.*`, `pc/ui_draw.c`, `pc/ui_input.c`, `pc/ui_files.c`; `pc/ui.h` for all of them | [playing.md](playing.md); `tools/check_frontend.py` |
| Enhanced | `pc/ui_enhanced.c` | [ENHANCED.md](ENHANCED.md); `tools/check_frontend.py` |
| stage editor | `pc/ui_editor.c`, `pc/stageedit.*`, `pc/stageart.*`, `pc/stage.h` | [editor.md](editor.md); `tools/check_editor.py` |
| the program without a window, for the tests | `pc/headless.c` | the head of the file |
| builds and packages | `Makefile`, `CMakeLists.txt`, `packaging/` | [README.md](../README.md); `packaging/make_packages.py`, `packaging/compare_builds.py` |

`rom[]` stays the C's address space for the game's data: `pc/assets.c` fills only the ranges that are data, everything else stays 0.

Two parts have a second version that behaves like the hardware, for comparisons: `pc/snes/ppu.c` (renderer) and `pc/snes/apu_glue.c` with LakeSnes's SPC700 (sound; `make pc SPC700=1`).

Files of the player are listed in [playing.md](playing.md). They are next to the program if that folder is writable or already holds an `umihara.ini` or `umihara.pak`, else in the
per-user folder of `SDL_GetPrefPath("", "umihara")`.
