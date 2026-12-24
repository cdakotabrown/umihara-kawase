/* Recorded play: the ring of recent attempts, the replays kept in battery RAM, playback, and the screens in
 * the same stretch of ROM (field title camera move, technique demonstrations, staff roll). See docs/replay.md */
#ifndef REPLAY_H
#define REPLAY_H
#include "game.h"

/* A recording is a list of 16-bit runs: low byte = buttons, high byte = how many frames they were held */
enum { RUN_B = 0x80, RUN_A = 0x40, RUN_X = 0x20, RUN_L = 0x10, RUN_UP = 8, RUN_DOWN = 4, RUN_LEFT = 2, RUN_RIGHT = 1,
       RUN_END = 0x00FF };                    /* the whole word: end of recording (also the first, empty run) */

/* What a recording is of: field number in the low byte, plus */
enum { TAKE_FIELD = 0x00FF,
       TAKE_NO_BONUS = 0x1000,                /* the 1-up had already been taken when the attempt began */
       TAKE_UNFINISHED = 0x2000,              /* still being played, or cut short: ends with RUN_END */
       TAKE_CLEARED = 0x4000,                 /* the player went through a door (neither bit: missed) */
       TAKE_NEW_GAME = 0x8000 };              /* not a recording: a new game started here */

enum { RING_BYTES = 0x800, NOWHERE = 0xFFFF };

typedef struct { u16 at, length, what; } Take;   /* where in the ring or in SRAM; bytes of what + runs */

/* the ring, $7EB000 */
void ring_reset(void);
bool ring_drop_oldest(void);
void ring_start_take(u16 at);
void take_begin(void);
void take_begin_recording(void);
void take_cleared(void);
void take_missed(void);
void take_mark_new_game(void);
void take_count(void);
bool take_find(u16 how_far_back, Take *t);
void ring_close_open_take(void);
bool ring_is_valid(void);

/* battery RAM, $700000 */
extern u8 sram[0x800];
bool sram_open(void);
void sram_unlock(void);
void sram_seal(void);
void sram_count(void);
bool sram_find(u16 how_far_back, Take *t);
bool sram_delete(u16 how_far_back);
typedef enum { SAVE_NO_ROOM, SAVE_OK, SAVE_CUT_SHORT } SaveResult;
SaveResult sram_save(u16 from, u16 length);
u16 attract_pick(void);

/* screens */
void field_intro(void);
void field_title_show(void);
void field_title_hide(void);
void camera_target(u16 *x, u16 *y);
void camera_pan_begin(void);
void camera_pan_step(void);
void camera_to_scroll(void);
void tutorial_show(void);
u16 demo_build_map(u16 demo);
void demo_pad(void);
void ending_fade(void);
void palette_fade_row(u16 row);
void staff_roll_begin(void);
void staff_roll_frame(void);
void staff_roll_line(u16 row, u16 y, u16 text);
u16 glyph_slot_tile(u16 slot);
void game_over_screen(void);
void game_over_background(void);
void logo_screen(void);

/* elsewhere */
extern u16 random2_next(void);                /* $81D361 (critters): the second generator, $023E */
#endif
