/* The engine around the game: frame loop, vblank uploads, input and its recorder, sound requests, maths, stage flow.
 * Overview and data formats: docs/kernel.md. */
#include "kernel.h"

/* ---- hardware registers used here ---- */
enum { INIDISP = 0x2100, OAMADDL = 0x2102, OAMDATA = 0x2104, VMAIN = 0x2115, VMADDL = 0x2116, CGADD = 0x2121,
       CGDATA = 0x2122, BG1HOFS = 0x210D, BG1VOFS = 0x210E, BG34NBA = 0x210C, TM = 0x212C, SLHV = 0x2137,
       OPHCT = 0x213C, STAT78 = 0x213F, APUIO3 = 0x2143, NMITIMEN = 0x4200, VTIMEL = 0x4209, MDMAEN = 0x420B,
       HDMAEN = 0x420C, RDNMI = 0x4210, TIMEUP = 0x4211, HVBJOY = 0x4212, JOY1L = 0x4218, JOY2L = 0x421A,
       JOYSER0 = 0x4016, JOYSER1 = 0x4017, DMA0 = 0x4300, DMA1 = 0x4310 };
enum { NMI_ON_AUTOJOY = 0x81, NMI_ON_AUTOJOY_VIRQ = 0xA1 };

static u16 hw_read16(u16 reg) { u8 lo = hw_read8(reg); return lo | hw_read8(reg + 1) << 8; }

/* one general DMA: `mode` is DMAP | B-bus register << 8 */
static void dma(u16 channel, u16 mode, u32 src, u16 size) {
    hw_write16(channel, mode);
    hw_write16(channel + 2, src);
    hw_write8(channel + 4, src >> 16);
    hw_write16(channel + 5, size);
    hw_write8(MDMAEN, channel == DMA0 ? 1 : 2);
}
static void dma_to_vram(u16 vram, u32 src, u16 size) {
    hw_write16(VMADDL, vram);
    dma(DMA0, 0x1801, src, size);
}

/* ================================================ input ================================================ */

/* Part of $8080E8. X counts as B and Y as A, so jumping and casting each have two buttons. */
static u16 read_pad(u16 joy, u16 serial) {
    u16 pad = hw_read16(joy) & (0xFFF0 | PAD_REEL);
    if (pad & BTN_X) pad |= BTN_B;
    if (pad & BTN_Y) pad |= BTN_A;
    return pad | (hw_read8(serial) & PAD_CONNECTED);
}
void read_pads(void) {
    pad1_held = read_pad(JOY1L, JOYSER0);
    pad2_held = read_pad(JOY2L, JOYSER1);
    pad1_raw = pad1_held;
    pad2_raw = pad2_held;
}

/* func_808BC0: which buttons went down since the last call */
void pads_find_presses(void) {
    pad1_pressed = pad1_held & pad1_released;
    pad1_released = ~pad1_held;
    pad2_pressed = pad2_held & pad2_released;
    pad2_released = ~pad2_held;
}

/* The log ring at $7EB000 (2 KiB) keeps the most recent attempts as input recordings, newest first in a chain:
 *   +0 link to the previous attempt (negative: this is the oldest)
 *   +2 end of this recording, bit 15 set while it is still being written
 *   +4 stage | game_flags bit 0 << 12 | $2000 in progress | $4000 cleared
 *   +6 runs: buttons in the low byte, frames in the high byte; $00FF ends the list */
#define LOG_RING      0xB000
#define LOG_MASK      0x07FE
#define LOG_END       0x00FF
#define log_word(at)  RAM16(LOG_RING + (at))
#define log_oldest    RAM16(0xAFFC)
#define log_newest    RAM16(0xAFFE)

/* func_82C4A5, another area's leaf, repeated here so the recorder can be tested: forget the oldest attempt to make
 * room. Fails, and stops the recording, when the attempt being written is the only one left. */
static bool log_forget_oldest(void) {
    u16 tail = log_oldest & LOG_MASK, at = log_newest;
    if (at == log_oldest) { log_write = 0xFFFF; return false; }
    u16 newer;
    do { host_busy(); newer = at; at = log_word(newer); } while (!(at & 0x8000) && at != tail);
    log_word(newer) = 0xFFFF;
    log_oldest = newer;
    return true;
}

static void log_mark_end(void) { log_word((log_newest + 2) & LOG_MASK) = log_write | 0x8000; }

/* Only the direction pad, B, A and L matter to the game; they are squeezed into one byte. The original leaves bit 5 empty. */
static u8 pack_buttons(u16 pad) { return (pad >> 8 & 0x8F) | (pad & (BTN_A | BTN_L)) >> 1 | (pad & PAD_REEL) << 4; }
static u16 unpack_buttons(u8 code) { return (code & 0x8F) << 8 | (code << 1 & (BTN_A | BTN_L)) | (code >> 4 & PAD_REEL); }

/* Second half of func_808B34: append this frame to the recording */
static void record_input(void) {
    if (log_write & 0x8000) return;
    u8 *run = &wram[LOG_RING + log_write], code = pack_buttons(pad1_held);
    if (run[0] == code && run[1] != 0xFF) { run[1]++; return; }

    u16 next = (log_write + 2) & LOG_MASK;
    if (next == log_oldest && !log_forget_oldest()) {
        log_word((next - 2) & LOG_MASK) = LOG_END;    /* out of room: the last run is lost to the end marker */
        return;
    }
    log_write = next;
    log_word(next) = 0x0100 | code;
    log_mark_end();
}

/* $808AEB: take the pad from a recording instead */
static void replay_input(void) {
    if (--replay_count == 0) {
        log_write += 2;                               /* low word of the pointer; recordings do not cross a bank */
        u16 run = mem16(replay_ptr);
        if (run == LOG_END) { stage_flags |= STAGE_OVER; return; }   /* (the real pad shows through for one frame) */
        replay_count = run >> 8;
    }
    pad1_held = unpack_buttons(mem8(replay_ptr));
}

/* func_808B34: the game's input for this frame */
void input_step(void) {
    if (!(stage_flags & STAGE_INPUT_LOCKED)) {
        if (game_flags & GAME_REPLAY) replay_input();
        else record_input();
    }
    pads_find_presses();
}

/* func_808BE7: reserve the word for the end marker when an attempt is over */
void recording_close(void) {
    if (game_flags & GAME_REPLAY || log_write & 0x8000) return;
    u16 next = (log_write + 2) & LOG_MASK;
    if (next == log_oldest && !log_forget_oldest()) {
        log_write = 0xFFFF;
        ring_reset();                                  /* one attempt filled all 2 KiB: throw it away */
        return;
    }
    log_write = next;
    log_mark_end();
}

/* ================================================ screen ================================================ */

/* func_8083EC: run the queued transfers, during vblank or with the screen off */
void vram_queue_flush(void) {
    hw_write8(VMAIN, 0x80);
    for (VramCopy *c = RAM_AT(VramCopy, VRAM_QUEUE); c->size; c++)
        dma_to_vram(c->vram, c->src | c->bank << 16, c->size);
    vram_queue_reset();
}

/* func_808A99 */
void vram_queue_reset(void) {
    vram_queue_end = VRAM_QUEUE;
    RAM16(VRAM_QUEUE) = 0;
}

/* func_808AA4: copy `size` bytes to VRAM word address `vram` at the next vblank. (The original takes the bank from
 * the stack.) A full queue silently drops the request. */
void vram_queue_add(u32 src, u16 vram, u16 size) {
    host_long_work(0x808000, 0x808AAB);               /* a vblank anywhere since the last request, when the menus lag */
    host_long_work(0x808AC9, 0x9DFFFF);
    u16 end = vram_queue_end;
    if (end == VRAM_QUEUE_LAST) return;
    host_long_work(0x808AAB, 0x808AB2);
    VramCopy *c = RAM_AT(VramCopy, end);
    *c = (VramCopy){ size, vram, src, src >> 16 };
    c[1].size = 0;
    host_long_work(0x808AB2, 0x808AC9);               /* if it comes right here, it empties the queue... */
    vram_queue_end = end + sizeof *c;                 /* ...and then what is added next is lost: the queue starts with a 0 */
}

/* Tile sources whose bit 15 is clear changed since the last upload. */
static bool needs_upload(u16 *tiles) {
    if (*tiles & 0x8000) return false;
    *tiles |= 0x8000;
    return true;
}
/* sprite tiles sit in a 16-tile wide grid: each row of 8x8 tiles is $100 VRAM words below the last */
static void upload_tile_rows(u16 vram, u32 src, int rows, u16 row_bytes) {
    for (int i = 0; i < rows; i++) dma_to_vram(vram + i * 0x100, src + i * row_bytes, row_bytes);
}

/* The line is drawn in software into 2bpp-style tiles at $1000 (planes 0-1 only), 64 bytes per 16x16 sprite, one
 * 8x8 column of two after the other. */
static void upload_line_tiles(void) {
    if (!line_tiles_end) return;
    u16 src = 0x1000, vram = 0x0040;
    for (;;) {
        do {
            static const u16 part[4] = { 0x000, 0x100, 0x010, 0x110 };
            for (int i = 0; i < 4; i++, src += 16) dma_to_vram(vram + part[i], src, 16);
            vram += 0x20;
        } while (vram < line_tiles_end);
        if (!line_tiles_end2) break;
        line_tiles_end = line_tiles_end2;
        line_tiles_end2 = 0;
        vram = 0x0240;
    }
    line_tiles_end = 0;
}

/* $8081AC. A frame is uploaded only once the main task declares it finished; when the game lags, the screen just
 * keeps the old one (NMI_KEEP_ALIVE still restores the brightness that the water line IRQ lowered). */
void nmi_handler(void) {
    hw_read8(RDNMI);
    nmi_count++;
    if (nmi_flags & NMI_FRAME_READY) {
        hw_write16(OAMADDL, 0);
        dma(DMA1, 0x0400, 0x1BE0, 0x220);
        vram_queue_flush();
        if (body_tiles == 0xFFFF - 0x8000) {          /* $7FFF: the squashed player, rescaled into $7E6000 */
            body_tiles = 0xFFFF;
            upload_tile_rows(0x0010, 0x7E6000, 4, 0x60);
        } else if (needs_upload(&body_tiles))
            upload_tile_rows(0x0010, 0x8F0000 | body_tiles, 4, 0x60);
        if (needs_upload(&arm_tiles))   upload_tile_rows(0x0400, 0x990000 | (u16)(arm_tiles + 0x5049), 2, 0x40);
        if (needs_upload(&hook_tiles))  upload_tile_rows(0x0420, 0x9B0000 | (u16)(hook_tiles + 0x59AF), 2, 0x40);
        if (needs_upload(&hook_tiles2)) upload_tile_rows(0x0100, 0x9B0000 | (u16)(hook_tiles2 + 0x59AF), 1, 0x20);
        upload_line_tiles();
        if (nmi_flags & NMI_HUD) {
            dma_to_vram(0x05F6, 0x0300, 12);          /* high score */
            dma_to_vram(0x05A7, 0x030C, 12);          /* score */
            dma_to_vram(0x05B8, 0x0318, 8);           /* countdown */
        }
        if (!(palette_start & 0x8000)) {
            hw_write8(CGADD, palette_start);
            dma(DMA0, 0x2200, 0x7E0000 | (PALETTE + palette_start * 2), palette_count * 2);
            palette_start |= 0x8000;
        }
        hw_write8(BG1HOFS, bg1_scroll_x); hw_write8(BG1HOFS, bg1_scroll_x >> 8);
        u16 y = bg1_scroll_y - 1;
        hw_write8(BG1VOFS, y); hw_write8(BG1VOFS, y >> 8);
        hw_write16(OAMADDL, oam_first | 0x8000);
        hw_write8(HDMAEN, hdma_enable);
    } else if (!(nmi_flags & NMI_KEEP_ALIVE))
        return;
    hw_write8(NMITIMEN, NMI_ON_AUTOJOY_VIRQ);
    hw_write8(INIDISP, 0x0F);
}

/* $808433: at the water surface, wait for the right edge of the picture and dim everything below */
void water_line_irq(void) {
    hw_read8(TIMEUP);
    hw_write8(NMITIMEN, NMI_ON_AUTOJOY);
    hw_read8(STAT78);
    do { hw_read8(SLHV); hw_read8(OPHCT); } while (!(hw_read8(OPHCT) & 1));   /* until H >= 256 */
    hw_write8(INIDISP, irq_brightness);
}

/* func_8084B4: power-on values for the PPU and the CPU's own registers, as (register, value) pairs */
void ppu_init(void) {
    for (u32 p = 0x808464; !(rom8(p) & 0x80); p += 2) hw_write8(INIDISP + rom8(p), rom8(p + 1));
    for (u32 p = 0x8084AB; !(rom8(p) & 0x80); p += 2) hw_write8(NMITIMEN + rom8(p), rom8(p + 1));
}

/* func_808A11 */
void screen_on(void) {
    nmi_flags |= NMI_FRAME_READY;
    yield_frame();
    hw_write8(INIDISP, 0x0F);
    irq_brightness = 0x0F;
}
/* func_808A2B */
void screen_off(void) {
    nmi_flags &= ~NMI_FRAME_READY;
    hw_write8(NMITIMEN, NMI_ON_AUTOJOY);
    hw_write8(INIDISP, 0x8F);
    hw_write8(HDMAEN, 0);
}
/* func_808A27 */
void screen_off_after_frame(void) { yield_frame(); screen_off(); }

/* func_808A42: every sprite off screen, tile 0, small */
void oam_clear(void) {
    for (int i = 0; i < 128; i++) oam_shadow[i] = (Sprite){ 0x00, 0xE0, 0 };
    memset(&oam_shadow[128], 0, 0x40);                /* 32 bytes too many; what follows is unused */
}
/* func_808A63 */
void oam_upload(void) {
    hw_write16(OAMADDL, 0);
    for (int i = 0; i < 0x220; i++) hw_write8(OAMDATA, wram[0x1BE0 + i]);
}
/* func_808A81 */
void palette_upload(void) {
    hw_write8(CGADD, 0);
    for (int i = 0; i < 0x200; i++) hw_write8(CGDATA, wram[PALETTE + i]);
}

static void hide(Sprite *s) { s->x = 0; s->y = 0xE0; }

/* func_809022 */
void sprites_hide_all(void) { for (int i = 0; i < 128; i++) hide(&oam_shadow[i]); }

/* func_809036: sprites 0-23 have fixed owners (line, player); the objects share 24-127, taking them from both ends */
void sprites_begin(void) {
    oam_low = 24 * sizeof(Sprite);
    oam_high = 128 * sizeof(Sprite);
    oam_first = 0;
}
/* func_809048: hide the unused middle, and give priority to the sprites allocated from the top */
void sprites_end(void) {
    for (u16 at = oam_low, n = (u16)(oam_high - oam_low) >> 2; n; n--, at += sizeof(Sprite))
        hide(RAM_AT(Sprite, 0x1BE0 + at));
    oam_first = (oam_high & 0x1FC) >> 1;
}

/* ================================================ sound ================================================ */

enum { SOUND_SFX = 1, SOUND_LOAD_SONG = 2, SOUND_LOAD_EFFECTS = 3, SOUND_CONTROL = 4 };     /* c/sound.h */
enum { CONTROL_FADE_OUT = 1 };

static void sound_send(u16 command, u16 param) {
    sound_param = param;
    sound_what = command;
    sound_command();
}

/* func_8088E5 */
void music_silence(void) {
    music_state = 0;
    sound_send(SOUND_LOAD_EFFECTS, 1);
    sound_send(SOUND_LOAD_SONG, 0);
}

/* func_808907: nothing happens if the song is already playing; otherwise the old one fades out first (blocking) */
void music_start_song(u16 song) {
    song &= 0x3F;
    if (music_state & 0x8000) {
        if (((music_state ^ song) & 0x3F) == 0) return;
        sound_send(SOUND_CONTROL, CONTROL_FADE_OUT);
        while (hw_read8(APUIO3) & 4) {}
    }
    music_state = (music_state & 0xFFC0) | song | 0x8000;
    sound_send(SOUND_LOAD_EFFECTS, 1);
    sound_send(SOUND_LOAD_SONG, song);
}

/* func_808968: request an effect for the next frame. One request per frame wins, by priority; so does an effect
 * still sounding (APUIO3 bit 0) over a less important new one. */
void sound_effect(u8 sfx) {
    if (sfx == SFX_STOP_DIZZY && (sfx_pending & 0xFF) != SFX_DIZZY) return;
    u8 priority = rom8(0x8089A9 + sfx);
    bool busy = sfx_pending & 0x8000 || hw_read8(APUIO3) & 1;
    if (busy && priority < sfx_priority) return;
    sfx_priority = priority;
    sfx_pending = sfx | 0x8000;
}

/* part of $808140: hand the request to the driver, once per frame */
static void sound_flush(void) {
    if (!(sfx_pending & 0x8000)) return;
    sfx_pending &= 0x7FFF;
    sound_send(SOUND_SFX, rom8(0x8089C9 + (sfx_pending & 0xFF)));   /* $1A and up: silence */
}

/* ================================================ maths ================================================ */

/* The SNES divider: 16 by 8 bits; a zero divisor gives $FFFF */
static u16 divide(u16 n, u8 d) { return d ? n / d : 0xFFFF; }
static u16 magnitude(s16 v) { return v < 0 ? -v : v; }

/* func_808C30: long side * secant(short / long), good for sides up to 255 */
u16 vector_length(s16 dx, s16 dy) {
    u16 x = magnitude(dx), y = magnitude(dy);
    u8 longer = y < x ? x : y, shorter = y < x ? y : x;
    u8 ratio = divide(shorter << 7, longer);          /* 128 = 1.0 */
    u32 sum = (longer << 8) + longer * rom8(0x808C7C + ratio);
    return sum >> 8;
}

/* func_808D00: direction of a vector */
u16 angle_of(s16 dx, s16 dy) {
    u16 x = magnitude(dx), y = magnitude(dy);
    bool steep = y >= x;
    u16 a = steep ? arctangent(x, y) : arctangent(y, x);
    if (dx >= 0) {
        if (dy >= 0) return steep ? 256 - a : a;
        return steep ? 768 + a : (1024 - a) & 1023;
    }
    if (dy >= 0) return steep ? 256 + a : 512 - a;
    return steep ? 768 - a : 512 + a;
}

/* func_808F0C */
s16 sine(u16 angle) { return roms16(0x818000 + (angle & 1023) * 2); }
/* func_808F18 */
SinCos sine_cosine(u16 angle) { return (SinCos){ sine(angle), sine(angle + 256) }; }

/* ================================================ data ================================================ */

/* func_808F34: LZ with a 16-byte window (kept in a ring, initially zero). A flag byte, highest bit first, says for
 * each of the next eight items: 0 = one literal byte; 1 = copy, a byte with length-1 in the high nibble and
 * distance 16-n in the low one. Length nibble 0 means a length byte follows; that 0 means a 16-bit one;
 * and that 0 is the end. Whenever `left` bytes are written, `next` redirects the output, so one stream can fill
 * several buffers. */
static void unpack_put(Unpack *u, u8 ring[16], unsigned *pos, u8 byte) {
    wram[u->dest++] = byte;
    ring[*pos] = byte;
    *pos = (*pos + 1) & 15;
    if (--u->left == 0) u->next(u);
}
void unpack(u32 src, Unpack *u) {
    u8 ring[16] = { 0 };
    unsigned pos = 0;
    for (;;) {
        u8 flags = rom8(src++);
        for (int item = 0; item < 8; item++, flags <<= 1) {
            u8 code = rom8(src++);
            if (!(flags & 0x80)) { unpack_put(u, ring, &pos, code); continue; }
            unsigned length = code >> 4;
            if (!length) length = rom8(src++);
            if (!length) {
                length = rom16(src);
                src += 2;
                if (!length) return;
            }
            unsigned from = (pos + (code & 15)) & 15;
            for (length++; length; length--, from = (from + 1) & 15) unpack_put(u, ring, &pos, ring[from]);
        }
    }
}

static u16 header_of(u8 stage) { return rom16(0x81F218 + stage * 2); }
/* func_809071 (for stage_id; X holds an offset to add) */
u16 stage_header(void) { return header_of(stage_id); }
/* func_809089 */
u16 stage_word_of(u8 stage, u16 offset) { return rom16(0x810000 | (u16)(header_of(stage) + offset)); }
/* func_809084 */
u16 stage_word(u16 offset) { return stage_word_of(stage_id, offset); }
/* func_8090A2 */
u8 stage_number_of(u8 stage) { return stage_word_of(stage, STAGE_NUMBER); }
/* func_80909D */
u8 stage_number(void) { return stage_number_of(stage_id); }

/* ================================================ tasks ================================================ */

/* func_808178 / $808197: a task runs until it yields; the kernel then resumes the next of the four. Only task 0
 * (main_task) does anything: tasks 1-3 are created on the idle loop `for (;;) yield_frame();` and nothing in the ROM
 * gives them other work. Swapping stacks has no C equivalent, so the platform supplies it. */
void yield_frame(void) { host_switch_task(); }

/* $8080E8: the scheduler, once per video frame */
void frame_loop(void) {
    for (;;) {
        host_wait_vblank();                           /* until the NMI has counted and the pads have been read */
        frame_logic();
    }
}
void frame_logic(void) {
    read_pads();
    sound_flush();
    for (int task = 0; task < 4; task++) host_switch_task();
}

/* $808000: reset */
void boot(void) {
    hw_write8(NMITIMEN, 0); hw_write8(MDMAEN, 0); hw_write8(HDMAEN, 0);
    hw_write16(VTIMEL, 262);
    /* (eight signature bytes at $0208 tell a reset from power-on, but both cases do the same) */
    ring_reset();
    memset(wram, 0, 0x1800);                          /* $1800-$1A01, the sound driver's memory, is left alone */
    memset(wram + 0x1A02, 0, 0x8000 - 0x1A02);        /* and so is $7E8000-$7EFFFF with the recordings */
    memset(wram + 0x10000, 0, 0x10000);
    for (int i = 0; i < 8; i++) wram[0x0208 + i] = rom8(0x80845C + i);
    hw_write16(VMADDL, 0);
    for (int i = 0; i < 0x8000; i++) hw_write16(0x2118, 0);
    /* here: four task stacks with a return address each, main_task in the first, the idle loop in the others */
    sound_init();
    music_state = sfx_priority = sfx_pending = 0;
    music_silence();
    hdma_enable = 0;
    hw_write8(BG34NBA, 0);
    nmi_flags = 0;
    hw_read8(RDNMI);
    hw_write8(NMITIMEN, NMI_ON_AUTOJOY);
    pad2_released = 0xFFFF;                           /* (twice; pad 1's was probably meant as well) */
    frame_loop();
}

/* ================================================ game flow ================================================ */

enum { START_LIVES = 0x10, GAME_SECONDS = 30 * 60, SHORT_GAME_SECONDS = 5 * 60, MISS_PENALTY = 20 };

static void prepare_field(void) {                     /* repeated at several places in the original */
    video_reset();
    stage_objects_load();
    music_start_song(stage_word(STAGE_MUSIC));
}

/* func_8087F6: screen off, everything that reaches the PPU each frame back to nothing */
void video_reset(void) {
    screen_off();
    nmi_flags |= NMI_HUD;
    vram_queue_reset();
    oam_clear();
    oam_upload();
    hw_write16(VTIMEL, 262);                          /* a line that never comes */
    hw_read8(RDNMI);
    hw_write8(NMITIMEN, NMI_ON_AUTOJOY);
    hdma_enable = 0;
    hw_write8(BG34NBA, 0);
    yield_frame();
    sprite_palette_load();
    body_tiles = arm_tiles = hook_tiles = hook_tiles2 = palette_start = 0xFFFF;
}

static void stage_run(bool paused);
/* func_8086FC: one attempt at stage_id, from the map load to the moment STAGE_OVER is set */
void play_stage(void) {
    video_reset();
    countdown_init();
    hud_tiles_load();
    hud_text_init();
    hdma_init();
    palette_upload();
    pad1_held = pad1_pressed = 0;
    line_draw_enable();
    line_init();
    line_reset();
    spawn_reset();
    object_pool_clear();
    critters_reset();
    noise_reset();
    field_load();
    movers_place();
    player_init();
    while ((u16)(object_tiles_end - 1) >= map_first_tile) host_busy();   /* leftover assertions: object and map tiles */
    while ((u16)(object_tiles_end - 1) >= 0x200) host_busy();  /* overlap in VRAM, so hang */
    map_draw_screen();
    backdrop_load();
    sprites_hide_all();
    palette_upload();
    stage_frame = 0;
    stage_flags = 0;
    field_intro();
    stage_frame = 0;
    stage_flags &= STAGE_ODD_FRAME;
    pad1_released = pad2_released = 0;                /* buttons already down do not count as presses */
    nmi_flags |= NMI_KEEP_ALIVE;
    stage_run(false);
}
/* The frames of the attempt. `paused`: begin in the middle of a pause (task_resume). */
static void stage_run(bool paused) {
    do {
        if (paused) {
            pause_run();
            paused = false;
        } else {
            host_resume_point(RESUME_STAGE);
            nmi_flags |= NMI_FRAME_READY;
            yield_frame();
            nmi_flags &= ~NMI_FRAME_READY;
            water_line_set();
            stage_frame++;
            pause_check();
        }
        input_step();
        movers_update();
        player_update();
        camera_update();
        spawn_update();
        object_pool_update();
        critters_update();
        line_frame();
        sprites_begin();
        player_draw();
        objects_draw();
        critters_draw();
        movers_draw();
        sprites_end();
        line_draw();
        countdown_update();
        water_update();
        noise_step();
    } while (!(stage_flags & STAGE_OVER));
    nmi_flags |= NMI_FRAME_READY;
    nmi_flags &= ~NMI_KEEP_ALIVE;
    exit_clear_door();
    sound_effect(SFX_SILENCE);
}

/* func_8088B2: attract mode plays a built-in recording or one from SRAM */
void play_demo(void) {
    u16 recording = attract_pick();
    stage_id = recording;
    game_flags = GAME_RUNNING | GAME_DEMO | GAME_REPLAY | (recording >> 12 & GAME_LIFE_TAKEN);
    prepare_field();
    play_stage();
}

static bool replay_menu_run(u16 *stage);
/* func_808840: watch recordings until the player leaves (false) or chooses a field to start from (true) */
bool replay_menu(u16 *stage) {
    screen_off_after_frame();
    hud_tiles_load();
    hdma_init();
    sprites_hide_all();
    palette_upload();
    game_flags = 0;
    return replay_menu_run(stage);
}
static bool replay_menu_run(u16 *stage) {
    for (;;) {
        screen_on();
        replay_menu_screen();
        u16 choice = RAM16(0x560C);
        if (!(choice & 0x8000)) return false;
        if (choice & 0x4000) { *stage = choice & 0xFF; return true; }
        stage_id = choice;
        game_flags = GAME_RUNNING | GAME_REPLAY | (choice >> 12 & GAME_LIFE_TAKEN);
        video_reset();                                /* a frame passes in it, still with the old score */
        RAM16(0x0257) = 0;                            /* score and lives, as for a new game */
        RAM16(0x0259) = START_LIVES << 8;
        stage_objects_load();
        music_start_song(stage_word(STAGE_MUSIC));
        play_stage();
        game_flags = GAME_RUNNING;
    }
}

/* $8085C2: which field follows, or false for the ending. Doors lead to different fields. But when the clock has run
 * out (30 minutes; 5 in the short game) anyone who got as far as field 12 goes straight to the last field, by
 * following first doors until one leads to the ending. */
static bool next_field(void) {
    u8 door = RAM8(0x043B) & 3;                       /* left by the player's exit animation */
    u8 next = stage_word(STAGE_EXITS + door);
    if (next == 0xFF) return false;
    stage_id = next;
    if (time_left == 0 && !(game_flags & GAME_SHORT)) in_bank_0 = true;       /* see kernel.h */
    if (time_left == 0 && (game_flags & GAME_SHORT || stage_number() >= 12))
        for (int i = 0; i < 64 && (next = stage_word(STAGE_EXITS)) != 0xFF; i++) stage_id = next;
    return true;
}

static void ending_run(void);
/* $808618: the last field dissolves around the player and the credits roll (details in the ending's own area) */
static void play_ending(void) {
    stage_flags = (stage_flags | STAGE_ENDING | STAGE_CLOCK_STOPPED) & ~STAGE_OVER;
    RAM16(0x0272) = 240;                              /* frames of fading */
    nmi_flags |= NMI_KEEP_ALIVE;
    ending_run();
}
static void ending_run(void) {
    do {
        host_resume_point(RESUME_ENDING);
        nmi_flags |= NMI_FRAME_READY;
        yield_frame();
        nmi_flags &= ~NMI_FRAME_READY;
        if (RAM16(0x0272)) water_line_set();
        else hw_write16(TM, 0x0013);
        stage_frame++;
        movers_update();
        spawn_update();
        object_pool_update();
        critters_update();
        sprites_begin();
        objects_draw();
        critters_draw();
        movers_draw();
        if (RAM16(0x0272)) {
            countdown_update();
            ending_fade();
            if (--RAM16(0x0272) == 0) {
                staff_roll_begin();
                nmi_flags &= ~NMI_HUD;
                hdma_enable = 0x20;
                RAM16(0x0BB2) = 0x200;                /* the water sinks out of the map */
                RAM16(0x0BBC) = RAM16(0x0BBE) = 0xC000;
                RAM16(0x0BBA) = RAM16(0x0BC4) = 0;
                staff_roll_frame();
            }
        } else
            staff_roll_frame();
        sprites_end();
        water_update();
        noise_step();
    } while (!(stage_flags & STAGE_OVER));
    nmi_flags |= NMI_KEEP_ALIVE;
    screen_off_after_frame();
    nmi_flags = 0;
    for (int i = 0; i < 120; i++) yield_frame();
    music_silence();
}

/* $808528-$8085C1: a game from stage_id until the lives or the fields run out */
static void play_fields(bool played);
static void game_finished(void);
static void play_game(bool short_game) {
    screen_off();
    game_flags = GAME_RUNNING;
    RAM16(0x0257) = 0;                                /* score: 6 BCD digits at $0257-$0259 */
    RAM16(0x0259) = START_LIVES << 8;                 /* its top byte, and the lives */
    time_left = GAME_SECONDS;
    if (short_game) { time_left = SHORT_GAME_SECONDS; game_flags |= GAME_SHORT; }
    take_mark_new_game();
    play_fields(false);
}
/* `played`: play_stage() has just returned for the first field (task_resume) */
static void play_fields(bool played) {
    do {
        if (!played) game_flags &= ~GAME_LIFE_TAKEN;
        for (;;) {
            if (!played) {
                video_reset();
                stage_objects_load();
                hud_tiles_load();
                hud_text_init();
                hdma_init();
                palette_upload();
                music_start_song(stage_word(STAGE_MUSIC));
                tutorial_show();
                take_begin_recording();
                play_stage();
            }
            played = false;
            recording_close();
            if (stage_flags & STAGE_CLEARED) break;
            take_missed();
            time_left = time_left < MISS_PENALTY ? 0 : time_left - MISS_PENALTY;
            u8 left = lives;
            lives = left & 0x0F ? left - 1 : left - 7;    /* BCD */
            host_long_work(0x808587, 0x8085B8);    /* the field's last frame is shown while this goes on */
            if (left == 0) {                          /* so 10 lives are 11 attempts */
                lives = 0;
                game_over_screen();
                return;
            }
        }
        take_cleared();
    } while (next_field());
    play_ending();
    game_finished();
}
static void game_finished(void) {
    lives = 0; stage_id = 0;                          /* one 16-bit write; after a miss it is an 8-bit one */
    game_over_screen();                               /* also enters the score, probably */
}

/* Not in the original: host_field_alone (game.h) */
static void play_alone(bool played) {
    for (;;) {
        if (!played) {
            screen_off();
            game_flags = GAME_RUNNING;
            RAM16(0x0257) = 0;
            RAM16(0x0259) = START_LIVES << 8;
            time_left = GAME_SECONDS;
            RAM16(0x0262) = 0xFFFF;                   /* run_pos (replay.c): nothing is recorded */
            stage_id = host_field_alone;
            video_reset();
            stage_objects_load();
            music_start_song(stage_word(STAGE_MUSIC));
            play_stage();
        }
        played = false;
        host_field_over(stage_flags & STAGE_CLEARED);
    }
}

/* $8084DF: task 0 */
static void main_loop(bool on_title);
void main_task(void) {
    RAM16(0x0255) = 0;                                /* high score 6158 (BCD, $0254-$0256) */
    RAM16(0x0254) = 0x6158;
    in_bank_0 = false;
    ppu_init();
    if (host_field_alone >= 0) play_alone(false);
    logo_screen();
    ppu_init();
    stage_id = 0;
    main_loop(false);
}
/* `on_title`: the title screen is already there */
static void main_loop(bool on_title) {
    for (;;) {
        s16 choice = on_title ? title_run() : title_screen();
        on_title = false;
        if ((choice & 0xFF) == 0) {                   /* bit 15: Select was pressed 100 times on the title */
            stage_id = 0;
            play_game(choice & 0x8000);
        } else if (choice < 0) {
            play_demo();
        } else {
            u16 stage;
            if (!replay_menu(&stage)) continue;
            stage_id = stage;
            play_game(false);
        }
    }
}

/* Not in the original: go on from one of the places where the game's memory says it all */
void task_resume(ResumePoint at) {
    if (at == RESUME_POWER_ON) main_task();
    if (at == RESUME_STAGE || at == RESUME_PAUSE) {
        u16 kind = game_flags;                        /* tells who called play_stage */
        stage_run(at == RESUME_PAUSE);
        if (host_field_alone >= 0) play_alone(true);
        if (!(kind & GAME_REPLAY)) play_fields(true);
        else if (!(kind & GAME_DEMO)) {
            u16 stage;
            game_flags = GAME_RUNNING;
            if (replay_menu_run(&stage)) { stage_id = stage; play_game(false); }
        }
    } else if (at == RESUME_ENDING) {
        ending_run();
        game_finished();
    }
    main_loop(at == RESUME_TITLE);
}
#ifndef UMIHARA_PROGRAM                               /* the tests do not care */
WEAK void host_resume_point(ResumePoint at) { (void)at; }
#endif
