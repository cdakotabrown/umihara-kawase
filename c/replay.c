/* Recorded play: the ring of recent attempts, the replays kept in battery RAM, playback, and the screens in
 * the same stretch of ROM. The formats are described in docs/replay.md. The frame-by-frame recorder and player is
 * input_step in c/kernel.c; this file starts, ends, keeps and finds recordings. */
#include "replay.h"
#include "sound.h"
#include "hud.h"

#define pad1            RAM16(0x0240)
#define play_flags      RAM16(0x0202)
#define game_mode       RAM16(0x0204)
#define field           RAM8(0x025B)
#define run_pos         RAM16(0x0262)         /* recording: the current run in the ring, or negative = not recording.
                                               * After recording_close (c/kernel.c): just past the last run */
#define playback_ptr    RAM16(0x0262)         /* playback: 24-bit address of the current run ... */
#define playback_bank   RAM8(0x0264)
#define playback_left   RAM16(0x0265)         /* ... and the frames left of it */
#define palette(i)      RAM16(0x5200 + 2 * (i))
enum { PLAY_OVER = 0x8000 };                  /* play_flags */
enum { MODE_BONUS_TAKEN = 1 };                /* game_mode */

/* ---- The ring: the last attempts, 2 KiB at $7EB000 ----------------------------------------------------------
 * Each take is { u16 older, newer; u16 what; u16 runs[]; }, offsets into the ring, everything wrapping. */
#define ring_oldest     RAM16(0xAFFC)
#define ring_newest     RAM16(0xAFFE)         /* the take being recorded, or the empty one after the last */
#define RING(at)        RAM16(0xB000 + (at))
enum { T_OLDER = 0, T_NEWER = 2, T_WHAT = 4, T_RUNS = 6 };
enum { RECORDING = 0x8000 };                  /* in T_NEWER: not finished; the rest is the current run's offset */

static u16 ring_add(u16 at, int n) { return (at + n) & 0x7FE; }
static bool would_hit_oldest(u16 at, u16 need) { return ((at - ring_oldest) & 0x7FE) < need; }

/* func_82C3BD */
void ring_reset(void) {
    RING(T_OLDER) = RING(T_NEWER) = NOWHERE;
    ring_oldest = ring_newest = 0;
}

/* func_82C4A5 (far entry func_82C4A1): make room by forgetting the oldest take. True if there is only the
 * current one, which then stops being recorded. */
bool ring_drop_oldest(void) {
    u16 oldest = ring_oldest & 0x7FE, t = ring_newest;
    if (t == ring_oldest) { run_pos = NOWHERE; return true; }
    for (;;) {                                /* find the one after it, by its link back */
        host_busy();
        u16 older = RING(t);
        if ((s16)older < 0) break;
        if (older == oldest) break;
        t = older;
    }
    RING(t) = NOWHERE;
    ring_oldest = t;
    return false;
}

/* func_82C4D9: open an empty take at this offset, linked to the newest one */
void ring_start_take(u16 at) {
    at &= 0x7FE;
    u16 older = ring_newest;
    if (would_hit_oldest(at + 4, 4) && ring_drop_oldest()) { ring_oldest = at; older = NOWHERE; }
    RING(at) = older;
    RING(ring_add(at, T_NEWER)) = NOWHERE;
    ring_newest = at;
}

/* func_82C43E: head the new take with the field about to be played */
void take_begin(void) {
    while (would_hit_oldest(ring_newest + T_RUNS, T_RUNS) && ring_drop_oldest()) { host_busy(); ring_reset(); }
    u16 t = ring_newest;
    RING(ring_add(t, T_WHAT)) = field | (game_mode & MODE_BONUS_TAKEN) << 12 | TAKE_UNFINISHED;
    RING(ring_add(t, T_NEWER)) = ring_add(t, T_RUNS) | RECORDING;
}

/* func_82C5BC: the same, and start recording. The first run is an empty one no buttons can match. */
void take_begin_recording(void) {
    take_begin();
    u16 newer = ring_add(ring_newest, T_NEWER), run = RING(newer) & 0x7FE;
    if (would_hit_oldest(run + 2, 2)) ring_drop_oldest();
    RING(run) = RUN_END;
    run_pos = run;
    RING(newer) = run | RECORDING;
}

static void take_finish(void) {
    if ((s16)run_pos < 0) { ring_reset(); return; }   /* it outgrew the ring: everything is lost */
    u16 newer = ring_add(ring_newest, T_NEWER);
    RING(newer) &= ~RECORDING;
    ring_start_take(RING(newer));
}

/* func_82C51F: went through a door */
void take_cleared(void) {
    u16 *what = &RING(ring_add(ring_newest, T_WHAT));
    *what = (*what & ~TAKE_UNFINISHED) | TAKE_CLEARED;
    take_finish();
}

/* func_82C53D: lost a life */
void take_missed(void) {
    RING(ring_add(ring_newest, T_WHAT)) &= ~TAKE_UNFINISHED;
    take_finish();
}

/* func_82C57A: a take without runs, shown as a dividing line in the replay menu's list */
void take_mark_new_game(void) {
    u16 end = ring_newest + T_RUNS;
    if (would_hit_oldest(end, T_RUNS)) ring_drop_oldest();
    RING(ring_add(ring_newest, T_NEWER)) = end | RECORDING;
    RING(ring_add(ring_newest, T_WHAT)) = TAKE_NEW_GAME;
    take_missed();
}

#define take_total      RAM16(0x0274)

/* func_82C334: number of takes in the ring, for the menu (the empty newest one not counted).
 * Quirk: the reset for a broken ring is called with jsr but returns with rtl, so the original would crash there. */
void take_count(void) {
    for (;;) {
        host_busy();
        u16 n = RING(ring_add(ring_newest, T_NEWER)) == NOWHERE ? NOWHERE : 0;
        for (u16 t = ring_newest; ++n != 0x200; ) {
            t = RING(t);
            if ((s16)t < 0) { take_total = n; return; }
        }
        ring_reset();
    }
}

/* func_82C366: the take this many steps before the newest. False if there is none or it is empty.
 * length counts `what` and the runs, plus room for an end mark if the take is unfinished. */
bool take_find(u16 how_far_back, Take *t) {
    u16 at = ring_newest;
    while (how_far_back--) { at = RING(at); if ((s16)at < 0) break; }
    t->what = NOWHERE;
    if ((s16)at < 0) return false;
    t->at = at;
    u16 end = RING(ring_add(at, T_NEWER));
    if (end == NOWHERE) return false;
    t->length = (end - at) & 0x7FE;
    if (end & RECORDING) t->length += 2;      /* the current run counts too */
    t->what = RING(ring_add(at, T_WHAT));
    if (t->what & TAKE_UNFINISHED) t->length += 2;
    return true;
}

/* $82C3D6, unused: after a reset in the middle of a take, close it and move on to an empty one. Boot meant to do
 * this when RAM survived (see docs/replay.md) but resets the ring in both cases. */
void ring_close_open_take(void) {
    for (;;) {
        u16 newer = ring_add(ring_newest, T_NEWER), end = RING(newer);
        if (!(end & RECORDING)) { ring_start_take(end); continue; }
        if (end == NOWHERE) return;
        if (((end - ring_newest) & 0x7FE) == T_RUNS) { RING(newer) = NOWHERE; return; }
        u16 run = end & 0x7FE;
        if (would_hit_oldest(run + 2, 8) && ring_drop_oldest()) { ring_reset(); return; }
        RING(newer) = ring_add(run, 4);       /* leaves room for an end mark */
        ring_start_take(ring_add(run, 4));
    }
}

/* $82C155, unused: do the links make sense? Every take must point back at the one before it, and offsets must be
 * even, inside the ring and in order. */
bool ring_is_valid(void) {
    u16 oldest = ring_oldest, t = oldest, before = NOWHERE;
    if (ring_newest & 1 || ring_newest >= RING_BYTES || oldest & 1 || oldest >= RING_BYTES) return false;
    for (;;) {
        host_busy();
        if (RING(t) != before) return false;
        before = t;
        u16 end = RING(ring_add(t, T_NEWER));
        if (end == NOWHERE) return true;
        bool open = end & RECORDING;
        end &= ~RECORDING;
        if (end & 1 || end >= RING_BYTES) return false;
        if (((end - oldest) & 0x7FF) <= ((t - oldest) & 0x7FF)) return false;
        if (open) return true;
        t = end;
    }
}

/* ---- Battery RAM -------------------------------------------------------------------------------------------- */
/* Header, then replays packed one after the other, chained by offset; 0 ends the chain.
 *   header  { u8 magic[7]; u8 state; u16 balance; u16 first; }     all 1024 words add up to 0
 *   replay  { u16 next, size; u8 name[8]; u16 what; u16 runs[]; }  size includes this 12-byte head */
#ifndef UMIHARA_PROGRAM
WEAK u8 sram[0x800];                          /* the test harness has no SRAM of its own */
#endif
#define SRAM(at)        (*(u16_any *)&sram[(at) & 0x7FF])
enum { S_STATE = 7, S_BALANCE = 8, S_FIRST = 10, S_DATA = 12 };
enum { R_NEXT = 0, R_SIZE = 2, R_NAME = 4, R_WHAT = 12, R_HEAD = 12, R_MIN = 24 };
enum { STATE_CLEAN = 0x30, STATE_WRITING = 0x77 };
#define SRAM_MAGIC      0x82C308              /* 8 bytes, the last one STATE_CLEAN */
#define sram_end        RAM16(0x0270)         /* first free byte (10, not 12, when empty) */
#define sram_total      RAM16(0x0272)
#define new_name(i)     RAM16(0x5700 + (i))   /* as typed in the menu */

static u16 sram_sum(void) { host_long_work(0x82C155, 0x82C800); u16 s = 0; for (int i = 0; i < 0x800; i += 2) s += SRAM(i); return s; }

/* func_82C2BA: about to change something. If the power goes now, the next boot knows and re-adds the sum
 * instead of wiping everything. */
void sram_unlock(void) { sram[S_STATE] = STATE_WRITING; }

/* func_82C2C5 (sum: func_82C2EB): make it add up to 0 again. The state byte is a high byte, so its change
 * is made good in the balance's high byte. */
void sram_seal(void) {
    SRAM(S_BALANCE) = 0;
    SRAM(S_BALANCE) = -sram_sum();
    sram[S_BALANCE + 1] += sram[S_STATE] - STATE_CLEAN;
    sram[S_STATE] = STATE_CLEAN;
}

/* func_82C1E5: check battery RAM, formatting it if it is new or damaged. False if it does not keep what is written. */
bool sram_open(void) {
    int i = 0;
    while (i < 8 && SRAM(i) == rom16(SRAM_MAGIC + i)) i += 2;
    bool good = i == 8 ? sram_sum() == 0 : i == 6 && sram[S_STATE] == STATE_WRITING;
    if (good && i == 6) sram_seal();
    for (;; good = false) {
        if (!good) {
            memset(sram, 0, sizeof sram);
            for (i = 0; i < 8; i += 2) SRAM(i) = rom16(SRAM_MAGIC + i);
            sram_seal();
        }
        if (sram_sum() != 0) return false;
        sram_unlock();
        good = true;
        for (u16 at = SRAM(S_FIRST); at; at = SRAM(at + R_NEXT)) {
            u16 next = SRAM(at + R_NEXT);
            if (!next) next = 0x800;
            if (next > 0x800 || next < (u16)(at + SRAM(at + R_SIZE))) { good = false; break; }
            for (i = 0; i < 8; i++) sram[(at + R_NAME + i) & 0x7FF] &= 0x7F;
        }
        if (good) { sram_seal(); return true; }
    }
}

/* func_82C310 */
void sram_count(void) {
    u16 at = S_FIRST, n = 0;
    while (SRAM(at)) { host_busy(); at = SRAM(at); n++; }
    sram_end = at == S_FIRST ? S_FIRST : at + SRAM(at + R_SIZE);
    sram_total = n;
}

/* The link that leads to the replay this many before the last (0 = last saved), or 0 */
static u16 sram_link_to(u16 how_far_back) {
    s16 n = sram_total - how_far_back - 1;
    u16 link = S_FIRST;
    for (; SRAM(link); link = SRAM(link)) { host_busy(); if (--n < 0) return link; }
    return 0;
}

/* func_82C73E */
bool sram_find(u16 how_far_back, Take *t) {
    u16 link = sram_link_to(how_far_back);
    if (!link) return false;
    t->at = SRAM(link);
    t->length = SRAM(t->at + R_SIZE);
    t->what = SRAM(t->at + R_WHAT);
    return true;
}

/* func_82C6DB: remove a replay and move the later ones down. */
bool sram_delete(u16 how_far_back) {
    u16 link = sram_link_to(how_far_back);
    if (!link) return false;
    u16 to = SRAM(link), from = SRAM(to);
    sram_unlock();
    if (!from) SRAM(link) = 0;
    while (from) {
        host_busy();
        s16 size = SRAM(from + R_SIZE);
        if (size <= 0) return false;          /* quirk: gives up with the lock still on */
        for (int i = 0; i < size; i++) sram[(to + i) & 0x7FF] = sram[(from + i) & 0x7FF];
        u16 next = SRAM(to);                  /* came along with the copy: still the old address */
        if (!next) break;
        SRAM(to) = to + size;
        to += size;
        SRAM(to) = SRAM(next);                /* the last one's 0 must be in place if it is not copied: harmless */
        from = next;
    }
    sram_seal();
    return true;
}

/* func_82C5FE: append part of the ring (from a take's `what` on) under the typed name. A negative `from` only asks
 * whether it would fit. A take that does not fit whole is cut short, if at least 6 words of it do. */
SaveResult sram_save(u16 from, u16 length) {
    u16 link = S_FIRST;
    while (SRAM(link)) { host_busy(); link = SRAM(link); }
    u16 at = link == S_FIRST ? S_DATA : link + SRAM(link + R_SIZE);
    bool cut = at + R_HEAD + length > 0x800;
    if (cut) {
        if (0x800 - at < R_MIN) return SAVE_NO_ROOM;
        length = 0x800 - at - R_HEAD;
    }
    if (!(from & 0x8000)) {
        sram_unlock();
        SRAM(at + R_NEXT) = 0;
        SRAM(at + R_SIZE) = length + R_HEAD;
        for (int i = 0; i < 8; i += 2) SRAM(at + R_NAME + i) = new_name(i);
        for (u16 i = 0; i < length; i += 2) SRAM(at + R_WHAT + i) = RING((from + i) & 0x7FF);
        if (cut) SRAM(at + R_WHAT) |= TAKE_UNFINISHED;
        if (SRAM(at + R_WHAT) & TAKE_UNFINISHED) SRAM(at + R_HEAD + length - 2) = RUN_END;
        SRAM(link) = at;
        sram_seal();
    }
    return cut ? SAVE_CUT_SHORT : SAVE_OK;
}

/* func_82AA9A: attract mode picks one of the three recordings in the ROM or any saved one, all equally likely,
 * and sets up its playback. Returns its `what`. */
u16 attract_pick(void) {
    enum { ROM_REPLAYS = 3, REPLAY_TABLE = 0x82AA8E };          /* { u24 runs; u8 field; } */
    if (sram_open()) sram_count(); else sram_total = 0;
    u16 n = sram_total + ROM_REPLAYS, r = random2_next();
    int pick = (u16)(r << 8 | r >> 8) % (n < 0x100 ? n : 0xFF);
    playback_left = 1;
    if (pick < ROM_REPLAYS) {
        playback_ptr = rom16(REPLAY_TABLE + 4 * pick);
        playback_bank = rom8(REPLAY_TABLE + 4 * pick + 2);
        return rom8(REPLAY_TABLE + 4 * pick + 3);
    }
    Take t = { 0 };
    sram_find(pick - ROM_REPLAYS, &t);
    playback_bank = 0x70;
    playback_ptr = t.at + R_WHAT + 2;
    return t.what;
}

/* ---- Start of a field: its number, and a camera move from the exit to the player ----------------------------- */
#define camera_x        RAM16(0x0214)         /* 1/64 pixel */
#define camera_y        RAM16(0x0216)
#define player_x        RAM16(0x0404)
#define player_y        RAM16(0x0406)
#define pan_dx          RAM16(0x0270)         /* distance to go when the pan began (demonstrations: last frame's pad) */
#define pan_dy          RAM16(0x0272)
#define pan_step_x      RAM16(0x0274)         /* one pixel towards the player, or 0 */
#define pan_step_y      RAM16(0x0276)
#define pan_error       RAM16(0x0278)
#define pan_left        RAMS16(0x027A)
enum { PIXEL = 0x40, CAMERA_MAX_X = 0x4000, CAMERA_MAX_Y = 0x4800, TITLE_VRAM = 0x05CD };

/* func_82C7D1 */
void field_title_hide(void) { vram_queue_add(0x82C7AD, TITLE_VRAM, 16); }

/* func_82C7E3: "FIELD nn", blinking while the camera waits. The number shown is byte 4 of the field's header,
 * not its index. */
void field_title_show(void) {
    enum { DIGITS = 0x82C7BD };
    u8 number = rom8(0x810000 + rom16(0x81F218 + 2 * field) + 4);
    vram_queue_add(0x82C7A1, TITLE_VRAM, 12);
    u16 at = TITLE_VRAM + 6;
    if (number / 10 & 15) vram_queue_add(DIGITS + 2 * (number / 10 & 15), at++, 2);
    vram_queue_add(DIGITS + 2 * (number % 10), at, 2);
}

static u16 clamp_camera(u16 v, u16 max) { return v < max ? v : v & 0x8000 ? 0 : max; }

/* func_82C768: where the camera has the player in view, kept inside the map */
void camera_target(u16 *x, u16 *y) {
    *x = clamp_camera(player_x - 128 * PIXEL, CAMERA_MAX_X) & ~(PIXEL - 1);
    *y = clamp_camera(player_y - 368 * PIXEL, CAMERA_MAX_Y) & ~(PIXEL - 1);
}

/* $82C83D-$82C890, first part of func_82C838: plan a straight line, Bresenham style */
void camera_pan_begin(void) {
    u16 x, y;
    camera_target(&x, &y);
    s16 dx = x - camera_x, dy = y - camera_y;
    pan_step_x = dx > 0 ? PIXEL : dx < 0 ? -PIXEL : 0;
    pan_step_y = dy > 0 ? PIXEL : dy < 0 ? -PIXEL : 0;
    pan_dx = dx < 0 ? -dx : dx;
    pan_dy = dy < 0 ? -dy : dy;
    u16 longest = pan_dx >= pan_dy ? pan_dx : pan_dy;
    pan_error = longest / 2;
    pan_left = longest / 2 / 32;              /* pixels */
}

/* func_82C9E5: one pixel along the longer axis. Six of these a frame. */
void camera_pan_step(void) {
    bool steep = pan_dx < pan_dy;
    u16 minor = steep ? pan_dx : pan_dy, major = steep ? pan_dy : pan_dx;
    if (steep) camera_y += pan_step_y; else camera_x += pan_step_x;
    if (pan_error < minor) {
        if (steep) camera_x += pan_step_x; else camera_y += pan_step_y;
        pan_error += major;
    }
    pan_error -= minor;
    camera_x = clamp_camera(camera_x, CAMERA_MAX_X);
    camera_y = clamp_camera(camera_y, CAMERA_MAX_Y);
    if (--pan_left < 0) {
        pan_step_x = pan_step_y = 0;
        camera_target(&camera_x, &camera_y);
    }
}

/* func_82CA7E: scroll registers, in pixels, from the camera position */
void camera_to_scroll(void) {
    RAM16(0x0218) = camera_x & ~(PIXEL - 1);  RAM16(0x0210) = camera_x / PIXEL & 0x1FF;
    RAM16(0x021A) = camera_y & ~(PIXEL - 1);  RAM16(0x0212) = camera_y / PIXEL & 0x1FF;
}

/* func_80B3D6, the end of the camera's own routine: fetch the map row that scrolled into view */
static void map_fill_row(u16 old_scroll_y) {
    u16 y = bg1_scroll_y;
    if (!((y ^ old_scroll_y) & 0x1F8)) return;
    u16 row = ((y - old_scroll_y) & 0x100 ? y : y + 0xE0) & 0x1F8;
    u16 vram = 0x4000 + (row << 2 & 0x3E0), cells = 0x2000 + row * 16;
    vram_queue_add(0x7E0000 | cells, vram, 64);
    vram_queue_add(0x7E0000 | (cells + 64), vram + 0x400, 64);
}

static bool panning(void) { return pan_step_x || pan_step_y; }

static void draw_everything(void) {
    sprites_begin();
    player_draw();
    objects_draw();
    critters_draw();
}

/* func_82C98B (func_82C9BF: the camera's part): the world stands still, only the camera moves */
static void field_intro_draw(void) {
    if (!panning()) camera_update();
    else {
        for (int i = 0; i < 6; i++) camera_pan_step();
        u16 old = bg1_scroll_y;
        camera_to_scroll();
        map_fill_row(old);
    }
    draw_everything();
    movers_draw();
    line_draw();
    sprites_end();
}

static bool skip_pressed(void) { return pad1_pressed & (BTN_B | BTN_START | BTN_A); }

/* func_82C838: before a field starts: "FIELD n" blinks for about two seconds while the camera goes from where the
 * map was loaded to the player. If it has not arrived by then, or a button was pressed, the screen goes dark for
 * the rest of the way. Attract mode skips the lot. */
void field_intro(void) {
    enum { TITLE_FRAMES = 128 };
    field_title_show();
    camera_pan_begin();
    pad1_held = pad2_held = pad1_pressed = pad2_pressed = 0;
    stage_frame = 0;
    movers_update();                          /* one frame of the game, so that everything has a picture */
    player_update();
    object_pool_update();
    critters_update();
    line_frame();
    draw_everything();
    movers_draw();
    line_draw();
    sprites_end();
    pad1_released = pad2_released = 0;        /* what is held now does not count as pressed */
    if (!(game_flags & GAME_DEMO) && host_field_alone < 0) {
        screen_on();
        do {
            nmi_flags |= NMI_FRAME_READY;
            yield_frame();
            nmi_flags &= ~NMI_FRAME_READY;
            water_line_set();
            pads_find_presses();
            field_intro_draw();
            if (++stage_frame % 16 == 0) { if (stage_frame & 16) field_title_show(); else field_title_hide(); }
        } while (!skip_pressed() && stage_frame < TITLE_FRAMES);
    }
    field_title_hide();
    if (!panning()) { nmi_flags |= NMI_FRAME_READY; return; }
    screen_off_after_frame();
    do { vram_queue_flush(); field_intro_draw(); } while (panning());
    nmi_flags |= NMI_FRAME_READY;
    yield_frame();
    screen_on();
}

/* ---- Technique demonstrations (func_82CAA4) --------------------------------------------------------------------
 * Before some fields the girl plays a short script on a bare map of 16x16 blocks. */
#define demo_script     RAM16(0x0267)         /* bank $82: { u8 buttons, frames; } like the recordings */
#define demo_left       RAM16(0x0269)
#define demo_clock      stage_frame           /* counts up from minus the length in frames */
#define SCENERY_MAP     0x2000                /* BG tile map, 64 words per row */
#define TERRAIN_MAP     0x4100                /* collision map, below its four hidden rows */

/* $82CB34-$82CC34, middle of func_82CAA4: build the demonstration's map and place the player (and a fish).
 * demo = address of { u8 column, row, blocks; } spans, ended by a word with bit 15 set, which is the player's
 * state and starts { u16 state; u8 x, y, fish_x, fish_y; s16 minus_frames; script[] }, positions in pixels. */
u16 demo_build_map(u16 demo) {
    for (; !(rom16(0x820000 | demo) & 0x8000); demo += 3) {
        u16 cell = rom8(0x820000 | demo) | rom8(0x820001 + demo) << 6;
        for (int n = rom8(0x820002 + demo); n > 0; n--, cell += 2) {
            RAM16(TERRAIN_MAP + cell) = RAM16(TERRAIN_MAP + cell + 64) = 0x4040;
            int joined = (RAM8(TERRAIN_MAP + cell - 1) & 0xF8 ? 2 : 0) | (RAM8(TERRAIN_MAP + cell - 64) & 0xF8 ? 1 : 0);
            u32 tiles = 0x82CF6B + 8 * joined;
            RAM16(SCENERY_MAP + 2 * cell) = rom16(tiles);
            RAM16(SCENERY_MAP + 2 * cell + 2) = rom16(tiles + 2);
            RAM16(SCENERY_MAP + 2 * cell + 128) = rom16(tiles + 4);
            RAM16(SCENERY_MAP + 2 * cell + 130) = rom16(tiles + 6);
        }
    }
    u32 d = 0x820000 | demo;
    RAM16(0x0400) = rom16(d);
    player_x = rom8(d + 2) * PIXEL;
    player_y = rom8(d + 3) * PIXEL + 0x4000;
    if (rom8(d + 4)) {                        /* object 0 becomes a fish */
        RAM16(0x0804) = rom8(d + 4) * PIXEL + rom8(d + 5) / 4;   /* quirk: y leaks into the fraction of x */
        RAM16(0x0806) = rom8(d + 5) * PIXEL + 0x4000;
        RAM16(0x0800) = 0x8002;  RAM16(0x0810) = 6;  RAM16(0x0812) = 12;  RAM16(0x081E) = 2;
        RAM16(0x081A) = RAM16(0x0494);  RAM16(0x0824) = 0x8002;  RAM16(0x0826) = 1;
    }
    demo_clock = rom16(d + 6);
    demo_script = demo + 6;
    demo_left = 1;
    return demo;
}

/* func_82CD66: this frame's buttons from the script. Unlike in recordings, bit 5 (X) works. */
void demo_pad(void) {
    if (--demo_left == 0) {
        demo_script += 2;
        demo_left = rom8(0x820001 + demo_script);
    }
    u8 b = rom8(0x820000 | demo_script);
    pad1 = (b & 0x8F) << 8 | (b << 1 & 0xE0);
}

enum { VMAIN = 0x2115, VMADD = 0x2116, VMDATA = 0x2118, BG34NBA = 0x210C, BG3HOFS = 0x2111, BG3VOFS = 0x2112, TM = 0x212C,
       CGWSEL = 0x2130, COLDATA = 0x2132, INIDISP = 0x2100, NMITIMEN = 0x4200, VTIME = 0x4209, RDNMI = 0x4210,
       HDMA6_LINE = 0x4362, HDMA7_LINE = 0x4372 };

static void vram_copy(u16 vram, u32 from, int bytes) {
    hw_write16(VMADD, vram);
    for (int i = 0; i < bytes; i += 2) hw_write16(VMDATA, mem16(from + i));
}
static void vram_clear(u16 vram, int words) {
    hw_write16(VMADD, vram);
    while (words--) hw_write16(VMDATA, 0);
}

/* func_82CAA4: run the field's demonstration, if it has one. Start, A or B skip it. The game proper runs, on a map
 * of its own and with the script as its pad; the field is loaded afterwards. */
void tutorial_show(void) {
    enum { DEMO_TABLE = 0x82CD95 };           /* { u16 field, demo; }, ended by a negative field */
    u32 entry = DEMO_TABLE;
    for (; rom16(entry) != field; entry += 4) if (rom16(entry) & 0x8000) return;

    memset(&wram[SCENERY_MAP], 0, 0x2000);
    memset(&wram[TERRAIN_MAP - 0x100], 0, 0x1200);
    hw_write8(VMAIN, 0x80);
    vram_copy(0x2000, 0x82CEEB, 0x80);        /* the blocks: four tiles, colours $20-$2F */
    for (int i = 0; i < 16; i++) palette(0x20 + i) = rom16(0x82CECB + 2 * i);
    player_init();
    line_draw_enable();
    line_init();
    line_reset();
    object_pool_clear();
    critters_reset();
    demo_build_map(rom16(entry + 2));

    u16 scroll_x = bg1_scroll_x, scroll_y = bg1_scroll_y;
    bg1_scroll_x = bg1_scroll_y = camera_x = camera_y = RAM16(0x0218) = RAM16(0x021A) = 0;
    map_draw_screen();
    countdown_init();
    hud_draw_time();
    hdma_enable = 0;
    hw_write8(BG34NBA, 0);
    hw_write16(TM, 0x0011);                   /* the map and sprites only */
    play_flags = STAGE_INPUT_LOCKED;          /* do not record this */
    u16 released = pan_dx = 0;
    palette(0) = 0;
    palette_upload();
    screen_on();
    do {
        nmi_flags |= NMI_FRAME_READY;
        yield_frame();
        demo_clock++;
        nmi_flags &= ~NMI_FRAME_READY;
        u16 pressed = pad1_held & released;   /* the real pad, before the script replaces it */
        pan_dx = released = ~pad1_held;
        if (pressed & (BTN_B | BTN_START | BTN_A)) break;
        demo_pad();
        input_step();
        player_update();
        object_pool_update();
        critters_update();
        line_frame();
        draw_everything();
        line_draw();
        sprites_end();
    } while (demo_clock & 0x8000);

    screen_off_after_frame();
    hw_write16(HDMA6_LINE, 0x0B80);  hw_write8(HDMA6_LINE + 2, 0);     /* put back what hdma_init set up */
    hw_write16(HDMA7_LINE, 0x0B98);  hw_write8(HDMA7_LINE + 2, 0);
    sound_effect(SFX_SILENCE);
    bg1_scroll_y = scroll_y;  camera_y = RAM16(0x021A) = scroll_y * PIXEL;
    bg1_scroll_x = scroll_x;  camera_x = RAM16(0x0218) = scroll_x * PIXEL;
}

/* ---- Staff roll ------------------------------------------------------------------------------------------------
 * Sprites, in a proportional font of 8x8 and 16x16 glyphs. Glyphs in use live in 96 slots of 8x8, uploaded as
 * they turn up; each of the last 8 lines remembers the slots of its glyphs. */
#define scroll_pixels   RAM16(0x0270)
#define scroll_fraction RAM16(0x0274)
#define SLOT(s)         RAM16(0x1000 + (s))           /* s = 2 * number; glyph in the low byte, 0xFF = part of a 16x16 */
enum { SLOT_USED = 0x8000, SLOT_NEW = 0x4000, SLOTS = 0xC0 };
#define LINE_SLOT(i)    RAM16(0xCC00 + (i))           /* 32 words a line */
#define GLYPH_TILES     0xC000                        /* what the slots hold; 16 tiles a row */
#define ROLL_LINES      0x82D4CA                      /* { u16 pixels below the line before; u16 text; } */
#define oam_first_free  RAM16(0x027C)
#define oam_last_free   RAM16(0x027E)                 /* the roll's sprites are handed out from the end */
enum { GLYPH_BIG = 0x80, GLYPH_ACCENTS = 3 };         /* glyphs below 3 are voicing marks, drawn over the last one */

/* func_82CF98 (func_82CF8C: the same with the count in $0272, once that is below 40): take one step off each of
 * red, green and blue in two of the sixteen 16-colour rows */
void palette_fade_row(u16 row) {
    int first = (row & 7) * 32;
    RAM16(0x0238) = first;                    /* have the NMI handler upload them */
    RAM16(0x023A) = 32;
    for (int i = first; i < first + 32; i++) {
        u16 c = palette(i);
        if (c & 0x001F) c -= 0x0001;
        if (c & 0x03E0) c -= 0x0020;
        if (c & 0x7C00) c -= 0x0400;
        palette(i) = c & 0x7FFF;
    }
}

/* func_82CF8C, once per frame before the staff roll: dim everything, two rows a frame */
void ending_fade(void) {
    if (pan_dy < 40) palette_fade_row(pan_dy);
}

/* func_82CFE0 */
void staff_roll_begin(void) {
    scroll_pixels = scroll_fraction = 0;
    memset(&wram[GLYPH_TILES], 0, 0xC00);
    memset(&LINE_SLOT(0), 0, 0x200);
    memset(&SLOT(0), 0, SLOTS);
    for (int i = 0; i < 16; i++) palette(0xF0 + i) = rom16(0x82D4AA + 2 * i);
    RAM16(0x0238) = 0xF0;
    RAM16(0x023A) = 16;
}

/* func_82D490: a slot's place in the 16-tile-wide sheet: four slots make a 2x2 block */
u16 glyph_slot_tile(u16 slot) { return ((slot & 4) << 3 | (slot & 0x38) >> 1 | (slot & 0xC2)) >> 1; }

static bool slot_holds(u16 slot, u16 glyph) { return (u8)SLOT(slot) == (u8)glyph; }

static void copy_glyph(u16 tile, u32 from, int bytes) {
    for (int i = 0; i < bytes; i++) RAM8(GLYPH_TILES + tile * 32 + i) = rom8(from + i);
}

/* Slot for a glyph, loading it if need be. The original hangs if none is free. */
static u16 glyph_slot(u16 glyph, u16 line_slot) {
    bool big = glyph & GLYPH_BIG;
    u16 slot = LINE_SLOT(line_slot) & 0xFF, tag;
    bool found = slot_holds(slot, glyph);
    if (big) { if (!found) for (slot = SLOTS - 8; slot && !(found = slot_holds(slot, glyph)); slot -= 8); }
    else     { if (!found) for (slot = 2; slot < SLOTS && !(found = slot_holds(slot, glyph)); slot += 2); }
    if (found) {
        SLOT(slot) |= SLOT_USED;
        tag = SLOT(slot) | 0xFF;
    } else if (big) {
        for (slot = SLOTS - 8; (SLOT(slot) | SLOT(slot + 2) | SLOT(slot + 4) | SLOT(slot + 6)) & SLOT_USED; )
            if ((slot -= 8) == 0) for (;;) host_busy();
        SLOT(slot) = glyph | SLOT_USED | SLOT_NEW;
        tag = SLOT_USED | SLOT_NEW | 0xFF;
        u32 art = 0x958000 + (glyph & 0x7F) * 128;
        copy_glyph(glyph_slot_tile(slot), art, 64);
        copy_glyph(glyph_slot_tile(slot) + 16, art + 64, 64);
    } else {
        for (slot = 2; SLOT(slot) & SLOT_USED; ) if ((slot += 2) == SLOTS) for (;;) host_busy();
        SLOT(slot) = glyph | SLOT_USED | SLOT_NEW;
        copy_glyph(glyph_slot_tile(slot), 0x9B8CAA + (glyph & 0x7F) * 32, 32);
    }
    if (big) SLOT(slot + 2) = SLOT(slot + 4) = SLOT(slot + 6) = tag;
    LINE_SLOT(line_slot) = slot;
    return slot;
}

/* func_82D298: draw one line. Text: a glyph number, 0x8000 | 15-bit signed pixels to move right, or 0 = end. */
void staff_roll_line(u16 line, u16 y, u16 text) {
    u16 x = 0, line_slot = (line & 7) * 64;
    for (u16 w; (w = rom16(0x820000 | text)) != 0; ) {
        text += 2;
        if (w & 0x8000) { x += ((w & 0x7FFF) ^ 0x4000) - 0x4000; continue; }
        bool big = w & GLYPH_BIG;
        u16 slot = glyph_slot(w, line_slot);
        line_slot += 2;
        if (oam_first_free < oam_last_free) {
            u16 o = oam_last_free -= 4;
            u16 at = (u8)(y - 12) << 8 | x;
            if (w < GLYPH_ACCENTS) at -= 6 << 8 | 4;
            RAM16(0x1BE0 + o) = at;
            RAM16(0x1BE2 + o) = 0x3E00 | glyph_slot_tile(slot);
            int shift = o >> 1 & 6;           /* two bits a sprite: x bit 8 = 0, size */
            u8 *high = &RAM8(0x1DE0 + (o >> 4));
            *high = (*high & ~(3 << shift)) | (big ? 2 << shift : 0);
        }
        if (w >= GLYPH_ACCENTS) x += big ? 14 : 10;
    }
}

/* func_82D02B: scroll by half a pixel, draw the lines in view and upload new glyphs in runs */
void staff_roll_frame(void) {
    enum { MUSIC_FADES = 0x0D00, ROLL_ENDS = 0x0D78 };
    for (int s = 0; s < SLOTS; s += 2) SLOT(s) &= ~(SLOT_USED | SLOT_NEW);

    u16 before = scroll_fraction;
    scroll_fraction += 0x80;
    if ((before ^ scroll_fraction) & 0xFF00) {
        scroll_pixels++;
        if (scroll_pixels == MUSIC_FADES) music_control(MUSIC_FADE_SLOW);
        u16 row = scroll_pixels;
        if (row >= ROLL_ENDS) { play_flags |= PLAY_OVER; row = 0; }    /* (0: a leftover of setting the flag) */
        if (scroll_pixels >= MUSIC_FADES) palette_fade_row(row);
    }

    u16 line = 0, y = -scroll_pixels + rom16(ROLL_LINES);
    while (y & 0x8000) y += rom16(ROLL_LINES + 4 * ++line);
    do {
        staff_roll_line(line, y, rom16(ROLL_LINES + 4 * line + 2));
        y += rom16(ROLL_LINES + 4 * ++line);
    } while (y < 0xEC);

    int run = -1;                             /* $82D118 lists the slots in tile order */
    for (int tile = 0; tile <= SLOTS / 2; tile++) {
        bool fresh = tile < SLOTS / 2 && SLOT(rom16(0x82D118 + 2 * tile)) & SLOT_NEW;
        if (fresh && run < 0) run = tile;
        if (!fresh && run >= 0) {
            vram_queue_add(0x7E0000 | (GLYPH_TILES + run * 32), run * 16, (tile - run) * 32);
            run = -1;
        }
    }
}

/* func_82DDAD: the game over screen's animated picture: 12 x 10 tiles, frames 0-5 once, then nothing moves but
 * the counter's low byte */
void game_over_background(void) {
    u16 t = RAM16(0x0250) + 0x30;
    if (t >= 0x0600) t &= 0x00FF;
    RAM16(0x0250) = t;
    u16 picture = rom16(0x82DE07 + (t >> 8 & 6));
    for (int row = 0; row < 10; row++) vram_queue_add(0x820000 | (picture + row * 24), 0x050A + row * 32, 24);
}

/* func_82DCD7: everything in VRAM for the game over screen */
static void game_over_load(void) {
    hw_write8(VMAIN, 0x80);
    backdrop_load_picture(0x898000);
    for (int i = 0; i < 16; i++) palette(i) = rom16(0x80EF01 + 2 * i);
    sprites_hide_all();
    vram_copy(0x0800, 0x92CB0E, 0x1600);
    vram_copy(0x1C00, 0x86F97E, 0x0700);      /* quirk: runs over the bank's end, so the last 126 bytes are low RAM */
    int n = 0;                                /* big sprites: { u8 x, y; u16 tile; } up to a pair 0, 0 */
    do {
        RAM16(0x1BE0 + n) = rom16(0x82E0DD + n);
        RAM16(0x1BE2 + n) = rom16(0x82E0DF + n);
        n += 4;
    } while (rom16(0x82E0DD + n));
    for (int i = 0; i < 0x20; i++) RAM8(0x1DE0 + i) = 0xAA;
    for (int i = 0; i < 16; i++) palette(0xC0 + i) = rom16(0x82E1EF + 2 * i);
    vram_clear(0x0400, 0x400);
    stage_frame = 0;
    vram_strings(0x82, 0xDDED);
    game_over_background();
    hw_write8(BG3HOFS, 0);     hw_write8(BG3HOFS, 0);
    hw_write8(BG3VOFS, 0xFB);  hw_write8(BG3VOFS, 0xFF);               /* 5 pixels down */
    palette(0x11) = 0x318C;
}

/* func_82DC3A: nine seconds, or until Start, A or B */
void game_over_screen(void) {
    nmi_flags = (nmi_flags | NMI_FRAME_READY) & ~NMI_KEEP_ALIVE;
    screen_off_after_frame();
    video_reset();
    nmi_flags &= ~NMI_HUD;
    hdma_init();
    vram_queue_flush();
    game_over_load();
    hdma_enable = 0x20;
    hw_write16(TM, 0x1006);                   /* sprites on the sub screen, added to ... */
    hw_write16(CGWSEL, 0x0202);               /* ... BG2 */
    hw_write8(COLDATA, 0xE0);
    palette_upload();
    music_start_song(SONG_GAME_OVER);
    nmi_flags = (nmi_flags | NMI_FRAME_READY) & ~NMI_KEEP_ALIVE;
    screen_on();
    for (int n = 540; n; n--) {
        yield_frame();
        game_over_background();
        pads_find_presses();
        if (skip_pressed()) break;
    }
    hw_write16(CGWSEL, 0);
}

/* func_82D9BD: the publisher's logo after power-on: four seconds, fading out over the last 16 frames */
void logo_screen(void) {
    enum { REGISTERS = 0x82D996 };            /* { u8 register, value; } ended by a negative register */
    for (u32 r = REGISTERS; !(rom8(r) & 0x80); r += 2) hw_write8(INIDISP + rom8(r), rom8(r + 1));
    hw_write8(VMAIN, 0x80);
    vram_clear(0, 16);
    vram_copy(0x2000, 0x97E660, 0x0CC0);
    vram_clear(0x4000, 0x400);
    vram_copy(0x4000, 0x82DABA, 0x0180);
    for (int i = 0; i < 16; i++) palette(i) = rom16(0x97E640 + 2 * i) ^ 0x7FFF;    /* stored as a negative */
    vram_queue_reset();
    oam_clear();
    oam_upload();
    palette_upload();
    hw_write16(VTIME, 0x0106);
    nmi_flags = 0;
    hw_read8(RDNMI);
    hw_write8(NMITIMEN, 0x81);
    hdma_enable = 0;
    hw_write8(BG34NBA, 0);
    yield_frame();
    hw_write8(INIDISP, 15);
    for (int n = 240; n; n--) {
        if (n < 16) hw_write8(INIDISP, n);
        yield_frame();
        pads_find_presses();
        if (skip_pressed()) break;
    }
    screen_off_after_frame();
}
