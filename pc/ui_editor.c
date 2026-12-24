/* The stage editor's window: draws the stage, and turns mouse and keys into calls of stageedit.h. Trying a stage out is the game itself, playing
 * one field alone (host_field_alone); the player's own game waits as a state in memory meanwhile. How it all works: docs/editor.md */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "host.h"
#include "state.h"
#include "stageedit.h"
#include "settings.h"
#include "assets_inside.h"
#include "snes/snes.h"
#include "../c/playermove.h"

enum { INK = 0xFFF4F1E8, SOFT = 0xFFA8B6C4, FAINT = 0xFF6F8194, ACCENT = 0xFFFF8A5C, PANEL = 0xFF131F2C, ROW = 0xFF29435A, WELL = 0xFF0C151F, WARN = 0xFFFFD166, GOOD = 0xFF7FD6A2 };
#define U(n) ((n) * ui_unit)
enum { CELL = 8, SIDE = MAP_W * CELL };               /* pixels */
#define MOD_NAME "My stages"

/* ================================================ state ================================================ */

typedef enum { TOOL_SELECT, TOOL_BLOCK, TOOL_ERASE, TOOL_SURFACE, TOOL_STAMP, TOOL_LADDER, TOOL_MOVER, TOOL_CREATURE, TOOL_DOOR, TOOL_TRY, TOOL_PASTE } Tool;
typedef enum { SHAPE_BOX, SHAPE_SLOPE, SHAPE_CEILING } Shape;
typedef enum { DRAG_NONE, DRAG_PAN, DRAG_AREA, DRAG_ERASE, DRAG_MARK, DRAG_PIECE, DRAG_THING, DRAG_SIZE, DRAG_CARRY, DRAG_WATER } Drag;
typedef enum { TAB_BLOCKS, TAB_SCENERY, TAB_THINGS, TAB_MOVERS, TAB_STAGE, TABS } Tab;

static bool wanted, open_, trying, watching, closing;
static int stage_now;                                 /* the id that Save writes to */
static StageDoc saved;                                /* what the file holds (its notes are not used) */
static bool nowhere, dirty, begun;                    /* there is no file yet; it differs from the file; a stage is open */
static bool saved_any;                                /* the game has to read its files again */
static Tool tool;
static int tool_item;                                 /* material, stamp, class */
static Shape shape;
static Tab tab;
static float tab_scroll[TABS];
static Drag drag;
static int from_x, from_y, last_x, last_y;            /* cells */
static bool drag_changed;
static u16 drag_panel;
static Thing grabbed;                                    /* the thing that is dragged or selected */
static bool selected;
static bool marked;
static int mark_x0, mark_y0, mark_x1, mark_y1;
static Piece clip_piece, moving;
static float zoom, look_x, look_y;                    /* output pixels for a pixel of the stage; the stage's pixel at the canvas' corner */
static bool fitted;
static float cx, cy, cw, ch;                          /* the canvas on the screen */
static char status[300];
static Colour status_colour;
static uint32_t status_until;
static unsigned checked_at, seen_change;
static uint32_t changed_at;
static char problem[400];
static enum { SHEET_NONE, SHEET_OPEN, SHEET_UNSAVED, SHEET_ORIGINAL } sheet;
static int after_unsaved;                             /* -1 close the editor, -2 the list, else open this stage */
static float sheet_scroll;

/* the last try */
enum { RUN_MOST = 60 * 60 * 10 };
static u16 *run_pad;
static struct { s16 x, y; } *run_way;
static int run_length, run_x, run_y, over;
static bool run_right, run_there, run_cleared, run_whole;
static int watch_length;

/* the player's game */
static u8 *kept_game;
static size_t kept_size;
static u8 kept_sram[sizeof sram];
static bool kept;

/* what the mouse and keys did since the last picture */
static bool left_pressed, left_released, right_pressed, right_released, middle_pressed, middle_released, left_down, space_down;
static struct { SDL_Scancode key; u16 mod; } keys[16];
static int key_count;
static char test_click[64];

static bool hook(const SDL_Event *e) {
    switch (e->type) {
    case SDL_MOUSEBUTTONDOWN:
        if (e->button.button == SDL_BUTTON_LEFT) left_pressed = left_down = true;
        if (e->button.button == SDL_BUTTON_RIGHT) right_pressed = true;
        if (e->button.button == SDL_BUTTON_MIDDLE) middle_pressed = true;
        return true;
    case SDL_MOUSEBUTTONUP:
        if (e->button.button == SDL_BUTTON_LEFT) { left_released = true; left_down = false; }
        if (e->button.button == SDL_BUTTON_RIGHT) right_released = true;
        if (e->button.button == SDL_BUTTON_MIDDLE) middle_released = true;
        return true;
    case SDL_KEYDOWN:
        if (e->key.keysym.scancode == SDL_SCANCODE_SPACE) space_down = true;
        if (key_count < 16) { keys[key_count].key = e->key.keysym.scancode; keys[key_count++].mod = e->key.keysym.mod; }
        return true;
    case SDL_KEYUP: if (e->key.keysym.scancode == SDL_SCANCODE_SPACE) space_down = false; return true;
    }
    return false;
}
static void hook_clear(void) { left_pressed = left_released = right_pressed = right_released = middle_pressed = middle_released = false; key_count = 0; *test_click = 0; mouse_wheel = 0; mouse_clicked = mouse_back = false; }

static void tell(Colour c, const char *text) { snprintf(status, sizeof status, "%s", text); status_colour = c; status_until = SDL_GetTicks() + 6000; }
static bool tell_problem(const char *why) { if (why) tell(WARN, why); return !why; }
static bool changed(void) {
    static unsigned compared_at;
    if (!drag_changed && compared_at != doc_changes) {        /* something carried over the stage is no change yet */
        compared_at = doc_changes;
        dirty = memcmp(&doc.header, &saved.header, sizeof doc.header) || memcmp(doc.terrain, saved.terrain, sizeof doc.terrain) || memcmp(doc.art, saved.art, sizeof doc.art);
    }
    return nowhere || dirty;
}
static void now_saved(void) { saved = doc; nowhere = dirty = false; }

/* ================================================ pictures ================================================ */

static StageTheme theme;
static int theme_of = -1;
static unsigned theme_images;
static SDL_Texture *canvas_picture, *material_picture[MATERIALS], *stamp_picture[STAMPS], *object_picture[2][64], *girl_picture, *door_picture, *thumb[64];
static StagePicture object_size[2][64], girl_size;
static bool object_tried[2][64];
static unsigned canvas_of;
static bool thumb_tried[64];

static void drop(SDL_Texture **t) { if (*t) SDL_DestroyTexture(*t); *t = NULL; }
static void drop_theme(void) {
    for (int i = 0; i < MATERIALS; i++) drop(&material_picture[i]);
    for (int i = 0; i < STAMPS; i++) drop(&stamp_picture[i]);
    drop(&door_picture);
    canvas_of = 0;
}
static void drop_thumbs(void) { for (int i = 0; i < 64; i++) { drop(&thumb[i]); thumb_tried[i] = false; } }
void editor_draw_reset(void) {
    drop_theme(); drop_thumbs(); drop(&canvas_picture); drop(&girl_picture);
    for (int k = 0; k < 2; k++) for (int i = 0; i < 64; i++) { drop(&object_picture[k][i]); object_tried[k][i] = false; free(object_size[k][i].argb); object_size[k][i].argb = NULL; }
    theme_of = -1;
}
static SDL_Texture *texture_of(const u32 *argb, int w, int h) {
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    SDL_Texture *t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!t) return NULL;
    SDL_UpdateTexture(t, NULL, argb, w * sizeof *argb);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    return t;
}
static void draw_cell(u32 *to, int pitch, const StageTheme *t, Art a) {
    if (!a.palette) return;
    const u8 *p = t->pixel[a.tile % 2048];
    const u32 *c = t->argb[(a.palette - 1) % 15];
    for (int y = 0; y < CELL; y++) for (int x = 0; x < CELL; x++) {
        int v = p[(a.flags & ART_FLIP_Y ? 7 - y : y) * 8 + (a.flags & ART_FLIP_X ? 7 - x : x)];
        if (v) to[y * pitch + x] = c[v];
    }
}
static void draw_stage(u32 *to, const StageTheme *t, const StageDoc *s) {
    for (int y = 0; y < SIDE; y++) for (int x = 0; x < SIDE; x++) to[y * SIDE + x] = t->backdrop[y * 224 / SIDE][x];
    for (int i = 0; i < STAGE_CELLS; i++) draw_cell(to + i / MAP_W * CELL * SIDE + i % MAP_W * CELL, SIDE, t, s->art[i]);
}
static u32 pixels[SIDE * SIDE];
static void pictures_update(void) {
    if (theme_of != doc.header.theme || theme_images != images_used) {
        drop_theme();
        theme_of = doc.header.theme; theme_images = images_used;
        stage_theme(theme_of, &theme);
    }
    if (canvas_picture && canvas_of == doc_changes) return;
    canvas_of = doc_changes;
    draw_stage(pixels, &theme, &doc);
    if (!canvas_picture) {
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
        canvas_picture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, SIDE, SIDE);
    }
    if (canvas_picture) SDL_UpdateTexture(canvas_picture, NULL, pixels, SIDE * sizeof *pixels);
}
static SDL_Texture *material_shown(int m) {           /* a block of it, 6 x 4 cells */
    if (material_picture[m]) return material_picture[m];
    static StageDoc s;
    static Panels p;
    static u8 all[STAGE_CELLS];
    static u32 to[48 * 32];
    memset(&s, 0, sizeof s); memset(&p, 0, sizeof p); memset(all, 1, sizeof all); memset(to, 0, sizeof to);
    s.header.theme = doc.header.theme;
    for (int y = 1; y < 5; y++) for (int x = 1; x < 7; x++) { int i = y * MAP_W + x; p.panel[i] = 1; p.material[i] = m; s.terrain[i] = art_book(doc.header.theme)->material[m].wall ? 0 : 64; }
    art_draw(&s, &p, all);
    for (int y = 0; y < 4; y++) for (int x = 0; x < 6; x++) draw_cell(to + y * 8 * 48 + x * 8, 48, &theme, s.art[(y + 1) * MAP_W + x + 1]);
    return material_picture[m] = texture_of(to, 48, 32);
}
static SDL_Texture *door_shown(void) {
    if (door_picture || !art_book(doc.header.theme)->door_known) return door_picture;
    static u32 to[32 * 32];
    memset(to, 0, sizeof to);
    for (int i = 0; i < 16; i++) draw_cell(to + i / 4 * 8 * 32 + i % 4 * 8, 32, &theme, art_book(doc.header.theme)->door[i / 4][i % 4]);
    return door_picture = texture_of(to, 32, 32);
}
static SDL_Texture *stamp_shown(int n) {
    const Stamp *s = &art_book(doc.header.theme)->stamp[n];
    if (stamp_picture[n]) return stamp_picture[n];
    u32 *to = calloc(s->w * s->h * 64, sizeof *to);
    if (!to) return NULL;
    for (int i = 0; i < s->w * s->h; i++) draw_cell(to + i / s->w * 64 * s->w + i % s->w * 8, s->w * 8, &theme, s->art[i]);
    stamp_picture[n] = texture_of(to, s->w * 8, s->h * 8);
    free(to);
    return stamp_picture[n];
}
static SDL_Texture *object_shown(bool mover, int class, StagePicture *size) {
    if (!object_tried[mover][class]) {
        object_tried[mover][class] = true;
        if (stage_picture(mover, class, mover ? -1 : class == 22 ? 0 : class == 23 || class == 24 ? 9 : 1 /* standing; the first is a jump */, &object_size[mover][class])) object_picture[mover][class] = texture_of(object_size[mover][class].argb, object_size[mover][class].w, object_size[mover][class].h);
    }
    *size = object_size[mover][class];
    return object_picture[mover][class];
}
static SDL_Texture *girl_shown(StagePicture *size) {
    if (!girl_picture) { free(girl_size.argb); if (stage_girl(&girl_size)) girl_picture = texture_of(girl_size.argb, girl_size.w, girl_size.h); }
    *size = girl_size;
    return girl_picture;
}
static void show(SDL_Texture *t, float x, float y, float w, float h, bool mirrored, int alpha) {
    if (!t) return;
    SDL_SetTextureAlphaMod(t, alpha);
    int x0 = lroundf(x), y0 = lroundf(y);
    SDL_RenderCopyEx(renderer, t, NULL, &(SDL_Rect){ x0, y0, lroundf(x + w) - x0, lroundf(y + h) - y0 }, 0, NULL, mirrored ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
}
static void show_in(SDL_Texture *t, int pw, int ph, float x, float y, float w, float h, float most, int alpha) {        /* as large as fits, in the middle */
    float s = fminf(fminf(w / pw, h / ph), most);
    show(t, x + (w - pw * s) / 2, y + (h - ph * s) / 2, pw * s, ph * s, false, alpha);
}

/* ================================================ small parts ================================================ */

static bool over_(float x, float y, float w, float h) { return mouse_x >= x && mouse_x < x + w && mouse_y >= y && mouse_y < y + h; }
static bool sheet_blocks;                             /* a sheet lies over everything else */
static const char *hint;
static bool pushed(float x, float y, float w, float h, const char *name) {
    if (*test_click && !strcmp(test_click, name) && !sheet_blocks) { *test_click = 0; return true; }
    if (!over_(x, y, w, h) || !left_pressed || sheet_blocks) return false;
    left_pressed = false;
    return true;
}
static bool button(float x, float y, float w, const char *text, bool on, bool can, const char *about) {
    float h = U(28);
    bool hot = can && over_(x, y, w, h) && !sheet_blocks && drag == DRAG_NONE;
    if (hot && about) hint = about;
    ui_round(x, y, w, h, U(6), on ? ACCENT : hot ? 0xFF35536D : ROW);
    ui_text(x, y + U(4), U(14), w, UI_CENTRE, !can ? FAINT : on ? 0xFF1A1208 : INK, text);
    return can && pushed(x, y, w, h, text);
}
static bool tile_button(float x, float y, float w, float h, bool on, const char *name, const char *about) {
    bool hot = over_(x, y, w, h) && !sheet_blocks && drag == DRAG_NONE && mouse_y > cy;
    if (hot && about) hint = about;
    ui_round(x, y, w, h, U(6), on ? ACCENT : hot ? 0xFF35536D : 0xFF1D3042);
    if (on) ui_round(x + U(2), y + U(2), w - U(4), h - U(4), U(5), 0xFF2B4258);
    return pushed(x, y, w, h, name);
}
static int step_row(float x, float *y, float w, const char *name, const char *value, const char *about) {        /* -1, 0, 1 */
    float h = U(26);
    int turned = 0;
    char label[80];
    if (over_(x, *y, w, h) && !sheet_blocks) hint = about;
    ui_text(x, *y + U(3), U(13), w * 0.40f, UI_LEFT, SOFT, name);
    float bx = x + w * 0.42f, bw = w * 0.58f;
    for (int k = 0; k < 2; k++) {
        float at = k ? bx + bw - U(20) : bx;
        bool hot = over_(at, *y, U(20), h) && !sheet_blocks;
        ui_round(at, *y + U(2), U(20), h - U(4), U(5), hot ? 0xFF35536D : ROW);
        ui_text(at, *y + U(4), U(12), U(20), UI_CENTRE, INK, k ? "▶" : "◀");
        snprintf(label, sizeof label, "%s%c", name, k ? '+' : '-');
        if (pushed(at, *y, U(20), h, label)) turned = k ? 1 : -1;
    }
    ui_text(bx + U(20), *y + U(3), U(13), bw - U(40), UI_CENTRE, INK, value);
    *y += U(29);
    return turned;
}
static bool hidden(float y, float h) { return (y + h <= cy || y >= cy + ch) && !*test_click; }         /* of a list; tests find all of it */
static void frame_of(float x, float y, float w, float h, float t, Colour c) { ui_fill(x, y, w, t, c); ui_fill(x, y + h - t, w, t, c); ui_fill(x, y + t, t, h - 2 * t, c); ui_fill(x + w - t, y + t, t, h - 2 * t, c); }

/* ================================================ files ================================================ */

static char *stage_path(int id) {
    char name[80];
    snprintf(name, sizeof name, "mods/" MOD_NAME "/stages/%02X.tmj", id);
    return player_path(name);
}
static bool stage_mine(int id) { return file_exists(stage_path(id)); }
static bool stage_there(int id) { static StageDoc s; return stage_mine(id) || stage_from_game(id, &s); }
static u8 number_of[64];                              /* + 1, of files the game has not read yet */
static const char *stage_title(int id) {              /* as the player knows it */
    static char text[4][60];
    static int turn;
    char *t = text[turn++ & 3];
    int number = id == stage_now ? doc.header.number : number_of[id] ? number_of[id] - 1 : field_header(id)->number;
    if (stage_spare(id) && id != stage_now && !stage_mine(id)) snprintf(t, 60, "New stage %02X", id);
    else if (stage_spare(id)) snprintf(t, 60, "Your field %d (%02X)", number, id);
    else snprintf(t, 60, "Field %d (%02X)", number, id);
    return t;
}
static bool run_from_notes(void);
static void stage_opened(int id) {
    stage_now = id;
    begun = true;
    now_saved();
    fitted = false; selected = marked = false; tool = TOOL_SELECT; drag = DRAG_NONE;
    checked_at = 0; *problem = 0;
    run_there = run_from_notes();
    if (theme_of != doc.header.theme) for (int i = 0; i < TABS; i++) tab_scroll[i] = 0;
}
static bool stage_open(int id) {
    static StageDoc s;
    char err[600] = "";
    s.notes = NULL;
    if (stage_mine(id) ? !stage_read(stage_path(id), &s, err, sizeof err) : !stage_from_game(id, &s)) { tell(WARN, *err ? err : "There is no such stage."); return false; }
    doc_begin(&s);
    s.notes = NULL;                                   /* it is the document's now */
    stage_opened(id);
    return true;
}
static int spare_id(void) { for (int id = 0; id < 64; id++) if (stage_spare(id) && id != stage_now && !stage_there(id)) return id; return -1; }
static void run_to_notes(void);
static bool stage_save(void) {
    char err[600] = "";
    if (!stage_check(&doc, err, sizeof err)) { tell(WARN, err); return false; }
    folder_create(player_path("mods")); folder_create(player_path("mods/" MOD_NAME)); folder_create(player_path("mods/" MOD_NAME "/stages"));
    run_to_notes();
    if (!stage_write(stage_path(stage_now), &doc, err, sizeof err)) { tell(WARN, err); return false; }
    file_remove(player_path("unsaved stage.tmj"));
    now_saved();
    saved_any = true;
    number_of[stage_now] = doc.header.number + 1;
    drop(&thumb[stage_now]); thumb_tried[stage_now] = false;
    snprintf(err, sizeof err, "Saved: %s is in the game now, as part of the mod \"" MOD_NAME "\".", stage_title(stage_now));
    tell(GOOD, err);
    return true;
}
static void new_stage(int of_theme) {
    int id = spare_id();
    if (id < 0) { tell(WARN, "All 14 places for new stages are taken. Change one of these, or a stage of the game."); return; }
    stage_now = -1;
    if (!doc_blank(of_theme)) { tell(WARN, "This theme has no blocks to build with."); return; }
    free(doc.notes); doc.notes = NULL;
    doc.header.number = 60 + id % 40;
    stage_opened(id);
    nowhere = true;
}

/* ================================================ trying a stage out ================================================ */

/* The run is kept in the stage's file, so that whoever gets the stage can watch it: "run x,y,right cleared pads*frames ..." */
static void run_to_notes(void) {
    if (!run_there || !run_whole || !run_length) return;
    Bytes b = { 0 };
    bytes_text(&b, "run %d,%d,%d %d", run_x, run_y, run_right, run_cleared);
    for (int i = 0; i < run_length; ) {
        int n = i;
        while (n < run_length && run_pad[n] == run_pad[i]) n++;
        bytes_text(&b, " %X*%d", run_pad[i], n - i);
        i = n;
    }
    bytes_u8(&b, 0);
    free(doc.notes);
    if ((doc.notes = malloc(b.size))) memcpy(doc.notes, b.data, b.size);
    bytes_free(&b);
}
static bool run_from_notes(void) {
    int right, cleared, used = 0;
    unsigned pad, n;
    run_length = 0;
    if (!run_pad) { run_pad = calloc(RUN_MOST, sizeof *run_pad); run_way = calloc(RUN_MOST, sizeof *run_way); }
    if (!run_pad || !run_way || !doc.notes || sscanf(doc.notes, "run %d,%d,%d %d%n", &run_x, &run_y, &right, &cleared, &used) != 4) return false;
    for (const char *at = doc.notes + used; sscanf(at, " %X*%u%n", &pad, &n, &used) == 2; at += used)
        while (n-- && run_length < RUN_MOST) { run_way[run_length].x = -1; run_pad[run_length++] = pad; }
    run_right = right; run_cleared = cleared; run_whole = true;
    return run_length > 0;
}
static void on_over(bool cleared) { over = cleared ? 2 : 1; }

static void try_stage(int x, int y, bool from_here, bool watch) {
    static StageDoc copy;
    static Thing list[THINGS];
    char err[600] = "";
    int count = things_find(list), at = 0;
    while (at < count && list[at].kind != THING_GIRL) at++;
    if (at == count) return;
    if (from_here || watch) {
        doc_step();
        const char *why = watch ? put_girl(run_x, run_y, run_right) : put_girl(x, y, list[at].right);
        copy = doc;
        count = things_find(list);
        for (at = 0; at < count && list[at].kind != THING_GIRL; ) at++;
        doc_step_drop();
        if (why) { tell(WARN, why); return; }
    } else copy = doc;
    if (!stage_put(&copy, stage_now, err, sizeof err)) { tell(WARN, err); return; }
    if (!watch) { run_x = list[at].x; run_y = list[at].y + 1; run_right = list[at].right; run_length = 0; run_whole = !from_here; run_there = true; run_cleared = false; }
    watch_length = watch ? run_length : 0;
    host_field_alone = stage_now;
    state_rewind_enable(false); state_rewind_enable(settings.rewind);              /* not back into the player's game */
    host_on_field_over = on_over;
    over = 0;
    trying = true; watching = watch;
    say("%s", "");
    open_ = false;
    host_reset();
}
bool editor_busy(void) { return kept; }
const char *editor_tag(void) {
    return !trying ? NULL : watching ? "Watching the run    Esc: back to the editor" : "Esc: back to the editor";
}
uint16_t editor_pad(uint16_t pad) {
    if (!trying || !run_pad) return pad;
    unsigned long f = snes.frame;
    if (watching) return f < (unsigned long)watch_length ? run_pad[f] : 0;
    pad &= ~(BTN_START | BTN_SELECT);
    if (f < RUN_MOST) {
        while ((unsigned long)run_length < f) { run_pad[run_length] = 0; run_way[run_length++].x = -1; }
        run_pad[f] = pad;
        run_way[f].x = -1;
        run_length = f + 1;                           /* also after going back in time: what came later has not happened */
    }
    return pad;
}

static unsigned kept_sum;
static unsigned memory_sum(void) {                    /* what the game can see */
    unsigned h = 2166136261u;
    for (size_t i = 0; i < sizeof wram; i++) h = (h ^ wram[i]) * 16777619u;
    for (size_t i = 0; i < sizeof sram; i++) h = (h ^ sram[i]) * 16777619u;
    for (size_t i = 0; i < sizeof snes.vram / sizeof *snes.vram; i++) h = (h ^ snes.vram[i]) * 16777619u;
    return h;
}
static void game_keep(void) {
    char err[300];
    if (kept) return;
    kept_game = state_pack(&kept_size, err, sizeof err);
    memcpy(kept_sram, sram, sizeof sram);
    kept_sum = memory_sum();
    kept = true;
}
static void game_back(void) {                         /* the player's own, where it was */
    char err[600] = "";
    if (!kept) return;
    stage_undo_put();
    host_field_alone = -1;
    host_on_field_over = NULL;
    trying = watching = false;
    state_rewind_enable(false); state_rewind_enable(settings.rewind);
    memcpy(sram, kept_sram, sizeof sram);
    kept = false;
    if (!kept_game || !state_unpack(kept_game, kept_size, err, sizeof err)) { host_reset(); if (*err) say("%s", err); }
    else {
        window_state_loaded();
        if (getenv("UMI_LOG")) {                      /* for the tests: nothing of it may have changed */
            printf("editor: the game is back, %s\n", memory_sum() == kept_sum ? "the same" : "DIFFERENT");
        }
    }
    memcpy(sram, kept_sram, sizeof sram);
    free(kept_game);
    kept_game = NULL;
}

/* ================================================ the canvas ================================================ */

static float sx(float px) { return cx + (px - look_x) * zoom; }
static float sy(float py) { return cy + (py - look_y) * zoom; }
static int cell_x(void) { return (int)floorf(((float)mouse_x - cx) / zoom / CELL + look_x / CELL); }
static int cell_y(void) { return (int)floorf(((float)mouse_y - cy) / zoom / CELL + look_y / CELL); }
static bool on_canvas(void) { return over_(cx, cy, cw, ch) && !sheet_blocks; }
static float fit_zoom(void) { return fminf(cw, ch) / (SIDE + 16); }
static void view_keep(void) {
    float least = fit_zoom() * 0.6f;
    zoom = zoom < least ? least : zoom > 12 * ui_unit ? 12 * ui_unit : zoom;
    float room_x = cw / zoom, room_y = ch / zoom, edge = 48;
    look_x = room_x > SIDE + 2 * edge ? (SIDE - room_x) / 2 : look_x < -edge ? -edge : look_x > SIDE + edge - room_x ? SIDE + edge - room_x : look_x;
    look_y = room_y > SIDE + 2 * edge ? (SIDE - room_y) / 2 : look_y < -edge ? -edge : look_y > SIDE + edge - room_y ? SIDE + edge - room_y : look_y;
}
static void view_fit(void) { zoom = fit_zoom(); look_x = (SIDE - cw / zoom) / 2; look_y = (SIDE - ch / zoom) / 2; fitted = true; }
static void view_zoom(float by) {
    float px = ((float)mouse_x - cx) / zoom + look_x, py = ((float)mouse_y - cy) / zoom + look_y;
    zoom *= by;
    float least = fit_zoom() * 0.6f;
    zoom = zoom < least ? least : zoom > 12 * ui_unit ? 12 * ui_unit : zoom;
    look_x = px - ((float)mouse_x - cx) / zoom; look_y = py - ((float)mouse_y - cy) / zoom;
}

static const struct { int class; const char *name, *about; } creatures[] = {
    { 4, "Goldfish on legs", "Walks to and fro and turns at edges." }, { 13, "Blue fish on legs", "Walks to and fro and turns at edges." },
    { 5, "Eel on legs", "Stops and spits eggs when it faces her." }, { 15, "Trout", "Walks on its head and shoots three eggs backwards." },
    { 16, "Shark", "Walks, stops and throws a thin fish." }, { 7, "Snail", "Crawls all the way round blocks." }, { 33, "Dark snail", "Crawls all the way round blocks." },
    { 8, "Bucket of flying fish", "Throws three flying fish every few seconds." }, { 9, "Bucket of frogs", "Throws frogs when she is near." },
    { 17, "Thin fish", "Hides under a ceiling and drops when she passes below." }, { 18, "Flat fish", "Lies there; flops about when she comes near." },
    { 19, "Octopus", "Squirts ink, then walks a little." }, { 20, "Octopus on a wall", "The same, up and down a wall." }, { 28, "Sea anemone", "Aims and shoots fireballs." },
    { 3, "Bamboo blind", "Hangs from a ceiling; the creature of the kind before it slides down behind it." }, { 51, "Seahorse", "Bobs up and down. Something to swing from." },
    { 47, "Extra life", "Catch it for another life." }, { 22, "Minnow", "Swims about, harmless." }, { 23, "Red butterfly", "Flies about, harmless." }, { 24, "Blue butterfly", "Flies about, harmless." },
};
enum { CREATURES = sizeof creatures / sizeof *creatures };
/* the same part exists with several looks: the first that this theme's own stages use, else the first of all */
static const struct { const char *name, *about; u8 class[7]; bool ground; } movers[] = {
    { "Belt to the right", "Paint it over blocks: it carries her to the right.", { 4 }, true }, { "Belt to the left", "Paint it over blocks: it carries her to the left.", { 5 }, true },
    { "Fast belt", "To the right at double speed.", { 6 }, true }, { "Spikes", "Paint them over blocks: deadly to stand on.", { 41 }, true },
    { "Ice", "Slippery, and the hook does not hold.", { 42 }, true }, { "Plain ground", "Paint over belts, spikes and ice to take them away.", { 0 }, true },
    { "Lifts going up", "Drag a column: platforms four cells wide rise in it without end.", { 8, 54, 58, 48, 44, 38 }, false },
    { "Lifts going down", "Drag a column: platforms four cells wide sink in it without end.", { 9, 55, 59, 49, 45, 39 }, false },
    { "Counterweight lift", "Drag a column: it rises by itself and sinks when she stands on it.", { 32, 33, 52, 53, 56 }, false },
    { "Hanging block", "Drag a column: a block that sinks by itself and can be pulled up.", { 11 }, false },
    { "Pillar from the floor", "Drag a column: it comes out of the floor and goes back.", { 15 }, false }, { "Pillar from the ceiling", "Drag a column: it comes down and goes back.", { 14 }, false },
    { "Shutter", "Two cells high; it opens when she waits beside it.", { 12 }, false }, { "Hanging bridge", "Drag a row between two banks.", { 24 }, false }, { "Weak bridge", "Drag a row: it tears when she lands hard.", { 25 }, false },
    { "Deadly lifts going up", "Like the lifts, but touching them costs a life.", { 46, 50 }, false }, { "Deadly lifts going down", "Like the lifts, but touching them costs a life.", { 47, 51 }, false },
};
enum { MOVERS = sizeof movers / sizeof *movers };
static int mover_class(int item) {
    const ArtBook *b = art_book(doc.header.theme);
    for (int i = 0; i < 7 && movers[item].class[i]; i++) if (b->mover_used[movers[item].class[i]]) return movers[item].class[i];
    return movers[item].class[0];
}
static const char *thing_name(const Thing *t) {
    static char text[80];
    if (t->kind == THING_GIRL) return "Umihara starts here";
    if (t->kind == THING_LADDER) return "Ladder";
    if (t->kind == THING_DOOR) {
        int to = doc.header.door[t->slot];
        snprintf(text, sizeof text, "Door %d, leads to %s", t->slot + 1, to == FIELD_NONE ? "the ending" : stage_title(to));
        return text;
    }
    if (t->kind == THING_CREATURE) { for (int i = 0; i < CREATURES; i++) if (creatures[i].class == t->class) return creatures[i].name; return stage_class_name(false, t->class); }
    for (int i = 0; i < MOVERS; i++) for (int k = 0; k < 7 && movers[i].class[k]; k++) if (movers[i].class[k] == t->class) return movers[i].name;
    return t->class == 40 ? "Door that opens when the boss is beaten" : t->class == 16 || t->class == 17 ? "Wave of blocks" : "Moving part";
}

static void draw_thing(const Thing *t, bool hot, bool chosen) {
    StagePicture size = { 0 };
    float x = sx(t->x * CELL), y = sy(t->y * CELL), w = t->w * CELL * zoom, h = t->h * CELL * zoom;
    SDL_Texture *p = NULL;
    if (t->kind == THING_GIRL && (p = girl_shown(&size))) {
        x = sx(t->x * CELL - size.w / 2); w = size.w * zoom; h = size.h * zoom; y = sy((t->y + 3) * CELL) - h;
        show(p, x, y, w, h, t->right, 255);
    }
    if (t->kind == THING_CREATURE) {
        p = object_shown(false, t->class, &size);
        if (p) {
            float middle = t->x * CELL;
            w = size.w * zoom; h = size.h * zoom;
            x = sx(middle - (t->right ? size.w - size.x : size.x)); y = creature_stands(t->class) ? sy((t->y + 2) * CELL) - h : sy(t->y * CELL + 4 - size.y);
            if (size.w < 12) ui_round(sx(middle - 6), y + h / 2 - 6 * zoom, 12 * zoom, 12 * zoom, 6 * zoom, 0x50FFFFFF);          /* or nobody would find it */
            show(p, x, y, w, h, t->right, 255);
        } else { x = sx(t->x * CELL - 8); w = h = 16 * zoom; ui_round(x, y, w, h, 4 * zoom, 0xC0FF8A5C); }
    }
    if (t->kind == THING_MOVER) {
        bool across = mover_across(t->class);
        if (!across) w = (t->class == 12 ? 1 : 4) * CELL * zoom;
        ui_fill(x, y, w, h, 0x4078B4FF);
        frame_of(x, y, w, h, fmaxf(1, zoom / 2), 0xA078B4FF);
        p = object_shown(true, t->class, &size);
        if (p && !across) {
            float at = t->second >= 0 ? sy(t->second * CELL) : t->class == 14 || t->class == 11 ? y : y + h - size.h * zoom;
            show(p, x, at, size.w * zoom, size.h * zoom, false, 230);
        } else if (p) for (int i = 0; i * size.w < t->w * CELL; i++) show(p, x + i * size.w * zoom, y, size.w * zoom, size.h * zoom, false, 230);
        if (t->second >= 0 && !p) ui_fill(sx((t->x + (t->right ? 1 : -1)) * CELL), sy(t->second * CELL), CELL * zoom, CELL * zoom, 0x9078B4FF);
    }
    if (hot || chosen) frame_of(x - 2, y - 2, w + 4, h + 4, fmaxf(2, U(1.5f)), chosen ? ACCENT : 0xC0FFFFFF);
}
static void draw_surfaces(void) {
    for (int i = 0; i < STAGE_CELLS; i++) {
        int t = doc.terrain[i], class = t >= 8 && t & 7 ? doc.header.mover[(t & 7) - 1] : 0, kind = surface_kind(class);
        if (!kind) continue;
        float x = sx(i % MAP_W * CELL), y = sy(i / MAP_W * CELL), s = CELL * zoom;
        if (x + s < cx || y + s < cy || x > cx + cw || y > cy + ch) continue;
        ui_fill(x, y, s, s, kind == ON_SPIKES ? 0x70E04848 : kind == ON_ICE ? 0x6070D8FF : 0x50FFD166);
        if (kind == ON_BELT && s > 9) ui_text(x, y - s * 0.12f, s * 0.8f, s, UI_CENTRE, 0xE0FFFFFF, class == 5 ? "◀" : "▶");
    }
}
static void draw_way(void) {                          /* where she went the last time */
    if (!run_there || !run_way) return;
    float t = fmaxf(2, zoom * 0.8f);
    int last = -1;
    for (int i = 0; i < run_length; i++) {
        if (run_way[i].x < 0) continue;
        if (last < 0 || abs(run_way[i].x - run_way[last].x) + abs(run_way[i].y - run_way[last].y) >= 3) { ui_fill(sx(run_way[i].x) - t / 2, sy(run_way[i].y) - t / 2, t, t, 0xB0FFE27A); last = i; }
    }
    if (last >= 0) ui_text(sx(run_way[last].x) - U(20), sy(run_way[last].y) - U(12), U(18), U(40), UI_CENTRE, run_cleared ? GOOD : ACCENT, run_cleared ? "✓" : "×");
}

static bool drag_apply(int x, int y) {                /* the change from where the drag began to here; false: nothing to be seen */
    int x0 = from_x < x ? from_x : x, x1 = from_x < x ? x : from_x, y0 = from_y < y ? from_y : y, y1 = from_y < y ? y : from_y;
    switch (tool) {
    case TOOL_BLOCK:
        if (shape == SHAPE_BOX || art_book(doc.header.theme)->material[tool_item].wall) paint_blocks(from_x, from_y, x, y, tool_item, drag_panel);
        else paint_slope(from_x, from_y, x, y, tool_item, drag_panel, shape == SHAPE_CEILING);
        return true;
    case TOOL_ERASE: piece_erase(from_x, from_y, x, y); return true;
    case TOOL_SURFACE: return tell_problem(paint_surface(from_x, from_y, x, y, movers[tool_item].class[0]));
    case TOOL_LADDER: return tell_problem(put_ladder(from_x, y0, y1 - y0 + 1));
    case TOOL_MOVER: {
        int class = mover_class(tool_item);
        bool across = mover_across(class);
        return tell_problem(put_mover(class, across ? x0 : from_x, across ? from_y : y0, across ? x1 - x0 + 1 : y1 - y0 + 1, -1));
    }
    default: return false;
    }
}
static bool carry_apply(int x, int y) {
    const Stamp *s = tool == TOOL_STAMP ? &art_book(doc.header.theme)->stamp[tool_item] : NULL;
    if (s) { paint_stamp(x - s->w / 2, y - s->h / 2, s); return true; }
    if (tool == TOOL_CREATURE) return tell_problem(put_creature(tool_item, x, y, x < MAP_W / 2));
    if (tool == TOOL_DOOR) return tell_problem(put_door(-1, x, y));
    if (tool == TOOL_PASTE) return tell_problem(piece_put(&clip_piece, x - clip_piece.w / 2, y - clip_piece.h / 2));
    return false;
}
static bool carries(void) { return tool == TOOL_STAMP || tool == TOOL_CREATURE || tool == TOOL_DOOR || tool == TOOL_PASTE; }
static void reselect(ThingKind kind, int x, int y) {
    static Thing list[THINGS];
    int n = things_find(list), best = -1, far = 9999;
    for (int i = 0; i < n; i++) if (list[i].kind == kind && abs(list[i].x - x) + abs(list[i].y - y) < far) { far = abs(list[i].x - x) + abs(list[i].y - y); best = i; }
    selected = best >= 0;
    if (selected) grabbed = list[best];
}

static void canvas_begin_drag(Drag kind, int x, int y) { drag = kind; from_x = last_x = x; from_y = last_y = y; drag_changed = false; }
static void canvas_mouse(void) {
    static Thing list[THINGS], original;
    static int grip_x, grip_y;
    static float pan_x, pan_y, was_x, was_y;
    int x = cell_x(), y = cell_y(), count = things_find(list), at = on_canvas() ? thing_at(list, count, x, y) : -1;
    float water = sy(doc.header.water_level), near_water = fabsf((float)mouse_y - water);

    if (drag == DRAG_NONE && on_canvas()) {
        if (mouse_wheel) { view_zoom(powf(1.2f, mouse_wheel)); mouse_wheel = 0; }
        if (middle_pressed || (left_pressed && space_down)) { drag = DRAG_PAN; pan_x = look_x; pan_y = look_y; was_x = mouse_x; was_y = mouse_y; left_pressed = false; return; }
        if (right_pressed) {
            if (carries() || tool == TOOL_TRY) { if (drag_changed) doc_step_drop(); drag_changed = false; tool = TOOL_SELECT; return; }
            if (at >= 0 && list[at].kind != THING_GIRL) { doc_step(); thing_remove(&list[at]); selected = false; tell(SOFT, "Removed. Ctrl+Z brings it back"); return; }
            canvas_begin_drag(DRAG_ERASE, x, y);
            doc_step();
            last_x = x - 1000;
        } else if (left_pressed) {
            left_pressed = false;
            if (tool == TOOL_SELECT) {
                marked = marked && x >= mark_x0 && x <= mark_x1 && y >= mark_y0 && y <= mark_y1;
                if (marked) {
                    canvas_begin_drag(DRAG_PIECE, x, y);
                    piece_take(&moving, mark_x0, mark_y0, mark_x1, mark_y1);
                } else if (at >= 0) {
                    grabbed = original = list[at];
                    selected = true;
                    grip_x = x - grabbed.x; grip_y = y - grabbed.y;
                    bool sizes = grabbed.kind == THING_LADDER || grabbed.kind == THING_MOVER, across = grabbed.kind == THING_MOVER && mover_across(grabbed.class);
                    int along = across ? grip_x : grip_y, whole = across ? grabbed.w : grabbed.h;
                    canvas_begin_drag(sizes && whole > 2 && (along <= 0 || along >= whole - 1) && grabbed.class != 12 ? DRAG_SIZE : DRAG_THING, x, y);
                    grip_x = drag == DRAG_SIZE ? along > 0 : grip_x;               /* which end */
                } else if (near_water < U(5) && doc.header.water_level < SIDE) { selected = false; canvas_begin_drag(DRAG_WATER, x, y); }
                else { selected = false; canvas_begin_drag(DRAG_MARK, x, y); }
            } else if (tool == TOOL_TRY) { tool = TOOL_SELECT; try_stage(x, y, true, false); return; }
            else if (carries()) { drag = DRAG_CARRY; }
            else {
                canvas_begin_drag(DRAG_AREA, x, y);
                if (tool == TOOL_BLOCK) drag_panel = panel_for(x, y, tool_item);
                doc_step();
                last_x = x - 1000;
            }
        } else if (tool == TOOL_SELECT && at < 0 && near_water < U(5) && doc.header.water_level < SIDE) hint = "The water: drag it up or down";
        else if (at >= 0 && tool == TOOL_SELECT) hint = thing_name(&list[at]);
    }
    /* what is carried is shown where it would go, as a change that is not one yet */
    if (carries() && (drag == DRAG_NONE || drag == DRAG_CARRY)) {
        static int shown_x, shown_y;
        bool here = on_canvas();
        if (drag_changed && (!here || shown_x != x || shown_y != y)) { doc_step_drop(); drag_changed = false; }
        if (here && !drag_changed) { doc_step(); drag_changed = carry_apply(x, y); if (!drag_changed) doc_step_drop(); shown_x = x; shown_y = y; }
        if (drag == DRAG_CARRY && left_released) {
            bool placed = drag_changed && here;
            drag = DRAG_NONE;
            if (placed) {
                drag_changed = false;                 /* now it is one */
                if (tool == TOOL_CREATURE || tool == TOOL_DOOR) reselect(tool == TOOL_DOOR ? THING_DOOR : THING_CREATURE, x, y);
                if (from_x == -1000 || tool == TOOL_PASTE || tool == TOOL_DOOR) tool = TOOL_SELECT;                 /* dragged from the list: once */
                from_x = 0;
            } else if (from_x == -1000) from_x = 0;   /* let go over the list: the next click in the stage puts it down */
        }
        return;
    }
    if (drag == DRAG_CARRY && tool == TOOL_TRY && left_released) {
        drag = DRAG_NONE;
        if (on_canvas()) { tool = TOOL_SELECT; try_stage(x, y, true, false); }
        return;
    }
    switch (drag) {
    case DRAG_PAN:
        look_x = pan_x - ((float)mouse_x - was_x) / zoom; look_y = pan_y - ((float)mouse_y - was_y) / zoom;
        if (middle_released || left_released) drag = DRAG_NONE;
        break;
    case DRAG_AREA: case DRAG_ERASE:
        if (x != last_x || y != last_y) {
            Tool was = tool;
            if (drag_changed) doc_step_back();
            if (drag == DRAG_ERASE) tool = TOOL_ERASE;
            drag_changed = drag_apply(x, y);
            tool = was;
            last_x = x; last_y = y;
        }
        if (drag == DRAG_AREA ? left_released : right_released) { if (!drag_changed) doc_step_drop(); drag = DRAG_NONE; drag_changed = false; }
        break;
    case DRAG_THING: case DRAG_SIZE:
        if (x != last_x || y != last_y) {
            if (drag_changed) doc_step_back(); else doc_step();
            const char *why;
            bool across = original.kind == THING_MOVER && mover_across(original.class);
            if (drag == DRAG_THING) why = thing_move(&original, x - grip_x, y - grip_y);
            else {
                int a = across ? original.x : original.y, b = a + (across ? original.w : original.h) - 1, to = across ? x : y;
                if (grip_x) b = to; else a = to;
                if (b < a) { int t = a; a = b; b = t; }
                thing_remove(&original);
                why = original.kind == THING_LADDER ? put_ladder(original.x, a, b - a + 1) : put_mover(original.class, across ? a : original.x, across ? original.y : a, b - a + 1, original.second);
                if (why) doc_step_back();
            }
            tell_problem(why);
            if (!why) *status = 0;
            drag_changed = true;
            last_x = x; last_y = y;
        }
        if (left_released) {
            if (drag_changed && last_x == from_x && last_y == from_y) doc_step_drop();
            else if (drag_changed) reselect(original.kind, drag == DRAG_THING ? x - grip_x : original.x, drag == DRAG_THING ? y - grip_y : original.y);
            drag = DRAG_NONE; drag_changed = false;
        }
        break;
    case DRAG_MARK:
        mark_x0 = from_x < x ? from_x : x; mark_x1 = from_x < x ? x : from_x; mark_y0 = from_y < y ? from_y : y; mark_y1 = from_y < y ? y : from_y;
        mark_x0 = mark_x0 < 0 ? 0 : mark_x0; mark_y0 = mark_y0 < 0 ? 0 : mark_y0; mark_x1 = mark_x1 > 63 ? 63 : mark_x1; mark_y1 = mark_y1 > 63 ? 63 : mark_y1;
        marked = (x != from_x || y != from_y) && mark_x1 >= mark_x0 && mark_y1 >= mark_y0;
        if (left_released) drag = DRAG_NONE;
        break;
    case DRAG_PIECE:
        if (x != last_x || y != last_y) {
            if (drag_changed) doc_step_back(); else doc_step();
            piece_erase(mark_x0, mark_y0, mark_x1, mark_y1);
            if (!tell_problem(piece_put(&moving, mark_x0 + x - from_x, mark_y0 + y - from_y))) doc_step_back();
            drag_changed = true;
            last_x = x; last_y = y;
        }
        if (left_released) {
            if (drag_changed && x == from_x && y == from_y) doc_step_drop();
            else if (drag_changed) { mark_x0 += x - from_x; mark_x1 += x - from_x; mark_y0 += y - from_y; mark_y1 += y - from_y; }
            drag = DRAG_NONE; drag_changed = false;
        }
        break;
    case DRAG_WATER: {
        int level = (int)(((float)mouse_y - cy) / zoom + look_y);
        level = (level < 16 ? 16 : level > 504 ? 504 : level) & ~3;
        if (level != doc.header.water_level) { if (!drag_changed) doc_step(); doc.header.water_level = level; doc_changes++; drag_changed = true; }
        if (left_released) { drag = DRAG_NONE; drag_changed = false; }
        break;
    }
    default: break;
    }
}
static void canvas_draw(void) {
    static Thing list[THINGS];
    SDL_Rect clip = { lroundf(cx), lroundf(cy), lroundf(cw), lroundf(ch) };
    int count = things_find(list), x = cell_x(), y = cell_y(), hot = on_canvas() && tool == TOOL_SELECT && drag == DRAG_NONE ? thing_at(list, count, x, y) : -1;
    ui_fill(cx, cy, cw, ch, WELL);
    SDL_RenderSetClipRect(renderer, &clip);
    show(canvas_picture, sx(0), sy(0), SIDE * zoom, SIDE * zoom, false, 255);
    draw_surfaces();
    if (zoom * CELL >= 14 && drag != DRAG_NONE) for (int i = 0; i <= MAP_W; i++) { ui_fill(sx(i * CELL), sy(0), 1, SIDE * zoom, 0x18FFFFFF); ui_fill(sx(0), sy(i * CELL), SIDE * zoom, 1, 0x18FFFFFF); }
    if (doc.header.water_level < SIDE) {
        ui_fill(sx(0), sy(doc.header.water_level), SIDE * zoom, (SIDE - doc.header.water_level) * zoom, 0x503070D0);
        ui_fill(sx(0), sy(doc.header.water_level) - 1, SIDE * zoom, fmaxf(2, U(1)), 0xC080C0FF);
    }
    draw_way();
    for (int i = 0; i < count; i++) {
        bool chosen = selected && drag == DRAG_NONE && list[i].kind == grabbed.kind && list[i].x == grabbed.x && list[i].y == grabbed.y;
        if ((list[i].kind == THING_DOOR || list[i].kind == THING_LADDER) && !chosen && i != hot) continue;       /* they are in the picture */
        draw_thing(&list[i], i == hot, chosen);
    }
    if (marked) {
        int dx = drag == DRAG_PIECE ? x - from_x : 0, dy = drag == DRAG_PIECE ? y - from_y : 0;
        float w = (mark_x1 - mark_x0 + 1) * CELL * zoom, h = (mark_y1 - mark_y0 + 1) * CELL * zoom;
        ui_fill(sx((mark_x0 + dx) * CELL), sy((mark_y0 + dy) * CELL), w, h, 0x30FFFFFF);
        frame_of(sx((mark_x0 + dx) * CELL), sy((mark_y0 + dy) * CELL), w, h, fmaxf(1, U(1.2f)), 0xE0FFFFFF);
    }
    if (on_canvas() && drag == DRAG_NONE && (tool == TOOL_BLOCK || tool == TOOL_ERASE || tool == TOOL_SURFACE || tool == TOOL_LADDER || tool == TOOL_MOVER))
        frame_of(sx(x * CELL), sy(y * CELL), CELL * zoom * (tool == TOOL_LADDER ? 2 : tool == TOOL_MOVER && !mover_across(mover_class(tool_item)) ? 4 : 1), CELL * zoom, fmaxf(1, U(1.2f)), 0xE0FFFFFF);
    SDL_RenderSetClipRect(renderer, NULL);
    if (tool == TOOL_TRY) {
        StagePicture size;
        SDL_Texture *p = girl_shown(&size);
        float s = on_canvas() ? zoom : U(1.4f);
        if (p) show(p, mouse_x - size.w * s / 2, mouse_y - size.h * s / 2, size.w * s, size.h * s, true, 220);
        hint = "Let her go where she shall start";
    }
}

/* ================================================ the panel on the left ================================================ */

static void pick(Tool t, int item, bool carried) {
    tool = t; tool_item = item; selected = marked = false; *status = 0;
    if (carried) { drag = DRAG_CARRY; from_x = -1000; drag_changed = false; }
}
static void panel_blocks(float x, float *y, float w) {
    const ArtBook *b = art_book(doc.header.theme);
    static const char *const names[] = { "Box", "Slope", "Ceiling" };
    static const char *const abouts[] = { "Drag a rectangle. Begin inside a block of the same kind to make that one larger.", "Drag from one end of the slope to the other.", "A slope under a ceiling: drag from one end to the other." };
    for (int i = 0; i < 3; i++) if (button(x + i * (w + U(4)) / 3, *y, (w - U(8)) / 3, names[i], shape == (Shape)i, true, abouts[i])) { shape = i; if (tool != TOOL_BLOCK) pick(TOOL_BLOCK, 0, false); }
    *y += U(34);
    for (int walls = 0; walls < 2; walls++) {
        int n = 0;
        float side = (w - U(8)) / 3, h = side * 0.74f;
        ui_text(x, *y, U(12), w, UI_LEFT, ACCENT, walls ? "WALLS BEHIND HER" : "BLOCKS");
        *y += U(19);
        for (int m = 0; m < b->materials; m++) {
            if (b->material[m].wall != walls) continue;
            char name[30];
            bool slopes = b->material[m].shapes >> 16 & 0xFF;
            float bx = x + n % 3 * (side + U(4)), by = *y + n / 3 * (h + U(4));
            snprintf(name, sizeof name, "block %d", m);
            if (!hidden(by, h)) {
                if (tile_button(bx, by, side, h, tool == TOOL_BLOCK && tool_item == m, name, walls ? "Only scenery: she walks in front of it." : slopes ? "Has pictures for slopes too." : "No pictures for slopes: a slope of it will look like steps."))
                    pick(TOOL_BLOCK, m, false);
                show_in(material_shown(m), 48, 32, bx + U(4), by + U(4), side - U(8), h - U(8), 4, 255);
            }
            n++;
        }
        *y += (n + 2) / 3 * (h + U(4)) + U(8);
    }
}
static void panel_scenery(float x, float *y, float w) {
    const ArtBook *b = art_book(doc.header.theme);
    float side = (w - U(4)) / 2, h = side * 0.72f;
    for (int i = 0; i < b->stamps; i++) {
        char name[30];
        bool ground = false;
        float bx = x + i % 2 * (side + U(4)), by = *y + i / 2 * (h + U(4));
        if (hidden(by, h)) continue;
        for (int k = 0; k < b->stamp[i].w * b->stamp[i].h; k++) ground |= b->stamp[i].shape[k] > 0;
        snprintf(name, sizeof name, "piece %d", i);
        if (tile_button(bx, by, side, h, tool == TOOL_STAMP && tool_item == i, name, ground ? "Drag it into the stage. She can stand on it." : "Drag it into the stage. Only scenery.")) pick(TOOL_STAMP, i, true);
        show_in(stamp_shown(i), b->stamp[i].w * 8, b->stamp[i].h * 8, bx + U(4), by + U(4), side - U(8), h - U(8), 2.5f * ui_unit, 255);
    }
    *y += (b->stamps + 1) / 2 * (h + U(4));
}
static void named_tile(float x, float y, float w, float h, SDL_Texture *t, StagePicture size, const char *name) {
    if (t) show_in(t, size.w, size.h, x + U(4), y + U(4), w - U(8), h - U(24), (size.w < 12 && size.h < 12 ? 4 : 1.5f) * ui_unit, 255);
    ui_text(x + U(3), y + h - U(18), U(11), w - U(6), UI_CENTRE, INK, name);
}
static void panel_things(float x, float *y, float w) {
    float side = (w - U(4)) / 2, h = U(66);
    StagePicture size = { 0 };
    ui_text(x, *y, U(12), w, UI_LEFT, ACCENT, "DRAG INTO THE STAGE");
    *y += U(19);
    if (tile_button(x, *y, side, h, tool == TOOL_DOOR, "Door", "Four are the most. Where they lead: tab Stage.")) pick(TOOL_DOOR, 0, true);
    show_in(door_shown(), 32, 32, x + U(4), *y + U(4), side - U(8), h - U(24), 2 * ui_unit, 255);
    ui_text(x + U(3), *y + h - U(18), U(11), side - U(6), UI_CENTRE, INK, "Door");
    if (tile_button(x + side + U(4), *y, side, h, tool == TOOL_LADDER, "Ladder", "Then drag it up or down in the stage.")) pick(TOOL_LADDER, 0, false);
    for (int i = 0; i < 4; i++) ui_fill(x + side + U(4) + side / 2 - U(9), *y + U(12) + i * U(8), U(18), U(2), SOFT);
    ui_fill(x + side + U(4) + side / 2 - U(11), *y + U(6), U(2), U(38), SOFT); ui_fill(x + side + U(4) + side / 2 + U(9), *y + U(6), U(2), U(38), SOFT);
    ui_text(x + side + U(7), *y + h - U(18), U(11), side - U(6), UI_CENTRE, INK, "Ladder");
    *y += h + U(8);
    ui_text(x, *y, U(12), w, UI_LEFT, ACCENT, "CREATURES");
    *y += U(19);
    for (int i = 0; i < CREATURES; i++) {
        float bx = x + i % 2 * (side + U(4)), by = *y + i / 2 * (h + U(4));
        if (hidden(by, h)) continue;
        if (tile_button(bx, by, side, h, tool == TOOL_CREATURE && tool_item == creatures[i].class, creatures[i].name, creatures[i].about)) pick(TOOL_CREATURE, creatures[i].class, true);
        SDL_Texture *t = object_shown(false, creatures[i].class, &size);
        named_tile(bx, by, side, h, t, size, creatures[i].name);
    }
    *y += (CREATURES + 1) / 2 * (h + U(4));
}
static void panel_movers(float x, float *y, float w) {
    float side = (w - U(4)) / 2, h = U(66);
    for (int ground = 1; ground >= 0; ground--) {
        int n = 0;
        ui_text(x, *y, U(12), w, UI_LEFT, ACCENT, ground ? "PAINT OVER BLOCKS" : "DRAG A COLUMN OR A ROW");
        *y += U(19);
        for (int i = 0; i < MOVERS; i++) {
            if (movers[i].ground != ground) continue;
            StagePicture size = { 0 };
            float bx = x + n % 2 * (side + U(4)), by = *y + n / 2 * (h + U(4));
            n++;
            if (hidden(by, h)) continue;
            if (tile_button(bx, by, side, h, (tool == TOOL_MOVER || tool == TOOL_SURFACE) && tool_item == i, movers[i].name, movers[i].about)) pick(ground ? TOOL_SURFACE : TOOL_MOVER, i, false);
            SDL_Texture *t = ground ? NULL : object_shown(true, mover_class(i), &size);
            if (ground) {
                static const Colour c[] = { 0xFFFFD166, 0xFFFFD166, 0xFFFFD166, 0xFFE04848, 0xFF70D8FF, 0xFF8799AA };
                static const char *const sign[] = { "▶", "◀", "▶▶", "▲▲▲", "", "" };
                ui_round(bx + U(14), by + U(24), side - U(28), U(16), U(3), c[i]);
                ui_text(bx, by + (i == 3 ? U(8) : U(22)), U(12), side, UI_CENTRE, i == 3 ? 0xFFE04848 : 0xFF1A1208, sign[i]);
            }
            named_tile(bx, by, side, h, t, size, movers[i].name);
        }
        *y += (n + 1) / 2 * (h + U(4)) + U(6);
    }
}
static int next_stage(int id, int by) {               /* FIELD_NONE, the ending, is among them */
    for (int i = 0; i < 70; i++) {
        id = id == FIELD_NONE ? by > 0 ? 0 : 63 : id + by;
        if (id < 0 || id > 63) return FIELD_NONE;
        if (id == stage_now || stage_there(id)) return id;
    }
    return FIELD_NONE;
}
static void header_change(void) { static uint32_t last; if (SDL_GetTicks() - last > 700) doc_step(); last = SDL_GetTicks(); }
static void panel_stage(float x, float *y, float w) {
    static const struct { u8 weight, limit; } often[] = { { 0, 0 }, { 80, 80 }, { 80, 120 }, { 60, 180 } };
    static const char *const often_name[] = { "Never", "Rarely", "Sometimes", "Often" };
    FieldHeader *h = &doc.header;
    char text[80];
    int by;
    ui_text(x, *y, U(12), w, UI_LEFT, ACCENT, "THIS STAGE");
    *y += U(19);
    #define CHANGE(what) do { header_change(); what; doc_changes++; } while (0)
    snprintf(text, sizeof text, "%d", h->number);
    if ((by = step_row(x, y, w, "Number", text, "What the player sees as FIELD.")) != 0) CHANGE(h->number = (h->number + by + 100) % 100);
    snprintf(text, sizeof text, "%d", h->music);
    if ((by = step_row(x, y, w, "Music", text, "Song 1 to 10. Extras, Sound test plays them.")) != 0) CHANGE(h->music = (h->music + by + 9) % 10 + 1);
    int seconds = (h->time_limit >> 12) * 600 + (h->time_limit >> 8 & 15) * 60 + (h->time_limit >> 4 & 15) * 10 + (h->time_limit & 15);
    snprintf(text, sizeof text, "%d:%02d", seconds / 60, seconds % 60);
    if ((by = step_row(x, y, w, "Time", text, "For the whole stage.")) != 0) {
        seconds += 30 * by;
        seconds = seconds < 30 ? 30 : seconds > 5970 ? 5970 : seconds;
        CHANGE(h->time_limit = seconds / 600 << 12 | seconds / 60 % 10 << 8 | seconds % 60 / 10 << 4 | seconds % 10);
    }
    snprintf(text, sizeof text, h->water_level >= SIDE ? "None" : "%d", (SIDE - h->water_level) / 8);
    if ((by = step_row(x, y, w, "Water", text, "How deep it is, in cells. It can be dragged in the stage too.")) != 0) {
        int level = h->water_level - 8 * by;
        CHANGE(h->water_level = level < 16 ? 16 : level > SIDE ? SIDE : level);
    }
    if (step_row(x, y, w, "Waves", h->backdrop_routine == 0xE603 ? "Moving" : "Still", "Does the water rise and fall?")) CHANGE(h->backdrop_routine ^= 1);
    *y += U(6);
    ui_text(x, *y, U(12), w, UI_LEFT, ACCENT, "WHERE THE DOORS LEAD");
    *y += U(19);
    static Thing list[THINGS];
    int count = things_find(list);
    for (int d = 0; d < 4; d++) {
        bool there = d == 0;                          /* the clock can lead through door 1 even if there is none */
        for (int i = 0; i < count; i++) there |= list[i].kind == THING_DOOR && list[i].slot == d;
        if (!there) continue;
        char name[20];
        snprintf(name, sizeof name, "Door %d", d + 1);
        if ((by = step_row(x, y, w, name, h->door[d] == FIELD_NONE ? "The ending" : stage_title(h->door[d]), "New stages appear in this list once they are saved.")) != 0) CHANGE(h->door[d] = next_stage(h->door[d], by));
    }
    *y += U(6);
    ui_text(x, *y, U(12), w, UI_LEFT, ACCENT, "COME BY THEMSELVES");
    *y += U(19);
    int kinds = 0;
    for (int s = 0; s < 4; s++) {
        int class = h->enemy[s], now = 0;
        Thing t = { .kind = THING_CREATURE, .class = class };
        if (!class || (s && (h->enemy[s - 1] == 8 || h->enemy[s - 1] == 9 || h->enemy[s - 1] == 16 || h->enemy[s - 1] == 19 || h->enemy[s - 1] == 20 || h->enemy[s - 1] == 28))) continue;
        kinds++;
        if (h->spawn[s].limit) now = h->spawn[s].limit < 100 ? 1 : h->spawn[s].limit < 150 ? 2 : 3;
        if ((by = step_row(x, y, w, thing_name(&t), often_name[now], "More of them may appear near her while she plays.")) != 0) { now = (now + by + 4) % 4; CHANGE(h->spawn[s].weight = often[now].weight; h->spawn[s].limit = often[now].limit); }
    }
    if (!kinds) *y += ui_paragraph(x, *y, U(12), w, SOFT, "Put enemies into the stage first; then more of the same kind can appear by themselves.");
    *y += U(10);
    int spare = spare_id();
    if (button(x, *y, w, "Copy as a new stage", false, spare >= 0, "It becomes a stage of its own; the one you began with stays as it is. Let a door lead to it.")) {
        stage_now = spare;
        nowhere = true;
        snprintf(text, sizeof text, "This is a new stage now: %s. Save it to keep it.", stage_title(stage_now));
        tell(GOOD, text);
    }
    *y += U(32);
    if (button(x, *y, w, stage_spare(stage_now) ? "Delete this stage" : "Back to the original", false, stage_mine(stage_now), "Throws your version away.")) sheet = SHEET_ORIGINAL;
    *y += U(32);
}
static void left_panel(float w) {
    static const char *const names[TABS] = { "Blocks", "Scenery", "Things", "Moving", "Stage" };
    static void (*const draw[TABS])(float, float *, float) = { panel_blocks, panel_scenery, panel_things, panel_movers, panel_stage };
    static float height[TABS];
    float top = U(44), at = U(8);
    float whole = 0;
    for (int i = 0; i < TABS; i++) whole += ui_text_width(U(13), names[i]) + U(9);
    ui_fill(0, U(40), w, ui_h - U(40), PANEL);
    for (int i = 0; i < TABS; i++) {
        float bw = (w - U(16)) * (ui_text_width(U(13), names[i]) + U(9)) / whole;
        bool hot = over_(at, top, bw, U(24)) && !sheet_blocks;
        if (tab == (Tab)i) ui_round(at, top, bw, U(24), U(6), ROW);
        ui_text(at, top + U(3), U(13), bw, UI_CENTRE, tab == (Tab)i ? 0xFFFFFFFF : hot ? INK : SOFT, names[i]);
        if (pushed(at, top, bw, U(24), names[i])) { tab = i; if (tool != TOOL_SELECT) pick(TOOL_SELECT, 0, false); }
        at += bw;
    }
    float x = U(10), y0 = U(74), room = ui_h - y0 - U(26), inner = w - U(24), y = y0 - tab_scroll[tab], whole_cy = cy, whole_ch = ch;
    int now = tab;
    if (over_(0, y0, w, room) && !sheet_blocks && mouse_wheel) { tab_scroll[tab] -= mouse_wheel * U(60); mouse_wheel = 0; }
    float most = fmaxf(0, height[now] - room);
    tab_scroll[now] = tab_scroll[now] > most ? most : tab_scroll[now] < 0 ? 0 : tab_scroll[now];
    y = y0 - tab_scroll[now];
    SDL_RenderSetClipRect(renderer, &(SDL_Rect){ 0, lroundf(y0), lroundf(w), lroundf(room) });
    cy = y0; ch = room;                               /* what is visible, for the lists */
    bool above = mouse_y < y0 || mouse_y >= y0 + room, blocked = sheet_blocks;
    bool press = left_pressed;
    if (above) left_pressed = false;
    draw[now](x, &y, inner);
    if (above) left_pressed = press;
    sheet_blocks = blocked;
    cy = whole_cy; ch = whole_ch;
    height[now] = y + tab_scroll[now] - y0 + U(8);
    if (most > 0) ui_round(w - U(6), y0 + room * tab_scroll[now] / height[now], U(3), room * room / height[now], U(1.5f), 0xFF45617A);
    SDL_RenderSetClipRect(renderer, NULL);
}

/* ================================================ the bars ================================================ */

static void leave_or_ask(int then) {
    after_unsaved = then;
    if (changed()) sheet = SHEET_UNSAVED;
    else if (then == -1) closing = true;
    else if (then == -2) { sheet = SHEET_OPEN; sheet_scroll = 0; }
    else if (then >= 100) new_stage(then - 100);
    else stage_open(then);
}
static void do_undo(bool redo) { if (drag_changed) return; selected = marked = false; if (!(redo ? doc_redo() : doc_undo())) tell(SOFT, redo ? "Nothing to do again" : "Nothing to undo"); }
static void top_bar(void) {
    float x = U(8), y = U(6), gap = U(5);
    ui_fill(0, 0, ui_w, U(40), 0xFF0F1A26);
    #define PUT(width, text, on, can, about) (x += U(width) + gap, button(x - U(width) - gap, y, U(width), text, on, can, about))
    if (PUT(52, "Close", false, true, "Back to the game, which waits where you left it (Esc)")) leave_or_ask(-1);
    if (PUT(60, "Stages", false, true, "Open another stage, or begin a new one (Ctrl+O)")) leave_or_ask(-2);
    if (PUT(48, "Save", changed(), true, "Into the mod \"" MOD_NAME "\"; the game uses it at once (Ctrl+S)")) stage_save();
    x += gap;
    if (PUT(48, "Undo", false, doc_steps() > 0, "Ctrl+Z")) do_undo(false);
    if (PUT(48, "Redo", false, true, "Ctrl+Y")) do_undo(true);
    x += gap;
    if (PUT(54, "Select", tool == TOOL_SELECT, true, "Move things and pieces of the stage (V)")) pick(TOOL_SELECT, 0, false);
    if (PUT(50, "Erase", tool == TOOL_ERASE, true, "Drag over what shall go (E). The right mouse button does this at any time")) pick(TOOL_ERASE, 0, false);
    x += gap;
    if (PUT(52, "Play", false, true, "Play the stage from its beginning (F5)")) try_stage(0, 0, false, false);
    StagePicture size = { 0 };
    SDL_Texture *p = girl_shown(&size);
    if (over_(x, y, U(30), U(28)) && !sheet_blocks) hint = "Drag her into the stage to play from there";
    ui_round(x, y, U(30), U(28), U(6), tool == TOOL_TRY ? ACCENT : ROW);
    if (p) show_in(p, size.w, size.h, x, y + U(1), U(30), U(26), 2 * ui_unit, 255);
    if (pushed(x, y, U(30), U(28), "Umihara")) pick(TOOL_TRY, 0, true);
    x += U(30) + gap;
    if (PUT(54, "Watch", false, run_there && run_length > 0, "Watch her do your last run once more (F6)")) try_stage(0, 0, false, true);
    char title[90];
    snprintf(title, sizeof title, "%s%s", stage_title(stage_now), changed() ? " *" : "");
    if (ui_w - x > U(60)) ui_text(x, y + U(4), U(14), ui_w - x - U(10), UI_RIGHT, SOFT, title);
}
static void bottom_bar(float left) {
    float y = ui_h - U(24), x = left + U(8), w = ui_w - left - U(16);
    ui_fill(0, y, ui_w, U(24), 0xFF0F1A26);
    DocUsage u = doc_usage();
    char text[100];
    snprintf(text, sizeof text, "Tiles %d of 900    Colours %d of 6", u.tiles, u.palettes);
    float right = ui_text_width(U(12), text) + U(10);
    ui_text(x, y + U(3), U(12), w, UI_RIGHT, u.tiles > 900 || u.palettes > 6 ? WARN : SOFT, text);
    const char *line = hint;
    Colour c = SOFT;
    if (*status && (int32_t)(status_until - SDL_GetTicks()) > 0) { line = status; c = status_colour; }
    else if (!line && *problem) { line = problem; c = WARN; }
    else if (!line && selected && tool == TOOL_SELECT) {
        static char about[200];
        snprintf(about, sizeof about, "%s.  Drag to move%s%s", thing_name(&grabbed), grabbed.kind == THING_GIRL ? "" : ", Del removes", grabbed.kind == THING_GIRL || grabbed.kind == THING_CREATURE ? ", R turns" : grabbed.kind == THING_LADDER || grabbed.kind == THING_MOVER ? ", drag an end to resize" : "");
        line = about;
    } else if (!line && marked) line = "Drag to move it.  Ctrl+C copy, Ctrl+X cut, Ctrl+V paste, Del removes";
    if (!line) {
        static const char *const about[] = { "Wheel: zoom    Middle button or Space: move the view    Right button: erase    F: whole stage",
                                             "Wheel: zoom    Space: move the view    Right button: erase", "Wheel: zoom    Right button: erase" };
        for (int i = 0; i < 3 && (!line || ui_text_width(U(12), line) > w - right); i++) line = about[i];
    }
    ui_text(x, y + U(3), U(12), w - right, UI_LEFT, c, line);
}

/* ================================================ sheets ================================================ */

static SDL_Texture *thumb_of(int id) {
    static StageDoc s;
    static StageTheme t;
    static int theme_there = -1;
    static u32 small[128 * 128];
    char err[300];
    if (thumb[id] || thumb_tried[id]) return thumb[id];
    thumb_tried[id] = true;
    if (stage_mine(id) ? !stage_read(stage_path(id), &s, err, sizeof err) : !stage_from_game(id, &s)) return NULL;
    number_of[id] = s.header.number + 1;
    if (theme_there != s.header.theme) stage_theme(theme_there = s.header.theme, &t);
    draw_stage(pixels, &t, &s);
    canvas_of = 0;                                    /* it uses the same memory */
    for (int y = 0; y < 128; y++) for (int x = 0; x < 128; x++) {
        u32 r = 0, g = 0, b = 0;
        for (int k = 0; k < 16; k++) { u32 c = pixels[(y * 4 + k / 4) * SIDE + x * 4 + k % 4]; r += c >> 16 & 255; g += c >> 8 & 255; b += c & 255; }
        small[y * 128 + x] = 0xFF000000 | r / 16 << 16 | g / 16 << 8 | b / 16;
    }
    stage_free(&s);
    return thumb[id] = texture_of(small, 128, 128);
}
static void sheet_frame(float *x, float *y, float w, float h, const char *title) {
    ui_fill(0, 0, ui_w, ui_h, 0xA0060C12);
    *x = (ui_w - w) / 2; *y = (ui_h - h) / 2;
    ui_round(*x, *y, w, h, U(12), PANEL);
    ui_text(*x + U(18), *y + U(12), U(19), w - U(36), UI_LEFT, 0xFFFFFFFF, title);
}
static void sheet_stages(void) {
    static const char *const theme_name[STAGE_THEMES] = { "Garden", "Wood", "Meadow", "", "Concrete", "Stone", "Pastel" };
    float x, y, w = ui_w - U(40), h = ui_h - U(40), side = U(104);
    int columns = (w - U(36)) / (side + U(8)), n = 0, made = 0;
    static float height;
    sheet_frame(&x, &y, w, h, "Stages");
    if (button(x + w - U(76), y + U(12), U(60), "Cancel", false, true, NULL)) { sheet = SHEET_NONE; return; }
    if (columns < 1) columns = 1;
    if (mouse_wheel) { sheet_scroll -= mouse_wheel * U(80); mouse_wheel = 0; }
    float top = y + U(48), room = h - U(60), most = fmaxf(0, height - room);
    sheet_scroll = sheet_scroll > most ? most : sheet_scroll < 0 ? 0 : sheet_scroll;
    float at = top - sheet_scroll, left = x + U(18);
    if (mouse_y < top || mouse_y > top + room) left_pressed = false;
    SDL_RenderSetClipRect(renderer, &(SDL_Rect){ lroundf(x), lroundf(top), lroundf(w), lroundf(room) });
    ui_text(left, at, U(12), w, UI_LEFT, ACCENT, "BEGIN A NEW ONE");
    at += U(20);
    for (int t = 0; t < STAGE_THEMES; t++) {
        if (!*theme_name[t]) continue;
        char name[40];
        float bx = left + n % columns * (side + U(8)), by = at + n / columns * U(38);
        n++;
        snprintf(name, sizeof name, "+ %s", theme_name[t]);
        if (button(bx, by, side, name, false, true, NULL)) { sheet = SHEET_NONE; new_stage(t); SDL_RenderSetClipRect(renderer, NULL); return; }
    }
    at += (n + columns - 1) / columns * U(38) + U(6);
    for (int mine = 1; mine >= 0; mine--) {
        bool any = false;
        for (int id = 0; id < 64; id++) any |= stage_mine(id) == mine;
        if (!any) continue;
        ui_text(left, at, U(12), w, UI_LEFT, ACCENT, mine ? "YOURS" : "THE GAME'S");
        at += U(20);
        n = 0;
        for (int number = 0; number < 100; number++) for (int id = 0; id < 64; id++) {      /* in the order of the numbers the player knows */
            if (stage_mine(id) != mine || (!mine && stage_spare(id)) || field_header(id)->number % 100 != number) continue;
            float bx = left + n % columns * (side + U(8)), by = at + n / columns * (side + U(26));
            char name[30];
            n++;
            if (by > top + room || by + side + U(20) < top) continue;
            snprintf(name, sizeof name, "stage %02X", id);
            bool hot = over_(bx, by, side, side + U(20));
            ui_round(bx - U(2), by - U(2), side + U(4), side + U(24), U(6), hot ? 0xFF35536D : 0xFF1D3042);
            if (!thumb[id] && !thumb_tried[id] && made++ > 1) continue;                    /* two for each picture */
            show(thumb_of(id), bx, by, side, side, false, 255);
            ui_text(bx, by + side + U(1), U(12), side, UI_CENTRE, INK, stage_title(id));
            if (pushed(bx, by, side, side + U(20), name)) { sheet = SHEET_NONE; stage_open(id); SDL_RenderSetClipRect(renderer, NULL); return; }
        }
        at += (n + columns - 1) / columns * (side + U(26)) + U(8);
    }
    height = at + sheet_scroll - top;
    SDL_RenderSetClipRect(renderer, NULL);
}
static void sheets(void) {
    float x, y, w = fminf(U(430), ui_w - U(20)), h = U(140);
    if (sheet == SHEET_OPEN) { sheet_stages(); return; }
    if (sheet == SHEET_UNSAVED) {
        sheet_frame(&x, &y, w, h, "Save the changes?");
        ui_paragraph(x + U(18), y + U(44), U(14), w - U(36), SOFT, stage_title(stage_now));
        float bw = (w - U(48)) / 3;
        int choice = button(x + U(18), y + h - U(44), bw, "Save them", true, true, NULL) ? 1 : button(x + U(24) + bw, y + h - U(44), bw, "Do not save", false, true, NULL) ? 2
                     : button(x + U(30) + 2 * bw, y + h - U(44), bw, "Cancel", false, true, NULL) ? 3 : 0;
        if (choice == 1 && !stage_save()) choice = 3;
        if (choice) sheet = SHEET_NONE;
        if (choice == 1 || choice == 2) { if (choice == 2) { file_remove(player_path("unsaved stage.tmj")); begun = false; now_saved(); } leave_or_ask(after_unsaved); }
    }
    if (sheet == SHEET_ORIGINAL) {
        sheet_frame(&x, &y, w, h, stage_spare(stage_now) ? "Delete this stage?" : "Throw your version away?");
        ui_paragraph(x + U(18), y + U(44), U(14), w - U(36), SOFT, "Its file is deleted. This cannot be undone.");
        float bw = (w - U(42)) / 2;
        bool yes = button(x + U(18), y + h - U(44), bw, "Delete it", false, true, NULL), no = button(x + U(24) + bw, y + h - U(44), bw, "Keep it", true, true, NULL);
        if (yes) {
            int id = stage_now;
            char err[600] = "";
            file_remove(stage_path(id));
            drop(&thumb[id]); thumb_tried[id] = false;
            stage_undo_put();
            assets_read(err, sizeof err);
            stage_now = -1;
            stage_open(stage_spare(id) ? 0 : id);
            tell(GOOD, "Deleted.");
        }
        if (yes || no) sheet = SHEET_NONE;
    }
}

/* ================================================ one picture ================================================ */

static void shortcuts(void) {
    for (int i = 0; i < key_count; i++) {
        SDL_Scancode k = keys[i].key;
        bool ctrl = keys[i].mod & (KMOD_CTRL | KMOD_GUI), shift = keys[i].mod & KMOD_SHIFT;
        if (sheet) { if (k == SDL_SCANCODE_ESCAPE) sheet = SHEET_NONE; continue; }
        if (drag != DRAG_NONE && k != SDL_SCANCODE_ESCAPE) continue;
        if (carries() && drag_changed) { doc_step_drop(); drag_changed = false; }
        /* letters by what is printed on the key */
        SDL_Keycode c = SDL_GetKeyFromScancode(k);
        if (k == SDL_SCANCODE_ESCAPE) {
            if (drag == DRAG_CARRY || tool != TOOL_SELECT) { drag = DRAG_NONE; pick(TOOL_SELECT, 0, false); }
            else if (drag != DRAG_NONE) { if (drag_changed) doc_step_drop(); drag = DRAG_NONE; drag_changed = false; }
            else if (marked || selected) marked = selected = false;
            else leave_or_ask(-1);
        } else if (ctrl && c == SDLK_z) do_undo(shift);
        else if (ctrl && c == SDLK_y) do_undo(true);
        else if (ctrl && c == SDLK_s) stage_save();
        else if (ctrl && c == SDLK_o) leave_or_ask(-2);
        else if (ctrl && c == SDLK_a) { mark_x0 = mark_y0 = 0; mark_x1 = mark_y1 = 63; tool = TOOL_SELECT; marked = true; selected = false; }
        else if (ctrl && (c == SDLK_c || c == SDLK_x)) {
            if (!marked && selected && grabbed.kind != THING_GIRL) { mark_x0 = grabbed.x; mark_y0 = grabbed.y; mark_x1 = grabbed.x + grabbed.w - 1 + (grabbed.second >= 0); mark_y1 = grabbed.y + grabbed.h - 1; marked = true; }
            if (!marked) { tell(SOFT, "Mark a piece first: drag over it with Select"); continue; }
            piece_take(&clip_piece, mark_x0, mark_y0, mark_x1, mark_y1);
            if (c == SDLK_x) { doc_step(); piece_erase(mark_x0, mark_y0, mark_x1, mark_y1); }
            marked = selected = false;
            tell(SOFT, "Copied. Ctrl+V puts it down, also in another stage with the same theme");
        } else if (ctrl && c == SDLK_v) { if (clip_piece.w) { pick(TOOL_PASTE, 0, false); from_x = 0; } else tell(SOFT, "Nothing was copied yet"); }
        else if (k == SDL_SCANCODE_DELETE || k == SDL_SCANCODE_BACKSPACE) {
            if (marked) { doc_step(); piece_erase(mark_x0, mark_y0, mark_x1, mark_y1); marked = false; }
            else if (selected && grabbed.kind != THING_GIRL) { doc_step(); thing_remove(&grabbed); selected = false; }
            else if (selected) tell(SOFT, "She has to start somewhere: move her instead");
        } else if (c == SDLK_r && selected) { doc_step(); if (!tell_problem(thing_turn(&grabbed))) doc_step_drop(); else grabbed.right = !grabbed.right; }
        else if (c == SDLK_v) pick(TOOL_SELECT, 0, false);
        else if (c == SDLK_e) pick(TOOL_ERASE, 0, false);
        else if (c == SDLK_b) { tab = TAB_BLOCKS; pick(TOOL_BLOCK, 0, false); }
        else if (c == SDLK_f) view_fit();
        else if (k == SDL_SCANCODE_F5) try_stage(0, 0, false, false);
        else if (k == SDL_SCANCODE_F6) { if (run_there && run_length) try_stage(0, 0, false, true); else tell(SOFT, "There is no run yet: play the stage first"); }
        else if (k == SDL_SCANCODE_LEFT) look_x -= 32; else if (k == SDL_SCANCODE_RIGHT) look_x += 32;
        else if (k == SDL_SCANCODE_UP) look_y -= 32; else if (k == SDL_SCANCODE_DOWN) look_y += 32;
        else if (k >= SDL_SCANCODE_1 && k < SDL_SCANCODE_1 + TABS) { tab = k - SDL_SCANCODE_1; pick(TOOL_SELECT, 0, false); }
    }
}
static void check_when_quiet(void) {
    if (seen_change != doc_changes) { seen_change = doc_changes; changed_at = SDL_GetTicks(); }
    if (checked_at == doc_changes || drag != DRAG_NONE || drag_changed || SDL_GetTicks() - changed_at < 300) return;
    checked_at = doc_changes;
    if (stage_check(&doc, problem, sizeof problem)) *problem = 0;
    char *own = strstr(problem, "Stage 00");          /* the check puts it in the place of the first stage */
    if (own && strlen(problem) + 3 < sizeof problem) { memmove(own + 10, own + 8, strlen(own + 8) + 1); memcpy(own, "This stage", 10); }
}
static void one_picture(void) {
    static int was_w, was_h;
    ui_begin(renderer);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    float left = fminf(U(252), ui_w * 0.45f);
    if (was_w != ui_w || was_h != ui_h) fitted = false;
    was_w = ui_w; was_h = ui_h;
    cx = left; cy = U(40); cw = ui_w - left; ch = ui_h - U(64);
    hint = NULL;
    sheet_blocks = sheet != SHEET_NONE;
    pictures_update();
    if (!fitted) view_fit();
    shortcuts();
    if (!open_ || closing) return;
    float mouse_top = cy;
    top_bar();
    left_panel(left);
    if (!open_ || closing) return;
    cy = mouse_top;
    canvas_mouse();
    if (!open_ || closing) return;
    view_keep();
    pictures_update();
    canvas_draw();
    check_when_quiet();
    bottom_bar(left);
    if (sheet) { sheet_blocks = false; sheets(); }
}

static void editor_run(void) {
    char err[600] = "";
    bool nav = input_nav_mode;
    if (trying) {
        trying = watching = false;
        host_field_alone = -1;
        stage_undo_put();
        const char *was = over == 2 ? "She made it! Save, and the run stays with the stage. F6 watches it" : over == 1 ? "Her way is drawn into the stage. F5 plays again, F6 watches it" : "Her way is drawn into the stage. F5 plays again";
        if (over) run_cleared = over == 2;
        tell(over == 2 ? GOOD : SOFT, was);
        over = 0;
    } else {
        int id = enhanced_in_game() ? stage_id & 63 : 0;
        game_keep();
        if (file_exists(player_path("unsaved stage.tmj"))) {
            static StageDoc s;
            s.notes = NULL;
            if (stage_read(player_path("unsaved stage.tmj"), &s, err, sizeof err)) {
                unsigned was = 0;
                if (s.notes) sscanf(s.notes, "stage %x", &was);
                doc_begin(&s);
                if (doc.notes) { char *rest = strchr(doc.notes, ';'); if (rest) memmove(doc.notes, rest + 1, strlen(rest)); }
                stage_opened(was & 63);
                nowhere = true;
                tell(GOOD, "This is what you had not saved the last time");
            }
        }
        if (!begun) begun = stage_open(id);
        if (!begun) { game_back(); say("The stage editor cannot read the stages. %s", err); return; }
    }
    open_ = true; closing = false; drag = DRAG_NONE; drag_changed = false; tool = TOOL_SELECT;
    left_down = space_down = false;
    input_nav_mode = true;
    input_menu_begins();
    window_event_hook = hook;
    hook_clear();
    window_test_note("open", "editor");
    while (open_ && !closing) {
        one_picture();
        hook_clear();
        if (!open_ || closing) break;
        window_show(true);
        window_events();
    }
    window_event_hook = NULL;
    input_nav_mode = nav;
    input_menu_ends();
    input_release_all();
    window_test_note("closed", "editor");
    if (closing) {
        closing = open_ = false;
        game_back();
        drop_thumbs();
        if (saved_any) {
            saved_any = false;
            say("%s", "");
            if (assets_read(err, sizeof err)) { if (!*window_message()) say("Your stages are in the game now"); }
            else say("%s", err);
        }
    }
}
void editor_open(void) { wanted = true; }
bool editor_checkpoint(void) {
    if (trying) {
        if (!watching && run_way && run_length && run_length <= RUN_MOST && state_here() == RESUME_STAGE) {
            run_way[run_length - 1].x = girl.x / 64; run_way[run_length - 1].y = (girl.y - 0x4000) / 64;
        }
        bool asked = input_pressed(ACT_MENU) | input_menu_chord();
        if (!asked && !over && !(watching && snes.frame > (unsigned long)watch_length + 120)) return false;
        window_sound_stop();
    } else if (!wanted) return false;
    wanted = false;
    editor_run();
    return true;
}
void editor_leaving(bool at_checkpoint) {
    if (!at_checkpoint) {                             /* no state can be put back now; the recordings can */
        if (kept) memcpy(sram, kept_sram, sizeof sram);
        return;
    }
    if (carries() && drag_changed) { doc_step_drop(); drag_changed = false; }
    if (kept && changed()) {
        char err[300];
        run_to_notes();
        Bytes b = { 0 };
        bytes_text(&b, "stage %02X;%s", stage_now, doc.notes ? doc.notes : "");
        bytes_u8(&b, 0);
        free(doc.notes);
        doc.notes = (char *)b.data;
        if (!stage_write(player_path("unsaved stage.tmj"), &doc, err, sizeof err)) fprintf(stderr, "%s\n", err);
    }
    open_ = false;
    game_back();
}

/* ================================================ for tests ================================================ */
/* open: the editor   tap NAME: clicks on what has this name   press C.R, move C.R, release C.R: the left button at a cell; rpress, rrelease: the right one
 * print: what is there now */
bool editor_test(const char *a) {
    float x, y;
    char word[20];
    if (!strcmp(a, "open")) { wanted = true; return true; }
    if (!strncmp(a, "tap ", 4)) { snprintf(test_click, sizeof test_click, "%s", a + 4); return open_; }
    if (!strcmp(a, "print")) {
        static Thing list[THINGS];
        int n = things_find(list), kind[5] = { 0 }, solid = 0;
        for (int i = 0; i < n; i++) kind[list[i].kind]++;
        for (int i = 0; i < STAGE_CELLS; i++) solid += doc.terrain[i] >= 8;
        printf("editor: stage %02X open %d trying %d solid %d girl %d doors %d ladders %d creatures %d movers %d steps %d changed %d run %d cleared %d at %d,%d problem \"%s\" status \"%s\"\n",
               stage_now, open_, trying, solid, kind[0], kind[1], kind[2], kind[3], kind[4], doc_steps(), changed(), run_length, run_cleared, girl.x / 64, (girl.y - 0x4000) / 64, problem, status);
        return true;
    }
    if (sscanf(a, "%19[a-z] %f.%f", word, &x, &y) == 3 || sscanf(a, "%19[a-z] %fx%f", word, &x, &y) == 3) {
        mouse_x = sx((x + 0.5f) * CELL); mouse_y = sy((y + 0.5f) * CELL);
        if (!strcmp(word, "press")) left_pressed = left_down = true;
        else if (!strcmp(word, "release")) { left_released = true; left_down = false; }
        else if (!strcmp(word, "rpress")) right_pressed = true;
        else if (!strcmp(word, "rrelease")) right_released = true;
        else if (strcmp(word, "move")) return false;
        return open_;
    }
    return false;
}
