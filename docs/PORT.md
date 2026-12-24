# The PC port: plan and interfaces

Goal: Umihara Kawase as a **native PC program**. The game logic is the readable C in `c/`; no 65816 and no SPC700 is emulated. The player
gives the program their own ROM once; it extracts every asset into a file of its own and never needs the ROM again. That file plus the
program can be copied to another computer (Windows, Linux, macOS; x86-64 and ARM64).

## Rules
- No ROM bytes, and nothing extracted from them, in source, docs or git.
- Parity mode (`host_parity`) is exactly the original's behaviour, at 256x224. Everything the port adds is off there.
- A change in `c/` must pass `make test`; a larger one `make test-long`.
- Tests write to `build/scratch/`, not to `/tmp`, which can be memory. Mesen runs queue for 6 places on the whole machine (`MESEN_SLOTS`).

## Parts and interfaces
| File | Provides |
|---|---|
| `c/*.c` game logic, `pc/parity.*`, `tools/pclockstep.py`, `tools/lua/u_lockstep.lua`, `docs/parity.md` | behaviour equal to the ROM, frame by frame |
| `c/placements.c`, `tools/check_*.py` (not spc), `tools/fuzz/` (not its line files) | the C against ROM code on invented situations |
| `c/line.*`, `tools/fuzz/line.c`, `tools/fuzz/possible.h`, `docs/line.md` | the fishing line: open hangs and differences |
| `c/spcdriver.*`, `c/sound.*`, `tools/check_spc.py`, `pc/native_sound.c` | the sound driver in C plus a native mixer. `native_sound.c` defines the same functions as `pc/snes/apu_glue.c`; when it exists the Makefile uses it, and `c/spcdriver.c`, in place of the SPC700 |
| `pc/assets.c`, `pc/assets.h`, `cfg/assets.txt`, `tools/check_assets.py`, `docs/assets.md` | ROM import, `umihara.pak`, export to PNG/WAV/JSON and back |
| `pc/video.c`, `pc/video.h`, `c/metasprites.c`, camera part of `c/scene.c` | the renderer. Defines the same functions as `pc/snes/ppu.c`, which the Makefile then drops; widescreen |
| `pc/host.c`, `pc/host.h`, `pc/state.c`, `pc/state.h`, `pc/headless.c` | machine glue, coroutine, save states on disk, rewind |
| `pc/window.c`, `pc/menu.c`, `pc/settings.c`, `pc/settings.h`, `pc/osd*.c` | window, input, menu, settings |
| `Makefile`, `CMakeLists.txt`, `packaging/`, `README.md` | builds, packages, tests in one command |

`rom[]` stays the C's address space for assets: `assets.c` fills only the ranges that are data, everything else stays 0.

```c
/* pc/assets.h */   /* err: a sentence for the player */
bool assets_import(const u8 *image, size_t size, const char *pak, char *err, size_t n);  /* checks the ROM (also with a 512-byte copier header), writes the pak */
bool assets_load(const char *pak, char *err, size_t n);                                  /* fills rom[] */
bool assets_export(const char *folder, char *err, size_t n);                             /* PNG, WAV, JSON... from the loaded pak */
bool assets_build(const char *folder, const char *pak, char *err, size_t n);             /* an edited folder -> pak */
/* pc/video.h */
extern int view_width;              /* 256 = original; up to VIEW_MAX. ppu_fb is view_width x 224, XRGB, no gap between rows */
enum { VIEW_MAX = 432 };
/* pc/state.h */
bool state_save(const char *path, char *err, size_t n);   /* both only where host_wait_vblank asks for them */
bool state_load(const char *path, char *err, size_t n);   /* works after a restart, on every platform; refuses other versions */
void state_rewind_enable(bool on);  bool state_rewind_step(void);    /* one logic frame back; false = nothing left */
/* pc/settings.h */ extern struct Settings settings;  bool settings_load(const char *path);  bool settings_save(const char *path);
```
Files of the player (`assets/`, `mods/`, `umihara.srm`, `umihara.ini`, `states/`, screenshots): next to the program if it is writable or already
holds an `umihara.ini` or `umihara.pak`, else in the per-user folder of `SDL_GetPrefPath("", "umihara")`.
