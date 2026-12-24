/* Status text, the water surface, the backdrop, pausing and the title screen ($80E3A9-$80F031). See docs/hud.md. */
#include "hud.h"
#include "sound.h"

enum { VMAIN = 0x2115, VMADD = 0x2116, VMDATA = 0x2118, BG2HOFS = 0x210F, BG2VOFS = 0x2110, BG3HOFS = 0x2111,
       BG3VOFS = 0x2112, BG4HOFS = 0x2113, BG4VOFS = 0x2114, TM = 0x212C, VTIME = 0x4209 };
#define DMA(channel) (0x4300 + 16 * (channel))

static void vram_words_at(u16 vram) { hw_write16(VMADD, vram); }
static void vram_word(u16 v) { hw_write16(VMDATA, v); }
static void vram_fill(u16 v, int words) { while (words--) vram_word(v); }
static void vram_copy(u32 src, int words) { for (int i = 0; i < words; i++) vram_word(rom16(src + 2 * i)); }
static void scroll(u16 reg, u16 v) { hw_write8(reg, v); hw_write8(reg, v >> 8); }
static void palette_copy(u32 src, int first_colour) {       /* 16 colours */
    for (int i = 0; i < 16; i++) RAM16(PALETTE + 2 * (first_colour + i)) = rom16(src + 2 * i);
}

/* ---- Score and lives ----------------------------------------------------------------------------------- */

#define FONT        0x9BC203                    /* 8x8, 2 bits per pixel, one glyph per 16 bytes */
#define DIGIT(d)    (0x90 | (d))                /* HUD tiles $90-$99 */
enum { TILE_COLON = 0x9B, CELL_LIFE = 0x3C9A, CELL_WHITE = 0x3000, CELL_ALERT = 0x3400 };

static u32 bcd_add(u32 a, u32 b, int digits) {              /* a carry comes out above the last digit */
    u32 sum = 0, carry = 0;
    for (int i = 0; i < digits; i++) {
        u32 d = (a >> 4 * i & 15) + (b >> 4 * i & 15) + carry;
        carry = d > 9;
        sum |= (carry ? d - 10 : d) << 4 * i;
    }
    return sum | carry << 4 * digits;
}

/* func_80E87E: six digits, leading zeros blank. Only the tile numbers are written: the palettes stay. */
void hud_draw_number(const u8 bcd[3], u16 *cells) {
    bool started = false;
    for (int i = 0; i < 6; i++) {
        u8 digit = bcd[2 - i / 2] >> (i & 1 ? 0 : 4) & 15;
        started |= digit || i == 5;
        *(u8 *)&cells[i] = started ? DIGIT(digit) : 0;
    }
}

static u32 bcd24(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16; }

/* func_80E820: add points (BCD), stop at 999999, keep the high score, redraw both. A demo scores nothing. */
void score_add(u16 points_bcd) {
    if (game_flags & GAME_DEMO) points_bcd = 0;
    u32 total = bcd_add(bcd24(score_bcd), points_bcd, 6);
    if (total >> 24) total = 0x999999;
    for (int i = 0; i < 3; i++) score_bcd[i] = total >> 8 * i;
    if (total >= bcd24(high_score)) memcpy(high_score, score_bcd, 3);
    hud_draw_number(score_bcd, hud_score);
    hud_draw_number(high_score, hud_high_score);
}

/* func_80E92A: lives as one to four icons, or from five on as an icon and a number */
void hud_draw_lives(void) {
    memset(hud_lives, 0, 4 * sizeof *hud_lives);
    if (lives < 5) {
        for (int i = 0; i < lives; i++) hud_lives[3 - i] = CELL_LIFE;
        return;
    }
    u8 tens = lives >> 4;
    hud_lives[2] = tens ? CELL_WHITE | DIGIT(tens) : CELL_LIFE;
    if (tens) hud_lives[1] = CELL_LIFE;
    hud_lives[3] = CELL_WHITE | DIGIT(lives & 15);
}

/* func_80E8F4: one more life. Quirk: meant to stop at 99, but 99 + 1 is 00 in BCD, which passes the test. */
void lives_add(void) {
    u8 n = bcd_add(lives, 1, 2);
    lives = n < 0x99 ? n : 0x99;
    hud_draw_lives();
    vram_queue_add(0x000320, 0x0598, 8);
    sound_effect(SFX_CONFIRM);
}

/* ---- The field's clock ---------------------------------------------------------------------------------- */

enum { FRAMES_PER_SECOND = 60, STAGE_WATER_ROUTINE = 0x1D, STAGE_TIME = 0x1F };

/* func_80E97B: start the clock with the field's time limit */
void countdown_init(void) {
    second_ticks = FRAMES_PER_SECOND;
    clock_bcd = stage_word(STAGE_TIME);
}

/* func_80E9FF: m:ss; the colon shows for the first half of each second, and the last 30 seconds change colour */
void hud_draw_time(void) {
    u16 colour = clock_bcd < 0x0031 ? CELL_ALERT : CELL_WHITE;
    hud_time[0] = colour | DIGIT(clock_bcd >> 8 & 15);
    hud_time[1] = colour | (second_ticks >= FRAMES_PER_SECOND / 2 ? TILE_COLON : 0);
    hud_time[2] = colour | DIGIT(clock_bcd >> 4 & 15);
    hud_time[3] = colour | DIGIT(clock_bcd & 15);
}

/* func_80E990: every 60 frames, one second less for the field and for the whole game. Running out costs a life. */
void countdown_update(void) {
    if (--second_ticks == 0) {
        second_ticks = FRAMES_PER_SECOND;
        if (!(stage_flags & STAGE_CLOCK_STOPPED)) {
            if (time_left) time_left--;
            if (clock_bcd && clock_bcd < 0x0012) sound_effect(SFX_CLOCK);
            else if (clock_bcd == 0x0031 || clock_bcd == 0x0021) sound_effect(SFX_CLOCK_WARNING);
            u16 now = bcd_add(clock_bcd, 0x9999, 4);        /* - 1 */
            if ((now & 0xFF) == 0x99) now = (now & 0xFF00) | 0x59;
            clock_bcd = now;
            if (now >= 0x9900) {                            /* below 0:00 */
                clock_bcd = 0;
                player_touch_deadly();
            }
        }
    }
    hud_draw_time();
}

/* ---- Screen set-up ---------------------------------------------------------------------------------------- */

#define HUD_GLYPHS 0x80E4DD                     /* font indices: P A U E \ F L D ` a b c d e f g h i j k H I S C */

/* func_80E49A: the status text's 24 glyphs to tiles $88-$9F; tiles 0 and 1 blank */
void hud_tiles_load(void) {
    hw_write8(VMAIN, 0x80);
    vram_words_at(0x0000);
    vram_fill(0, 16);
    vram_words_at(0x0440);
    for (int i = 0; i < 24; i++) vram_copy(FONT + 16 * rom8(HUD_GLYPHS + i), 8);
}

/* func_80E788: clear the status text and draw what does not change: SC, HI, and the row of waves */
void hud_text_init(void) {
    hw_write8(VMAIN, 0x80);
    vram_words_at(0x0580);
    vram_fill(CELL_WHITE, 0x80);
    for (int i = 0; i < 20; i++) hud_high_score[i] = CELL_WHITE;       /* all five fields */
    vram_words_at(0x05F3);
    vram_word(CELL_WHITE | 0x9C);  vram_word(CELL_WHITE | 0x9D);       /* HI */
    vram_words_at(0x05A4);
    vram_word(CELL_WHITE | 0x9E);  vram_word(CELL_WHITE | 0x9F);       /* SC */
    score_add(0);
    hud_draw_lives();
    hud_draw_time();
    vram_words_at(0x0598);
    for (int i = 0; i < 4; i++) vram_word(hud_lives[i]);
    vram_words_at(0x0560);
    for (int i = 0; i < 32; i++) vram_word(CELL_WHITE | 0xA8 | (i & 3));
}

/* Per-scanline register changes, HDMA channels 5-7 */
#define HDMA_BACKDROP      0x80E568             /* BG2 scroll: the picture's halves lie side by side in the tilemap */
#define HDMA_LAYERS_INIT   0x80E5A3             /* layers on: BG3 only on the text lines and in the waves */
#define HDMA_TEXT_INIT     0x80E5B6             /* BG3 scroll: puts the text rows and the waves on their lines */
enum { HDMA_LAYERS = 0x0B80, HDMA_LAYERS_WATER = 0x0B8C, HDMA_TEXT = 0x0B98, WATER_SCROLL_X = 0x0BA8, WATER_SCROLL_Y = 0x0BAA };

/* func_80E501 */
void hdma_init(void) {
    for (int i = 0; i < 0x13; i++) RAM8(HDMA_LAYERS + i) = rom8(HDMA_LAYERS_INIT + i);
    for (int i = 0; i < 0x15; i++) RAM8(HDMA_TEXT + i) = rom8(HDMA_TEXT_INIT + i);
    static const struct { u16 mode_and_register; u32 table; } channel[3] = {
        { 0x0F03, HDMA_BACKDROP }, { 0x2C00, HDMA_LAYERS }, { 0x1103, HDMA_TEXT },
    };
    for (int i = 0; i < 3; i++) {
        hw_write16(DMA(5 + i), channel[i].mode_and_register);
        hw_write16(DMA(5 + i) + 2, channel[i].table);
        hw_write16(DMA(5 + i) + 4, channel[i].table >> 16);
    }
    water_effect_init();
    hdma_enable = 0xE0;
}

/* func_80E3AB: a 256x224 picture for BG2 as 896 tiles of 16 colours (grey, one palette for all of them) */
void backdrop_load_picture(u32 picture) {
    scroll(BG2HOFS, 0);
    scroll(BG2VOFS, 0x011F);
    palette_copy(0x80E47A, 0);
    hw_write8(VMAIN, 0x80);
    vram_words_at(0x4800);
    if (!picture) {
        yield_frame();
        picture = rom24(0x80E45B + 4 * (stage_word(STAGE_THEME) & 7));
    }
    vram_copy(picture, 0x3800);
    /* 16x16 cells. Each row of 32 holds a row of the top half of the picture and, 256 pixels to the right,
     * one of the bottom half. Tiles come in two columns of 128 pixels. */
    vram_words_at(0x3F20);
    for (int row = 0; row < 7; row++) {
        static const u16 quarter[4] = { 0x080, 0x240, 0x160, 0x320 };   /* upper left, upper right, lower left, ... */
        for (int q = 0; q < 4; q++)
            for (int i = 0; i < 8; i++) vram_word(quarter[q] + 0x20 * row + 2 * i);
    }
}

/* func_80E3A9: the picture that goes with the field's theme */
void backdrop_load(void) { backdrop_load_picture(0); }

/* ---- Water ------------------------------------------------------------------------------------------------ */

/* func_80E5CB */
void water_effect_init(void) {
    splash_cooldown_reset();
    water_waves_init();
    water_waves_update();
}

/* The theme's waves: 24-bit pointer to 4-tile pictures, then pictures (low nibble) and speed / 4 (high nibble) */
static u32 wave_info(void) { return 0x80E6E6 + 4 * (stage_word(STAGE_THEME) & 7); }

/* func_80E706 */
void water_waves_init(void) {
    u8 timing = rom8(wave_info() + 3);
    water.wave_clock = 0xFFFF;
    water.wave_end = (timing & 0x0F) << 8;
    water.wave_speed = (timing & 0xF0) >> 2;
}

/* func_80E730: animate the waves; a full round also moves them 16 pixels along */
void water_waves_update(void) {
    u16 before = water.wave_clock;
    water.wave_clock += water.wave_speed;
    if (!((before ^ water.wave_clock) & 0xFF00)) return;
    if (water.wave_clock >= water.wave_end) {
        water.wave_clock &= 0xFF;
        water.x += 16;
    }
    u32 pictures = rom24(wave_info());
    vram_queue_add((pictures & 0xFF0000) | (u16)(pictures + (water.wave_clock >> 8) * 64), 0x0540, 64);
}

/* func_80E5D8: once per frame. The field's header names the routine that moves its water. */
void water_update(void) {
    splash_cooldown_tick();
    water_waves_update();
    water.y_before = water.y;
    switch (stage_word(STAGE_WATER_ROUTINE)) {
    case 0xE602: break;                                     /* still */
    case 0xE603: water_tide(); break;
    case 0xE5F1: water_current(); break;                    /* no field uses it */
    }
}

/* $80E603: 16 pixels up and down in 128 frames */
void water_tide(void) {
    u16 before = water.level;
    water.level = water.rest_level + (sine(stage_frame * 8) >> 5);
    water.speed_y = water.level - before;
    water.speed_x = 1;
    water.x++;
    water.y = water.level * 64 + 0x4000;
}

/* $80E5F1: drifts slowly to the right */
void water_current(void) {
    if (stage_frame & 3) return;
    water.speed_x = 1;
    water.x++;
}

/* func_80E65C: put the surface on its scanline. From there down an interrupt darkens the screen: more on even frames
 * than on odd ones, and only even frames show the waves. At 60 Hz that looks half transparent. */
void water_line_set(void) {
    u16 *layers = RAM_AT(u16, HDMA_LAYERS_WATER);           /* pairs of line count and layer mask */
    enum { PLAIN = 0x1300, WITH_TEXT = 0x1700, FIRST_LINE = 0x98, SCREEN_END = 0xE0, NEVER = 0x106 };
    stage_flags ^= STAGE_ODD_FRAME;
    if (stage_flags & STAGE_ODD_FRAME) {
        layers[0] = PLAIN | 1;  layers[1] = 0;
        water.brightness = 10;
        return;
    }
    water.brightness = 8;
    u16 line = water.level - bg1_scroll_y;
    hw_write16(VTIME, line < 0xDF ? line : NEVER);
    RAM16(WATER_SCROLL_Y) = 0x5F - line;
    RAM16(WATER_SCROLL_X) = bg1_scroll_x - water.x;

    u16 waves = line - 8;                                   /* the waves' first line */
    s16 above = (waves < SCREEN_END ? waves : SCREEN_END) - FIRST_LINE, lines;
    if (above > 0) {
        *layers++ = PLAIN | above;
        u16 left = SCREEN_END - waves;
        lines = left < 8 ? left : 8;
    } else {
        lines = above + 8;                                  /* the table's fixed part already covers some of them */
    }
    if (lines > 0) *layers++ = WITH_TEXT | lines;
    *layers++ = PLAIN | 1;
    *layers = 0;
}

/* ---- Pause -------------------------------------------------------------------------------------------------- */

/* func_80EA7B, func_80EA8D: "PAUSE" in the middle of the screen, or blanks */
void pause_text_show(void) { vram_queue_add(PROGRAM_BANK | 0xEA63, 0x05CD, 12); }
void pause_text_hide(void) { vram_queue_add(PROGRAM_BANK | 0xEA6F, 0x05CD, 12); }

/* func_80EB47: a frame during which only drawing goes on. Select opens the replay menu. */
void pause_frame(void) {
    nmi_flags |= NMI_FRAME_READY;
    yield_frame();
    nmi_flags &= ~NMI_FRAME_READY;
    water_line_set();
    camera_update();
    sprites_begin();
    player_draw();
    objects_draw();
    critters_draw();
    movers_draw();
    line_draw();
    sprites_end();
    enum { SELECTS = BTN_SELECT | BTN_A };
    if (pad1_held & BTN_SELECT & pause_buttons) {
        sound_effect(SFX_CONFIRM);
        if (game_flags & GAME_REPLAY) {
            replay_menu_in_replay();
            if (RAM16(0x560C) & 0x8000) stage_flags |= STAGE_OVER;
        } else {
            replay_save_menu();
        }
        pause_buttons &= ~SELECTS;
    } else {
        /* the menu only opens on a new press: the bit is set again once the button is up */
        pause_buttons = (pause_buttons & ~SELECTS) | ((pad1_held & BTN_SELECT) ^ SELECTS);
    }
}

#define line_sprite_limit RAM16(0x0224)                      /* 12, until going through a door changes it (c/scene.c) */
/* func_80EA95: Start pauses, and Start again goes on. During a demo it ends the demo instead. */
void pause_check(void) {
    if (pad1_held & BTN_START && game_flags & GAME_DEMO) {
        stage_flags |= STAGE_OVER;
        return;
    }
    if (line_sprite_limit != 12) return;                    /* the player is going through a door */
    if (!(pad1_held & BTN_START & pause_buttons)) {
        pause_buttons = (pad1_held & BTN_START) ^ BTN_START;
        return;
    }
    pause_buttons &= ~(BTN_SELECT | BTN_A);
    stage_flags |= STAGE_PAUSED;
    sound_effect(SFX_CURSOR);
    pause_text_show();
    music_control(MUSIC_DUCK);
    do pause_frame(); while (!(stage_flags & STAGE_OVER) && pad1_held & BTN_START);
    pause_run();
}
/* second half of func_80EA95: ... until it is pressed again */
void pause_run(void) {
    while (!(stage_flags & STAGE_OVER)) {
        host_resume_point(RESUME_PAUSE);
        pause_frame();
        if (pad1_held & BTN_START) break;
    }
    sound_effect(SFX_CURSOR);
    pause_text_hide();
    stage_flags &= ~STAGE_PAUSED;
    music_control(MUSIC_UNDUCK);
    pause_buttons = 0;
}

/* ---- Title screen -------------------------------------------------------------------------------------------- */

enum { TITLE_START, TITLE_REPLAY, TITLE_SOUND, TITLE_CHOICES };
enum { TITLE_FRAMES = 1500, TITLE_SECRET_PRESSES = 100 };
#define MUSIC_MONO 0x4000                                   /* in music_state */
#define CURSOR_CELLS 0x80EEA7                               /* VRAM address of the cursor for each choice */

/* func_80ED8B: strings in ROM: { VRAM address, cells..., 0 }..., 0 */
void vram_strings(u32 bank, u16 strings) {
    u32 p = bank << 16 | strings;
    do {
        vram_words_at(rom16(p));
        for (p += 2; rom16(p); p += 2) vram_word(rom16(p));
        p += 2;
    } while (rom16(p));
}

/* func_80EDA9: "( STEREO )" or "(MONAURAL)", as for vram_strings */
u16 title_sound_label(void) { return music_state & MUSIC_MONO ? 0xEEC7 : 0xEEAD; }

/* func_80EDBA */
void title_apply_sound_mode(void) { music_control(music_state & MUSIC_MONO ? SOUND_MONO : SOUND_STEREO); }

/* func_80F023: a key was pressed, so stay for at least five more seconds */
void title_stay_awake(void) { if (title_timeout < 300) title_timeout = 300; }

/* func_80EC60 */
void title_draw(void) {
    RAM8(0x2115) = 0x80;                                    /* meant for VMAIN, but the data bank is $7E here */
    backdrop_load_picture(0x898000);
    palette_copy(0x80EF01, 0);
    scroll(BG3HOFS, 0);
    hw_write8(BG3VOFS, 0xFF); hw_write8(BG3VOFS, 0xFF);
    for (int i = 0; i < 6; i++) RAM16(0x0210 + 2 * i) = 0;  /* all scroll positions */
    vram_word(0x4000);                                      /* meant for VMADD, which happens to be $4000 already */
    vram_fill(0, 0x380);
    vram_words_at(0x2000);
    vram_copy(0x8ED415, 0x0E00);                            /* the logo */

    /* the font as 4 bits per pixel: both halves of a tile are the same, so colour n becomes 5n */
    vram_words_at(0x0820);
    for (int i = 0; i < 126; i++) {
        vram_copy(FONT + 0x20 + 16 * i, 8);
        vram_copy(FONT + 0x20 + 16 * i, 8);
    }
    for (int i = 1; i <= 3; i++) RAM16(PALETTE + 2 * (0x20 + 5 * i)) = RAM16(PALETTE + 2 * (0x10 + i));
    for (u32 p = 0x80EDDB; rom16(p); p += 6) {              /* runs of consecutive tiles: address, tile, count */
        vram_words_at(rom16(p));
        for (int i = 0; i < rom16(p + 4); i++) vram_word(rom16(p + 2) + i);
    }
    palette_copy(0x80EF21, 0x30);
    scroll(BG4HOFS, 0);                                     /* no effect: mode 1 has no BG4 */
    hw_write8(BG4VOFS, 0xFF); hw_write8(BG4VOFS, 0xFF);
    vram_words_at(0x0400);
    vram_fill(0, 0x380);
    vram_words_at(0x0010);
    vram_copy(FONT + 0x20, 0x3F0);
    vram_strings(0x80, 0xEE55);                             /* copyright, START, REPLAY */
    vram_strings(0x80, title_sound_label());
}

/* func_80EF41: move the cursor and act on the buttons */
void title_input(void) {
    u16 before = title_cursor, choice = before, pressed = pad1_pressed;
    if (pressed & BTN_SELECT) {
        title_selects++;
        /* the 100th press adds "(5 MIN.)" to START, for as long as it is not followed by another one */
        if (title_selects == TITLE_SECRET_PRESSES) vram_queue_add(PROGRAM_BANK | 0xEEF1, rom16(CURSOR_CELLS) + 8, 16);
        if (title_selects == TITLE_SECRET_PRESSES + 1) vram_queue_add(PROGRAM_BANK | 0xEEE1, rom16(CURSOR_CELLS) + 8, 16);
    }
    if (pressed & BTN_UP && choice == 0) {
        choice = TITLE_CHOICES - 1;
    } else {                                                /* Up and Down (or Select) at once cancel out */
        if (pressed & BTN_UP) choice--;
        if (pressed & (BTN_DOWN | BTN_SELECT)) choice = choice + 1 < TITLE_CHOICES ? choice + 1 : 0;
    }
    title_cursor = choice;
    if (pressed & (BTN_START | BTN_A)) {
        if (choice == TITLE_SOUND) {
            music_state ^= MUSIC_MONO;
            title_apply_sound_mode();
            sound_effect(SFX_CURSOR);
            vram_queue_add(PROGRAM_BANK | (title_sound_label() + 2), rom16(0x80EEAD), 20);
            title_stay_awake();
        } else {
            sound_effect(SFX_CONFIRM);
            stage_flags |= STAGE_OVER;
        }
    }
    if (choice != before) {
        vram_queue_add(PROGRAM_BANK | 0xF032, rom16(CURSOR_CELLS + 2 * (before & 31)), 2);      /* blank */
        vram_queue_add(PROGRAM_BANK | 0xF034, rom16(CURSOR_CELLS + 2 * (choice & 31)), 2);      /* cursor */
        sound_effect(SFX_CURSOR);
        title_stay_awake();
    }
}

/* func_80EBC6: 0 = start, 1 = replays, -1 = nobody did anything. Bit 15 with 0: Select was pressed 100 times. */
s16 title_screen(void) {
    video_reset();
    nmi_flags &= ~NMI_HUD;
    hud_tiles_load();
    hdma_init();
    vram_queue_flush();                                     /* the first wave picture */
    hdma_enable = 0x20;                                     /* only the backdrop's */
    sprite_palette_load();
    title_draw();
    palette_upload();
    screen_on();
    hw_write16(TM, 0x0007);
    stage_flags = game_flags = 0;
    stage_frame = 0;
    title_cursor = TITLE_START;
    title_timeout = TITLE_FRAMES;
    title_selects = 0;
    title_apply_sound_mode();
    music_start_song(SONG_TITLE);
    return title_run();
}
s16 title_run(void) {
    do {
        host_resume_point(RESUME_TITLE);
        nmi_flags |= NMI_FRAME_READY;
        yield_frame();
        nmi_flags &= ~NMI_FRAME_READY;
        stage_frame++;
        pads_find_presses();
        title_input();
        random2_next();
        if (stage_flags & STAGE_OVER) break;
        if (--title_timeout == 0) title_cursor = 0xFFFF;
    } while (title_timeout);
    if (title_cursor == TITLE_START && title_selects == TITLE_SECRET_PRESSES) return (s16)0x8000;
    return title_cursor;
}
