# Umihara Kawase: working guide

Goal: understand the game and write **readable C** for it, each routine checked against the real ROM.
Slow LoROM, 1 MiB, code runs in banks `$80 $81 $82 $9D`. Hand-written 65816. DBR is usually the code bank, D varies.
`src/bank*.s` is generated from the ROM + coverage data and rebuilds the ROM exactly. Lines ending in `?` were never
executed in our runs (decoded statically, M/X widths may be wrong). Never edit `src/bank*.s` or `cfg/snes.cfg` by hand.

## Known so far
- `$808000` boot, `$8081AC` NMI, `$808433` IRQ, frame loop `$8080E8`.
- Cooperative multitasking: four tasks, stack pointers at `$1F00-$1F07`, stacks `$40` apart around `$1E38`. Each frame
  the kernel resumes every task in turn; `func_808178` = yield until next frame. Task 0 starts at `$84DE+1`,
  the others at an idle loop (`$808197`). A routine that yields cannot be function-tested as a whole.
- Objects dispatch through method tables: `jsr ($0000,x)`, `($0002,x)`... with X = a class/state descriptor in ROM.
- `$0200` frame counter (NMI), `$0201` NMI flags, `$0240/$0242` pads 1/2 held, `$0280-$02F1` VRAM DMA queue
  (7-byte entries, end pointer `$02F2`, `func_808AA4` appends), `$023C` RNG, `$1BE0` OAM shadow,
  `$7E5200` palette shadow, `$7E4000` terrain map (64 bytes per row), `$1A04/$1A06` sound request, `$700000` SRAM (replays).
- `func_81D346` = random_next, `func_818858` = terrain_solid_at: see `c/terrain.c`, the style model.

## Files (one owner per area; write only your own)
- `c/<area>.c`, `c/<area>.h`, `c/tests/<area>.c`; `docs/<area>.md`
- `cfg/labels.d/<area>.txt`: `80E29E name ; comment` (CPU address, assembler-safe unique CamelCase name)
- `cfg/ram.d/<area>.txt`: `<hex addr> <hex size> <name> ; comment` (only when sure it is global, not per-task or per-object)
- `cfg/entries.d/*.txt`: code only reachable through tables or pushed addresses. After changing anything in `cfg/`: `make disasm && make`.

## Checking
`python3 tools/functest.py <area> [test name] [--deps terrain,...]`. See `c/tests/test.h`.
Captures are cached; NODATA: try `--recapture --scenario random,replay,play2 --frames 15000`. Emulator runs are
queued machine-wide, so don't start loops of them. `tools/lua/watch.lua` logs writers of WRAM bytes (see header).
Calls into another area: declare the function in your .h as extern with the address in a comment and stub nothing;
if the test needs it, `--deps` or port the leaf yourself as static.

## Style
Real names, structs for objects, enums for states, units in comments (e.g. 1/256 pixel). Explain *what the game does*.
No register names as variables, no gotos mirroring branches. Put the original address above every function.
Preserve quirks and mention them. Be honest: mark guesses "probably", list what is untested and why.

## State of the C
- Everything is written and runs as a program (docs/playing.md). docs/coverage.md lists every routine with the checks that compare it with
  the original; `tools/check_all.py` runs them all (`--long`: the full amount; how long it takes: [README.md](../README.md)).
- `functest.py all` links every area. The main flow, boot, NMI and screens that wait for frames are compared as a whole program by
  `tools/pclockstep.py` (docs/parity.md).
- Scenarios `fieldNN` force stage id NN (`$025B`), which reaches much that attract mode and stage 0 do not.
- `build/cap/` holds the captures; some were made by hand (`tools/capture/`, `c/tests/objects_capture.py`) and `--recapture` would lose
  those. `make clean` keeps them.
- `tools/check_*.py`, `tools/fuzz/run.sh` (line, objects, enemies): C against ROM code in an interpreter, for what play does not reach.
