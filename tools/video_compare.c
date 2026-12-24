/* Built and run by tools/check_video.py. Plays the game with invented input and checks pc/video.c on every picture:
 *   1. at width 256 it equals pc/snes/ppu.c, a plain renderer that was verified against Mesen pixel by pixel
 *   2. the part of a wide picture that the original shows is the original's. In a field: field and sprites, and the backdrop as long
 *      as the camera is not near an edge (the backdrop then stays in the middle on purpose, and so does the status text)
 *   3. the parts beyond it are what the original would show with its camera there: the game's own drawing routines are run once
 *      more for a camera at the wide picture's left and right end, and that picture is compared. The same for the field's two edges
 * With --field, comparing begins with that field (not in the ending scenes), and --frames counts from there.
 * --plain W only draws, W pixels wide, and prints a hash of the whole memory over all logic frames.
 * The two renderers are compiled with their public names changed: ppu_draw is ref_draw in one and vid_draw in the other. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "../pc/host.h"
#include "../pc/video.h"
#include "../pc/snes/snes.h"
#include "../c/kernel.h"
#include "../c/view.h"
#include "../c/line.h"
#include "../c/hud.h"

#define RENDERER(n) extern u32 *n##_fb; void n##_frame_begin(void); void n##_hdma_init(void); unsigned n##_hdma(void); void n##_draw(int);
RENDERER(ref)
RENDERER(vid)
extern int vid_origin;                                /* video.c: x of the original picture in the wide one */
u32 *ppu_fb;                                          /* what host.c expects of a renderer */
int ppu_mosaic_counter;
void ppu_mosaic_write(uint8_t v) { if (v & 15) host_fail("the game uses mosaic after all"); }
unsigned ppu_take_hdma_cost(void) { return 0; }

static const char *scene = "play", *folder;
static unsigned long limit = 3000, shot_every;
static int field = -1, width = 398;
static unsigned seed = 1, first_seed = 1;
static bool plain;
static bool waiting;                                  /* for the field asked for with --field: nothing is compared or counted yet */
static struct { unsigned long pictures, wrong, wide, wide_wrong, sides, sides_wrong, girls; double ms; int pieces; } result;

/* ---------------------------------------------------------------- pictures ---- */
enum { SIZE = 256 * 224 };
static u32 want[SIZE], have[SIZE], part[SIZE], wide[VIEW_MAX * 224];

/* what HDMA and the water line change from line to line */
typedef struct {
    u8 reg[0x40]; u16 hofs[4], vofs[4]; u8 scroll_prev, hofs_prev;
    u16 addr[8]; u8 count[8], done[8], go[8];
} Registers;
static Registers lines[225], ours;
#define EACH(X) X(ppureg, reg) X(hofs, hofs) X(vofs, vofs) X(scroll_prev, scroll_prev) X(hofs_prev, hofs_prev)
#define EACH_HDMA(X) X(hdma_addr, addr) X(hdma_line, count) X(hdma_done, done) X(hdma_do, go)
#define SAVE(a, b) memcpy(&r.b, &snes.a, sizeof r.b);
#define LOAD(a, b) memcpy(&snes.a, &r.b, sizeof r.b);
static Registers registers(void) { Registers r; memset(&r, 0, sizeof r); EACH(SAVE) EACH_HDMA(SAVE) return r; }
static void set_registers(Registers r) { EACH(LOAD) EACH_HDMA(LOAD) }
static void set_hdma(Registers r) { EACH_HDMA(LOAD) }

static void write_picture(const char *what, const u32 *p, int w) {
    char name[600];
    if (!folder) return;
    snprintf(name, sizeof name, "%s/%s-%d-%u-%05lu-%s.rgb", folder, scene, field, first_seed, snes.frame, what);
    FILE *f = fopen(name, "wb");
    if (!f) return;
    for (int i = 0; i < w * 224; i++) { fputc(p[i] >> 16, f); fputc(p[i] >> 8, f); fputc(p[i], f); }
    fclose(f);
}

void ppu_frame_start(void) {
    if (waiting) return;
    if (plain) { view_width = width; vid_frame_begin(); vid_hdma_init(); return; }
    Registers r = registers();
    view_width = 256;
    vid_frame_begin(); vid_hdma_init();
    ours = registers();
    set_registers(r);
    ref_frame_begin(); ref_hdma_init();
}
unsigned ppu_line(int y) {
    if (waiting) return 0;
    if (plain) { vid_hdma(); vid_draw(y); return 0; }
    Registers before = registers();
    set_hdma(ours);
    vid_hdma();
    ours = registers();
    set_registers(before);
    ref_hdma();
    lines[y] = registers();
    if (memcmp(ours.reg, lines[y].reg, sizeof ours.reg) || memcmp(ours.hofs, lines[y].hofs, 16))
        host_fail("HDMA differs from the reference");
    ref_draw(y);
    vid_draw(y);
    return 0;
}

/* the picture of this frame once more, at another width; `only`: layers to leave on */
static void draw_again(u32 *to, int w, u8 only, int scroll) {
    view_width = w; vid_fb = to;
    set_registers(lines[1]);
    if (scroll >= 0) snes.hofs[0] = scroll;
    vid_frame_begin();
    for (int y = 1; y < 225; y++) {
        set_registers(lines[y]);
        snes.ppureg[0x2C] &= only;
        if (scroll >= 0) snes.hofs[0] = scroll;
        vid_draw(y);
    }
    view_width = 256; vid_fb = have;
}
static bool same_part(const u32 *small, int at) {
    for (int y = 0; y < 224; y++) if (memcmp(small + y * 256, wide + y * width + at, 1024)) return false;
    return true;
}

/* The sprites as the game places them with its camera elsewhere: at both ends of the wide picture; and at both ends of the wide
 * picture at the field's left edge and at its right edge, wherever the game really is. In those two the girl and her line are often
 * far off the original screen, which in play is rare. */
enum { HERE = 0, AT_LEFT = 2, AT_RIGHT = 4, CAMERAS = 6 };         /* each: left end, right end */
typedef struct { int scroll; bool girl; u16 first; u8 oam[0x220]; ViewSprites view; } Camera;
typedef struct { bool there, girl_here; Camera at[CAMERAS]; } Sides;
static Sides sides_next, sides;
/* Sprites 0-13 are the line, 16-22 the girl. Drawing them again shows whether the table still has what the game's routine makes:
 * the menu that opens in a pause hides them without drawing (AS_HIDDEN), and drawing the girl may turn her rod a step more (UNKNOWN). */
enum { LINE_HIDDEN_END = 12, GIRL = 16, GIRL_END = 23 };           /* the menu leaves the line's last two pieces */
enum Redrawn { SAME, AS_HIDDEN, UNKNOWN };
static bool all_hidden(int from, int to) { while (from < to) if (oam_shadow[from++].y < 0xE0) return false; return true; }
static enum Redrawn redrawn(void draw(void), int from, int to) {
    static u8 memory[sizeof wram];
    bool hidden = all_hidden(from, to);
    View v = view;
    memcpy(memory, wram, sizeof wram);
    draw();
    bool same = !memcmp(&oam_shadow[from], (Sprite *)(memory + 0x1BE0) + from, (to - from) * sizeof(Sprite));
    memcpy(wram, memory, sizeof wram);
    view = v;
    return same ? SAME : hidden ? AS_HIDDEN : UNKNOWN;
}
static void draw_from_elsewhere(void) {
    static u8 memory[sizeof wram];
    sides_next.there = false;
    bool torn = line.flags & LINE_TORN || line.loose_angle & 0x8000;     /* drawing would move the hook that fell off */
    if (!(nmi_flags & NMI_KEEP_ALIVE) || stage_flags & (STAGE_OVER | STAGE_ENDING) || !(game_flags & GAME_RUNNING) || torn) return;
    enum Redrawn line_now = redrawn(line_draw, 0, LINE_HIDDEN_END), girl_now = redrawn(player_draw, GIRL, GIRL_END);
    View v = view;
    memcpy(memory, wram, sizeof wram);
    int left = bg1_scroll_x - (width - 256) / 2;
    left = left < 0 ? 0 : left > 512 - width ? 512 - width : left;
    for (int i = 0; i < CAMERAS; i++) {
        Camera *c = &sides_next.at[i];
        int window = i < AT_LEFT ? left : i < AT_RIGHT ? 0 : 512 - width;
        bg1_scroll_x = c->scroll = window + i % 2 * (width - 256);
        for (int twice = 0; twice < 2; twice++) {     /* drawing turns the phase of what flickers: twice for the same one */
            sprites_begin(); objects_draw(); critters_draw(); movers_draw(); sprites_end();
        }
        line_draw();
        if (line_now == AS_HIDDEN) for (int i = 0; i < LINE_HIDDEN_END; i++) { oam_shadow[i].y = 0xE0; view_slot(i, 0, 0xE0); }     /* as the menu does */
        if (girl_now != AS_HIDDEN) player_draw();
        /* half across the right edge the game parks all of her, which its own camera never lets happen: nothing to compare with */
        const ViewSlot *body = &view.drawn.slot[17], *side = &view.drawn.slot[19];
        c->girl = !(girl_now != AS_HIDDEN && body->used && body->x >= 256 && side->x < 256);
        c->first = oam_first;
        c->view = view.drawn;
        memcpy(c->oam, &wram[0x1BE0], sizeof c->oam);
        memcpy(wram, memory, sizeof wram);
    }
    view = v;
    sides_next.there = true;
    sides_next.girl_here = girl_now != UNKNOWN;
}
static void hide_sprites(int from, int to) { for (int i = from; i < to; i++) snes.oam[i * 4 + 1] = 0xE0; }

static void set_camera(const Camera *c) {
    memcpy(snes.oam, c->oam, sizeof snes.oam);
    lines[1].reg[2] = c->first; lines[1].reg[3] = 0x80;
    view.shown = c->view;
}

static void check_wide(void) {
    enum { FIELD_AND_SPRITES = 0x11, BACKDROP = 2 };
    u8 oam[0x220];
    memcpy(oam, snes.oam, sizeof oam);
    video_sprite_limit = false;
    if (view.shown.pieces > result.pieces) result.pieces = view.shown.pieces;
    if (view.kind == VIEW_ENDING)                     /* the staff roll's letters stay in the middle */
        for (int i = 24; i < 128; i++) if ((oam[i * 4 + 3] & 0x3E) == 0x3E) snes.oam[i * 4 + 1] = 0xE0;
    /* pictures made for 256 pixels have everything in the middle, a field at least this */
    bool still = lines[1].reg[0x2D] & 0x10 || view.kind == VIEW_SCREEN || view.kind == VIEW_BARE;
    int middle = (width - 256) / 2;
    draw_again(wide, width, 0xFF, -1);                /* to find out where the original part is */
    int at = vid_origin;
    u8 layers = still ? 0xFF : at == middle ? FIELD_AND_SPRITES | BACKDROP : FIELD_AND_SPRITES;
    if (layers != 0xFF) draw_again(wide, width, layers, -1);
    draw_again(part, 256, layers, -1);
    result.wide++;
    if ((!same_part(part, at) || (still && at != middle)) && result.wide_wrong++ < 2) {
        printf("picture %lu: the middle of the wide picture differs\n", snes.frame);
        write_picture("middle", part, 256); write_picture("wide", wide, width);
    }
    if (sides.there && view.kind == VIEW_STAGE) {
        Registers r = lines[1];
        ViewSprites shown = view.shown;
        for (int i = 0; i < CAMERAS; i++) {
            const Camera *c = &sides.at[i], *other = &sides.at[i ^ 1];
            bool girl = c->girl && (i >= AT_LEFT || sides.girl_here);
            if (i == AT_LEFT || i == AT_RIGHT + 1) continue;                      /* the camera the wide picture is made from */
            /* the wide picture: as the game is, or for a camera at the field's edge */
            if (i < AT_LEFT) memcpy(snes.oam, oam, sizeof oam);
            else set_camera(other);
            if (!girl) hide_sprites(GIRL, GIRL_END);
            draw_again(wide, width, FIELD_AND_SPRITES, i < AT_LEFT ? -1 : other->scroll);
            set_camera(c);
            if (!girl) hide_sprites(GIRL, GIRL_END);
            draw_again(part, 256, FIELD_AND_SPRITES, c->scroll);
            lines[1] = r;
            view.shown = shown;
            result.sides++;
            result.girls += girl;
            if (!same_part(part, i % 2 * (width - 256)) && result.sides_wrong++ < 2) {
                printf("picture %lu: the %s side differs%s\n", snes.frame, i % 2 ? "right" : "left",
                       i < AT_LEFT ? "" : i < AT_RIGHT ? " at the field's left edge" : " at the field's right edge");
                write_picture("side", part, 256); write_picture("wide", wide, width);
            }
        }
    }
    memcpy(snes.oam, oam, sizeof oam);
    video_sprite_limit = true;
}

static double now(void) { struct timespec t; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

void frontend_frame(void) {
    static int16_t sink[2048];
    while (apu_take_samples(sink, 1024) == 1024) {}
    if (waiting) return;
    result.pictures++;
    if (!plain) {
        if (memcmp(want, have, sizeof want) && result.wrong++ < 2) {
            printf("picture %lu differs from the reference\n", snes.frame);
            write_picture("reference", want, 256); write_picture("ours", have, 256);
        }
        Registers r = registers();
        if (snes.frame % 3 == 0) check_wide();
        double start = now();
        draw_again(wide, width, 0xFF, -1);
        result.ms += now() - start;
        set_registers(r);
        if (nmi_flags & NMI_FRAME_READY) sides = sides_next;      /* as host.c is about to do with the sprite table */
    }
    if (shot_every && snes.frame % shot_every == 0) write_picture("wide", wide, width);
    if (snes.frame >= limit) host_quit();
}

/* ---------------------------------------------------------------- playing ---- */
static bool is(const char *name) { return !strcmp(scene, name); }
static unsigned roll(unsigned n) { seed = seed * 1103515245 + 12345; return (seed >> 16 & 0x7FFF) % n; }
static bool menu_open;                                /* scene menu: REPLAY has been chosen on the title */
static bool scene_forced;                             /* the ending or the game over screen has been brought about */

u16 frontend_pad(int player) {
    static u16 pad;
    static int left;
    unsigned long t = host_yields;
    if (player || is("idle") || scene_forced) return 0;
    if (is("menu")) {                                 /* the title's REPLAY, then anything. A game started by that ends soon: see below */
        bool title = !(game_flags & GAME_RUNNING) && title_timeout && title_timeout < 1450;
        if (!menu_open && title && t % 8 == 0) { menu_open = title_cursor == 1; return menu_open ? BTN_START : BTN_DOWN; }
        if (!menu_open) return 0;
        static const u16 keys[9] = { BTN_DOWN, BTN_UP, BTN_START, BTN_B, 0, 0, BTN_RIGHT, BTN_LEFT, BTN_A };
        if (left-- <= 0) { left = roll(6) + 1; pad = keys[roll(9)]; }
        return pad;
    }
    if (!(game_flags & GAME_RUNNING) || t < 400) return t >= 300 && t % 50 == 0 ? BTN_START : 0;
    if (left-- > 0) return pad;
    static const u16 way[9] = { BTN_RIGHT, BTN_LEFT, BTN_RIGHT, BTN_LEFT, BTN_DOWN, BTN_UP, BTN_UP | BTN_RIGHT, BTN_UP | BTN_LEFT, 0 };
    left = roll(40) + 2;
    pad = way[roll(9)];
    if (!roll(3)) pad |= BTN_B;
    if (roll(2)) pad |= BTN_Y;
    if (!roll(12)) pad |= BTN_L;
    if (!roll(12)) pad |= BTN_R;
    if (is("pause") && !roll(4)) pad = roll(2) ? BTN_START : BTN_SELECT;
    return pad;
}
bool frontend_pad_connected(int player) { return player == 0; }

static u32 memory_hash;
static void add_to_hash(const u8 *p, int n) { for (int i = 0; i < n; i += 4) { u32 w; memcpy(&w, p + i, 4); memory_hash = memory_hash * 31 + w; } }

void frontend_yield(void) {
    enum { DOORS = 0x04C2, EXIT_TIMER = 0x043A, EXIT_DOOR = 0x043B };
    static bool field_set;
    static int played;
    if (field >= 0 && !field_set && game_flags & GAME_RUNNING) {
        stage_id = field; field_set = true;
        if (waiting) { waiting = false; limit += snes.frame; }
    }
    if (waiting) return;
    add_to_hash(wram, sizeof wram); add_to_hash(sram, sizeof sram);
    add_to_hash(snes.vram, sizeof snes.vram); add_to_hash(snes.cgram, sizeof snes.cgram); add_to_hash(snes.oam, sizeof snes.oam);
    if (!plain) draw_from_elsewhere();
    if (!(nmi_flags & NMI_KEEP_ALIVE) || ++played < 400 || scene_forced) return;
    if (is("menu")) {                                 /* game over, title and the menu again, now with recordings to play */
        if (game_flags & GAME_REPLAY) return;
        lives = 0; stage_flags |= STAGE_OVER;
        played = 0; menu_open = false;
    } else if (is("ending")) {                               /* as if she had gone through a door that leads to it */
        for (int n = 0; n < 4; n++) if (RAM16(DOORS + 2 * n)) RAM8(EXIT_DOOR) = n;
        RAM8(EXIT_TIMER) = 192;
        stage_flags |= STAGE_CLEARED | STAGE_OVER;
        scene_forced = true;
    } else if (is("gameover")) { lives = 0; stage_flags |= STAGE_OVER; scene_forced = true; }
}
__attribute__((weak)) int frontend_state_request(void) { return 0; }
__attribute__((weak)) void frontend_state_done(const char *text) { (void)text; }
__attribute__((weak)) void frontend_checkpoint(void) {}

int main(int argc, char **argv) {
    static u8 image[0x100000];
    for (int i = 2; i + 1 < argc; i += 2) {
        const char *name = argv[i], *value = argv[i + 1];
        if (!strcmp(name, "--scene")) scene = value;
        else if (!strcmp(name, "--field")) field = atoi(value);
        else if (!strcmp(name, "--seed")) seed = first_seed = atoi(value);
        else if (!strcmp(name, "--frames")) limit = atol(value);
        else if (!strcmp(name, "--width")) width = atoi(value);
        else if (!strcmp(name, "--plain")) { width = atoi(value); plain = true; }
        else if (!strcmp(name, "--shots")) shot_every = atol(value);
        else if (!strcmp(name, "--folder")) folder = value;
        else host_fail("unknown option");
    }
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : NULL;
    if (!f || fread(image, 1, sizeof image, f) != sizeof image) host_fail("cannot read the ROM");
    fclose(f);
    ref_fb = want;
    vid_fb = plain ? wide : have;
    video_sprite_limit = true;
    waiting = field >= 0 && is("play");
    host_init(image, sizeof image);
    host_run();
    if (plain) { printf("memory %08x after %lu logic frames\n", memory_hash, host_yields); return 0; }
    printf("pictures %lu wrong %lu, middles %lu wrong %lu, sides %lu wrong %lu, %.3f ms, %d pieces, %lu sides with the girl\n", result.pictures, result.wrong,
           result.wide, result.wide_wrong, result.sides, result.sides_wrong, result.ms / result.pictures, result.pieces, result.girls);
    return result.wrong || result.wide_wrong || result.sides_wrong;
}
