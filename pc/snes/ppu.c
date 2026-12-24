/* Software PPU: draws the frame the SNES would display from VRAM/CGRAM/OAM and the PPU registers.
 * A reference for tests, not part of the program (that uses pc/video.c). Covers: BG modes 0 and 1 (2/4bpp, 8x8 or 16x16 tiles, 32/64-wide maps),
 * sprites with the OBSEL sizes, per-layer priorities, colour math (add/subtract, half, fixed colour or
 * subscreen), windows (both windows, all four mask logics, per screen via TMW/TSW, and the colour window's
 * clip-to-black / prevent-math), mosaic, screen brightness and forced blank, and HDMA (applied line by line
 * while drawing). Semantics follow Mesen2's SnesPpu where the documents are vague.
 * Not implemented: mode 7, hi-res, interlace, the 32-sprites / 34-tiles per line limits. */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "snes.h"
#include "cpu.h"

#define R(n) snes.ppureg[(n) & 0x3F]

static const uint8_t MODE_BPP[8][4] = {
    {2, 2, 2, 2}, {4, 4, 2, 0}, {4, 4, 0, 0}, {8, 4, 0, 0}, {8, 2, 0, 0}, {4, 2, 0, 0}, {4, 0, 0, 0}, {8, 0, 0, 0},
};

typedef struct { uint16_t color; uint8_t prio; uint8_t layer; uint8_t math_ok; } Px;   /* layer: 0-3 BG, 4 OBJ, 5 back */

/* ---- HDMA ------------------------------------------------------------------------------------------ */
static const uint8_t HDMA_LEN[8] = {1, 2, 2, 4, 4, 4, 2, 4};
static const uint8_t HDMA_OFS[8][4] = {{0,0,0,0},{0,1,0,0},{0,0,0,0},{0,0,1,1},{0,1,2,3},{0,1,0,1},{0,0,0,0},{0,0,1,1}};

static uint8_t hdma_byte(int ch, uint32_t *src)
{
    uint8_t v = bus_read(*src);
    *src = (*src & 0xFF0000) | ((*src + 1) & 0xFFFF);
    return v;
}

static unsigned hdma_cost;          /* master clocks HDMA took from the CPU (see timing.c) */

/* HDMA as Mesen2's SnesDmaController (state and timing): each run waits to a multiple of 8 master clocks,
 * takes 8 clocks of overhead plus 8 per byte read or written, then waits to a whole CPU cycle; it runs on
 * every line while any channel is enabled, even after all tables have ended. */
static unsigned hdma_sync_start(void) { return 8 - ((mclk + hdma_cost) & 7) + 8; }
unsigned hdma_cpu_speed = 6;        /* the CPU cycle HDMA interrupts (timing.c sets it) */
static unsigned hdma_sync_end(unsigned c) { unsigned sp = hdma_cpu_speed; return sp - c % sp; }

static void hdma_init(void)
{
    for (int ch = 0; ch < 8; ch++) { snes.hdma_done[ch] = 0; snes.hdma_do[ch] = 0; }
    if (!snes.hdmaen) return;
    unsigned c = hdma_sync_start();
    for (int ch = 0; ch < 8; ch++) {
        snes.hdma_do[ch] = 1;
        if (!(snes.hdmaen & (1 << ch))) continue;
        uint8_t *r = snes.dmareg[ch];
        uint32_t a = (uint32_t)r[4] << 16 | (r[2] | r[3] << 8);
        snes.hdma_line[ch] = hdma_byte(ch, &a);
        c += 8;
        if (!snes.hdma_line[ch]) snes.hdma_done[ch] = 1;
        if (r[0] & 0x40) {                              /* indirect: the data address follows */
            uint8_t lo = hdma_byte(ch, &a);
            c += 8;
            if (!snes.hdma_done[ch]) { uint8_t hi = hdma_byte(ch, &a); c += 8; snes.hdma_ind[ch] = lo | hi << 8; }
            else snes.hdma_ind[ch] = lo << 8;
        }
        snes.hdma_addr[ch] = a & 0xFFFF;
    }
    hdma_cost += c + hdma_sync_end(c);
}

static int last_active(int ch)
{
    for (int k = ch + 1; k < 8; k++) if ((snes.hdmaen & (1 << k)) && !snes.hdma_done[k]) return 0;
    return 1;
}

static unsigned hdma_line(void)
{
    if (!snes.hdmaen) return 0;
    unsigned moved = 0, c = hdma_sync_start();
    for (int ch = 0; ch < 8; ch++) {                    /* this line's transfers */
        if (!(snes.hdmaen & (1 << ch)) || snes.hdma_done[ch] || !snes.hdma_do[ch]) continue;
        uint8_t *r = snes.dmareg[ch];
        int mode = r[0] & 7, indirect = r[0] & 0x40;
        uint32_t a = indirect ? ((uint32_t)r[7] << 16 | snes.hdma_ind[ch]) : ((uint32_t)r[4] << 16 | snes.hdma_addr[ch]);
        for (int k = 0; k < HDMA_LEN[mode]; k++) bbus_write(r[1] + HDMA_OFS[mode][k], hdma_byte(ch, &a));
        moved += HDMA_LEN[mode];
        c += 8 * HDMA_LEN[mode];
        if (indirect) snes.hdma_ind[ch] = a & 0xFFFF; else snes.hdma_addr[ch] = a & 0xFFFF;
    }
    for (int ch = 0; ch < 8; ch++) {                    /* then step every table for the next line */
        if (!(snes.hdmaen & (1 << ch)) || snes.hdma_done[ch]) continue;
        uint8_t *r = snes.dmareg[ch];
        snes.hdma_line[ch]--;                           /* the whole byte, repeat flag included */
        snes.hdma_do[ch] = snes.hdma_line[ch] & 0x80;
        uint32_t a = (uint32_t)r[4] << 16 | snes.hdma_addr[ch];
        uint8_t next = bus_read(a);
        c += 8;
        if (!(snes.hdma_line[ch] & 0x7F)) {
            snes.hdma_line[ch] = next;
            a = (a & 0xFF0000) | ((a + 1) & 0xFFFF);
            if (r[0] & 0x40) {
                if (!next && last_active(ch)) {         /* Mesen: only one byte, the low one is $00 */
                    snes.hdma_ind[ch] = hdma_byte(ch, &a) << 8;
                    c += 8;
                } else {
                    uint8_t lo = hdma_byte(ch, &a), hi = hdma_byte(ch, &a);
                    snes.hdma_ind[ch] = lo | hi << 8;
                    c += 16;
                }
            }
            if (!next) snes.hdma_done[ch] = 1;
            snes.hdma_do[ch] = 1;
            snes.hdma_addr[ch] = a & 0xFFFF;
        }
    }
    hdma_cost += c + hdma_sync_end(c);
    return moved;
}

/* ---- windows and mosaic ----------------------------------------------------------------------------- */
static uint8_t win_mask[6][256];    /* this line: 1 = pixel inside the masked area (BG1-4, OBJ, colour) */
int ppu_mosaic_counter;          /* lines left in the current vertical mosaic block (Mesen's counter) */

static void compute_windows(void)
{
    uint8_t l1 = R(0x26), r1 = R(0x27), l2 = R(0x28), r2 = R(0x29);
    for (int k = 0; k < 6; k++) {
        uint8_t sel = R(0x23 + (k >> 1)) >> ((k & 1) * 4);
        int en1 = sel & 2, inv1 = sel & 1, en2 = sel & 8, inv2 = sel & 4;
        if (!(sel & 0x0A)) { memset(win_mask[k], 0, 256); continue; }
        int logic = k < 4 ? R(0x2A) >> (k * 2) & 3 : R(0x2B) >> ((k - 4) * 2) & 3;
        for (int x = 0; x < 256; x++) {
            int w1 = l1 > r1 ? 0 : (x >= l1 && x <= r1);
            int w2 = l2 > r2 ? 0 : (x >= l2 && x <= r2);
            if (inv1) w1 = l1 > r1 ? 1 : !w1;           /* Mesen: an empty inverted window masks everything */
            if (inv2) w2 = l2 > r2 ? 1 : !w2;
            int m;
            if (en1 && en2) m = logic == 0 ? (w1 | w2) : logic == 1 ? (w1 & w2) : logic == 2 ? (w1 ^ w2) : !(w1 ^ w2);
            else if (en1) m = w1;
            else if (en2) m = w2;
            else m = 0;
            win_mask[k][x] = m;
        }
    }
}

void ppu_mosaic_write(uint8_t v)                    /* $2106 (bus.c): turning it on restarts the block */
{
    if (!(R(0x06) & 15) && (v & 15)) ppu_mosaic_counter = (v >> 4) + 2;
}

/* ---- backgrounds ------------------------------------------------------------------------------------ */
typedef struct { uint16_t map, chr; int w64, h64, ts, bpp; } BgCfg;

/* the 8 pixels (colour indices, in screen order) of the 8x8 piece of tile covering map pixel (xx, yy) */
static inline uint16_t fetch8(const BgCfg *b, unsigned xx, unsigned yy, uint8_t c[8])
{
    unsigned tx = xx / b->ts, ty = yy / b->ts;
    uint16_t ma = b->map + ((ty & 31) << 5 | (tx & 31));
    if (b->w64 && (tx & 32)) ma += 0x400;
    if (b->h64 && (ty & 32)) ma += b->w64 ? 0x800 : 0x400;
    ma &= 0x7FFF;
    uint16_t ent = snes.vram[ma * 2] | snes.vram[ma * 2 + 1] << 8;
    unsigned sx = xx % b->ts, sy = yy % b->ts;
    unsigned col = sx >> 3;
    if (ent & 0x4000) col = (b->ts >> 3) - 1 - col;
    if (ent & 0x8000) sy = b->ts - 1 - sy;
    uint16_t tile = (ent & 0x3FF) + col + ((sy >> 3) << 4);
    uint16_t base = (b->chr + (tile & 0x3FF) * 4 * b->bpp + (sy & 7)) & 0x7FFF;
    uint8_t pl[8];
    for (int p = 0; p < b->bpp; p += 2) {
        uint16_t wa = (base + p * 4) & 0x7FFF;
        pl[p] = snes.vram[wa * 2];
        pl[p + 1] = snes.vram[wa * 2 + 1];
    }
    for (int i = 0; i < 8; i++) {
        int bit = (ent & 0x4000) ? i : 7 - i, v = 0;
        for (int p = 0; p < b->bpp; p++) v |= (pl[p] >> bit & 1) << p;
        c[i] = v;
    }
    return ent;
}

static void draw_bg(int l, int bpp, int y, int mode, Px *line, const uint8_t prio_lo_hi[2], const uint8_t *mask)
{
    int msize = (R(0x06) >> 4) + 1, mos = (R(0x06) >> l & 1) && msize > 1;
    if (R(0x06) >> l & 1) y -= msize - ppu_mosaic_counter;  /* stay on the block's first line */
    uint8_t sc = R(0x07 + l), nba = R(0x0B + (l >> 1));
    BgCfg b = {(uint16_t)((sc & 0xFC) << 8), (uint16_t)(((l & 1) ? (nba >> 4) : (nba & 15)) << 12),
               sc & 1, sc & 2, (R(0x05) >> (4 + l) & 1) ? 16 : 8, bpp};
    unsigned yy = (y + snes.vofs[l]) & 0x3FF;
    int pal_base = mode == 0 ? l * 32 : 0;
    uint8_t c[8];
    for (int x = 0; x < 256; ) {
        unsigned xx = ((mos ? x - x % msize : x) + snes.hofs[l]) & 0x3FF;
        uint16_t ent = fetch8(&b, xx, yy, c);
        int pr = prio_lo_hi[ent >> 13 & 1], pal = ent >> 10 & 7;
        int ci0 = bpp == 2 ? pal * 4 + pal_base : bpp == 4 ? pal * 16 : 0;
        /* without mosaic, the rest of this 8-pixel piece comes from the same fetch */
        for (int i = xx & 7, end = mos ? i + 1 : 8; i < end && x < 256; i++, x++) {
            if (!c[i] || (mask && mask[x]) || pr <= line[x].prio) continue;
            int ci = ci0 + c[i];
            line[x].color = snes.cgram[ci * 2] | snes.cgram[ci * 2 + 1] << 8;
            line[x].prio = pr;
            line[x].layer = l;
            line[x].math_ok = 1;
        }
    }
}

/* ---- sprites --------------------------------------------------------------------------------------
 * As the PPU (and Mesen2) does it: during the previous line, OAM is scanned from sprite 0 for up to 32
 * sprites in range (more sets "range over"), then their tiles are fetched starting from the last one found,
 * at most 34 8-pixel tiles ("time over": the lowest-numbered sprites lose tiles first). Tiles left or right
 * of the screen are not fetched. Later fetches overwrite earlier ones, so the lowest sprite number wins
 * where opaque pixels overlap, whatever the priorities; the winner is then compared with the backgrounds. */
static const uint8_t OBJ_W[8][2] = {{8,16},{8,32},{8,64},{16,32},{16,64},{32,64},{16,32},{16,32}};
static const uint8_t OBJ_H[8][2] = {{8,16},{8,32},{8,64},{16,32},{16,64},{32,64},{32,64},{32,32}};
static uint8_t spr_col[256], spr_pal[256], spr_pri[256];     /* this line's sprite pixels; pri 0xFF = none */
static int prev_line_blank;                                 /* no sprite evaluation during forced blank */

static void eval_sprites(int line)
{
    memset(spr_pri, 0xFF, sizeof spr_pri);
    if (prev_line_blank) return;
    int sl = line - 1;                                      /* evaluated during the previous line */
    uint8_t obsel = R(0x01);
    uint16_t base = (obsel & 7) << 13, gap = ((obsel >> 3 & 3) + 1) << 12;
    int sz = obsel >> 5;
    int found[32], n = 0;
    int first = R(0x03) & 0x80 ? R(0x02) >> 1 : 0;          /* OAMADDH bit 7: the scan starts at the addressed sprite */
    for (int s = 0; s < 128; s++) {
        int i = (first + s) & 127;
        uint8_t hi = snes.oam[0x200 + i / 4] >> ((i & 3) * 2);
        int X = (hi & 1) ? snes.oam[i * 4] - 256 : snes.oam[i * 4], Y = snes.oam[i * 4 + 1];
        int w = OBJ_W[sz][hi >> 1 & 1], h = OBJ_H[sz][hi >> 1 & 1];
        if (X != -256 && (X + w <= 0 || X > 255)) continue;
        int endY = Y + h;
        if (!((sl >= Y && sl < endY) || ((uint8_t)endY < Y && sl < (uint8_t)endY))) continue;
        if (n < 32) found[n++] = i;
    }
    int tiles = 0;
    for (int k = n - 1; k >= 0; k--) {
        int i = found[k];
        const uint8_t *o = &snes.oam[i * 4];
        uint8_t hi = snes.oam[0x200 + i / 4] >> ((i & 3) * 2);
        int X = (hi & 1) ? o[0] - 256 : o[0], Y = o[1];
        int w = OBJ_W[sz][hi >> 1 & 1], cols = w / 8;
        uint8_t attr = o[3];
        int hflip = attr & 0x40;
        int col_off = cols;
        if (X <= -8 && X != -256) col_off += X / 8;         /* skip tiles hidden left of the screen */
        for (;;) {
            if (++tiles > 34) return;                       /* time over */
            col_off--;
            int ygap = sl - Y, yoff, rowoff;
            if (attr & 0x80) {
                int pos = ygap < w ? w - 1 - ygap : w * 3 - 1 - ygap;   /* rectangular sprites flip per half */
                yoff = pos & 7; rowoff = pos >> 3;
            } else { yoff = ygap & 7; rowoff = ygap >> 3; }
            int row = ((o[2] >> 4) + rowoff) & 15;
            int coff = hflip ? col_off : cols - col_off - 1;
            int tile = row << 4 | ((o[2] + coff) & 15);
            uint16_t wa = (base + (tile << 4) + ((attr & 1) ? gap : 0) + yoff) & 0x7FFF;
            uint16_t wb = (wa + 8) & 0x7FFF;
            uint8_t p0 = snes.vram[wa * 2], p1 = snes.vram[wa * 2 + 1], p2 = snes.vram[wb * 2], p3 = snes.vram[wb * 2 + 1];
            int drawx = X + ((cols - col_off - 1) << 3);
            int endx = (X == -256 ? 0 : X) + ((cols - col_off - 1) << 3) + 8;
            for (int px = 0; px < 8; px++) {
                int x = drawx + px;
                if (x < 0 || x > 255) continue;
                int b = 7 - (hflip ? 7 - px : px);
                int c = (p0 >> b & 1) | (p1 >> b & 1) << 1 | (p2 >> b & 1) << 2 | (p3 >> b & 1) << 3;
                if (!c) continue;
                spr_col[x] = c;
                spr_pal[x] = attr >> 1 & 7;
                spr_pri[x] = attr >> 4 & 3;
            }
            if (col_off == 0 || endx >= 256) break;
        }
    }
}

static void draw_obj(Px *line, const uint8_t prio[4], const uint8_t *mask)
{
    for (int x = 0; x < 256; x++) {
        if (spr_pri[x] == 0xFF || (mask && mask[x])) continue;
        int pr = prio[spr_pri[x]];
        if (pr <= line[x].prio) continue;
        int ci = 128 + spr_pal[x] * 16 + spr_col[x];
        line[x].color = snes.cgram[ci * 2] | snes.cgram[ci * 2 + 1] << 8;
        line[x].prio = pr;
        line[x].layer = 4;
        line[x].math_ok = spr_pal[x] >= 4;                  /* only palettes 4-7 take part in colour math */
    }
}

/* ---- one screen (main or sub) ------------------------------------------------------------------------ */
static void draw_screen(int y, uint8_t layers, uint8_t windowed, Px *line)
{
    int mode = R(0x05) & 7;
    for (int x = 0; x < 256; x++) line[x] = (Px){ snes.cgram[0] | snes.cgram[1] << 8, 0, 5, 1 };
    /* priority values: higher is in front (order from the PPU documentation for modes 0 and 1) */
    static const uint8_t bgp0[4][2] = {{8, 11}, {7, 10}, {2, 5}, {1, 4}};
    static const uint8_t bgp1[4][2] = {{8, 11}, {7, 10}, {2, 5}, {0, 0}};
    static const uint8_t objp[4] = {3, 6, 9, 12};
    for (int l = 0; l < 4; l++) {
        int bpp = MODE_BPP[mode][l];
        if (!bpp || !(layers & (1 << l))) continue;
        uint8_t pr[2];
        if (mode == 0) { pr[0] = bgp0[l][0]; pr[1] = bgp0[l][1]; }
        else { pr[0] = bgp1[l][0]; pr[1] = bgp1[l][1];
               if (l == 2 && mode == 1 && (R(0x05) & 8)) pr[1] = 13; }
        draw_bg(l, bpp, y, mode, line, pr, windowed >> l & 1 ? win_mask[l] : NULL);
    }
    if (layers & 0x10) draw_obj(line, objp, windowed & 0x10 ? win_mask[4] : NULL);
}

/* Mesen2's ApplyColorMathToPixel: clip to black, then (if the pixel allows it) add/subtract the sub screen
 * or the fixed colour; an empty sub-screen pixel means the fixed colour, without halving */
static uint16_t color_math(Px m, Px s, int x)
{
    uint8_t cgwsel = R(0x30), cgadsub = R(0x31);
    int inside = win_mask[5][x];
    uint16_t c = m.color;
    int half = cgadsub >> 6 & 1;
    switch (cgwsel >> 6) {
    case 1: if (!inside) { c = 0; half = 0; } break;
    case 2: if (inside) { c = 0; half = 0; } break;
    case 3: c = 0; break;
    }
    int lbit = m.layer == 5 ? 0x20 : (1 << m.layer);
    if (!(cgadsub & lbit) || !m.math_ok) return c;
    switch (cgwsel >> 4 & 3) {
    case 1: if (!inside) return c; break;
    case 2: if (inside) return c; break;
    case 3: return c;
    }
    int sr, sg, sb;
    if ((cgwsel & 2) && s.layer != 5) { sr = s.color & 31; sg = s.color >> 5 & 31; sb = s.color >> 10 & 31; }
    else { sr = snes.fixed_r; sg = snes.fixed_g; sb = snes.fixed_b; if (cgwsel & 2) half = 0; }
    int r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
    if (cgadsub & 0x80) {
        r -= sr; g -= sg; b -= sb; if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
        r >>= half; g >>= half; b >>= half;
    } else {
        r = (r + sr) >> half; g = (g + sg) >> half; b = (b + sb) >> half;
        if (r > 31) r = 31; if (g > 31) g = 31; if (b > 31) b = 31;
    }
    return r | g << 5 | b << 10;
}

uint32_t *ppu_fb;

/* HDMA cost since the last call, in master clocks */
unsigned ppu_take_hdma_cost(void) { unsigned c = hdma_cost; hdma_cost = 0; return c; }

/* line 0: the PPU's per-frame resets, then (on hardware at H=12) HDMA set-up */
void ppu_frame_begin(void)
{
    prev_line_blank = R(0x00) & 0x80;
    ppu_mosaic_counter = (R(0x06) & 15) ? (R(0x06) >> 4) + 2 : 0;
}
void ppu_hdma_init(void) { hdma_init(); }
void ppu_frame_start(void) { ppu_frame_begin(); hdma_init(); }

/* HDMA for the next visible line (hardware: at H=1104 of the line before) */
unsigned ppu_hdma(void) { return hdma_line(); }

/* line 1-224: HDMA for this line, then draw it (the enhanced profile's whole-frame drawing) */
unsigned ppu_line(int line)
{
    unsigned moved = hdma_line();
    ppu_draw(line);
    return moved;
}

/* draw line 1-224 with the PPU state as it is now */
void ppu_draw(int line)
{
    if (ppu_mosaic_counter && !--ppu_mosaic_counter && (R(0x06) & 15)) ppu_mosaic_counter = (R(0x06) >> 4) + 1;
    if (!ppu_fb) return;
    int y = line - 1;
    uint32_t *out = ppu_fb + y * 256;
    uint8_t inidisp = R(0x00);
    int blank = inidisp & 0x80;
    if (!blank) eval_sprites(line);
    prev_line_blank = blank;
    if (blank) { memset(out, 0, 256 * 4); return; }
    int bright = inidisp & 15;
    static uint8_t luts[16][32], lut_ready;
    if (!lut_ready) {                                   /* 5-bit channel * brightness / 15 -> 8 bits */
        for (int b = 0; b < 16; b++) for (int v = 0; v < 32; v++) { int t = v * b / 15; luts[b][v] = t << 3 | t >> 2; }
        lut_ready = 1;
    }
    const uint8_t *lut = luts[bright];
    Px main[256], sub[256];
    compute_windows();
    draw_screen(line, R(0x2C), R(0x2E), main);
    uint8_t cgwsel = R(0x30);
    if (cgwsel & 2) draw_screen(line, R(0x2D), R(0x2F), sub);
    for (int x = 0; x < 256; x++) {
        uint16_t c = color_math(main[x], (cgwsel & 2) ? sub[x] : main[x], x);
        out[x] = 0xFF000000u | lut[c & 31] << 16 | lut[c >> 5 & 31] << 8 | lut[c >> 10 & 31];
    }
    return;
}
