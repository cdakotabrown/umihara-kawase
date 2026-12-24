# The machine layer: the game's task, save states, rewind

Files: `pc/host.c` (registers, frames, the task), `pc/coro.c` (the stack switch), `pc/state.c` (states, history), `pc/headless.c` and
`tools/check_state.py` (tests). In `c/`: `host_resume_point()` at five loops and `task_resume()` in `c/kernel.c`.

## One frame
`host_wait_vblank` (called by `frame_loop`): `state_wait` → `frontend_checkpoint` (menu, saving, loading, rewinding) → `frame_pass`: draw the
picture, `frontend_frame` (show it, then wait for the moment), read the pads, `nmi_handler` → back to `frame_loop`, which runs the game's
logic at once. A press therefore shows in the picture after next, as on the console; with `host_early` (Enhanced) one picture sooner ([video.md](video.md)). Pace: `host_frame_rate` (60.0988 Hz),
kept by the front end's clock, not by the display.

A logic frame takes one video frame, with one exception: **the game waits for the old song to fade** before it loads the next one
(`while (hw_read8(APUIO3) & 4)` in `music_start_song`; the original waits there too). Then `time_passes` lets video frames go by in the middle of the
logic: 16-19 of them where the title gives way to the demo or a game, and back (0.3 s). `--waits` lists them. The console takes as long: at the
same logic frame of attract mode it polls the port 98,652 times (`build/parity/attract_1.log`), about 18 frames' worth, and then loads the song, 80 frames in all. Measured over 6000 frames
of attract mode and three random games there are no others with the native sound driver (its port writes take no time). With
`make pc SPC700=1` loading takes real time, as on the console: about 75 frames at power-on, 36 for the title song, 70 per field song, and now and then one
extra when a request crosses the end of a frame. There a port access counts as 100 clocks (`PORT_CLOCKS`): with 24 the sound program could
miss a byte, and the game then waited for ever ("the sound program does not answer").

## The task's stack
`yield_frame()` is called from nested menus and loops, so the game's one task has a stack of its own (1 MiB). `coro.c` switches with a few
instructions of assembly:

| system | how | tested |
|---|---|---|
| x86-64 Linux | assembly: callee-saved registers, x87 and SSE control words | yes, gcc and clang, also with ASan |
| x86-64 Windows | the same, plus rdi, rsi, xmm6-15, 32 bytes of home space, and StackBase, StackLimit and DeallocationStack in the TIB (without them `__chkstk` or an exception would fail) | the checks under Wine; on one real Windows PC by playing for some minutes |
| ARM64 Linux, macOS | x19-x30, d8-d15 | only the switch itself, in a CPU emulator (unicorn); assembles for both |
| x86-64 macOS | as Linux | assembles only |
| ARM64 Windows, MSVC | fibers | no |
| anything else, or `-DCORO_PORTABLE` | ucontext (fibers on Windows) | yes, Linux and Wine |

ARM64 by review against the AAPCS64 and Apple's additions: x19-x28, the frame pointer, the link register and the low halves of v8-v15 are all that a call must
keep; the stack pointer is a multiple of 16 at the switch and at the first instruction of the task; x18, which macOS reserves, is not touched; the frame
pointer starts at 0, so a debugger's backtrace ends. FPCR is not saved, since nothing changes it. Nobody has run the program on an ARM64 machine or on a Mac.

A canary at the end of the stack stops the program with a message if it ever overflows.

## Save states: how the stack is avoided
Bytes of a C stack mean nothing to another build or another platform. Two ways round that were considered: make every yield re-enterable
(about 25 places, most of them several calls deep in menus with cursors, blink counters and half-drawn boxes in local variables), or
run the game again from an earlier moment. This is a mixture:

- **Resume points** (`host_resume_point`, `c/kernel.h`) are the loops where the game spends its time and nothing lives in local variables of
  the loop or of any caller: `title_run`, `stage_run`, `pause_run`, `ending_run`, and power-on. `task_resume(point)` enters the game's flow there; `game_flags`
  says whether a game, a demo or a recording was being played. Memory is all such a state needs.
- **Everywhere else** (logo, menus, name entry, boxes opening, field intro, demonstrations, game over...) the program knows the memory at the last resume point and
  has kept what the task was told since (`Past` in `state.h`): the pads at every vblank, every answer read from `$2143`, and during which
  access to a sound port the extra vblanks fell. Loading puts that memory back and runs the logic again on a fresh stack, without picture
  and sound, which takes well under a microsecond (menus) to some 20 microseconds (play) a frame. It must arrive **at exactly the memory in the file**, byte for byte,
  and must have asked for exactly the recorded answers. Then the stack is right too. If not (another version of the game's logic), the
  state is refused and the running game goes on untouched: until then it waits on the other of two stacks.

The answers of the sound driver are recorded, so its timing does not matter for this. Everything else is a function of memory and pads: nothing in
`c/` keeps state in C variables (`nm` shows none), nothing reads a clock.

A state holds: work RAM, battery RAM, video memory and registers, `view` (widescreen sprites), the pads, the clock, `apu_glue_state` (sound driver and mixer, 70 KB before
packing), and if the task is not at a resume point the earlier memory as a difference plus the recorded input.

### File
`"UMISTATE"`, u32 version, u32 CRC-32, u32 size, then the image packed against zeros and the moment (`put_moment`). Little-endian, fixed-width
fields. **Change `STATE_VERSION` whenever a field changes** in `machine_stream`, `put_moment` or `View`; the sound's
part has its own number. A change of the game's logic needs no new number for states at resume points; others are refused by the comparison.
No assets are in it other than what the game has unpacked into its RAM and VRAM.

### What is refused, and what is only put off
- Loading: "This file is not a saved state."; "This saved state is damaged." (CRC, then every length and count); "... made by an older version of this program,
  which kept them differently. It cannot be loaded any more."; "... made by a newer version ..."; and, when the version fits but the comparison fails, "... made by a
  different version of the game." Nothing changes then.
- A file is written whole or not at all (`file_write`: `<name>.new`, flushed to the disk, then put in place of the old one).
- Saving after more than 400,000 frames (nearly two hours) in one menu without a resume point: "This menu has been open for too long".
- While the game waits for the old song to fade, nobody asks: `frontend_checkpoint` comes up to 0.3 s later.
- In parity runs there are no states.
- A file with a *valid* checksum but invented contents is not defended against beyond memory errors in the loader: the game's own code trusts its RAM.

### Battery RAM
Neither a state from last week nor rewinding may wipe out a recording. If the battery RAM of the moment differs from the present one, the present one stays,
provided that the game cannot tell (its memory comes out the same with it, and it was not writing to it) and no recording is being
played from it. Otherwise, in the replay menu and during a replay, the moment's comes back and `state_replaced_sram` is set, so that the front end can keep a
copy of `umihara.srm`. After rewinding this is settled when the game goes on (`state_settle`); until then `sram` is the old moment's, so the front end
calls `state_settle` before it writes the file at exit.

## Rewind
The last image is kept whole; every logic frame adds the difference to the one before it (XOR, run lengths; 2-4 KB), in a ring of at most 48 MB and 5 minutes.
A step back applies one difference. The task's stack is only rebuilt, as above, when the game goes on. Loading a state does not clear the history: one can rewind to before it.

## A frame that never ends
The original has loops that never end on some data, and freezes. In the program, the loops in `c/` whose end depends on data call `host_busy()` (`c/game.h`),
which counts. After a million turns in one logic frame (`HOST_MOST_TURNS`; normal play stays below 20) the host leaves the task where it is and goes back 60 frames in the rewind
history; if it gets stuck again within a few seconds, 240, 960, 3840 frames, and then it starts over, keeping the battery RAM of the last whole frame. Without a history (rewind
switched off) it starts over at once. The player is told (`host_notice`). No threads or signals, so it works the same everywhere. Not in parity runs: there the C must hang
where the game hangs. `c/line.c` has a way out of its own, which only lets the line go (docs/line.md). A loop that does not call `host_busy()` still
freezes the program. `--stuck-at N` tries it out.

## Measured (23 Dec 2026, this Linux machine under load)
`tools/check_state.py --moments 25`: 31 scenarios, a state at 25 random frames of each, loaded by a new process that goes on for up to 400 frames with the
same input. Memory, picture, sound output and battery RAM of **every** frame equal those of the uninterrupted run:

| | states | bad |
|---|---|---|
| in a field (id 0 and 13 others, among them the bosses `08 3B 3C 3D 3E`). Fields and pauses together: 399 with water in view, 153 with the line out or hooked, 41 dying | 441 | 0 |
| pause | 58 | 0 |
| title | 42 | 0 |
| logo to title, or the title's preparation | 67 | 0 |
| menus from the title, demonstration, field loading and intro, on the way to a field | 68 | 0 |
| after a field: next field, game over | 44 | 0 |
| pause menu, name entry, boxes | 38 | 0 |
| ending: fade, staff roll, what follows | 17 | 0 |

(Replays playing: 7, demos: 9; both are counted under "in a field". The rest of the 925 loads repeat states with other recordings in battery RAM; 0 bad.)
Rewind in the same 31 scenarios, going back 100 frames every 173 and playing them again: equal at every step; also 8300 frames back.
Also at 398 pixels width (all scenarios, 8 moments: 296 loads, first picture included) and with the SPC700 build (56): 0 bad. A state file is the same at every width.

Built one way and loaded another, 0 bad: gcc to clang on Linux (130), Linux to the Windows exe under Wine (78) and back (78). On a real Windows only a state in memory was tried: the stage editor keeps the player's game in one and puts it back. Not tried: ARM64, macOS.

States: 24-155 KB. Saving 1-7 ms, loading 1-9 ms (up to 23 ms under Wine); after 97,000 frames in one menu 40 ms. Rewind: 0.08 ms and about 3.8 KB a frame
in play (one minute: 14 MB; the 48 MB hold about four minutes), a step back 1-2 ms, 11 ms at worst on the loaded machine.

Damaged files (`--damage 60 --moments 4`, `--seed 1` and `2`, build with ASan and UBSan): 3840 files cut, flipped, or changed with a corrected checksum: refused, or loaded and
played on for 60 frames; no memory error, no hang.

Long random play, 40,000 frames each, going back 300 frames every 1373 and playing them again: 7 scripts, equal at every step; and 3 menu-heavy scripts of 24,000 frames.
The same scripts with saving, loading and going back at random (`--stress`), the battery RAM staying as for a player: every moment could be gone on from.
The freeze of `build/hang_12500.sta` (line cast while falling below the map) is gone with the way out in `c/line.c`.

## Running it in parts
`tools/check_state.py --slice K/N --out FOLDER` runs one of N parts of about equal length; `--moments`, `--go-on` and `--jobs` set the amount. With 12 moments and
`--slice 1/8 --jobs 2` a part takes under half a minute; everything with 25 moments took two minutes at 3 jobs, more when the machine is busy. `tools/check_all.py` runs three small parts,
with `--long` all scenarios. For damaged files, with a build of its own:

    make pc PCB=build/state-asan PC_CFLAGS="-std=gnu11 -O1 -g -w -fno-strict-aliasing -fwrapv -fsanitize=address,undefined" PC_LDFLAGS=-fsanitize=address,undefined
    tools/check_state.py --exe build/state-asan/umihara_headless --damage 60 --seed 1 --moments 4 play1 field3C pausemenu menus3 replay attract cleared ending
