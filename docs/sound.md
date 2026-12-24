# Sound: `$9D8000-$9DFFFF` and the data behind it

C: `c/sound.c` (main CPU side), `c/spcdriver.c` (the sound CPU's own program), `pc/native_sound.c` (the program's mixer, clock,
settings and sound test). `tools/sound_dump.py list` lists songs, effects and samples, `song N` / `sfx N` / `all` print the
tracks as events.

## Asking for sound

The game uses the wrappers in bank `$80` (`c/kernel.c`): `music_start_song`, `sound_effect` (one request per frame, by
priority), `music_silence`. They call the driver: command to `$1900`, parameter to `$1902`, `jsl $1D8004`. The call returns
when the sound CPU has confirmed, so the big ones stop the game for several frames.

| command | parameter | |
|---|---|---|
| 1 | effect 1-26 | play it |
| 2 | song 1-10 | load and play; nothing happens if it is the current one |
| 3 | 1 | load the effects; forgets the song's samples, which lie behind them. Always done before a new song |
| 4 | 1, 2, 3 | fade out in 16, 64 or 127 ticks, then stop |
| | 4, 5 | half volume (pause), back |
| | 6, 7, 8 | tempo doubled, halved, normal |
| | 9, 10 | stereo, mono |

Port 3 (`$2143`) read back: bit 0 an effect is sounding, bit 1 a song is playing, bit 2 still fading.
Quirk: other parameters for command 4 jump to a random address; the game never sends any. 6-8 are never sent either.

## Songs

| | |
|---|---|
| 1, 2, 4, 6, 7, 8 | fields, looping. Header byte 5 of a field (low 6 bits) picks one. Intro + loop in seconds: 0 + 92, 12 + 84, 1 + 86, 16 + 73, 20 + 70, 38 + 68 |
| 3 | game over, 7 s, once |
| 5 | title, 22 s, once; then silence until the demo |
| 9, 10 | no tracks |

## Effects

Meanings come from the code that asks for them. Request `$1A` and above send driver number `$1A`, 0 too (table
`$8089C9`); the rest are the same in both. A higher priority (`$8089A9`) wins.

| | priority | |
|---|---|---|
| `$01` | `$10` | the hook sticks in terrain |
| `$02` | `$10` | also from the hook's code (`$80C4DE`): probably it bounces off |
| `$03` | `$10` | the line is back or lost |
| `$04` | `$10` | cast |
| `$05`, `$06` | `$20` | the girl is lost; `$06` when squashed |
| `$07` | `$18` | a creature is caught |
| `$08` | `$18` | a hooked creature is dizzy: 4.6 s. Request `$1B` stops it, and only it |
| `$09`, `$0A` | `$18` | the door opens, closes |
| `$0B`-`$13`, `$15` | `$10`-`$15` | creatures and movers. `$0B` splash, `$0D` one appears |
| `$14` | `$10` | nothing asks for it |
| `$16`, `$17` | `$20` | the clock: ticking, warning |
| `$18`, `$19` | `$20`, `$21` | cursor and pause; confirm and 1-up |
| `$1A` | `$FF` | silence |

## Loading (`SoundLoad`, `$9D8236`)

Every packet: data on ports 1-3, then a new token on port 0, then wait until it comes back. The first token is the command
number. "Bytes" below skip token 0, which would end the block.

1. The sequence, a byte at a time on port 2.
2. Samples. The driver keeps a list of what is in sound RAM, one for effects and one for songs (`$1940`, the idle one at
   `$1840`), and compares it with what the new song needs. Port 1 says what follows:
   - `$11`: nothing is loaded; ports 2-3 = where to start.
   - `$FF`: everything needed is there. (Samples no longer needed just stay.)
   - otherwise first 16-bit packets source, destination, size for each sample that must move to close gaps, then `$22` with
     the address for new ones.
   
   Then the missing samples, 3 bytes at a time.
3. Start and loop address of each sample, 16 bits a packet.
4. Per sample two packets: id and envelope; then gain and pitch multiplier (whole and fraction).
5. Token 0, all ports 0.

`SoundInit` (`$9D8008`) sends the program with the boot ROM's protocol: `$9D8808`, blocks `{ u16 length, address, bytes }`,
5600 bytes to `$0700` and the drum kit, 44 bytes, to `$1D20`; start at `$0700`. `c/spcdriver.c` needs of these only the two
headers and the end mark (`$9D8808`, `$9D9DEC`, `$9D9E1C`, 4 bytes each), the drum kit (`$9D9DF0`: 11 times sample id, pan, echo on, key)
and the tables at `$9D994D-$9D99CB`, in sound RAM:

| | |
|---|---|
| `$1841` | 13 words: DSP pitches of the semitones of octave 7, halved, and the next C |
| `$185B` | 4 echo filters of 8 signed bytes |
| `$187B` | gate, 16 values, in 1/128 of the note (+ 1) |
| `$188B` | pan, 21 levels from silent to full |
| `$18A0`, `$18B0` | velocity; volume of commands `90-9F` |

## Data, from `$1DA000`

Seven 24-bit offsets, counted as if the ROM banks were joined (`SoundRomAddress`):

| | |
|---|---|
| 0, 1 | tables of 24-bit offsets: the effects' sequence (one for all), the songs' |
| 2, 3 | sample lists: 16 bytes, 0 = end; for the effects, for each song |
| 4 | offsets of the 28 samples: `{ u16 length, base; }`, then BRR data |
| 5 | offsets of `{ u16 start, loop }`, relative to that base (always `$0010`) |
| 6 | 6 bytes a sample: id, ADSR1, ADSR2, GAIN, pitch multiplier |

A sequence: `{ u16 length, address - 2, phrase table }`, data. Songs go to `$2000` in sound RAM, effects to `$3100`, samples
from `$4800`, the echo buffer at the top.

Sample: 9-byte BRR blocks, 16 PCM samples each; the length is a multiple of 9. Loop point = `loop - $0010` bytes from the start; a sample
that does not loop has it at the end. At DSP pitch `$1000` it plays at 32000 Hz; a note's pitch is the table's, times the sample's multiplier (8.8).

Room: a song's sequence `$1100` bytes, the effects' `$1700`; 16 samples for the effects and 16 for a song, ids unique among both; all samples
must end below `$FF00` - 2 KiB times the echo delay. Nothing checks that. Addresses inside sequences are absolute.

## The sound CPU's program

Two layers, song and effects, each with 8 channels; effects take over a voice while they sound, and use only 6 and 7.
Timer 0 gives 500 steps a second; each adds the tempo to a byte, and every overflow is a tick: `tempo * 500 / 256` ticks
per second.

A song or effect starts with `{ u8 tempo; u8 on[8]; u16 track[8] }`. Effects are found through a table of such headers.
Track bytes:

| | |
|---|---|
| `00-4F` | note (12 per octave), then length in ticks, then gate (high nibble) and velocity (low). After `FE`: a phrase number; inside a phrase, a drum of the kit |
| `50 51 52` | go to; if the counter is 0; if not |
| `60 61 62` | counter = n, + 1, - 1 |
| `70-8F` | noise at frequency 0-31, length, gate and velocity |
| `90-9F` | volume in steps |
| `B0`, `B1-B7` | ADSR; other voice registers |
| `C1 C2` | noise on, off |
| `C4 C5 C6` | echo set-up (5 bytes), on, off |
| `C8 CA` | pitch slide, off |
| `E0 E1 E2 E3` | pan, detune, pan slide, volume slide |
| `E4 E6` | sample, volume |
| `E5 E7` | noise slide, write any DSP register |
| `E8 E9 EA` | vibrato, off, fade-in |
| `EC ED` | tremolo, off |
| `F0`, `FF` | loop point; go back there (in a phrase: its end) |
| `F1 F2 F3` | repeat, first ending, end of repeat |
| `F4 F5` | call, return |
| `F6 F7` | master volume, fade |
| `F8` | stop |
| `F9 FA` | tempo slide, tempo |
| `FB FD` | tie, rest |
| `FC` | transpose |
| `FE EB` | phrases on, off |

Sound RAM: `$0202`/`$0209` tempo and volume (song: + `$10`), `$1D20` drum kit, `$1E00`/`$1E40` sample
directories and `$1E80`/`$1EE0` instruments (effects/songs). All variables: the structs in `c/spcdriver.c`.

Quirks, all kept: a faded song plays on, very quietly; the end of a fade clears "song playing"; an effect's end clears "effect" though its other
channel goes on; inverted pan writes 128 - v; a pass of the program takes 3 ms idle and about 10 ms in a tick, so notes come late by varying
amounts, and when a pass takes more than 9-10 periods (many commands at once, clearing the echo buffer) ticks are lost.

## The program's own sound (`pc/native_sound.c`)

No sound CPU runs. A write to port 0 calls `spc_poll_ports()`, which has the answer ready at once, so a song loads in no time (the
original stands still for 1-1.5 s). `spc_run()` is called when the driver's timer moves on. The driver keeps count of the time the
sound CPU would have taken (`took()`): its DSP writes reach the mixer at those times, and it is not called again before it would have been done.

The mixer computes what LakeSnes's `dsp.c` computes, sample for sample, at 32040 Hz. Settings (`pc/native_sound.h`): volume of song and
effects (a voice belongs to whoever set its volume last), interpolation (Gaussian as in the DSP, cubic, none), output rate (Kaiser-windowed sinc, 32 taps;
at 32040 the samples are untouched). Defaults = the original. The sound test starts a second sound machine in place of the game's, plays through the
same driver, and puts everything back.

## Tests

- `tools/check_spc.py`: `c/spcdriver.c` against the original program, one pass at a time: every DSP write in order, ports, timers, all of sound
  RAM but its scratch bytes. All songs into their loops, all effects, control commands, mixtures, random sequences with every command. All but 22 of the
  original's 1954 instructions run; those cannot (`$0C7B-$0C97`, `$156F-$1582`: their switches `$0480` and `$3A` are only ever cleared).
  `--time` compares the time account with the real cycle counts and prints the best fit (only this needs numpy).
- `tools/check_mixer.py [mixer] [song] [state] [answers]` (needs only gcc; 30 s to a minute for all; `--jobs`):
  - `mixer`: our mixer and `dsp.c`, same writes, same sound RAM: every sample equal.
  - `song` (`song:3,9` = some of its scripts): the whole native path against the original program on LakeSnes's SPC700, same requests; also the
    original against itself with other timing of the main CPU.
  - `state`: save states taken anywhere, inside effects and fades too, damaged ones, and that the sound test leaves no trace.
  - `answers`: random requests as the game makes them, without pauses, with resets inside a load, states and visits to the sound test: every packet
    is answered at once, so the game cannot get stuck in `apu_wait`; afterwards a song starts, fades end, no voice hangs. Every song and effect
    alone: sounds, does not clip, one-shots end.
- `tools/check_replay.py sound`: every byte `c/sound.c` sends to the ports, against the ROM's code. Not covered: a list of all 16 samples, which no song has.
- `tools/functest.py sound`: `sound_command` and `sound_rom_addr` in real play.

Requests the game never makes, and that go wrong in the original as well: song 0 while a song's number is remembered (it sends garbage, and
the original program stops answering), a song straight after command 3 without a
fade before it if it is the same one (stays silent), 5 without 4 and 8 without 6 or 7 (volume or tempo 0).

A fade with nothing to fade (songs 9 and 10 have no tracks; an edited song may stop all of its own; the game's songs 1-8 never do, 3 and 5 only fall silent) never reports its end in the original, and `music_start_song`
would wait for ever. The driver reports it at once, so that an edited stage may have music 9 or 10 = silence. `spc_exact` brings the original's
behaviour back, for `tools/check_spc.py`. Parity runs do not see the difference: there the game reads the sound status from the log.

What differs from the emulated sound CPU:
- Songs start 1-1.6 s sooner, as nothing waits for the transfer. In the game a song change therefore falls on another place in the old song.
  Counted from the end of the load they start about 0.08 s later: the original clears the echo buffer twice before the transfers, while the
  game waits; here that time passes afterwards.
- Notes are the same but come up to 3 ms sooner or later, 1 ms on average: the time account is off by about 20 cycles a pass (of 4900), which adds up
  until the phase of the passes is unrelated. Where that costs or saves a lost tick, the rest is shifted by one (10-20 ms, seldom 40); the original does the
  same to itself when the main CPU's timing changes a little. With effects over a song this adds up at random, in both directions: after 48 s with
  60 effects up to 0.23 s from the original, which is up to 0.17 s from itself; no trend (mean of 48 runs under 0.01 s). So the waveform is
  not the same, but level (0.2 dB over a song, 0.8 dB in the median 20 ms) and spectrum (1.2 dB in any third of an octave) are.
- Effects with a slide start with a slightly different pitch, as in the original, where it depends on the moment of the request.
- In the game, both builds with the same keys (59000 logic frames: 23 fields, the bosses' among them, ending, staff roll, demos) enter every field at
  the same logic frame, and 98.5 % of the 16134 notes are the same in the same order. The differences looked at lie in the fade-outs before a song
  change (other place in the song, other volume), or are the echo bit one tick sooner or later.
- The mixer is as exact as `dsp.c`, which works sample by sample; the console's DSP takes registers at different cycles within a sample. Not compared with a console.
