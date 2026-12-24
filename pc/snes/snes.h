/* The hardware the game talks to: memory map, PPU memory (no renderer yet),
 * DMA, math registers, WRAM port, a stand-in APU, joypads, and NMI delivery. */
#ifndef SNES_H
#define SNES_H
#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint8_t wram[0x20000];
    uint8_t vram[0x10000];
    uint8_t cgram[0x200];
    uint8_t oam[0x220];
    const uint8_t *rom;
    size_t rom_size;

    /* PPU ports */
    uint8_t ppureg[0x40];          /* last value written to $2100-$213F */
    uint16_t vram_addr;            /* word address */
    uint8_t vmain;
    uint16_t oam_addr;             /* byte address */
    uint8_t oam_latch;
    uint16_t cg_addr;              /* byte address */
    uint8_t cg_latch;
    uint32_t wram_port;            /* $2181-$2183 */
    uint16_t hofs[4], vofs[4];     /* BG scroll (write-twice registers) */
    uint8_t scroll_prev, hofs_prev;
    uint8_t fixed_r, fixed_g, fixed_b;   /* COLDATA */

    /* HDMA state per channel */
    uint16_t hdma_addr[8], hdma_ind[8];
    uint8_t hdma_line[8], hdma_done[8], hdma_do[8];

    /* CPU-side registers */
    uint8_t nmitimen, hdmaen, memsel;
    uint8_t wrmpya, wrdivb;
    uint16_t wrdiv, rddiv, rdmpy;
    uint8_t dmareg[8][16];
    uint16_t joy[2];               /* auto-read joypad values ($4218/$421A) */

    /* video timing */
    int line;                      /* scanline 0-261; 225-261 is vblank */
    uint64_t line_start;           /* mclk at the start of the current line */
    uint64_t autojoy_end;          /* auto-joypad read busy until this mclk */
    uint8_t nmi_flag;              /* RDNMI bit 7 */
    unsigned long frame;

} Snes;

extern Snes snes;

void snes_init(const uint8_t *rom, size_t size);
void snes_nmi(void);               /* deliver one NMI (runs the game's handler to its RTI) */
void game_run(uint32_t pc);
void bbus_write(uint8_t reg, uint8_t v);
uint8_t bus_read(uint32_t addr);   /* untimed (DMA, HDMA, tools) */
void bus_write(uint32_t addr, uint8_t v);
extern void (*joy_read_hook)(void);   /* called when the game reads JOY1L (replay mode) */

/* apu_glue.c: the SPC700 + DSP (LakeSnes), caught up to mclk on every port access */
void apu_glue_init(void);
uint8_t apu_port_read(int port);
void apu_port_write(int port, uint8_t v);
int apu_take_samples(int16_t *out, int max_frames);   /* new 32 kHz stereo frames since the last call */

/* time (pc/host.c) */
void timing_set_mode(int cycle_timing);
extern void (*frame_start_hook)(void);

/* frontends implement these (pc/window.c, pc/headless.c) */
void frontend_vblank(void);        /* line 225: the frame is complete (present, pace, poll input) */
void frontend_joypad(void);        /* auto-joypad read: set snes.joy[] */
extern uint32_t *ppu_fb;           /* 256x224 XRGB framebuffer to draw into, or NULL to skip drawing */
uint8_t bbus_read(uint8_t reg);

/* ppu.c, pc/video.c: HDMA and drawing, driven line by line by the scheduler */
void ppu_frame_start(void);        /* line 0: ppu_frame_begin + ppu_hdma_init */
void ppu_frame_begin(void);        /* line 0: the PPU's per-frame resets */
void ppu_hdma_init(void);          /* HDMA set-up for the frame */
extern unsigned hdma_cpu_speed;    /* speed of the CPU cycle HDMA interrupts (its end sync) */
unsigned ppu_line(int line);       /* lines 1-224: run HDMA, draw the line; returns HDMA bytes moved */
unsigned ppu_hdma(void);           /* one line of HDMA (for the next line) */
void ppu_draw(int line);           /* draw line 1-224 */
unsigned ppu_take_hdma_cost(void); /* master clocks HDMA has taken since the last call */        /* generated: run recompiled code from pc until the NMI sentinel */

#define NMI_SENTINEL 0x7FFFFEu     /* fake return address pushed for snes_nmi(); never real code */

/* hooks called by the generated code at the game's wait-for-NMI points ("stz $2F") */
void hook_logic_done(uint32_t pc); /* before the stz: the frame's logic is finished */
void hook_wait(uint32_t pc);       /* after the stz: deliver this frame's NMI(s) */
uint32_t ram_exec(uint32_t pc);    /* code the game builds in WRAM (mvn + rts); returns the next pc */

#endif
