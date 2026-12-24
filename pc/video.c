/* The renderer. It covers what this game does with the PPU, and only that:
 *   - mode 1: BG1 (8x8 tiles, the field), BG2 (16x16, the backdrop picture), BG3 (8x8, 4 colours: status text, waves, menus)
 *   - 8x8 and 16x16 sprites with the priority order starting at any sprite, and the console's limits per line if wanted
 *   - registers changed from line to line by HDMA (scrolling, layers on and off) and brightness by the water line interrupt
 *   - adding the sub screen's sprites to the main screen (game over)
 * No windows, mosaic, other modes or sizes: the game never uses them (docs/video.md says how that was checked).
 * At view_width 256 the picture is the console's, pixel for pixel. */
#include "video.h"
#include "host.h"
#include "../c/kernel.h"
#include "../c/view.h"
#include "snes/snes.h"

#define R(n) snes.ppureg[n]                           /* $21nn, as last written */
typedef uint64_t u64;
enum { SCREEN = 256, STAGE_W = 512, LINES = VIEW_HEIGHT };

_Static_assert(VIEW_REACH >= VIEW_MAX - SCREEN, "sprites would be missing at the sides");

int view_width = SCREEN;
bool video_sprite_limit, video_hud_edges = true, video_stretch_backdrop, video_half_waves;
u32 *ppu_fb;
int ppu_mosaic_counter;                               /* host.c expects these; no mosaic here */
void ppu_mosaic_write(uint8_t v) { (void)v; }
unsigned ppu_take_hdma_cost(void) { return 0; }

int video_width_for(double screen_aspect, double pixel_aspect) {
    int w = (int)(LINES * screen_aspect / pixel_aspect / 2 + 0.5) * 2;
    return w < VIEW_MIN ? VIEW_MIN : w > VIEW_MAX ? VIEW_MAX : w;
}

/* ================================================ HDMA ================================================ */

/* A table is { count, data } ..., ended by 0: the data goes to the registers on the first of `count` lines, or with bit 7
 * set there is new data for each line. */
static u8 table_byte(int ch) {
    u8 v = bus_read((u32)snes.dmareg[ch][4] << 16 | snes.hdma_addr[ch]);
    snes.hdma_addr[ch]++;
    return v;
}
static void next_entry(int ch) {
    snes.hdma_line[ch] = table_byte(ch);
    snes.hdma_done[ch] = !snes.hdma_line[ch];
    snes.hdma_do[ch] = 1;
}
static void hdma_start(void) {
    for (int ch = 0; ch < 8; ch++) {
        snes.hdma_done[ch] = snes.hdma_do[ch] = 0;
        if (!(snes.hdmaen >> ch & 1)) continue;
        snes.hdma_addr[ch] = snes.dmareg[ch][2] | snes.dmareg[ch][3] << 8;
        next_entry(ch);
    }
}
static void hdma_line(void) {
    static const u8 bytes[8] = { 1, 2, 2, 4, 4, 4, 2, 4 };
    static const u8 offset[8][4] = { {0}, {0, 1}, {0}, {0, 0, 1, 1}, {0, 1, 2, 3}, {0, 1, 0, 1}, {0}, {0, 0, 1, 1} };
    for (int ch = 0; ch < 8; ch++) {
        if (!(snes.hdmaen >> ch & 1) || snes.hdma_done[ch] || !snes.hdma_do[ch]) continue;
        const u8 *r = snes.dmareg[ch];
        for (int i = 0; i < bytes[r[0] & 7]; i++) bbus_write(r[1] + offset[r[0] & 7][i], table_byte(ch));
    }
    for (int ch = 0; ch < 8; ch++) {
        if (!(snes.hdmaen >> ch & 1) || snes.hdma_done[ch]) continue;
        snes.hdma_do[ch] = --snes.hdma_line[ch] & 0x80;
        if (!(snes.hdma_line[ch] & 0x7F)) next_entry(ch);
    }
}

/* ================================================ one line's pixels ================================================ */

/* What is in front so far, for each pixel: colour number and rank, 0 = nothing yet */
typedef struct { u8 colour[VIEW_MAX + 16], rank[VIEW_MAX + 16]; } Line;       /* 8 spare pixels on either side */
enum { SPARE = 8 };
/* Ranks in mode 1 with BG3 in front ($2105 bit 3), { low, high } tile priority; sprites by their own priority 0-3 */
static const u8 BG_RANK[3][2] = { { 8, 11 }, { 7, 10 }, { 2, 13 } }, SPRITE_RANK[4] = { 3, 6, 9, 12 };
enum { RANK_SUM = 0x80 };                             /* flag: this sprite pixel's colours take part in colour maths */

/* 8 pixels of a bitplane byte, one per byte in screen order; [1] is mirrored */
static u64 spread[2][256];
static void spread_init(void) {
    for (int v = 0; v < 256; v++)
        for (int i = 0; i < 8; i++) {
            ((u8 *)&spread[0][v])[i] = v >> (7 - i) & 1;
            ((u8 *)&spread[1][v])[i] = v >> i & 1;
        }
}
/* a row of an 8x8 tile, `at` = VRAM word address */
static inline u64 tile_row(u16 at, bool four_bits, bool mirrored) {
    const u8 *p = &snes.vram[(at & 0x7FFF) * 2];
    const u64 *s = spread[mirrored];
    u64 row = s[p[0]] | s[p[1]] << 1;
    if (four_bits) {
        p = &snes.vram[((at + 8) & 0x7FFF) * 2];
        row |= s[p[0]] << 2 | s[p[1]] << 3;
    }
    return row;
}

/* ================================================ backgrounds ================================================ */

typedef struct { u16 map, tiles; bool wide, high, big, four_bits; u8 low, up; } Layer;

static Layer layer_now(int bg) {
    u8 sc = R(0x07 + bg), base = R(0x0B + (bg >> 1)) >> (bg & 1) * 4 & 15;
    Layer l = { (sc & 0xFC) << 8, base << 12, sc & 1, sc & 2, R(0x05) >> (4 + bg) & 1, bg < 2, BG_RANK[bg][0], BG_RANK[bg][1] };
    if (bg == 2 && !(R(0x05) & 8)) l.up = 5;
    return l;
}

/* Draw the map's pixels from (mx, my) on into screen pixels x to end-1 */
static void draw_layer(Line *to, const Layer *l, int mx, int my, int x, int end) {
    int cell = l->big ? 4 : 3;                        /* log2 of a map cell's size */
    int ty = my >> cell;
    u16 row = l->map + ((ty & 31) << 5) + (l->high && ty & 32 ? (l->wide ? 0x800 : 0x400) : 0);
    int fine_y = my & ((1 << cell) - 1);
    for (int step; x < end; x += step, mx += step) {
        int tx = mx >> cell;
        u16 at = (row + (tx & 31) + (l->wide && tx & 32 ? 0x400 : 0)) & 0x7FFF;
        u16 entry = snes.vram[at * 2] | snes.vram[at * 2 + 1] << 8;
        bool mirrored = entry & 0x4000;
        int y = entry & 0x8000 ? fine_y ^ ((1 << cell) - 1) : fine_y;
        int tile = entry & 0x3FF;
        if (l->big) tile += (mx >> 3 & 1) ^ mirrored;
        tile += y >> 3 << 4;
        u64 pixels = tile_row(l->tiles + (tile & 0x3FF) * (l->four_bits ? 16 : 8) + (y & 7), l->four_bits, mirrored);
        int skip = mx & 7;
        step = 8 - skip;
        if (step > end - x) step = end - x;
        if (!pixels) continue;
        u8 c[8], palette = (entry >> 10 & 7) << (l->four_bits ? 4 : 2), rank = entry & 0x2000 ? l->up : l->low;
        memcpy(c, &pixels, 8);
        u8 *colour = to->colour + SPARE + x, *ranks = to->rank + SPARE + x;
        for (int i = 0; i < step; i++)
            if (c[skip + i] && rank > ranks[i]) { colour[i] = palette + c[skip + i]; ranks[i] = rank; }
    }
}

/* ================================================ sprites ================================================ */

typedef struct { s16 x; u16 attr; u8 y, size; } Shape;
static Shape shapes[128 + VIEW_PIECES];               /* this picture's sprites, the foremost first */
static int shape_count;
#ifdef VIDEO_CHECK
int vid_origin;                                       /* tools/video_compare.c wants to know */
#define origin vid_origin
#else
static int origin;                                    /* this picture: screen x of the original picture's left edge */
#endif
static bool last_line_blank;                          /* the console prepares a line's sprites during the line before */

static Shape table_sprite(int i) {
    const u8 *o = &snes.oam[i * 4];
    u8 high = snes.oam[0x200 + i / 4] >> (i & 3) * 2;
    return (Shape){ o[0] - (high & 1 ? 256 : 0), o[2] | o[3] << 8, o[1], high & 2 ? 16 : 8 };
}
static void add_shape(Shape s) { if (shape_count < (int)(sizeof shapes / sizeof *shapes)) shapes[shape_count++] = s; }

/* pieces left out of the table that belong just before its entry `at` */
static void add_pieces(int at, bool in_front) {
    int n = view.shown.pieces < VIEW_PIECES ? view.shown.pieces : VIEW_PIECES;
    for (int k = 0; k < n; k++) {
        const ViewPiece *p = &view.shown.piece[in_front ? n - 1 - k : k];      /* in front: the last one drawn is foremost */
        if (p->before == at && !p->in_front == !in_front) add_shape((Shape){ p->x + origin, p->attr, p->y, p->big ? 16 : 8 });
    }
}

static void collect_sprites(int kind) {
    enum { ROLL_LETTER = 0x3E00 };                    /* priority 3, palette 7 (c/replay.c, staff_roll_line) */
    int first = R(0x03) & 0x80 ? R(0x02) >> 1 : 0;    /* the sprite in front of all others */
    bool pieces = view_width > SCREEN && kind != VIEW_SCREEN;
    int middle = (view_width - SCREEN) / 2;
    shape_count = 0;
    for (int n = 0; n < 128; n++) {
        int i = (first + n) & 127;
        if (pieces) {
            if (i == 0) add_pieces(128, true);        /* after the table's own ones in front, if there are any */
            add_pieces(i, first && i >= first);
        }
        Shape s = table_sprite(i);
        /* the staff roll's letters belong to the screen, not to the field behind them */
        int left = kind == VIEW_ENDING && i >= VIEW_SLOTS && (s.attr & 0x3E00) == ROLL_LETTER ? middle : origin;
        if (pieces && i < VIEW_SLOTS) {
            const ViewSlot *slot = &view.shown.slot[i];
            if (slot->used && slot->oam_pos == (snes.oam[i * 4] | snes.oam[i * 4 + 1] << 8)) { s.x = slot->x; s.y = slot->y; }
        }
        s.x += left;
        add_shape(s);
    }
    if (pieces) add_pieces(first ? first : 128, false);
}

/* one 8-pixel column of a sprite on this line; sprites drawn later replace earlier ones */
static void draw_sprite_column(Line *to, const Shape *s, int column, int row) {
    if (s->attr & 0x8000) row = s->size - 1 - row;
    int x = s->x + column * 8;
    if (x <= -8 || x >= view_width) return;
    bool mirrored = s->attr & 0x4000;
    if (mirrored) column = s->size / 8 - 1 - column;
    int tile = (s->attr & 0x100) | ((s->attr + (row >> 3 << 4)) & 0xF0) | ((s->attr + column) & 15);
    u64 pixels = tile_row(tile * 16 + (row & 7), true, mirrored);
    if (!pixels) return;
    u8 c[8], palette = s->attr >> 9 & 7, base = 128 + palette * 16;
    u8 rank = SPRITE_RANK[s->attr >> 12 & 3] | (palette >= 4 ? RANK_SUM : 0);
    memcpy(c, &pixels, 8);
    for (int i = 0; i < 8; i++)
        if (c[i]) { to->colour[SPARE + x + i] = base + c[i]; to->rank[SPARE + x + i] = rank; }
}

/* The line's sprites on their own: among sprites the order in the table decides, whatever their priority against the
 * backgrounds. The console finds the first 32 on the line, then fetches at most 34 columns, beginning with the last. */
static bool line_sprites(Line *to, int y) {
    bool limited = (video_sprite_limit || host_parity) && view_width == SCREEN;
    static s16 found[128 + VIEW_PIECES];
    int n = 0, columns = 0;
    if (last_line_blank) return false;
    for (int i = 0; i < shape_count; i++) {
        const Shape *s = &shapes[i];
        if ((u8)(y - s->y) >= s->size) continue;
        if ((s->x <= -s->size || s->x >= view_width) && !(limited && s->x == -256)) continue;     /* -256 counts: a quirk */
        found[n++] = i;
        if (limited && n == 32) break;
    }
    if (!n) return false;
    memset(to->rank, 0, sizeof to->rank);
    while (n--) {
        const Shape *s = &shapes[found[n]];
        for (int column = 0; column < s->size / 8; column++) {
            int x = s->x + column * 8;
            if (limited) {
                if (x <= -8 && s->x != -256) continue;                         /* off the screen: not fetched */
                if (s->x != -256 && x >= view_width) break;
                if (++columns > 34) return true;
            }
            draw_sprite_column(to, s, column, (u8)(y - s->y));
        }
    }
    return true;
}

/* ================================================ a whole line ================================================ */

static int kind;                                      /* of this picture: enum ViewKind */

/* BG2, the backdrop: 256 pixels wide, standing still. In a wide view it is stretched, or its mirror image goes on at the sides (always so
 * outside the fields: the title's wallpaper would be distorted). */
static void draw_backdrop(Line *to, const Layer *l, int my) {
    int middle = (view_width - SCREEN) / 2;
    if (!middle) { draw_layer(to, l, snes.hofs[1], my, 0, SCREEN); return; }
    static Line picture;
    memset(picture.rank, 0, sizeof picture.rank);
    draw_layer(&picture, l, snes.hofs[1], my, 0, SCREEN);
    if (video_stretch_backdrop && (kind == VIEW_STAGE || kind == VIEW_ENDING)) {
        for (int x = 0; x < view_width; x++) {
            int from = SPARE + (2 * x + 1) * SCREEN / (2 * view_width), at = SPARE + x;
            if (picture.rank[from] > to->rank[at]) { to->colour[at] = picture.colour[from]; to->rank[at] = picture.rank[from]; }
        }
        return;
    }
    draw_layer(to, l, snes.hofs[1], my, middle, middle + SCREEN);
    for (int i = 0; i < middle; i++) {
        int from[2] = { SPARE + i, SPARE + SCREEN - 1 - i }, at[2] = { SPARE + middle - 1 - i, SPARE + middle + SCREEN + i };
        for (int side = 0; side < 2; side++)
            if (picture.rank[from[side]] > to->rank[at[side]]) {
                to->colour[at[side]] = picture.colour[from[side]];
                to->rank[at[side]] = picture.rank[from[side]];
            }
    }
}

/* BG3 in a field: rows of its map have their own places on a wide screen (c/hud.c, hud_text_init) */
enum { WAVES = 11 };
static void draw_text(Line *to, const Layer *l, int my) {
    enum { MAP_IN_PLAY = 0x0400, LIVES = 12, SCORE_TIME = 13, HIGH_SCORE = 15 };
    int middle = (view_width - SCREEN) / 2, mx = snes.hofs[2], row = my >> 3 & 31;
    if ((kind == VIEW_STAGE || kind == VIEW_ENDING) && l->map == MAP_IN_PLAY && middle) {
        if (row == WAVES) { draw_layer(to, l, mx - origin + SCREEN * 4, my, 0, view_width); return; }
        if (video_hud_edges && (row == LIVES || row == SCORE_TIME || row == HIGH_SCORE)) {
            draw_layer(to, l, mx, my, 0, SCREEN / 2);
            draw_layer(to, l, mx + SCREEN / 2, my, view_width - SCREEN / 2, view_width);
            return;
        }
    }
    draw_layer(to, l, mx, my, middle, middle + SCREEN);
}

static void draw_screen(Line *to, const Line *sprites, u8 layers, int line) {
    memset(to->rank, 0, sizeof to->rank);
    memset(to->colour, 0, sizeof to->colour);
    if (layers & 1) {
        Layer l = layer_now(0);
        int mx = snes.hofs[0] - origin, x = 0, end = view_width;
        if (kind == VIEW_SCREEN) { x = origin; end = origin + SCREEN; }
        else if (view_width > SCREEN) {               /* nothing beyond the map's edges */
            if (mx < 0) x = -mx;
            if (end > STAGE_W - mx) end = STAGE_W - mx;
        }
        draw_layer(to, &l, mx + x, line + snes.vofs[0], x, end);
    }
    if (layers & 2) { Layer l = layer_now(1); draw_backdrop(to, &l, line + snes.vofs[1]); }
    if (layers & 4) { Layer l = layer_now(2); draw_text(to, &l, line + snes.vofs[2]); }
    if (layers & 0x10 && sprites)
        for (int x = SPARE; x < SPARE + view_width; x++)
            if ((sprites->rank[x] & 0x7F) > (to->rank[x] & 0x7F)) { to->rank[x] = sprites->rank[x]; to->colour[x] = sprites->colour[x]; }
}

static inline u16 cgram_colour(u8 i) { return snes.cgram[i * 2] | snes.cgram[i * 2 + 1] << 8; }

static u32 palette[256];                              /* CGRAM as XRGB at this brightness */
static u8 palette_brightness;                         /* 0xFF = not made yet for this picture */
static u8 level[32];                                  /* 5-bit channel -> 8 bits at this brightness */
static inline u32 rgb(u16 c) { return 0xFF000000u | level[c & 31] << 16 | level[c >> 5 & 31] << 8 | level[c >> 10 & 31]; }
static void set_brightness(u8 b) {
    if (b == palette_brightness) return;
    palette_brightness = b;
    for (int v = 0; v < 32; v++) { int t = v * b / 15; level[v] = t << 3 | t >> 2; }
    for (int i = 0; i < 256; i++) palette[i] = rgb(cgram_colour(i));
}

/* colour maths: add or subtract the sub screen; where that is empty, the fixed colour */
static u16 blend(u16 a, u16 b, bool subtract, bool half) {
    u16 out = 0;
    for (int shift = 0; shift < 15; shift += 5) {
        int x = a >> shift & 31, y = b >> shift & 31, v = subtract ? (x > y ? x - y : 0) : x + y;
        if (half) v >>= 1;
        out |= (v > 31 ? 31 : v) << shift;
    }
    return out;
}
static bool takes_part(u8 rank) {                     /* does $2131 name this pixel's layer? */
    static const u8 bit[14] = { 0x20, 0, 4, 0x10, 0, 4, 0x10, 2, 1, 0x10, 2, 1, 0x10, 4 };
    u8 b = bit[rank & 0x7F];
    return R(0x31) & b && (b != 0x10 || rank & RANK_SUM);
}

void ppu_draw(int line) {
    if (!ppu_fb) return;
    u32 *out = ppu_fb + (line - 1) * view_width;
    bool blank = R(0x00) & 0x80;
    if (blank) { memset(out, 0, view_width * sizeof *out); last_line_blank = true; return; }
    static Line sprites, front, behind;
    bool any = line_sprites(&sprites, line - 1);
    last_line_blank = false;
    set_brightness(R(0x00) & 15);
    draw_screen(&front, any ? &sprites : NULL, R(0x2C), line);
    if (!(R(0x31) & 0x3F)) {
        for (int x = 0; x < view_width; x++) out[x] = palette[front.colour[SPARE + x]];
        if (video_half_waves && R(0x2C) & 4 && ((line + snes.vofs[2]) >> 3 & 31) == WAVES) {
            draw_screen(&behind, any ? &sprites : NULL, R(0x2C) & ~4, line);
            for (int x = 0; x < view_width; x++) {
                u32 a = out[x], b = palette[behind.colour[SPARE + x]];
                out[x] = 0xFF000000u | ((a & b & 0xFFFFFF) + ((a ^ b) >> 1 & 0x7F7F7F));
            }
        }
        return;
    }
    bool sub = R(0x30) & 2, subtract = R(0x31) & 0x80, half = R(0x31) & 0x40;
    u16 fixed = snes.fixed_r | snes.fixed_g << 5 | snes.fixed_b << 10;
    if (sub) draw_screen(&behind, any ? &sprites : NULL, R(0x2D), line);
    for (int x = 0; x < view_width; x++) {
        int i = SPARE + x;
        u16 c = cgram_colour(front.colour[i]);
        if (takes_part(front.rank[i])) {
            bool pixel = sub && behind.rank[i];
            c = blend(c, pixel ? cgram_colour(behind.colour[i]) : fixed, subtract, half && (pixel || !sub));
        }
        out[x] = rgb(c);
    }
}

/* ================================================ a whole picture ================================================ */

/* Where the original picture lies in the wide one: in the middle, except that a field's edges stop at the picture's. */
static int find_origin(void) {
    int middle = (view_width - SCREEN) / 2;
    if (!middle || (kind != VIEW_STAGE && kind != VIEW_ENDING)) return middle;
    int scroll = snes.hofs[0], left = scroll - middle;
    if (left > STAGE_W - view_width) left = STAGE_W - view_width;
    if (left < 0) left = 0;
    return scroll - left;
}

void ppu_frame_begin(void) {
    if (!spread[0][1]) spread_init();
    palette_brightness = 0xFF;
    last_line_blank = R(0x00) & 0x80;
    kind = R(0x2D) & 0x10 ? VIEW_SCREEN : view.kind;  /* sprites on the sub screen: game over, in the middle of a game */
    origin = find_origin();
    collect_sprites(kind);
}
void ppu_hdma_init(void) { hdma_start(); }
void ppu_frame_start(void) { ppu_frame_begin(); hdma_start(); }
unsigned ppu_hdma(void) { hdma_line(); return 0; }
unsigned ppu_line(int line) { hdma_line(); ppu_draw(line); return 0; }

void video_vblank(void) {
    if (nmi_flags & NMI_FRAME_READY) view.shown = view.drawn;     /* nmi_handler uploads the sprite table that goes with it */
    view.kind = !(game_flags & GAME_RUNNING) ? VIEW_SCREEN : stage_flags & STAGE_INPUT_LOCKED ? VIEW_BARE
        : stage_flags & STAGE_ENDING ? VIEW_ENDING : VIEW_STAGE;
}
