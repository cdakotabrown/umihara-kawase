/* Comparison of the native build with a log of the real game, one logic frame at a time (docs/parity.md).
 *
 * The host calls, when it was started with --parity:
 *   parity_open           before boot()
 *   parity_read_pads      where the frame loop reads the pads: once per logic frame, before task 0 is resumed and before
 *                         the pending sound request is sent. Also applies the scenario's RAM pokes. The host then sets
 *                         may set $0200 to *nmis (nothing reads it)
 *   parity_joyser         for every hw_read8($4016 / $4017)
 *   parity_apuio3         for every hw_read8($2143)
 *   parity_apu_wait       for every wait for the sound CPU's answer (apu_wait), before waiting
 *   parity_yield          when task 0 calls yield_frame(), BEFORE the frame is uploaded (before nmi_handler)
 *   parity_uploaded       in the frame loop, after the upload and before task 0 is resumed
 * At the first difference, or at the end of the log, parity_yield prints one line and ends the process:
 *   PARITY OK <frames> video <n> skipped <n>   exit status 0; times video memory was compared or could not be
 *   PARITY DIFF <frame> <parts>   exit status 1: contents differ
 *   PARITY HANG <frame> <text>    exit status 1: SIGTERM came (Linux only)
 *   PARITY SYNC <frame> <text>    exit status 1: the program read $2143 more or less often than the game */
#ifndef PARITY_H
#define PARITY_H
#include "../c/game.h"

bool parity_open(const char *log);
void parity_read_pads(u16 *joy1, u16 *joy2, u8 *nmis);
u8   parity_joyser(int port);                        /* 0: $4016, 1: $4017; bit 0 = pad connected */
u8   parity_apuio3(void);
void parity_apu_wait(void);
void parity_yield(void);
void parity_uploaded(void);

long parity_frame(void);                             /* logic frames finished so far */
void parity_limit(long frames);                      /* stop after so many (--frames) */
/* Also asked for by the environment, PARITY_DUMP=n,file. Write wram, vram, cgram, oam, sram, one after the other, at the end of logic frame n, and exit with status 0.
 * Differences before that are not reported. PARITY_TRACE=1 prints a line whenever the field or the state of the game changes.
 * PARITY_BEFORE=n,folder writes, for every n-th logic frame, the picture as it is before the next logic frame changes the water line, as raw RGB:
 * folder/<frame>.before. That is what the game shows when it is late. */
void parity_dump_at(long n, const char *path);

/* the host's memories; sram is optional */
extern u8 vram[0x10000], cgram[0x200], oam[0x220];
#endif
