/* Save states in files and rewind. How and why: docs/state.md. */
#ifndef STATE_H
#define STATE_H
#include "../c/game.h"
#include "../c/kernel.h"

/* Only inside frontend_checkpoint(). They return normally, with everything in place; on failure nothing has changed and err says why, in
 * a sentence for the player. A file works after a restart, on every platform and in later builds, as long as STATE_VERSION and the
 * game's logic are the same. */
bool state_save(const char *path, char *err, size_t n);
bool state_load(const char *path, char *err, size_t n);
/* The player's recordings are not part of what is brought back: after loading or rewinding, the battery RAM stays as it is unless the
 * game is in the middle of using it (its replay menu, a replay). Then it is that of the moment, and this is set. After rewinding
 * that is settled when the game goes on, so write `sram` to disk only in frontend_frame(). */
extern bool state_replaced_sram;
extern unsigned state_unsettled;          /* for tests: moments whose task could not be run again after going back; must stay 0 */
extern bool state_rewind_sram;            /* for tests: rewinding always brings the battery RAM back too */

void state_rewind_enable(bool on);        /* keep a history from now on; off: forget it */
bool state_rewind_step(void);             /* one logic frame back; false = nothing left. host_draw() shows it */
size_t state_rewind_frames(void);         /* steps left */
size_t state_rewind_bytes(void);          /* memory the history takes, at most STATE_REWIND_BYTES and what is needed for one state */
enum { STATE_REWIND_BYTES = 48 << 20, STATE_REWIND_FRAMES = 5 * 60 * 60 };

/* the same as the files, in memory; free() the result */
u8 *state_pack(size_t *size, char *err, size_t n);
bool state_unpack(const u8 *data, size_t size, char *err, size_t n);

ResumePoint state_here(void);             /* the place in the game's task where it waits now; RESUME_NONE: none of those */
const char *state_moment(void);           /* for tests: where the task is, "stage" or "120 frames after pause" */

/* ---- between host.c and state.c ---------------------------------------------------------------------------- */

/* Reads or writes the machine as plain little-endian fields. Reading past the end gives zeros and sets `bad`. */
typedef struct { u8 *data; size_t at, size; bool saving, bad; } Stream;
void stream(Stream *s, void *what, size_t size);
void machine_stream(Stream *s);           /* host.c: all but the sound. Begins with wram and sram; sets `bad` if a value is impossible */

/* What the game's task was told by the outside since the last resume point: with it the task can be run again (host_replay_*). */
typedef struct { u16 pad[2]; u8 pad2_there; u32 count; } PadRun;
typedef struct { u8 value; u32 count; } AnswerRun;
typedef struct { u32 frames, passes, answers, accesses, waits; } Position;       /* how much of each has gone by */
typedef struct {
    int refs;
    size_t counted;                       /* its share of state_rewind_bytes() */
    ResumePoint point;                    /* where the task was, with this memory: */
    u8 wram[0x20000], sram[0x800];
    u8 nmitimen, pad2_there; u16 pad[2];
    PadRun *pads; u32 pad_runs, pad_room;             /* for each vblank: one before each logic frame, and more while the game waits for the sound */
    AnswerRun *answers; u32 answer_runs, answer_room; /* for each read of $2143 */
    u32 *waits; u32 wait_room;                        /* each extra vblank: the number of the access to a sound port it came during */
} Past;
void state_wait(ResumePoint at);          /* host_wait_vblank: the task is parked; RESUME_NONE = it has live local variables */
bool state_rescue(size_t frames);         /* the present memory is a broken frame: back to so many frames before it. False: no history */
void state_settle(void);                  /* after frontend_checkpoint, before the game goes on */
void past_pass(bool extra);               /* a vblank with new pads */
void past_answer(u8 value);
void past_access(void);                   /* an access to a sound port is over */

/* host.c: run the task again from p, on a stack of its own, up to `until`. wram and sram must hold p's. True if it ended there without
 * asking for anything p does not hold; then host_replay_keep makes it the game's task. The machine but for wram and sram is unchanged. */
bool host_replay(const Past *p, Position until, ResumePoint at);
void host_replay_keep(void);
bool host_pad2_there(void);
#endif
