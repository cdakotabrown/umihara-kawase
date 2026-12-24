#include <stdio.h>
#include <stdlib.h>
#include "../c/kernel.h"
#include "../c/hud.h"
#include "host.h"
#include "parity.h"
#include "snes/snes.h"
#include "snes/cpu.h"
#include "coro.h"
#include "state.h"
#if __has_include("video.h")
#include "video.h"
#include "../c/view.h"
#define HAVE_VIEW
#endif

_Alignas(16) u8 wram[0x20000], rom[0x100000], sram[0x800];    /* structs are laid over them */
u8 vram[0x10000], cgram[0x200], oam[0x220];           /* copies of the PPU's, for parity.c and dumps */
Snes snes;                                            /* the PPU's memory and registers; its wram is not used */
Cpu cpu;
uint64_t mclk, next_event, last_cycle_start;          /* master clock: only the sound CPU goes by it */
uint8_t fastrom, nmi_pending, timing_in_read, hdma_pending;

bool host_parity;
unsigned long host_yields;
void (*host_message)(const char *);
void (*host_notice)(const char *);
void host_fail(const char *what) {
    fprintf(stderr, "%s\n", what);
    if (host_message) host_message(what);
    exit(2);
}

/* ================================================ the game's task ================================================ */

/* yield_frame() is called from the bottom of nested menus and loops, so the task needs a stack of its own. There are two: while a
 * loaded state is being brought back to life on one, the game that was running waits on the other. */
enum { TASK_STACK = 1 << 20 };
static Coro *task[2];
static int task_now;
static bool in_task;
static int next_task;                                 /* the frame loop resumes four tasks in turn; only the first does anything */
static ResumePoint task_from, marked, parked_at;      /* parked_at: what host_resume_point said about the yield the task is in */

static void task_entry(void) { task_resume(task_from); }
static void task_create(int which, ResumePoint from) {
    task_from = from;
    if (task[which]) coro_restart(task[which], task_entry);
    else if (!(task[which] = coro_new(task_entry, TASK_STACK))) host_fail("out of memory");
}
unsigned host_most_turns = HOST_MOST_TURNS, host_turns_seen;
static unsigned turns;                                /* host_busy() in this logic frame */
static bool stuck;                                    /* the task was left in the middle of a frame that did not end */

static void task_run(void) {
    turns = 0;
    in_task = true;
    coro_enter(task[task_now]);
    in_task = false;
    if (turns > host_turns_seen) host_turns_seen = turns;
    if (coro_overflowed(task[task_now])) host_fail("the game's stack is full");
}

void host_resume_point(ResumePoint at) { marked = at; }

/* host_replay: the task runs again with what it was told before, unheard and unseen */
static struct {
    bool on, failed;
    const Past *past;
    Position at, end;
    u32 pad_run, pad_left, answer_run, answer_left;
    u8 pad2_there;
} replay;

int host_field_alone = -1;
void (*host_on_field_over)(bool cleared);
void host_field_over(bool cleared) { if (!replay.on && host_on_field_over) host_on_field_over(cleared); }

static void replay_fail(void);
void host_busy(void) {
    if (host_parity || ++turns <= host_most_turns || !in_task) return;
    if (replay.on) replay_fail();
    stuck = true;
    coro_leave();                                     /* for good: rescue() */
}

void host_switch_task(void) {
    if (in_task) {
        parked_at = marked;
        marked = RESUME_NONE;
        host_yields++;
        if (!replay.on) {
            memcpy(vram, snes.vram, sizeof vram); memcpy(cgram, snes.cgram, sizeof cgram); memcpy(oam, snes.oam, sizeof oam);
            if (host_parity) parity_yield();
            frontend_yield();
        }
        coro_leave();
        return;
    }
    if (next_task++ % 4) return;
    task_run();
}

/* ================================================ registers ================================================ */

/* An access to a sound port takes time only when the SPC700 is emulated and has to notice it. */
#if defined SPC700_SOUND || !__has_include("native_sound.c")
enum { PORT_CLOCKS = 100 };                          /* much less, and the driver misses a byte now and then */
#else
enum { PORT_CLOCKS = 0 };
#endif
enum { VBLANK_LINE = 225, FRAME_CLOCKS = 262 * 1364, POLL_CLOCKS = 48 };
static uint64_t frame_end;                            /* mclk of the next vblank */
static u16 irq_line;
static bool showing;                                  /* inside frame_pass */
static bool pad2_there;                               /* asked for with the pads */
bool host_pad2_there(void) { return pad2_there; }
static void frame_pass(bool extra);
static void replay_access(void);
static u8 replay_answer(void);

static void time_passes(unsigned clocks) {            /* waiting for the sound CPU can take several frames */
    mclk += clocks;
    if (mclk >= frame_end && !showing && !host_parity) frame_pass(true);
}

void ppu_mosaic_write(uint8_t v);
static void vram_step(void) { static const u8 step[4] = { 1, 32, 128, 128 }; snes.vram_addr += step[snes.vmain & 3]; }

static void ppu_write(u8 reg, u8 v) {
    if (reg == 0x06) ppu_mosaic_write(v);
    snes.ppureg[reg] = v;
    switch (reg) {
    case 0x02: snes.oam_addr = (snes.oam_addr & 0x200) | v << 1; break;
    case 0x03: snes.oam_addr = (v & 1) << 9 | (snes.ppureg[0x02] << 1); break;
    case 0x04:
        if (snes.oam_addr >= 0x200) snes.oam[0x200 | (snes.oam_addr & 0x1F)] = v;
        else if (!(snes.oam_addr & 1)) snes.oam_latch = v;
        else { snes.oam[snes.oam_addr - 1] = snes.oam_latch; snes.oam[snes.oam_addr] = v; }
        snes.oam_addr = (snes.oam_addr + 1) & 0x3FF;
        break;
    case 0x0D: case 0x0F: case 0x11: case 0x13:
        snes.hofs[(reg - 0x0D) >> 1] = (v << 8 | (snes.scroll_prev & ~7) | (snes.hofs_prev & 7)) & 0x3FF;
        snes.scroll_prev = snes.hofs_prev = v;
        break;
    case 0x0E: case 0x10: case 0x12: case 0x14:
        snes.vofs[(reg - 0x0E) >> 1] = (v << 8 | snes.scroll_prev) & 0x3FF;
        snes.scroll_prev = v;
        break;
    case 0x15: snes.vmain = v; if (v & 0x0C) host_fail("VRAM address translation is not supported"); break;
    case 0x16: snes.vram_addr = (snes.vram_addr & 0xFF00) | v; break;
    case 0x17: snes.vram_addr = (snes.vram_addr & 0x00FF) | v << 8; break;
    case 0x18: snes.vram[(snes.vram_addr & 0x7FFF) * 2] = v;     if (!(snes.vmain & 0x80)) vram_step(); break;
    case 0x19: snes.vram[(snes.vram_addr & 0x7FFF) * 2 + 1] = v; if (snes.vmain & 0x80) vram_step(); break;
    case 0x21: snes.cg_addr = v << 1; break;
    case 0x22:
        if (!(snes.cg_addr & 1)) snes.cg_latch = v;
        else { snes.cgram[snes.cg_addr - 1] = snes.cg_latch; snes.cgram[snes.cg_addr] = v & 0x7F; }
        snes.cg_addr = (snes.cg_addr + 1) & 0x1FF;
        break;
    case 0x32:
        if (v & 0x20) snes.fixed_r = v & 31;
        if (v & 0x40) snes.fixed_g = v & 31;
        if (v & 0x80) snes.fixed_b = v & 31;
        break;
    }
}
void bbus_write(uint8_t reg, uint8_t v) {             /* also HDMA's way in (ppu.c) */
    if (replay.on) { if (reg >= 0x40 && reg < 0x80) replay_access(); return; }
    if (reg < 0x40) ppu_write(reg, v);
    else if (reg < 0x80) { apu_port_write(reg & 3, v); time_passes(PORT_CLOCKS); past_access(); }
}

/* what (H)DMA reads: LoROM, WRAM and its mirrors */
uint8_t bus_read(uint32_t a) { return mem8(a); }

static void dma_run(u8 channels) {
    if (replay.on) return;
    static const u8 pattern[8][4] = {{0,0,0,0},{0,1,0,1},{0,0,0,0},{0,0,1,1},{0,1,2,3},{0,1,0,1},{0,0,0,0},{0,0,1,1}};
    for (int c = 0; c < 8; c++) {
        if (!(channels >> c & 1)) continue;
        u8 *r = snes.dmareg[c];
        if (r[0] & 0x80) host_fail("DMA from the PPU is not supported");
        u16 from = r[2] | r[3] << 8;
        u32 count = r[5] | r[6] << 8;
        if (!count) count = 0x10000;
        for (u32 i = 0; i < count; i++) {
            bbus_write(r[1] + pattern[r[0] & 7][i & 3], mem8(r[4] << 16 | from));
            if (!(r[0] & 0x08)) from += r[0] & 0x10 ? -1 : 1;
        }
        r[2] = from; r[3] = from >> 8; r[5] = r[6] = 0;
    }
}

void hw_write8(u16 reg, u8 v) {
    if (reg >= 0x2100 && reg < 0x2200) { bbus_write(reg, v); return; }
    if (reg >= 0x4300 && reg < 0x4380) { snes.dmareg[reg >> 4 & 7][reg & 15] = v; return; }
    switch (reg) {
    case 0x4200: snes.nmitimen = v; break;
    case 0x4209: irq_line = (irq_line & 0x100) | v; break;
    case 0x420A: irq_line = (irq_line & 0x0FF) | (v & 1) << 8; break;
    case 0x420B: dma_run(v); break;
    case 0x420C: snes.hdmaen = v; break;
    }
}
void hw_write16(u16 reg, u16 v) { hw_write8(reg, v); hw_write8(reg + 1, v >> 8); }

u8 hw_read8(u16 reg) {
    static bool counter_high;
    switch (reg) {
    case 0x2143:                                      /* only the game asks for this one: is an effect, a song sounding? */
        if (host_parity) return parity_apuio3();
        /* fallthrough */
    case 0x2140: case 0x2141: case 0x2142: {
        if (replay.on) return replay_answer();
        u8 v = apu_port_read(reg & 3);
        past_answer(v);
        time_passes(POLL_CLOCKS);
        past_access();
        return v;
    }
    case 0x213C: counter_high = !counter_high; return !counter_high;      /* the beam is always at the right edge */
    case 0x213F: counter_high = false; return 0;
    case 0x4218: case 0x4219: case 0x421A: case 0x421B: return snes.joy[(reg - 0x4218) >> 1] >> (reg & 1) * 8;
    case 0x4016: case 0x4017:                         /* 17th bit of the serial read: a pad is connected */
        return host_parity ? parity_joyser(reg & 1) : reg == 0x4016 || pad2_there;
    }
    return 0;
}

/* c/sound.c: wait until the sound CPU has answered */
void apu_wait(u8 port, u8 value) {
    if (replay.on) { replay_access(); return; }
    uint64_t start = mclk;
    if (host_parity) parity_apu_wait();
    while (apu_port_read(port) != value) {
        time_passes(POLL_CLOCKS);
        if (mclk - start > 600ull * FRAME_CLOCKS) host_fail("the sound program does not answer");
    }
    time_passes(PORT_CLOCKS);
    past_access();
}

/* ================================================ frames ================================================ */

static bool quit, reset;
void host_quit(void) { quit = true; }
void host_reset(void) { reset = true; }
#include <setjmp.h>
static jmp_buf power;

const double host_frame_rate = 21477270.0 / (262 * 1364 - 2);        /* every other frame is 4 clocks short */
void (*host_poke)(void);

static void draw(void) {
    ppu_frame_start();
    for (int y = 1; y < VBLANK_LINE; y++) {
        ppu_line(y);
        if (y == irq_line && snes.nmitimen & 0x20) water_line_irq();
    }
    ppu_take_hdma_cost();
}
extern int ppu_mosaic_counter;
bool host_early, host_steady_water;

/* The console shows a frame's work only after the next vblank has uploaded it, and by then the water line belongs to the frame after. In a
 * field we know what comes next: that vblank, then water_line_set at the top of the loop (c/kernel.c stage_run and ending_run, c/hud.c
 * pause_frame). So do both now, draw, and put everything back. It is the very picture that otherwise comes one frame later
 * (tools/check_early.py). False: not such a moment. */
static bool draw_early(void) {
    ResumePoint at = state_here();
    if (!host_early || host_parity || !ppu_fb || !(snes.nmitimen & 0x80)) return false;
    if (at != RESUME_STAGE && at != RESUME_PAUSE && at != RESUME_ENDING) return false;
#ifdef HAVE_VIEW
    static u8 kept_wram[sizeof wram];
    static Snes keep;
    static View kept_view;
    int mosaic = ppu_mosaic_counter;
    u16 line = irq_line;
    memcpy(kept_wram, wram, sizeof wram); keep = snes; kept_view = view;
    video_vblank();
    nmi_handler();
    if (at == RESUME_ENDING && !RAM16(0x0272)) hw_write16(0x212C, 0x0013);         /* TM; the water is gone */
    else {
        /* the original draws the waves in every other frame, and the water darker in those; steady: every frame halfway */
        if (host_steady_water) stage_flags |= STAGE_ODD_FRAME;
        water_line_set();
        if (host_steady_water) { water.brightness = 9; video_half_waves = true; }
    }
    draw();
    video_half_waves = false;
    memcpy(wram, kept_wram, sizeof wram); snes = keep; view = kept_view;
    ppu_mosaic_counter = mosaic; irq_line = line;
    return true;
#else
    return false;
#endif
}

void host_draw(void) {
    static Snes keep;
    int mosaic = ppu_mosaic_counter;
    if (!ppu_fb || draw_early()) return;
#ifdef HAVE_VIEW
    static View kept_view;
    kept_view = view;
#endif
    keep = snes;
    draw();
    snes = keep;
#ifdef HAVE_VIEW
    view = kept_view;
#endif
    ppu_mosaic_counter = mosaic;
}

/* One video frame: the picture, then vblank. The game's logic for the frame has already run, so it never lags. The pads are read as
 * late as possible: after frontend_frame() has waited for the moment. `extra`: the logic is not over, it waits for the sound CPU. */
static void frame_pass(bool extra) {
    showing = true;
    if (mclk < frame_end) mclk = frame_end;
    frame_end = mclk + FRAME_CLOCKS;
    u32 *to = ppu_fb;
    if (!extra && draw_early()) ppu_fb = NULL;        /* what drawing does to the machine must happen all the same */
    draw();
    ppu_fb = to;
    snes.frame++;
    frontend_frame();
    if (host_parity) parity_read_pads(&snes.joy[0], &snes.joy[1], &(u8){ 0 });
    else {
        for (int i = 0; i < 2; i++) snes.joy[i] = frontend_pad(i);
        pad2_there = frontend_pad_connected(1);
        past_pass(extra);
    }
    if (host_poke) host_poke();
    if (snes.nmitimen & 0x80) {
#ifdef HAVE_VIEW
        video_vblank();
#endif
        nmi_handler();
        if (host_parity) parity_uploaded();
    }
    showing = false;
}

/* ================================================ states: state.c, docs/state.md ================================================ */

#define FIELD(f) stream(s, &(f), sizeof(f))
void machine_stream(Stream *s) {
    FIELD(wram); FIELD(sram);                         /* these two first (state.h) */
    FIELD(snes.vram); FIELD(snes.cgram); FIELD(snes.oam);
    FIELD(snes.ppureg); FIELD(snes.vram_addr); FIELD(snes.vmain); FIELD(snes.oam_addr); FIELD(snes.oam_latch);
    FIELD(snes.cg_addr); FIELD(snes.cg_latch); FIELD(snes.hofs); FIELD(snes.vofs); FIELD(snes.scroll_prev); FIELD(snes.hofs_prev);
    FIELD(snes.fixed_r); FIELD(snes.fixed_g); FIELD(snes.fixed_b);
    FIELD(snes.hdma_addr); FIELD(snes.hdma_ind); FIELD(snes.hdma_line); FIELD(snes.hdma_done); FIELD(snes.hdma_do);
    FIELD(snes.nmitimen); FIELD(snes.hdmaen); FIELD(snes.dmareg); FIELD(snes.joy);
#ifdef HAVE_VIEW
    FIELD(view);
#endif
    uint64_t frame = snes.frame, yields = host_yields, left = frame_end - mclk;       /* `long` differs between systems */
    s32 mosaic = ppu_mosaic_counter;
    u8 there = pad2_there;
    FIELD(frame); FIELD(yields); FIELD(mclk); FIELD(left); FIELD(irq_line); FIELD(mosaic); FIELD(there);
    if (s->saving) return;
    if (left > FRAME_CLOCKS || mosaic < 0 || mosaic > 32) s->bad = true;
    if (s->bad) return;                               /* the caller puts everything back */
    snes.oam_addr &= 0x3FF; snes.cg_addr &= 0x1FF; irq_line &= 0x1FF;            /* used as they are */
    snes.fixed_r &= 31; snes.fixed_g &= 31; snes.fixed_b &= 31;
    snes.frame = frame; host_yields = yields; frame_end = mclk + left;
    ppu_mosaic_counter = mosaic;
    pad2_there = there;
}

/* The replay stops by itself when the task asks for more than was recorded: it is not on the recorded path then. */
static void replay_fail(void) {
    replay.failed = true;
    if (in_task) coro_leave();                        /* for good */
}
static void replay_pass(void) {
    const Past *p = replay.past;
    if (replay.at.passes == replay.end.passes) { replay_fail(); return; }
    replay.at.passes++;
    while (!replay.pad_left) replay.pad_left = p->pads[replay.pad_run++].count;
    replay.pad_left--;
    const PadRun *r = &p->pads[replay.pad_run - 1];
    snes.joy[0] = r->pad[0]; snes.joy[1] = r->pad[1];
    pad2_there = r->pad2_there;
    if (host_poke) host_poke();
    if (snes.nmitimen & 0x80) nmi_handler();
}
static void replay_access(void) {
    while (replay.at.waits < replay.end.waits && replay.past->waits[replay.at.waits] == replay.at.accesses && !replay.failed) {
        replay.at.waits++;
        replay_pass();
    }
    replay.at.accesses++;
}
static u8 replay_answer(void) {
    if (replay.at.answers == replay.end.answers) { replay_fail(); return 0; }
    replay.at.answers++;
    while (!replay.answer_left) replay.answer_left = replay.past->answers[replay.answer_run++].count;
    replay.answer_left--;
    u8 v = replay.past->answers[replay.answer_run - 1].value;
    replay_access();
    return v;
}

bool host_replay(const Past *p, Position until, ResumePoint at) {
    static Snes keep;
    u16 line = irq_line;
    int turn = next_task;
    unsigned long yields = host_yields;
    bool there = pad2_there;
    ResumePoint was = parked_at;
    keep = snes;
#ifdef HAVE_VIEW
    static View kept_view;                            /* the game's drawing writes to it */
    kept_view = view;
#endif

    memset(&replay, 0, sizeof replay);
    replay.on = true; replay.past = p; replay.end = until;
    snes.nmitimen = p->nmitimen; snes.joy[0] = p->pad[0]; snes.joy[1] = p->pad[1]; pad2_there = p->pad2_there;
    host_yields -= until.frames;
    next_task = 0;
    marked = RESUME_NONE;
    parked_at = p->point;
    task_now ^= 1;
    task_create(task_now, p->point);
    if (p->point != RESUME_POWER_ON) {                /* up to the wait at the top of the loop */
        host_yields--;
        task_run();
        if (parked_at != p->point) replay.failed = true;
    }
    while (!replay.failed && replay.at.frames < until.frames) {
        replay.at.frames++;
        replay_pass();
        if (!replay.failed) frame_logic();
    }
    bool good = !replay.failed && !memcmp(&replay.at, &until, sizeof until) && parked_at == at;

    replay.on = false;
    task_now ^= 1;
    snes = keep; irq_line = line; next_task = turn; host_yields = yields; pad2_there = there; parked_at = was;
    marked = RESUME_NONE;
#ifdef HAVE_VIEW
    view = kept_view;
#endif
    return good;
}
void host_replay_keep(void) { task_now ^= 1; next_task = 0; }

/* The last logic frame did not end. The same input would lead there again, so go back a second and let the player do something else;
 * further each time if that does not help, and in the end start over. Without a history only that is left. */
static unsigned long waits;                           /* since the program began; host_yields goes back */
static void rescue(void) {
    enum { SECOND = 60 };
    static unsigned long last;
    static size_t back = SECOND;
    stuck = false;
    back = last && waits - last < back + 5 * SECOND ? back * 4 : SECOND;
    last = waits;
    bool gone_back = back <= 64 * SECOND && state_rescue(back);
    const char *text = gone_back ? "The game got stuck and was taken back a little." : "The game got stuck and had to start over.";
    if (host_notice) host_notice(text); else fprintf(stderr, "%s\n", text);
    if (!gone_back) longjmp(power, 2);
}

/* c/kernel.c's frame loop: until the next vblank has been handled */
void host_wait_vblank(void) {
    if (quit) longjmp(power, 1);
    if (!host_parity) {
        waits++;
        if (stuck) rescue(); else state_wait(parked_at);
        frontend_checkpoint();
        if (quit) longjmp(power, 1);
        if (reset) longjmp(power, 2);
        state_settle();
    }
    frame_pass(false);
}

/* A raw ROM, for tests; players' programs fill rom[] with assets_load. */
void host_load_image(const u8 *image, size_t size) {
    if (size != sizeof rom) host_fail("the ROM must be 1 MiB, without a copier header");
    memcpy(rom, image, sizeof rom);
}
void host_init(const u8 *image, size_t size) { if (image) host_load_image(image, size); }

void host_run(void) {
    if (setjmp(power) == 1) return;
    reset = stuck = in_task = showing = replay.on = false;
    next_task = 0;
    memset(&snes, 0, sizeof snes);
    snes.ppureg[0] = 0x80;
    memset(wram, 0, sizeof wram);
    irq_line = 0x1FF;
    mclk = 186;
    frame_end = FRAME_CLOCKS;
    apu_glue_init();
    task_create(task_now, RESUME_POWER_ON);
    parked_at = RESUME_POWER_ON;                      /* until it begins */
    marked = RESUME_NONE;
    boot();
}
