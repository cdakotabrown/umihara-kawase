# Umihara Kawase for the PC

A native port of **Umihara Kawase** (海腹川背, Super Famicom, TNN / NHK SC, 1994) for Windows, Linux and macOS. The game's logic is readable C,
written from the original's machine code and compared with it routine by routine and frame by frame. No Super Famicom is emulated: neither its
processor nor its sound processor runs in the program.

**You need your own ROM.** Nothing of the game is in this folder or in the packages. At its first start the program asks for the ROM
(Umihara Kawase, Japan, 1 MiB, SHA-1 `c4da5c1aaf998f0c7114adff0436246728a2139e`), writes its pictures, music and stages as ordinary
files into the folder `assets`, and never needs the ROM again.

## Playing
Start the program and drop the ROM on its window. Arrows walk and aim, Z jumps, X throws the line, Enter pauses, Esc opens the menu, F1 helps.
A controller works at once. The rest is in [docs/playing.md](docs/playing.md): all keys, your files, settings, the command line, and what to do when
something is wrong.

There are two play styles. **Enhanced**, the normal one, has a wide picture, retry, rewind, steady water and less delay after a button; **Original**
is as on the console. The game's logic is the same in both; one option of Enhanced, off at first, lets you reel while steering ([docs/ENHANCED.md](docs/ENHANCED.md)). In both: saving by itself, saved states, screenshots, keys and buttons of your choice, and:
- a **stage editor**: build stages with the mouse, drop Umihara anywhere and play from there ([docs/editor.md](docs/editor.md));
- **mods**: the game's graphics, stages and sounds are PNG, WAV, Tiled and JSON files, and a folder in `mods/` replaces any of them ([docs/assets.md](docs/assets.md)).

## Building
A C compiler (gcc or clang) and SDL2 2.0.18 or later are enough. No ROM is needed to build.

**CMake, all systems**, from this folder:
```
cmake -B build/cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build/cmake
```
| system | before that |
|---|---|
| Debian, Ubuntu | `apt install cmake gcc libsdl2-dev` |
| Fedora | `dnf install cmake gcc SDL2-devel` |
| macOS | Xcode's command line tools, `brew install cmake sdl2` |
| Windows, MSYS2 (UCRT64 shell) | `pacman -S mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,SDL2}` |
| Windows, Visual Studio | the component "Clang for Windows"; `-T ClangCL`, and `-DCMAKE_PREFIX_PATH=<unpacked SDL2-devel-VC>` |

Without an SDL2 on the system, `-DUMIHARA_FETCH_SDL2=ON` downloads its source and links it into the program.

**make, on Linux**: `make pc` gives `build/pc/umihara` and `build/pc/umihara_headless` (no window, for tests); `make windows` gives
`build/pc-win/umihara.exe` with MinGW-w64, one file that needs only DLLs of Windows (paths: `MINGW_ROOT`, `SDL2_WIN`); `make package` makes the
two archives in `build/dist/` and checks them. This one needs the ROM, to prove that nothing of it is inside.

| built and run | how |
|---|---|
| Linux x86-64, gcc and clang | every check below |
| Linux x86-64, the package | needs glibc 2.34 or later (Ubuntu 22.04, Debian 12, Fedora 35); run on a newer one only |
| Windows x86-64, MinGW-w64, by make and by CMake | the window tests under Wine; the package by make also on one real Windows PC |
| macOS, ARM64, MSYS2, Visual Studio | **not tried**: the code is written for them, nobody has built it there |

## How it is verified
The ROM is the reference for everything. `make test` runs a short form of all checks (a minute and a half on
24 processors, five minutes when they are busy), `make test-long` the full one and the game from five different compilers. Both need the ROM as `baserom/umihara.sfc`; those that watch the real game also need the Mesen2 of `tools/setup.sh`.

- **Routines**: `tools/functest.py` runs the C on registers and memory captured from the running game and compares every byte it leaves.
  `tools/fuzz/` and `tools/check_*.py` do the same with invented situations, the ROM's own code running in a small interpreter beside the C.
  99.1 % of the original's decoded instructions (32,377 of 32,667) ran inside a comparison that passed, here or in the next item. The reason for each
  of the rest: [docs/coverage.md](docs/coverage.md).
- **The whole game**: `tools/pclockstep.py` plays the same keys in the program and in Mesen2 and compares memory every logic frame, and pictures:
  [docs/parity.md](docs/parity.md).
- **Sound**: the driver's writes to the sound chip, in order, against the original program's: [docs/sound.md](docs/sound.md).
- **Picture, states, assets, window**: [docs/video.md](docs/video.md), [docs/state.md](docs/state.md), [docs/assets.md](docs/assets.md), [docs/editor.md](docs/editor.md), `tools/check_frontend.py`.
- **Compilers**: `packaging/compare_builds.py`: gcc, clang, unsigned `char` as on ARM, address and undefined behaviour sanitizers, and the Windows
  program under Wine give the same memory, picture and sound for the same keys.

`make` alone disassembles your ROM into `src/`, builds the ROM again from that and compares the two byte for byte (needs `tools/setup.sh`).

## Layout
| | |
|---|---|
| `c/` | the game: objects, line, terrain, fields, menus, sound driver. `game.h` maps the original's memory |
| `c/tests/` | what `functest.py` calls |
| `pc/` | the machine under it: window, menu, settings, renderer, mixer, states, assets, stage editor |
| `docs/` | how the game and the program work: [the list](docs/README.md), or begin with the [drawing of it all](docs/ARCHITECTURE.md) |
| `tools/` | the checks, and programs that found things out |
| `cfg/`, `src/` | names, and which bytes are code; the disassembly, which `make disasm` writes to `src/` from your ROM (not in git) |
| `packaging/` | packages, and the checks that nothing of the ROM is in them |
| `baserom/`, `build/` | your ROM; everything that is made. Neither is in git |

## Licences
This project's own code and documents: MIT ([LICENSE](LICENSE)). The licence does not cover the game.

The program contains [SDL2](https://libsdl.org) (zlib licence), a small part of LakeSnes (MIT, `pc/lakesnes`) and glyphs of the
font named in `pc/font/OFL.txt` (SIL Open Font License). Umihara Kawase belongs to its makers; this project is not connected with them. The folder
`assets`, saved states and screenshots contain their work: do not pass them on.
