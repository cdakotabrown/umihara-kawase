/* Kernel: boot, cooperative tasks, NMI uploads, input and its recorder, sound requests, small maths, stage flow.
 * See docs/kernel.md. */
#ifndef KERNEL_H
#define KERNEL_H
#include "game.h"

enum Button {                                    /* pads as read_pads leaves them */
    BTN_B = 0x8000, BTN_Y = 0x4000, BTN_SELECT = 0x2000, BTN_START = 0x1000,
    BTN_UP = 0x0800, BTN_DOWN = 0x0400, BTN_LEFT = 0x0200, BTN_RIGHT = 0x0100,
    BTN_A = 0x0080, BTN_X = 0x0040, BTN_L = 0x0020, BTN_R = 0x0010,
    BTN_DPAD = 0x0F00,
    PAD_CONNECTED = 0x0001,                      /* 17th bit of the serial read */
};

/* --- globals (cfg/ram.d/kernel.txt) --- */
#define nmi_count        RAM8(0x0200)
#define nmi_flags        RAM8(0x0201)
#define stage_flags      RAM16(0x0202)
#define game_flags       RAM16(0x0204)
#define bg1_scroll_x     RAM16(0x0210)           /* camera, pixels */
#define bg1_scroll_y     RAM16(0x0212)
#define hdma_enable      RAM8(0x021C)
#define line_tiles_end   RAM16(0x0220)           /* fishing line sprites: upload up to this VRAM word, 0 = none */
#define line_tiles_end2  RAM16(0x0222)           /* the same for the second bank of them (from $0240) */
#define body_tiles       RAM16(0x0226)           /* tile sources: offset, bit 15 = already uploaded */
#define arm_tiles        RAM16(0x0228)
#define hook_tiles       RAM16(0x022A)
#define hook_tiles2      RAM16(0x022C)
#define map_first_tile   RAM16(0x022E)
#define object_tiles_end RAM16(0x0230)
#define oam_first        RAM16(0x0236)           /* sprite given top priority this frame */
#define palette_start    RAM16(0x0238)           /* first colour to upload, bit 15 = nothing to do */
#define palette_count    RAM16(0x023A)
#define pad1_held        RAM16(0x0240)
#define pad2_held        RAM16(0x0242)
#define pad1_pressed     RAM16(0x0244)
#define pad2_pressed     RAM16(0x0246)
#define pad1_released    RAM16(0x0248)           /* complement of last frame's pad */
#define pad2_released    RAM16(0x024A)
#define pad1_raw         RAM16(0x024C)           /* the real pad, even while a replay drives pad1_held */
#define pad2_raw         RAM16(0x024E)
#define stage_frame      RAM16(0x0250)
#define time_left        RAM16(0x0252)           /* seconds until the game sends you to the last field */
#define lives            RAM8(0x025A)            /* BCD */
#define stage_id         RAM8(0x025B)
#define log_write        RAM16(0x0262)           /* recorder position in the log ring; negative = not recording */
#define replay_ptr       (RAM16(0x0262) | (u32)RAM8(0x0264) << 16)   /* during playback the same bytes are a pointer */
#define replay_count     RAM16(0x0265)           /* frames left of the current input run */
#define oam_low          RAM16(0x027C)           /* free sprite slots: byte offsets into oam_shadow */
#define oam_high         RAM16(0x027E)
#define vram_queue_end   RAM16(0x02F2)
#define irq_brightness   RAM8(0x0BC0)
#define sound_what    RAM16(0x1900)
#define sound_param      RAM16(0x1902)
#define music_state      RAM16(0x1A00)           /* bit 15 playing, bit 14 mono/stereo option, bits 0-5 song */
#define sfx_priority     RAM16(0x1A04)
#define sfx_pending      RAM16(0x1A06)           /* bit 15 = send it next frame */

enum NmiFlag   { NMI_HUD = 0x10, NMI_KEEP_ALIVE = 0x40, NMI_FRAME_READY = 0x80 };
enum StageFlag {
    STAGE_ODD_FRAME = 0x0001, STAGE_PAUSED = 0x0200, STAGE_CLOCK_STOPPED = 0x0400,
    STAGE_CLEARED = 0x4000, STAGE_OVER = 0x8000,
    STAGE_INPUT_LOCKED = 0x0100,                 /* neither recorded nor replayed; we never saw it set */
    STAGE_ENDING = 0x0800,                       /* probably */
};
enum GameFlag  {
    GAME_LIFE_TAKEN = 0x0001,                    /* the 1-up was already collected in this field */
    GAME_REPLAY = 0x0100, GAME_DEMO = 0x0200, GAME_SHORT = 0x0400, GAME_RUNNING = 0x8000,
};

/* One transfer waiting for vblank. The list ends with size 0. */
typedef struct __attribute__((packed)) VramCopy { u16 size, vram; u16 src; u8 bank; } VramCopy;
#define VRAM_QUEUE      0x0280
#define VRAM_QUEUE_LAST 0x02F0                   /* 16 entries fit */
#define PALETTE         0x5200                   /* $7E5200, 256 colours */

typedef struct Sprite { u8 x, y; u16 attr; } Sprite;
#define oam_shadow      RAM_AT(Sprite, 0x1BE0)   /* 128 sprites, then 32 bytes of x high bits and sizes */

/* Offsets into a field's 37-byte header at $81:[$81F218 + 2 * stage] (full layout: c/fields.h) */
enum { STAGE_MAP = 0, STAGE_THEME = 3, STAGE_NUMBER = 4, STAGE_MUSIC = 5, STAGE_EXITS = 0x21 };

/* tasks and frames */
void yield_frame(void);                          /* func_808178 */
void boot(void);
void frame_loop(void);
void nmi_handler(void);
void water_line_irq(void);
void read_pads(void);
void pads_find_presses(void);                    /* func_808BC0 */
void input_step(void);                           /* func_808B34 */
void recording_close(void);                      /* func_808BE7 */

/* game flow */
void main_task(void);
/* Places where nothing but the game's memory matters: the top of a loop around yield_frame() with no live local variables, here or
 * in any caller. A saved state starts the task again there (pc/state.c, docs/state.md). */
typedef enum { RESUME_NONE, RESUME_POWER_ON, RESUME_TITLE, RESUME_STAGE, RESUME_PAUSE, RESUME_ENDING, RESUME_POINTS } ResumePoint;
void task_resume(ResumePoint at);                /* the game's task from there on: main_task() is RESUME_POWER_ON */
void frame_logic(void);                          /* one pass of frame_loop, after the vblank */
void play_stage(void);                           /* func_8086FC */
void video_reset(void);                          /* func_8087F6 */
bool replay_menu(u16 *stage);                    /* func_808840 */
void play_demo(void);                            /* func_8088B2 */

/* screen */
void ppu_init(void);
void screen_on(void);
void screen_off(void);
void screen_off_after_frame(void);
void oam_clear(void);
void oam_upload(void);
void palette_upload(void);
void vram_queue_reset(void);
void vram_queue_add(u32 src, u16 vram, u16 size);
void vram_queue_flush(void);
void sprites_hide_all(void);
void sprites_begin(void);
void sprites_end(void);

/* sound */
void music_start_song(u16 song);
void music_silence(void);
void sound_effect(u8 sfx);
enum Sfx {
    SFX_SILENCE = 0x1A, SFX_STOP_DIZZY = 0x1B,
    SFX_MISS = 0x05, SFX_CRUSHED = 0x06, SFX_CATCH = 0x07, SFX_DIZZY = 0x08, SFX_DOOR_OPEN = 0x09, SFX_DOOR_CLOSE = 0x0A,
    SFX_SPLASH = 0x0B, SFX_CLOCK = 0x16, SFX_CLOCK_WARNING = 0x17, SFX_CURSOR = 0x18, SFX_CONFIRM = 0x19,
};

/* maths; angles are 1024 to the turn, 0 = right, 256 = down the screen */
u16 vector_length(s16 dx, s16 dy);
u16 angle_of(s16 dx, s16 dy);
s16 sine(u16 angle);                             /* 512 = 1.0 */
typedef struct { s16 sin, cos; } SinCos;
SinCos sine_cosine(u16 angle);

/* data */
typedef struct Unpack Unpack;
typedef void (*UnpackNext)(Unpack *);            /* called when `left` runs out; sets dest/left/next for the next part */
struct Unpack { u16 dest, left; UnpackNext next; };
void unpack(u32 src, Unpack *u);
u16 stage_header(void);                          /* $81:xxxx of the current stage's header */
u16 stage_word_of(u8 stage, u16 offset);
u16 stage_word(u16 offset);
u8 stage_number(void);
/* BUG in the original, without effect: when a field is cleared with no time left, $8085F1 calls StageNumber with `jsr`, but it ends in `rtl`.
 * One byte too many comes off the stack, a 0, so from then on task 0 runs in bank $00, a mirror of $80. (Its stack also moves up a byte each time;
 * after some 60 such fields it would run into the next one.) Seen only in the bank bytes it queues for its own data. $1F08: not used by the original. */
#define in_bank_0        RAM8(0x1F08)
#define PROGRAM_BANK     (in_bank_0 ? 0x000000 : 0x800000)
u8 stage_number_of(u8 stage);

/* Other areas. Names are ours, for readability; the address is what counts. */
extern void host_switch_task(void);              /* the stack swap itself: no C equivalent */
extern void host_wait_vblank(void);              /* sleeps until nmi_handler has run (the original spins on nmi_count) */
extern void sound_init(void);                    /* $9D8000: upload the SPC program */
extern void sound_command(void);                 /* $9D8004: execute sound_what(sound_param) */
extern void logo_screen(void);                   /* $82D9BD */
extern void host_resume_point(ResumePoint at);   /* tells the platform that the next yield_frame() is such a place */
extern s16 title_screen(void);                   /* $80EBC6: 0 start, 1 replays, -1 timed out */
extern s16 title_run(void);                      /* its second half: the frames */
extern void replay_menu_screen(void);            /* $82AB1E: result in $7E560C */
extern u16 attract_pick(void);                   /* $82AA9A: a recording header word */
extern void ring_reset(void);                    /* $82C3BD */
extern void take_mark_new_game(void);            /* $82C57A */
extern void take_begin_recording(void);          /* $82C5BC */
extern void take_missed(void);                   /* $82C53D */
extern void take_cleared(void);                  /* $82C51F */
extern void game_over_screen(void);              /* $82DC3A */
extern void stage_objects_load(void);            /* $81EC81: water level, enemy and mover classes */
extern void sprite_palette_load(void);           /* $81EC72 */
extern void hud_tiles_load(void);                /* $80E49A */
extern void hud_text_init(void);                 /* $80E788 */
extern void hdma_init(void);                     /* $80E501 */
extern void tutorial_show(void);                 /* $82CAA4: demonstration before fields 0-5 and 39 */
extern void countdown_init(void);                /* $80E97B */
extern void line_draw_enable(void);              /* $80B5ED: also what allows pausing */
extern void line_init(void);                     /* $80C829 */
extern void line_reset(void);                    /* $80BE73 */
extern void spawn_reset(void);                   /* $81CB6D */
extern void object_pool_clear(void);             /* $819A88 (objects) */
extern void critters_reset(void);                /* $81D998 */
extern void noise_reset(void);                   /* $81D270 */
extern void field_load(void);                    /* $80AF87 */
extern void movers_place(void);                  /* $828097 */
extern void map_draw_screen(void);               /* $80B1EB */
extern void backdrop_load(void);                 /* $80E3A9 */
extern void field_intro(void);                   /* $82C838: "FIELD n", scroll to the player */
extern void water_line_set(void);                /* $80E65C */
extern void pause_check(void);                   /* $80EA95 */
extern void pause_run(void);                     /* its end: from Start being up again to the end of the pause */
extern void movers_update(void);                 /* $8280C5: platforms, conveyors */
extern void movers_draw(void);                   /* $828132 */
extern void camera_update(void);                 /* $80B25B */
extern void spawn_update(void);                  /* $81CBD0: new enemies */
extern void object_pool_update(void);            /* $819AA0: fish and other things she can hook */
extern void critters_update(void);               /* $81DA2E: small creatures and shots */
extern void line_frame(void);                    /* $80BEA2 */
extern void line_draw(void);                     /* $80B604 */
extern void player_draw(void);                   /* $80A4E1 */
extern void objects_draw(void);                  /* $81E72A */
extern void critters_draw(void);                 /* $81E770 */
extern void countdown_update(void);              /* $80E990 */
extern void water_update(void);                  /* $80E5D8 */
extern void noise_step(void);                    /* $81D298: ambient sounds, probably */
extern void exit_clear_door(void);               /* $80A7B1 */
extern void ending_fade(void);                   /* $82CF8C */
extern void staff_roll_begin(void);              /* $82CFE0 */
extern void staff_roll_frame(void);              /* $82D02B */
extern void player_init(void);                   /* $8090AF, playermove.c */
extern void player_update(void);                 /* $80972F, playermove.c */
#endif
