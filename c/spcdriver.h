/* The sound CPU's own program (SPC700, $0700 in sound RAM), as C. See docs/sound.md for the formats, c/sound.h for
 * the other end of the ports.
 *
 * It keeps its variables where the original has them, in the 64 KiB of sound RAM, and reads its tables from the
 * program image that the main CPU uploads (nothing of the ROM is in this source). To use it in place of the SPC700:
 *   spc_power_on(aram);                       then let the main CPU's sound_init() talk to it
 *   spc_poll_ports();                         after every main-CPU write to port 0 and while it waits for an answer
 *   spc_run();                                as often as convenient, at least once per timer 0 period
 * The host supplies the DSP, the ports and the two timers through the hooks below. */
#ifndef SPCDRIVER_H
#define SPCDRIVER_H
#include "game.h"

/* ---- supplied by the host */
void spc_dsp_write(u8 reg, u8 value);
u8   spc_dsp_read(u8 reg);                    /* only FLG ($6C) and EDL ($7D): what was last written */
u8   spc_port_in(int port);                   /* what the main CPU wrote to $2140-$2143 */
void spc_port_out(int port, u8 value);        /* what it reads there */
void spc_timers_start(u8 period0, u8 period1);/* restart both from zero; periods in 1/8000 s */
u8   spc_timer_read(int timer);               /* periods since the last read, 0-15; reading clears it */

/* ---- the driver */
void spc_power_on(u8 *aram);                  /* boot ROM: waits on the ports for a program */
void spc_start(void);                         /* the program's own start; for a host that has filled sound RAM itself */
void spc_poll_ports(void);                    /* look at the ports once: a command, or the next packet of an upload */
bool spc_voice_is_effect(int voice);          /* an effect holds this DSP voice now, not the song */
bool spc_busy(void);                          /* no program yet, or in the middle of an upload: no music meanwhile */
void spc_tick(u8 elapsed, bool echo_step);    /* `elapsed` periods of timer 0 have passed; at least one of timer 1 */
void spc_run(void);                           /* one pass of the main loop: ports, then a tick if timer 0 has moved */

/* How long the original would have taken for everything done so far, in its cycles of 1/1024000 s (nearly). */
extern u32 spc_cycles;
extern u32 *spc_work_log;                     /* for tools/check_spc.py --time */

/* An upload in progress. The original keeps this in its registers and program counter; everything else that
 * a save state needs is in sound RAM. */
typedef enum {
    SPC_READY,
    BOOT_WAIT, BOOT_HEADER, BOOT_FIRST_BYTE, BOOT_DATA,
    UPLOAD_PHRASES_LOW, UPLOAD_PHRASES_HIGH, UPLOAD_SEQUENCE, UPLOAD_PLAN, UPLOAD_MOVE_TO, UPLOAD_MOVE_SIZE,
    UPLOAD_SAMPLES, UPLOAD_DIRECTORY, UPLOAD_INSTRUMENTS
} UploadStage;
typedef struct {
    UploadStage stage;
    u8 token;                                 /* of the packet last answered */
    bool first;                               /* nothing received yet in this stage */
    u16 to, from;
} SpcUpload;
extern SpcUpload spc_upload;

/* A fade without a song to fade (one without tracks, or whose tracks have all stopped) never ends in the original, and the game
 * waits for that end. No song of the game's gets there, a player's own can. false: such a fade is over at once.
 * true: as in the original, for tools/check_spc.py. */
extern bool spc_exact;
#endif
