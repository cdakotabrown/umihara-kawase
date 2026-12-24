/* Status text (score, time, lives), the water surface, the backdrop, pausing and the title screen. See docs/hud.md. */
#ifndef HUD_H
#define HUD_H
#include "kernel.h"

/* --- globals (cfg/ram.d/hud.txt) --- */
#define high_score       (&RAM8(0x0254))         /* 3 bytes BCD, low byte first */
#define score_bcd            (&RAM8(0x0257))
#define pause_buttons    RAM16(0x0260)           /* complement of Start and Select last frame */
#define second_ticks     RAM8(0x026D)            /* frames left of the current second */
#define clock_bcd        RAM16(0x026E)           /* time left: minutes, seconds */
#define title_cursor     RAM16(0x0270)
#define title_timeout    RAM16(0x0272)           /* frames until the demo starts */
#define title_selects    RAM16(0x0274)           /* times Select was pressed */

/* BG3 text row images, uploaded by the NMI: words, tile | palette and priority */
#define hud_high_score   RAM_AT(u16, 0x0300)
#define hud_score        RAM_AT(u16, 0x030C)
#define hud_time         RAM_AT(u16, 0x0318)
#define hud_lives        RAM_AT(u16, 0x0320)

typedef struct {                                 /* $0BB0 */
    u16 x;                   /* the surface pattern's horizontal position, pixels */
    u16 level;               /* pixels from the field's top */
    u16 unused_4;
    u16 rest_level;          /* the level the tide swings around */
    s16 speed_x;             /* current, pixels per frame: carries whoever stands on a SURFACE_WET_ONLY surface */
    s16 speed_y;             /* level change this frame */
    u16 y, y_before;         /* level as a body coordinate (1/64 pixel, + $4000), now and a frame ago */
    u16 brightness;          /* INIDISP from the surface down, set by the scanline interrupt */
    u16 wave_clock;          /* picture << 8 | fraction */
    u16 wave_speed;          /* 1/256 picture per frame */
    u16 wave_end;            /* pictures << 8 */
} Water;
#define water (*RAM_AT(Water, 0x0BB0))

/* score and lives */
void score_add(u16 points_bcd);
void lives_add(void);
void hud_draw_number(const u8 bcd[3], u16 *cells);
void hud_draw_lives(void);

/* clock */
void countdown_init(void);
void countdown_update(void);
void hud_draw_time(void);

/* screen set-up */
void hud_tiles_load(void);
void hud_text_init(void);
void hdma_init(void);
void backdrop_load(void);
void backdrop_load_picture(u32 picture);

/* water */
void water_effect_init(void);
void water_waves_init(void);
void water_waves_update(void);
void water_update(void);
void water_tide(void);
void water_current(void);
void water_line_set(void);

/* pause */
void pause_text_show(void);
void pause_text_hide(void);
void pause_frame(void);
void pause_check(void);
void pause_run(void);

/* title */
s16 title_screen(void);
s16 title_run(void);
void title_draw(void);
void title_input(void);
void vram_strings(u32 bank, u16 strings);
u16 title_sound_label(void);
void title_apply_sound_mode(void);
void title_stay_awake(void);

/* other areas (the rest is declared in kernel.h) */
extern void splash_cooldown_reset(void);         /* $81D397 (critters) */
extern void splash_cooldown_tick(void);          /* $81D39D (critters) */
extern void player_touch_deadly(void);           /* $80914E (playermove): lose a life */
extern u16 random2_next(void);                   /* $81D361 (critters) */
extern void replay_save_menu(void);              /* $82AB25 (replay) */
extern void replay_menu_in_replay(void);         /* $82AB17 (replay): result in $7E560C */
#endif
