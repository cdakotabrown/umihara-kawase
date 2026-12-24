# LakeSnes APU (vendored)

The SPC700 CPU, S-DSP and APU glue from [LakeSnes](https://github.com/angelo-wf/LakeSnes) by angelo_wf and
contributors, MIT license (`LICENSE.txt`), commit `9db90b86e46a377609305e298dd92d71cd1d4c8a`.

Local changes: `#include "snes.h"` became `lake_host.h`, and the `Snes` type `LakeHost` (the APU only reads
its `palTiming` flag), so these files don't clash with the port's own `pc/snes/snes.h`. The timers' first
tick comes after SPC cycle 128 (timer 2: 16) instead of cycle 1, the phase Mesen2 has (lines marked `port:`),
and `apu_cycle` calls `apu_cycle_hook` before every SPC cycle, which `pc/snes/apu_glue.c` uses to stop the SPC
at an exact cycle, mid-instruction if need be (the SPC runs as a coroutine).
The PC port drives it from `pc/snes/apu_glue.c`.
