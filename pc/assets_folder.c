/* The loaded assets as a folder of ordinary files (assets_export), and such a folder, perhaps edited, as a pak (assets_build).
 * Which file holds what and what may be edited: docs/assets.md. The folder is complete: building needs neither ROM nor pak.
 * What cannot be edited is in it too, and the check at the end (image_check) refuses it if it was changed. */
#include "assets_inside.h"
#include "stage.h"
#include "../c/fields.h"
#include "../c/metasprites.h"
#include <stdlib.h>

enum { PATH = 1200, ROWS = 15, BLOCKS = 6 };             /* a theme's palettes; a stage's */
enum { CELL_FRONT = 0x2000, CELL_FLIP_X = 0x4000, CELL_FLIP_Y = 0x8000 };
#define GID_FLIP_X 0x80000000u
#define GID_FLIP_Y 0x40000000u
#define GID_OTHER  0x3FFFFFFFu

typedef struct { u16 colour[ROWS][16]; u8 tile[THEME_TILES][32]; bool there; } Theme;
typedef struct { u8 terrain[4096]; u16 cell[4096]; u8 info[0x108]; } StageMap;
_Static_assert(sizeof(StageMap) == MAP_BYTES, "as unpacked");
typedef struct { u32 use[THEMES][THEME_TILES][16]; } Usage;                 /* how often a tile is drawn with each palette */

static u32 stage_header_at(const u8 *r, int id) { return 0x8000 | get16(r + STAGE_LIST + 2 * id) % 0x8000; }

/* themes that share their tiles have one file, named after the first */
static int theme_file(int theme) {
    for (int i = 0; i < asset_count; i++) {
        char list[400];
        if (assets[i].kind != A_TILESET || !asset_text(&assets[i], "themes", list)) continue;
        for (char *p = strtok(list, ","); p; p = strtok(NULL, ",")) if (atoi(p) == theme) return assets[i].name[strlen("themes/theme")] - '0';
    }
    return theme;
}

/* ================================================ colours ================================================ */

static u32 rgb(u16 c) {
    u32 r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
    return (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | b << 3 | b >> 2;
}
static void show_palette(Picture *p, const u16 *colour, int count, bool see_through) {
    for (int i = 0; i < count; i++) p->palette[p->colours++] = rgb(colour[i]) | (see_through && i % 16 == 0) << 24;
}
static void write_colours(Bytes *b, const u16 *colour, int count) {
    bytes_text(b, "[");
    for (int i = 0; i < count; i++) bytes_text(b, "%s\"#%06x\"", i ? ", " : "", rgb(colour[i]));
    bytes_text(b, "]");
}
static bool read_colours(const JsonFile *f, const Json *list, const char *name, u16 *colour, int count, char *err, size_t n) {
    if (!list || list->type != J_LIST || list->count != count) return fail(err, n, "%s: %s must be a list of %d colours.", f->path, name, count);
    for (const Json *j = list->first; j; j = j->next) {
        char *end = NULL;
        unsigned long v = j->type == J_TEXT && j->text[0] == '#' && strlen(j->text) == 7 ? strtoul(j->text + 1, &end, 16) : 0;
        if (!end || *end) return fail(err, n, "%s: a colour of %s is not written as \"#rrggbb\".", f->path, name);
        *colour++ = (v >> 19 & 31) | (v >> 11 & 31) << 5 | (v >> 3 & 31) << 10;
    }
    return true;
}
static void palette_of(const u8 *r, const char *name, u16 colour[16]) {
    char full[80];
    snprintf(full, sizeof full, "palettes/%s", name);
    const Asset *a = asset_find(A_PALETTE, full);
    if (!a) a = asset_find(A_PALETTE, "palettes/text");
    for (int i = 0; i < 16; i++) colour[i] = (get16(r + a->at + 2 * i) ^ (asset_number(a, "negative", 0) ? 0x7FFF : 0)) & 0x7FFF;
}

/* ================================================ tiles <-> pictures ================================================ */

/* One 8x8 tile back from a picture. A picture that still has as many colours as it was exported with is taken by its colour numbers,
 * whatever the colours look like. Any other goes by colour: all pixels must be in one of the palettes, `first` before the others. */
static bool tile_read(const Picture *p, const char *path, int x, int y, int colours, const u16 (*palette)[16], int palettes, int first, int bpp, u8 *tile, char *err, size_t n) {
    u8 v[64];
    u32 bad = 0;
    if (x + 8 > p->width || y + 8 > p->height) return fail(err, n, "%s is too small.", path);
    bool good = p->index && p->colours == colours;
    for (int i = 0; good && i < 64; i++) {
        u8 c = p->index[(y + i / 8) * p->width + x + i % 8];
        if (c >= colours) good = false;
        v[i] = c & ((1 << bpp) - 1);
    }
    for (int t = -1; !good && t < palettes; t++) {
        const u16 *q = palette[t < 0 ? first : t];
        good = true;
        for (int i = 0; good && i < 64; i++) {
            size_t at = (size_t)(y + i / 8) * p->width + x + i % 8;
            u32 c = p->rgb ? p->rgb[at] : p->palette[p->index[at]], k = 1;
            if (c >> 24) { v[i] = 0; continue; }
            while (k < 1u << bpp && (rgb(q[k]) ^ c) & 0xF8F8F8) k++;
            if (k == 1u << bpp) { k = 0; if ((rgb(q[0]) ^ c) & 0xF8F8F8) { good = false; if (t < 0) bad = c; } }
            v[i] = k;
        }
    }
    if (!good) return fail(err, n, "%s: the 8x8 tile at %d, %d has colours that are not together in one of its palettes, such as #%06x. Colours are changed in the .json file.", path, x, y, bad);
    memset(tile, 0, bpp * 8);
    for (int i = 0; i < 64; i++)
        for (int plane = 0; plane < bpp; plane++) tile[plane / 2 * 16 + i / 8 * 2 + plane % 2] |= (v[i] >> plane & 1) << (7 - i % 8);
    return true;
}

/* a larger picture would lose what does not fit; a smaller one is reported by tile_read, if anything is missing */
static bool not_larger(Picture *p, const char *path, int w, int h, char *err, size_t n) {
    if (p->width <= w && p->height <= h) return true;
    fail(err, n, "%s has %d x %d pixels, but there is room for %d x %d. Pictures must keep their size.", path, (int)p->width, (int)p->height, w, h);
    picture_free(p);
    return false;
}

typedef struct { int bpp, w, h, across, count; } Layout; /* blocks of w x h tiles, so many side by side */
static Layout layout_of(const Asset *a) {
    Layout l = { asset_number(a, "bpp", 4), asset_number(a, "w", 1), asset_number(a, "h", 1), asset_number(a, "across", 16), 0 };
    l.count = a->size / (l.bpp * 8 * l.w * l.h);
    return l;
}
static void tile_place(const Layout *l, int i, int *x, int *y) {
    int block = i / (l->w * l->h), t = i % (l->w * l->h);
    *x = (block % l->across * l->w + t % l->w) * 8;
    *y = (block / l->across * l->h + t / l->w) * 8;
}
static void gfx_palette(const u8 *r, const Theme *themes, const Asset *a, u16 colour[16]) {
    char name[400];
    if (!asset_text(a, "palette", name)) strcpy(name, "text");
    if (!strncmp(name, "theme", 5) && name[5] >= '0' && name[5] < '0' + THEMES) memcpy(colour, themes[name[5] - '0'].colour[atoi(name + 7) % ROWS], 32);
    else palette_of(r, name, colour);
}

static bool gfx_export(const char *folder, const Theme *themes, const Asset *a, char *err, size_t n) {
    char path[PATH];
    Layout l = layout_of(a);
    u16 colour[16];
    Picture p = picture_new(l.across * l.w * 8, (l.count + l.across - 1) / l.across * l.h * 8);
    gfx_palette(rom, themes, a, colour);
    show_palette(&p, colour, 1 << l.bpp, true);
    for (int i = 0; i < l.count * l.w * l.h; i++) {
        int x, y;
        tile_place(&l, i, &x, &y);
        tile_draw(&p, x, y, rom + a->at + i * l.bpp * 8, l.bpp, 0, false, false, false);
    }
    snprintf(path, sizeof path, "%s/%s.png", folder, a->name);
    bool ok = png_write(path, &p, err, n);
    picture_free(&p);
    return ok;
}
static bool gfx_build(const char *folder, const Theme *themes, const Asset *a, Image *m, char *err, size_t n) {
    char path[PATH];
    Layout l = layout_of(a);
    Picture p;
    u16 colour[1][16];
    layered_path(path, folder, "%s.png", a->name);
    TRY(png_read(path, &p, err, n));
    TRY(not_larger(&p, path, l.across * l.w * 8, (l.count + l.across - 1) / l.across * l.h * 8, err, n));
    gfx_palette(m->rom, themes, a, colour[0]);
    bool ok = true;
    for (int i = 0; ok && i < l.count * l.w * l.h; i++) {
        int x, y;
        u8 tile[32];
        tile_place(&l, i, &x, &y);
        ok = tile_read(&p, path, x, y, 1 << l.bpp, colour, 1, 0, l.bpp, tile, err, n);
        if (ok) image_put(m, a->at + i * l.bpp * 8, tile, l.bpp * 8);
    }
    picture_free(&p);
    return ok;
}

/* ================================================ themes ================================================ */

static void themes_unpack(Theme *themes) {
    static u8 a[THEME_A_BYTES];
    for (int t = 0; t < THEMES; t++) {
        const u8 *p = rom + THEME_LIST + 8 * t;
        lz_unpack(rom, NULL, rom_offset(get24(p)), a, sizeof a, NULL);
        for (int i = 0; i < ROWS * 16; i++) themes[t].colour[i / 16][i % 16] = get16(a + 2 * i);
        memcpy(themes[t].tile, a + 480, 0x8000);
        lz_unpack(rom, NULL, rom_offset(get24(p + 3)), themes[t].tile[1024], THEME_B_BYTES, NULL);
    }
}
static int usual_palette(const Usage *u, int theme, int tile) {             /* 0-14 */
    int best = 0;
    for (int i = 0; i < ROWS; i++) if (u->use[theme][tile][i] > u->use[theme][tile][best]) best = i;
    return best;
}
static bool theme_export(const char *folder, const Theme *t, const Usage *u, int file, char *err, size_t n) {
    char path[PATH];
    Picture p = picture_new(256, THEME_TILES / 32 * 8);
    show_palette(&p, t->colour[0], ROWS * 16, true);
    for (int i = 0; i < THEME_TILES; i++) tile_draw(&p, i % 32 * 8, i / 32 * 8, t->tile[i], 4, 16 * usual_palette(u, file, i), false, false, false);
    snprintf(path, sizeof path, "%s/themes/theme%d.png", folder, file);
    bool ok = png_write(path, &p, err, n);
    for (int row = 0; ok && row < ROWS; row++) {         /* for Tiled: all tiles in one palette */
        bool used = false;
        for (int i = 0; i < THEME_TILES && !used; i++) used = u->use[file][i][row];
        if (!used) continue;
        p.colours = 0;
        show_palette(&p, t->colour[row], 16, true);
        for (int i = 0; i < THEME_TILES; i++) tile_draw(&p, i % 32 * 8, i / 32 * 8, t->tile[i], 4, 0, false, false, false);
        snprintf(path, sizeof path, "%s/stages/tiles/theme%d_palette%02d.png", folder, file, row + 1);
        ok = png_write(path, &p, err, n);
    }
    picture_free(&p);
    if (!ok) return false;
    Bytes b = { 0 };
    bytes_text(&b, "{\"palettes\": [\n");
    for (int i = 0; i < ROWS; i++) { bytes_text(&b, "  "); write_colours(&b, t->colour[i], 16); bytes_text(&b, i < ROWS - 1 ? ",\n" : "\n"); }
    bytes_text(&b, "]}\n");
    snprintf(path, sizeof path, "%s/themes/theme%d.json", folder, file);
    ok = file_write(path, &b, err, n);
    bytes_free(&b);
    return ok;
}
static bool theme_colours_build(const char *folder, Theme *t, int file, char *err, size_t n) {
    char path[PATH];
    JsonFile f;
    layered_path(path, folder, "themes/theme%d.json", file);
    TRY(json_read(path, &f, err, n));
    const Json *list = json_get(f.root, "palettes");
    bool ok = (list && list->type == J_LIST && list->count == ROWS) || fail(err, n, "%s must have %d palettes.", path, ROWS);
    int i = 0;
    for (const Json *j = ok ? list->first : NULL; ok && j; j = j->next) ok = read_colours(&f, j, "each palette", t->colour[i++], 16, err, n);
    json_free(&f);
    return ok;
}
static bool theme_tiles_build(const char *folder, Theme *t, const Usage *u, int file, char *err, size_t n) {
    char path[PATH];
    Picture p;
    layered_path(path, folder, "themes/theme%d.png", file);
    TRY(png_read(path, &p, err, n));
    TRY(not_larger(&p, path, 32 * 8, (THEME_TILES + 31) / 32 * 8, err, n));
    bool ok = true;
    for (int i = 0; ok && i < THEME_TILES; i++)
        ok = tile_read(&p, path, i % 32 * 8, i / 32 * 8, ROWS * 16, (const u16 (*)[16])t->colour, ROWS, usual_palette(u, file, i), 4, t->tile[i], err, n);
    picture_free(&p);
    return ok;
}

/* ================================================ stages ================================================ */
/* A map for the editor Tiled (mapeditor.org): layers "back" and "front" of 8x8 tiles, "terrain" with what is solid and what stands where. */

static void property(Bytes *b, const char *name, const char *type, const char *format, ...) PRINTF_LIKE(4, 5);
static void property(Bytes *b, const char *name, const char *type, const char *format, ...) {
    char value[200];
    va_list a;
    va_start(a, format);
    vsnprintf(value, sizeof value, format, a);
    va_end(a);
    bytes_text(b, "%s\n   {\"name\":\"%s\", \"type\":\"%s\", \"value\":%s}", b->data[b->size - 1] == '[' ? "" : ",", name, type, value);
}
static const char *class_name(const u8 *r, bool mover, int class) {
    u32 at = mover ? 0x10000 | get16(r + MOVER_LIST + 2 * class) % 0x8000 : 0x8000 | get16(r + OBJECT_LIST + 2 * class) % 0x8000;
    for (int i = 0; i < asset_count; i++) if (assets[i].kind == A_RECORD && assets[i].at == at) return strchr(assets[i].name, '/') + 1;
    return "?";
}
static int blank_tile(const StageMap *s) {                /* the first one in the list: what empty cells show */
    for (int i = 0; i < THEME_TILES; i++) if (s->info[2 + i / 8] >> (i & 7) & 1) return i;
    return 0;
}
static void stage_tiles(const StageMap *s, u16 theme_tile[1024]) {
    int k = 0;
    for (int i = 0; i < THEME_TILES && k < 1024; i++) if (s->info[2 + i / 8] >> (i & 7) & 1) theme_tile[k++] = i;
    while (k < 1024) theme_tile[k++] = 0;
}
static void stage_unpack(int id, StageMap *s) {
    lz_unpack(rom, NULL, rom_offset(get24(rom + stage_header_at(rom, id))), (u8 *)s, MAP_BYTES, NULL);
}
static void count_usage(const StageMap *s, int file, Usage *u) {
    u16 tile[1024];
    stage_tiles(s, tile);
    for (int i = 0; i < 4096; i++) {
        int row = (s->cell[i] >> 10 & 7) - 2;
        if (s->cell[i] && row >= 0) u->use[file][tile[s->cell[i] & 0x3FF]][(s->info[0x102 + row] - 1) & 15]++;
    }
}

static const char *const header_number[][2] = { { "creature", "6" }, { "weight", "4" }, { "limit", "4" }, { "mover", "7" } };

/* `tiles`: the folder of the tile sets' pictures, seen from the file */
static bool stage_file(const char *path, const FieldHeader *h, const StageMap *map, const char *tiles, const char *notes, char *err, size_t n) {
    #define s (*map)
    const u8 *palettes = s.info + 0x102;
    int theme = theme_file(h->theme);
    u16 tile[1024];
    Bytes b = { 0 };
    stage_tiles(&s, tile);

    bytes_text(&b, "{\"type\":\"map\", \"version\":\"1.10\", \"tiledversion\":\"1.10.2\", \"orientation\":\"orthogonal\", \"renderorder\":\"right-down\", \"infinite\":false,\n"
                   " \"width\":64, \"height\":64, \"tilewidth\":8, \"tileheight\":8, \"nextlayerid\":5, \"nextobjectid\":4097,\n \"properties\":[");
    property(&b, "field_number", "int", "%d", h->number);
    property(&b, "theme", "int", "%d", h->theme);
    property(&b, "music", "int", "%d", h->music);
    property(&b, "time", "string", "\"%x:%02x\"", h->time_limit >> 8, h->time_limit & 0xFF);
    property(&b, "water_level", "int", "%d", h->water_level);
    property(&b, "water_moves", "bool", "%s", h->backdrop_routine == 0xE603 ? "true" : "false");
    const u8 *number[4] = { h->enemy, &h->spawn[0].weight, &h->spawn[0].limit, h->mover };
    for (int k = 0; k < 4; k++)
        for (int i = 0; i < atoi(header_number[k][1]); i++) {
            char name[20];
            snprintf(name, sizeof name, "%s%d", header_number[k][0], i + 1);
            property(&b, name, "int", "%d", number[k][k == 1 || k == 2 ? 2 * i : i]);
        }
    for (int i = 0; i < 4; i++) {
        char name[20];
        snprintf(name, sizeof name, "door%d", i);
        if (h->door[i] == FIELD_NONE) property(&b, name, "string", "\"END\""); else property(&b, name, "string", "\"%02X\"", h->door[i]);
    }
    property(&b, "palettes", "string", "\"%d %d %d %d %d %d\"", palettes[0], palettes[1], palettes[2], palettes[3], palettes[4], palettes[5]);
    property(&b, "blank_tile", "int", "%d", blank_tile(&s));
    if (notes) { bytes_text(&b, ",\n  {\"name\":\"editor\", \"type\":\"string\", \"value\":\""); bytes_add(&b, notes, strlen(notes)); bytes_text(&b, "\"}"); }
    bytes_text(&b, "],\n \"tilesets\":[");
    for (int i = 0; i < BLOCKS; i++)
        bytes_text(&b, "%s\n  {\"firstgid\":%d, \"name\":\"colours %d\", \"image\":\"%s/theme%d_palette%02d.png\", \"imagewidth\":256, \"imageheight\":512, "
                       "\"tilewidth\":8, \"tileheight\":8, \"tilecount\":2048, \"columns\":32, \"margin\":0, \"spacing\":0}", i ? "," : "", 1 + i * THEME_TILES, i + 1, tiles, theme, palettes[i]);
    bytes_text(&b, ",\n  {\"firstgid\":%d, \"name\":\"terrain\", \"image\":\"%s/terrain.png\", \"imagewidth\":256, \"imageheight\":48, \"tilewidth\":8, \"tileheight\":8, "
                   "\"tilecount\":192, \"columns\":32, \"margin\":0, \"spacing\":0}],\n \"layers\":[", 1 + BLOCKS * THEME_TILES, tiles);
    for (int layer = 0; layer < 3; layer++) {
        static const char *const name[3] = { "back", "front", "terrain" };
        bytes_text(&b, "%s\n  {\"type\":\"tilelayer\", \"id\":%d, \"name\":\"%s\", \"x\":0, \"y\":0, \"width\":64, \"height\":64, \"opacity\":%s, \"visible\":true, \"data\":[",
                   layer ? "," : "", layer + 1, name[layer], layer == 2 ? "0.5" : "1");
        for (int i = 0; i < 4096; i++) {
            u32 gid = 0;
            u16 w = s.cell[i];
            if (layer == 2) gid = s.terrain[i] ? 1 + BLOCKS * THEME_TILES + s.terrain[i] : 0;
            else if (w && !!(w & CELL_FRONT) == layer) {
                int row = (w >> 10 & 7) - 2;
                if (row < 0) { bytes_free(&b); return fail(err, n, "%s: the stage has a tile in a palette of the text.", path); }
                gid = 1 + row * THEME_TILES + tile[w & 0x3FF];
                if (w & CELL_FLIP_X) gid |= GID_FLIP_X;
                if (w & CELL_FLIP_Y) gid |= GID_FLIP_Y;
            }
            bytes_text(&b, "%s%s%u", i ? "," : "", i % 64 ? "" : "\n   ", gid);
        }
        bytes_text(&b, "]}");
    }
    /* what the markers in the terrain mean, to look at */
    bytes_text(&b, ",\n  {\"type\":\"objectgroup\", \"id\":4, \"name\":\"for reading only\", \"x\":0, \"y\":0, \"opacity\":1, \"visible\":true, \"draworder\":\"topdown\", \"objects\":[");
    int things = 0;
    for (int i = 0; i < 4096; i++) {
        u8 kind = s.terrain[i], what = i < 4095 ? s.terrain[i + 1] : 0;
        char text[60] = "";
        if (kind >= 4 && kind < 8) { if (h->mover[kind - 1]) snprintf(text, sizeof text, "mover %d: %s", kind, class_name(rom, true, h->mover[kind - 1])); }
        else if (kind >= 1 && kind <= 3) {
            i++;
            if (kind == 1 && !what) strcpy(text, "ladder");
            else if (kind == 1) snprintf(text, sizeof text, "door %d", (what - 1) & 3);
            else if (!what) snprintf(text, sizeof text, "start, facing %s", kind == 2 ? "left" : "right");
            else if ((what & 7) < 7 && h->enemy[(what & 7) - ((what & 7) > 0)]) snprintf(text, sizeof text, "creature %d: %s", what & 7, class_name(rom, false, h->enemy[(what & 7) - 1]));
        }
        if (!text[0]) continue;
        int at = kind < 4 ? i - 1 : i;
        bytes_text(&b, "%s\n   {\"id\":%d, \"name\":\"%s\", \"type\":\"\", \"x\":%d, \"y\":%d, \"width\":%d, \"height\":8, \"rotation\":0, \"visible\":true}",
                   things++ ? "," : "", at + 1, text, at % 64 * 8, at / 64 * 8, kind < 4 ? 16 : 8);
    }
    bytes_text(&b, "]}]}\n");
    bool ok = file_write(path, &b, err, n);
    bytes_free(&b);
    return ok;
    #undef s
}
static bool stage_export(const char *folder, const Theme *themes, int id, char *err, size_t n) {
    static StageMap s;
    const FieldHeader *h = (const FieldHeader *)(rom + stage_header_at(rom, id));
    const u8 *palettes = s.info + 0x102;
    u16 tile[1024];
    char path[PATH];
    bool ok;
    stage_unpack(id, &s);
    stage_tiles(&s, tile);
    snprintf(path, sizeof path, "%s/stages/%02X.tmj", folder, id);
    TRY(stage_file(path, h, &s, "tiles", NULL, err, n));

    /* the picture: backdrop, then the map */
    Picture p = picture_new(512, 512);
    u16 colour[16];
    palette_of(rom, "backdrop", colour);
    show_palette(&p, colour, 16, false);
    for (int i = 0; i < BLOCKS; i++) show_palette(&p, themes[h->theme].colour[(palettes[i] - 1) & 15], 16, false);
    u32 backdrop = rom_offset(get24(rom + 0x645B + 4 * h->theme));
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            int bx = x % 32, by = y % 28, t = bx / 16 * 448 + by * 16 + bx % 16;
            tile_draw(&p, x * 8, y * 8, rom + (backdrop + 32 * t) % ROM_SIZE, 4, 0, false, false, false);
        }
    for (int i = 0; i < 4096; i++) {
        u16 w = s.cell[i];
        int row = (w >> 10 & 7) - 2;
        tile_draw(&p, i % 64 * 8, i / 64 * 8, themes[h->theme].tile[tile[w & 0x3FF]], 4, 16 + 16 * (row < 0 ? 0 : row), w & CELL_FLIP_X, w & CELL_FLIP_Y, true);
    }
    snprintf(path, sizeof path, "%s/stages/%02X.png", folder, id);
    ok = png_write(path, &p, err, n);
    picture_free(&p);
    return ok;
}

/* the terrain's shapes, a colour for each mover slot; ids 1-7 are markers and show their number */
static bool terrain_export(const char *folder, char *err, size_t n) {
    static const u8 digit[8][5] = { { 0 }, { 2, 6, 2, 2, 7 }, { 7, 1, 7, 4, 7 }, { 7, 1, 3, 1, 7 }, { 5, 5, 7, 1, 1 }, { 7, 4, 7, 1, 7 }, { 7, 4, 7, 5, 7 }, { 7, 1, 2, 2, 2 } };
    static const u32 colour[10] = { 1u << 24, 0xE0E0E0, 0xE06060, 0x60C060, 0x6080E0, 0xE0C040, 0xC060E0, 0x40C0C0, 0xE09040, 0xFF40A0 };
    const Asset *shapes = asset_find(A_TABLE, "terrain/shape_rows");
    char path[PATH];
    Picture p = picture_new(256, 48);
    for (int i = 0; i < 10; i++) p.palette[p.colours++] = colour[i];
    for (int id = 1; id < 192; id++)
        for (int i = 0; i < 64; i++) {
            int x = i % 8, y = i / 8;
            bool set = id < 8 ? y >= 1 && y < 6 && x >= 2 && x < 5 && digit[id][y - 1] >> (4 - x) & 1 : rom[shapes->at + (id >> 3) * 8 + y] >> (7 - x) & 1;
            if (set) p.index[(id / 32 * 8 + y) * 256 + id % 32 * 8 + x] = id < 8 ? 9 : 1 + (id & 7);
        }
    snprintf(path, sizeof path, "%s/stages/tiles/terrain.png", folder);
    bool ok = png_write(path, &p, err, n);
    picture_free(&p);
    return ok;
}

/* ---- back */

typedef struct { StageMap map; FieldHeader header; u16 tile[4096]; } Stage;  /* tile: of the theme, for cells that are not empty */

static const Json *property_of(const JsonFile *f, const char *name) {
    const Json *list = json_get(f->root, "properties");
    for (const Json *j = list && list->type == J_LIST ? list->first : NULL; j; j = j->next) {
        const Json *key = json_get(j, "name");
        if (key && key->type == J_TEXT && !strcmp(key->text, name)) return json_get(j, "value");
    }
    return NULL;
}
static bool property_number(const JsonFile *f, const char *name, long low, long high, long *out, char *err, size_t n) {
    return json_int(property_of(f, name), low, high, out) || fail(err, n, "%s: the property %s must be a whole number from %ld to %ld.", f->path, name, low, high);
}
static const char *property_text(const JsonFile *f, const char *name) { const Json *j = property_of(f, name); return j && j->type == J_TEXT ? j->text : ""; }

static bool layer_read(const JsonFile *f, const char *name, u32 cell[4096], char *err, size_t n) {
    const Json *list = json_get(f->root, "layers");
    for (const Json *j = list && list->type == J_LIST ? list->first : NULL; j; j = j->next) {
        const Json *key = json_get(j, "name"), *data = json_get(j, "data");
        if (!key || key->type != J_TEXT || strcmp(key->text, name)) continue;
        if (!data || data->type != J_LIST) return fail(err, n, "%s: please save the map with the tile layer format CSV.", f->path);
        if (data->count != 4096) return fail(err, n, "%s: the layer %s must be 64 x 64 tiles.", f->path, name);
        for (const Json *e = data->first; e; e = e->next) {
            if (e->type != J_NUMBER || !(e->number >= 0 && e->number < 4294967296.0)) return fail(err, n, "%s: the layer %s is damaged.", f->path, name);
            *cell++ = (u32)e->number;
        }
        return true;
    }
    return fail(err, n, "%s: the layer %s is missing.", f->path, name);
}
static bool stage_header_read(const JsonFile *f, Stage *s, char *err, size_t n) {
    FieldHeader *h = &s->header;
    long v, minutes = -1, seconds = -1;
    memset(h, 0, sizeof *h);
    TRY(property_number(f, "field_number", 0, 255, &v, err, n)); h->number = v;
    TRY(property_number(f, "theme", 0, THEMES - 1, &v, err, n)); h->theme = v;
    TRY(property_number(f, "music", 1, 10, &v, err, n)); h->music = v;
    TRY(property_number(f, "water_level", 0, 65535, &v, err, n)); h->water_level = v;
    const Json *moves = property_of(f, "water_moves");
    if (!moves || moves->type != J_BOOL) return fail(err, n, "%s: the property water_moves must be true or false.", f->path);
    h->backdrop_routine = moves->number ? 0xE603 : 0xE602;
    char rest;
    if (sscanf(property_text(f, "time"), "%ld:%ld%c", &minutes, &seconds, &rest) != 2 || minutes < 0 || minutes > 99 || seconds < 0 || seconds > 59)
        return fail(err, n, "%s: the property time must be minutes and seconds, like 5:00.", f->path);
    h->time_limit = (minutes / 10 << 4 | minutes % 10) << 8 | seconds / 10 << 4 | seconds % 10;
    u8 *number[4] = { h->enemy, &h->spawn[0].weight, &h->spawn[0].limit, h->mover };
    for (int k = 0; k < 4; k++)
        for (int i = 0; i < atoi(header_number[k][1]); i++) {
            char name[20];
            snprintf(name, sizeof name, "%s%d", header_number[k][0], i + 1);
            TRY(property_number(f, name, 0, k == 1 || k == 2 ? 255 : 63, &v, err, n));
            number[k][k == 1 || k == 2 ? 2 * i : i] = v;
        }
    for (int i = 0; i < 4; i++) {
        char name[20], *end;
        snprintf(name, sizeof name, "door%d", i);
        const char *t = property_text(f, name);
        v = strtol(t, &end, 16);
        if (!strcmp(t, "END")) v = FIELD_NONE;
        else if (!*t || *end || v < 0 || v >= FIELD_COUNT) return fail(err, n, "%s: the property %s must be the name of a stage, 00 to 3F, or END.", f->path, name);
        h->door[i] = v;
    }
    return true;
}
static bool stage_parse(const JsonFile *f, Stage *s, Usage *u, char *err, size_t n) {
    TRY(stage_header_read(f, s, err, n));
    u8 *info = s->map.info, *palettes = info + 0x102;
    int p[BLOCKS];
    long blank;
    char rest;
    memset(&s->map, 0, sizeof s->map);
    if (sscanf(property_text(f, "palettes"), "%d %d %d %d %d %d%c", p, p + 1, p + 2, p + 3, p + 4, p + 5, &rest) != BLOCKS)
        return fail(err, n, "%s: the property palettes must be six numbers.", f->path);
    for (int i = 0; i < BLOCKS; i++) {
        if (p[i] < 1 || p[i] > ROWS) return fail(err, n, "%s: the palettes are numbered 1 to 15.", f->path);
        palettes[i] = p[i];
    }
    TRY(property_number(f, "blank_tile", 0, THEME_TILES - 1, &blank, err, n));

    /* which tile numbers belong to which tile set: Tiled may have changed them */
    struct { u32 first; int block; } set[24];             /* 0 = terrain, 1-6 = with the colours of that block */
    int sets = 0;
    const Json *list = json_get(f->root, "tilesets");
    for (const Json *j = list && list->type == J_LIST ? list->first : NULL; j && sets < 24; j = j->next) {
        const Json *name = json_get(j, "name");
        long first;
        if (!name || name->type != J_TEXT) return fail(err, n, "%s: please embed the tile sets in the map.", f->path);
        if (!json_int(json_get(j, "firstgid"), 1, 0x0FFFFFFF, &first)) return fail(err, n, "%s: the tile sets are damaged.", f->path);
        set[sets].first = first;
        set[sets++].block = !strcmp(name->text, "terrain") ? 0 : !strncmp(name->text, "colours ", 8) ? atoi(name->text + 8) : -1;
    }
    static u32 gid[3][4096];
    static const char *const layer[3] = { "back", "front", "terrain" };
    for (int i = 0; i < 3; i++) TRY(layer_read(f, layer[i], gid[i], err, n));
    static u8 used[THEME_TILES];
    int file = theme_file(s->header.theme), rank[THEME_TILES], count = 0;
    memset(used, 0, sizeof used);
    used[blank] = 1;
    for (int l = 0; l < 3; l++)
        for (int i = 0; i < 4096; i++) {
            u32 g = gid[l][i] & GID_OTHER, best = 0;
            int from = -1;
            if (!g) continue;
            for (int k = 0; k < sets; k++) if (set[k].first <= g && set[k].first >= best) { best = set[k].first; from = set[k].block; }
            u32 t = g - best;
            if (from < 0 || from > BLOCKS || (from == 0) != (l == 2) || t >= (l == 2 ? 192 : THEME_TILES) || (l == 2 && gid[l][i] != g))
                return fail(err, n, "%s: the layer %s has a tile in column %d, row %d that cannot be there.", f->path, layer[l], i % 64, i / 64);
            if (l == 2) { s->map.terrain[i] = t; continue; }
            if (s->map.cell[i]) return fail(err, n, "%s: column %d, row %d has a tile in the back and in the front; only one is possible.", f->path, i % 64, i / 64);
            used[t] = 1;
            s->tile[i] = t;
            s->map.cell[i] = (from + 1) << 10 | l * CELL_FRONT | (gid[l][i] & GID_FLIP_X ? CELL_FLIP_X : 0) | (gid[l][i] & GID_FLIP_Y ? CELL_FLIP_Y : 0);
            u->use[file][t][palettes[from - 1] - 1]++;
        }
    for (int t = 0; t < THEME_TILES; t++) {
        if (!used[t]) continue;
        if (t < blank) return fail(err, n, "%s uses tile %d, but the first %ld (blank_tile) cannot be used.", f->path, t, blank);
        rank[t] = count++;
        info[2 + t / 8] |= 1 << (t & 7);
    }
    put16(info, count);
    if (count > 1000) return fail(err, n, "%s uses %d different tiles, about 900 are the most.", f->path, count);
    for (int i = 0; i < 4096; i++) if (s->map.cell[i]) s->map.cell[i] |= rank[s->tile[i]];
    return true;
}
static bool stage_build(const char *folder, int id, Image *m, Usage *u, Bytes *packed, char *err, size_t n) {
    static Stage s;
    char path[PATH];
    JsonFile f;
    layered_path(path, folder, "stages/%02X.tmj", id);
    TRY(json_read(path, &f, err, n));
    bool ok = stage_parse(&f, &s, u, err, n);
    json_free(&f);
    if (!ok) return false;
    lz_pack((const u8 *)&s.map, MAP_BYTES, packed);
    image_put(m, stage_header_at(m->rom, id), (const u8 *)&s.header, sizeof s.header);
    return true;
}

/* ================================================ sprite sheets ================================================ */

enum { SHEET_WIDE = 128 };                               /* pixels: 8 big or 16 small tiles */
static void sheet_place(const Sheet *s, int i, int *x, int *y) {             /* i-th 8x8 tile as stored; a big one is stored row by row */
    if (i < 4 * s->big) { *x = i / 4 % 8 * 16 + i % 2 * 8; *y = i / 32 * 16 + i % 4 / 2 * 8; return; }
    i -= 4 * s->big;
    *x = i % 16 * 8; *y = (s->big + 7) / 8 * 16 + i / 16 * 8;
}
static int sheet_height(const Sheet *s) { return (int)((s->big + 7) / 8 * 16 + (s->small + 15) / 16 * 8); }
static u32 sheet_find(const u8 *r, const Asset *a) {     /* where it is now: some record points to it */
    for (int i = 0; i < asset_count; i++) {
        char name[400];
        if (assets[i].kind == A_RECORD && asset_text(&assets[i], "sheet", name) && !strcmp(name, strchr(a->name, '/') + 1))
            return rom_offset(get24(r + assets[i].at + (assets[i].name[0] == 'm' ? 10 : 8)));
    }
    return a->at;
}
/* the palette each tile is first used with */
static void sheet_palettes(const Sheet *s, u8 *row) {
    int tiles = 4 * s->big + s->small;
    memset(row, 0xFF, tiles);
    for (int f = 0; f < s->frame_count; f++) {
        u32 list = s->frames + get16(rom + s->frames + 2 + 4 * f);
        for (int i = 0; i < (get16(rom + s->frames + 4 + 4 * f) & 0x7FFF); i++) {
            u16 attr = get16(rom + list + 6 * i + 4), t = attr & 0x1FF, p = attr >> 9 & 7;
            if (p >= s->palette) p = 0;
            for (int k = 0; k < (attr & PIECE_BIG ? 4 : 1); k++) {
                int at = attr & PIECE_BIG ? t + k : 4 * (int)s->big + t;
                if (at < tiles && row[at] == 0xFF) row[at] = p;
            }
        }
    }
    for (int i = 0; i < tiles; i++) if (row[i] == 0xFF) row[i] = 0;
}
static bool sheet_frames_export(const char *folder, const Asset *a, const Sheet *s, char *err, size_t n) {
    int left = 0, top = 0, right = 8, bottom = 8;
    for (int pass = 0; pass < 2; pass++) {
        static Picture p;
        int across = 8, wide = right - left + 2, high = bottom - top + 2;
        if (pass) {
            u16 colour[7 * 16];
            p = picture_new(across * wide, (s->frame_count + across - 1) / across * high);
            for (u32 i = 0; i < 16 * s->palette; i++) colour[i] = get16(rom + s->at + 6 + 2 * i) & 0x7FFF;
            show_palette(&p, colour, 16 * s->palette, true);
        }
        for (int f = 0; f < s->frame_count; f++) {
            u32 list = s->frames + get16(rom + s->frames + 2 + 4 * f);
            for (int i = (get16(rom + s->frames + 4 + 4 * f) & 0x7FFF) - 1; i >= 0; i--) {     /* the first piece is on top */
                const u8 *q = rom + list + 6 * i;
                int x = (s16)get16(q), y = (s16)get16(q + 2), attr = get16(q + 4), size = attr & PIECE_BIG ? 16 : 8;
                if (!pass) {
                    if (x < -128 || y < -128 || x > 128 || y > 128) continue;
                    left = x < left ? x : left; top = y < top ? y : top;
                    right = x + size > right ? x + size : right; bottom = y + size > bottom ? y + size : bottom;
                    continue;
                }
                bool fx = attr & 0x4000, fy = attr & 0x8000;
                for (int k = 0; k < size / 8 * size / 8; k++) {
                    int tx = k % 2, ty = k / 2, t = attr & PIECE_BIG ? (attr & 0x1FF) + (fx ? 1 - tx : tx) + 2 * (fy ? 1 - ty : ty) : 4 * (int)s->big + (attr & 0x1FF);
                    if (t < (int)(4 * s->big + s->small))
                        tile_draw(&p, f % across * wide + 1 + x - left + 8 * tx, f / across * high + 1 + y - top + 8 * ty,
                                  rom + s->at + 6 + 32 * s->palette + 32 * t, 4, 16 * ((attr >> 9 & 7) % (s->palette ? s->palette : 1)), fx, fy, true);
                }
            }
        }
        if (pass) {
            char path[PATH];
            snprintf(path, sizeof path, "%s/%s_frames.png", folder, a->name);
            bool ok = png_write(path, &p, err, n);
            picture_free(&p);
            return ok;
        }
    }
    return true;
}
static bool sheet_export(const char *folder, const Asset *a, char *err, size_t n) {
    Sheet s;
    char path[PATH];
    u16 colour[7][16];
    static u8 row[4 * 512 + 2048];
    if (!sheet_open(rom, NULL, sheet_find(rom, a), &s)) return fail(err, n, "%s is damaged.", a->name);
    int tiles = 4 * s.big + s.small;
    Bytes b = { 0 };
    bytes_text(&b, "{\"palettes\": [\n");
    for (u32 i = 0; i < s.palette; i++) {
        for (int k = 0; k < 16; k++) colour[i][k] = get16(rom + s.at + 6 + 32 * i + 2 * k) & 0x7FFF;
        bytes_text(&b, "  "); write_colours(&b, colour[i], 16); bytes_text(&b, i + 1 < s.palette ? ",\n" : "\n");
    }
    bytes_text(&b, " ],\n \"big_tiles\": %u,\n \"small_tiles\": %u,\n \"frames\": [", s.big, s.small);
    u32 next = 2 + 4 * s.frame_count;
    bool ok = true;
    for (int f = 0; ok && f < s.frame_count; f++) {
        u32 at = get16(rom + s.frames + 2 + 4 * f), count = get16(rom + s.frames + 4 + 4 * f);
        int same = -1;
        for (int k = 0; at != next && k < f && same < 0; k++) if (get16(rom + s.frames + 2 + 4 * k) == at && get16(rom + s.frames + 4 + 4 * k) == count) same = k;
        bytes_text(&b, "%s\n  {", f ? "," : "");
        if (same >= 0) { bytes_text(&b, "\"same_as\": %d}", same); continue; }
        if (at != next) ok = fail(err, n, "%s: frame %d is not where it should be.", a->name, f);
        bytes_text(&b, "\"front\": %s, \"pieces\": [", count & 0x8000 ? "true" : "false");
        for (u32 i = 0; i < (count & 0x7FFF); i++) {
            const u8 *q = rom + s.frames + at + 6 * i;
            u16 attr = get16(q + 4);
            bool big = attr & PIECE_BIG;
            if (big && attr & 3) ok = fail(err, n, "%s: frame %d has a piece out of line.", a->name, f);
            bytes_text(&b, "%s\n    {\"x\": %d, \"y\": %d, \"size\": %d, \"tile\": %d, \"palette\": %d, \"flip_x\": %s, \"flip_y\": %s, \"bit12\": %d}", i ? "," : "", (s16)get16(q), (s16)get16(q + 2),
                       big ? 16 : 8, big ? (attr & 0x1FF) / 4 : attr & 0x1FF, attr >> 9 & 7, attr & 0x4000 ? "true" : "false", attr & 0x8000 ? "true" : "false", attr >> 12 & 1);
        }
        bytes_text(&b, "]}");
        next = at + 6 * (count & 0x7FFF);
    }
    bytes_text(&b, "]}\n");
    snprintf(path, sizeof path, "%s/%s.json", folder, a->name);
    ok = ok && file_write(path, &b, err, n);
    bytes_free(&b);
    if (!ok) return false;

    Picture p = picture_new(SHEET_WIDE, sheet_height(&s));
    show_palette(&p, colour[0], 16 * s.palette, true);
    sheet_palettes(&s, row);
    for (int i = 0; i < tiles; i++) {
        int x, y;
        sheet_place(&s, i, &x, &y);
        tile_draw(&p, x, y, rom + s.at + 6 + 32 * s.palette + 32 * i, 4, 16 * row[i], false, false, false);
    }
    snprintf(path, sizeof path, "%s/%s.png", folder, a->name);
    ok = png_write(path, &p, err, n) && sheet_frames_export(folder, a, &s, err, n);
    picture_free(&p);
    return ok;
}

static bool number_of(const JsonFile *f, const Json *j, const char *key, long low, long high, long *out, char *err, size_t n) {
    return json_int(json_get(j, key), low, high, out) || fail(err, n, "%s: \"%s\" must be a whole number from %ld to %ld.", f->path, key, low, high);
}
static bool yes(const Json *j, const char *key) { const Json *v = json_get(j, key); return v && v->type == J_BOOL && v->number; }
static bool sheet_parse(const char *folder, const Asset *a, const JsonFile *f, Bytes *out, char *err, size_t n) {
    const Json *palettes = json_get(f->root, "palettes"), *frames = json_get(f->root, "frames");
    u16 colour[7][16];
    long big, small;
    if (!palettes || palettes->type != J_LIST || palettes->count < 1 || palettes->count > 7) return fail(err, n, "%s must have 1 to 7 palettes.", f->path);
    if (!frames || frames->type != J_LIST || frames->count > 128) return fail(err, n, "%s must have a list of up to 128 frames.", f->path);
    TRY(number_of(f, f->root, "big_tiles", 0, 128, &big, err, n) && number_of(f, f->root, "small_tiles", 0, 512, &small, err, n));
    Sheet s = { .palette = palettes->count, .big = big, .small = small };
    int k = 0;
    for (const Json *j = palettes->first; j; j = j->next) TRY(read_colours(f, j, "each palette", colour[k++], 16, err, n));
    bytes_u16(out, 32 * s.palette); bytes_u16(out, 128 * big); bytes_u16(out, 32 * small);
    for (u32 i = 0; i < 16 * s.palette; i++) bytes_u16(out, colour[i / 16][i % 16]);

    char path[PATH];
    Picture p;
    layered_path(path, folder, "%s.png", a->name);
    TRY(png_read(path, &p, err, n));
    TRY(not_larger(&p, path, SHEET_WIDE, sheet_height(&s), err, n));
    bool ok = true;
    for (int i = 0; ok && i < 4 * big + small; i++) {
        int x, y;
        u8 tile[32];
        sheet_place(&s, i, &x, &y);
        ok = tile_read(&p, path, x, y, 16 * s.palette, (const u16 (*)[16])colour, s.palette, 0, 4, tile, err, n);
        if (ok) bytes_add(out, tile, 32);
    }
    picture_free(&p);
    if (!ok) return false;

    Bytes pieces = { 0 };
    u16 at[128], counts[128];
    u32 list = 2 + 4 * frames->count;
    k = 0;
    for (const Json *j = frames->first; j && ok; j = j->next, k++) {
        const Json *all = json_get(j, "pieces");
        long same;
        if (json_get(j, "same_as")) {
            ok = number_of(f, j, "same_as", 0, k - 1, &same, err, n);
            if (ok) { at[k] = at[same]; counts[k] = counts[same]; }
            continue;
        }
        if (!all || all->type != J_LIST || all->count > 128) { ok = fail(err, n, "%s: frame %d must have a list of up to 128 pieces.", f->path, k); break; }
        at[k] = list + pieces.size;
        counts[k] = all->count | (yes(j, "front") ? 0x8000 : 0);
        for (const Json *q = all->first; q && ok; q = q->next) {
            long x, y, size, tile, palette, bit;
            ok = number_of(f, q, "x", -256, 255, &x, err, n) && number_of(f, q, "y", -256, 255, &y, err, n) && number_of(f, q, "size", 8, 16, &size, err, n);
            ok = ok && ((size != 12 && size % 8 == 0) || fail(err, n, "%s: the size of a piece is 8 or 16.", f->path));
            ok = ok && number_of(f, q, "tile", 0, (size == 16 ? big : small) - 1, &tile, err, n) && number_of(f, q, "palette", 0, 7, &palette, err, n) && number_of(f, q, "bit12", 0, 1, &bit, err, n);
            if (!ok) break;
            bytes_u16(&pieces, x); bytes_u16(&pieces, y);
            bytes_u16(&pieces, (size == 16 ? tile * 4 | PIECE_BIG : tile) | palette << 9 | bit << 12 | (yes(q, "flip_x") ? 0x4000 : 0) | (yes(q, "flip_y") ? 0x8000 : 0));
        }
        if (ok && list + pieces.size > 0xFFFF) ok = fail(err, n, "%s has too many pieces.", f->path);
    }
    if (ok) {
        bytes_u16(out, frames->count);
        for (int i = 0; i < frames->count; i++) { bytes_u16(out, at[i]); bytes_u16(out, counts[i]); }
        bytes_add(out, pieces.data, pieces.size);
    }
    bytes_free(&pieces);
    return ok;
}
static bool sheet_build(const char *folder, const Asset *a, Bytes *out, char *err, size_t n) {
    char path[PATH];
    JsonFile f;
    layered_path(path, folder, "%s.json", a->name);
    TRY(json_read(path, &f, err, n));
    bool ok = sheet_parse(folder, a, &f, out, err, n);
    json_free(&f);
    return ok;
}

/* ================================================ numbers and texts ================================================ */
/* palettes.json, objects.json (the records), texts.json (cells), replays.json, fixed.json: { "name": ... } for each entry */

enum { F_PALETTES, F_OBJECTS, F_TEXTS, F_REPLAYS, F_FIXED, FILES };
static const char *const file_name[FILES] = { "palettes", "objects", "texts", "replays", "fixed" };
static int file_of(const Asset *a) {
    switch (a->kind) {
    case A_PALETTE: return F_PALETTES;
    case A_RECORD: return F_OBJECTS;
    case A_CELLS: case A_MENUTEXT: case A_STAFFROLL: return F_TEXTS;
    case A_REPLAY: return F_REPLAYS;
    case A_TABLE: case A_BACKDROPS: case A_FIELDLIST: case A_REPLAYLIST: case A_TUTORIAL: case A_WAVEINFO: return F_FIXED;
    case A_SHEET: return a->check ? F_FIXED : -1;
    default: return -1;
    }
}
/* how the numbers of an entry without named fields are written */
static void number_form(const Asset *a, Field *f, int *across) {
    char type[400];
    *f = (Field){ .type = 'u', .bits = a->kind == A_CELLS || a->kind == A_STAFFROLL ? 16 : 8 };
    if (a->kind == A_TABLE && asset_text(a, "type", type)) { f->type = type[0]; f->bits = atoi(type + 1); }
    *across = asset_number(a, "cols", 16);
}
static void number_write(Bytes *b, const Field *f, const u8 *p) {
    int v = f->bits == 8 ? f->type == 's' ? (s8)p[0] : p[0] : f->bits == 24 ? (int)get24(p) : f->type == 's' ? (s16)get16(p) : get16(p);
    if (f->type == 'x' || f->type == 'h') bytes_text(b, "\"$%0*X\"", f->bits / 4, v); else bytes_text(b, "%d", v);
}
static bool number_read(const char *path, const Asset *a, const Field *f, const Json *j, u8 *out, char *err, size_t n) {
    long v, low = f->type == 's' ? -(1L << (f->bits - 1)) : 0, high = (1L << (f->type == 's' ? f->bits - 1 : f->bits)) - 1;
    if (!json_int(j, low, high, &v)) return fail(err, n, "%s: %s%s%s must be whole numbers from %ld to %ld.", path, a->name, f->name[0] ? ", " : "", f->name, low, high);
    for (int i = 0; i < f->bits / 8; i++) out[i] = v >> 8 * i;
    return true;
}

static const char *const button_name[8] = { "right", "left", "down", "up", "l", "bit5", "a", "b" };       /* c/kernel.c, pack_buttons */

static void entry_write(Bytes *b, const Asset *a) {
    const u8 *p = rom + a->at;
    if (a->kind == A_PALETTE) {
        u16 colour[16];
        palette_of(rom, a->name + strlen("palettes/"), colour);
        write_colours(b, colour, 16);
    } else if (a->kind == A_RECORD) {
        char list[400];
        const char *q = list;
        Field f;
        u32 i = 0;
        asset_text(a, "fields", list);
        bytes_text(b, "{");
        while (i < a->size && field_next(&q, &f)) {
            if (strcmp(f.name, "sprites")) {
                bytes_text(b, "%s\"%s\": %s", i ? ", " : "", f.name, f.times > 1 ? "[" : "");
                for (int k = 0; k < f.times; k++) { if (k) bytes_text(b, ", "); number_write(b, &f, p + i + k * f.bits / 8); }
                bytes_text(b, f.times > 1 ? "]" : "");
            }
            i += f.bits / 8 * f.times;
        }
        bytes_text(b, "}");
    } else if (a->kind == A_REPLAY) {
        bytes_text(b, "[");
        for (int i = 0; ; i += 2) {
            if (i && !get16(p + i)) break;
            bytes_text(b, "%s[\"", i ? ", " : "");
            bool any = false;
            for (int k = 0; k < 8; k++) if (p[i] >> k & 1) { bytes_text(b, "%s%s", any ? "+" : "", button_name[k]); any = true; }
            bytes_text(b, "\", %d]", p[i + 1]);
            if (i && !p[i + 1]) break;                   /* one ends with a button that is held until the stage is over */
        }
        bytes_text(b, "]");
    } else {
        Field f;
        int across;
        number_form(a, &f, &across);
        bytes_text(b, "[");
        for (u32 i = 0; i < a->size; i += f.bits / 8) {
            int k = i / (f.bits / 8);
            bytes_text(b, "%s%s", i ? ", " : "", k % across || (int)a->size * 8 / f.bits <= across ? "" : "\n    ");
            number_write(b, &f, p + i);
        }
        bytes_text(b, "]");
    }
}
static bool entry_read(const JsonFile *file, const Asset *a, const Json *j, Image *m, char *err, size_t n) {
    static u8 data[8192];
    const char *path = file->path;
    if (!j) return fail(err, n, "%s: %s is missing.", path, a->name);
    memset(data, 0, sizeof data);
    if (a->kind == A_PALETTE) {
        u16 colour[16];
        TRY(read_colours(file, j, a->name, colour, 16, err, n));
        for (int i = 0; i < 16; i++) put16(data + 2 * i, colour[i] ^ (asset_number(a, "negative", 0) ? 0x7FFF : 0));
    } else if (a->kind == A_RECORD) {
        char list[400];
        const char *q = list;
        Field f;
        u32 i = 0;
        asset_text(a, "fields", list);
        while (i < a->size && field_next(&q, &f)) {
            const Json *v = json_get(j, f.name), *e = v && f.times > 1 ? v->first : v;
            if (strcmp(f.name, "sprites"))
                for (int k = 0; k < f.times; k++, e = e ? e->next : NULL) TRY(number_read(path, a, &f, e, data + i + k * f.bits / 8, err, n));
            i += f.bits / 8 * f.times;
        }
    } else if (a->kind == A_REPLAY) {
        u32 i = 0;
        if (j->type != J_LIST || !j->count) return fail(err, n, "%s: %s must be a list.", path, a->name);
        for (const Json *run = j->first; run; run = run->next, i += 2) {
            const Json *keys = run->type == J_LIST ? run->first : NULL;
            long frames;
            if (!keys || keys->type != J_TEXT || !json_int(keys->next, i && run->next ? 1 : 0, 255, &frames))
                return fail(err, n, "%s: %s is a list of [\"buttons\", frames], with 1 to 255 frames.", path, a->name);
            if (i + 2 > a->size - (asset_number(a, "open", 0) || !frames ? 0 : 2)) return fail(err, n, "%s: %s is too long.", path, a->name);
            for (const char *t = keys->text; *t; ) {
                size_t w = strcspn(t, "+");
                int k = 0;
                while (k < 8 && (strlen(button_name[k]) != w || strncmp(button_name[k], t, w))) k++;
                if (k == 8) return fail(err, n, "%s: %s has a button without a meaning: %s.", path, a->name, keys->text);
                data[i] |= 1 << k;
                t += w + (t[w] == '+');
            }
            data[i + 1] = frames;
        }
    } else {
        Field f;
        int across;
        number_form(a, &f, &across);
        if (j->type != J_LIST || j->count != (int)(a->size / (f.bits / 8))) return fail(err, n, "%s: %s must be a list of %u numbers.", path, a->name, a->size / (f.bits / 8));
        u32 i = 0;
        for (const Json *e = j->first; e; e = e->next, i += f.bits / 8) TRY(number_read(path, a, &f, e, data + i, err, n));
    }
    image_put(m, a->at, data, a->size);
    return true;
}

static bool numbers_export(const char *folder, int file, char *err, size_t n) {
    char path[PATH];
    Bytes b = { 0 };
    bytes_text(&b, "{");
    for (int i = 0; i < asset_count; i++) {
        if (file_of(&assets[i]) != file) continue;
        bytes_text(&b, "%s\n  \"%s\": ", b.size > 1 ? "," : "", assets[i].name);
        entry_write(&b, &assets[i]);
    }
    if (file == F_FIXED) {
        static u16 far[65536];
        int count = far_indices(far);
        bytes_text(&b, ",\n  \"maths/far_angles\": [");
        for (int i = 0; i < count; i++) bytes_text(&b, "%s[%d,%d]", !i ? "" : i % 12 ? ", " : ",\n    ", far[i], rom[rom_offset(0x808E05 + far[i])]);
        bytes_text(&b, "]");
        for (int l = 0; l < loose_count; l++) {
            bytes_text(&b, ",\n  \"%s\": [", loose[l].name);
            for (int i = 0; i < loose[l].count; i++) bytes_text(&b, "%s%d", i ? ", " : "", rom[loose[l].at + i * loose[l].step]);
            bytes_text(&b, "]");
        }
    }
    bytes_text(&b, "\n}\n");
    snprintf(path, sizeof path, "%s/%s.json", folder, file_name[file]);
    bool ok = file_write(path, &b, err, n);
    bytes_free(&b);
    return ok;
}
static bool far_read(const JsonFile *f, Image *m, char *err, size_t n) {
    const Json *angles = json_get(f->root, "maths/far_angles");
    bool ok = angles && angles->type == J_LIST;
    long index, v;
    for (const Json *j = ok ? angles->first : NULL; j && ok; j = j->next) {
        ok = j->type == J_LIST && j->count == 2 && json_int(j->first, 257, 65535, &index) && json_int(j->first->next, 0, 255, &v);
        if (ok) { m->angle_known[index] = 1; m->angle[index] = v; }
    }
    int i = 0;
    for (int l = 0; l < loose_count && ok; l++) {
        const Json *list = json_get(f->root, loose[l].name);
        ok = list && list->type == J_LIST && list->count == loose[l].count;
        for (const Json *j = ok ? list->first : NULL; j && ok; j = j->next) { ok = json_int(j, 0, 255, &v); if (ok) m->loose[i++] = v; }
    }
    return ok || fail(err, n, "%s: maths/far_angles or one of the lists after it is damaged.", f->path);
}
static bool numbers_build(const char *folder, int file, Image *m, char *err, size_t n) {
    char path[PATH];
    JsonFile f;
    layered_path(path, folder, "%s.json", file_name[file]);
    TRY(json_read(path, &f, err, n));
    bool ok = true;
    for (int i = 0; ok && i < asset_count; i++) if (file_of(&assets[i]) == file) ok = entry_read(&f, &assets[i], json_get(f.root, assets[i].name), m, err, n);
    if (ok && file == F_FIXED) ok = far_read(&f, m, err, n);
    json_free(&f);
    return ok;
}

/* ================================================ all of it ================================================ */

static const char *const folders[] = { "", "/graphics", "/themes", "/stages", "/stages/tiles", "/sprites", "/sound" };

bool assets_export(const char *folder, char *err, size_t n) {
    char path[PATH];
    if (strlen(folder) > 1000) return fail(err, n, "The name of the folder is too long.");
    files_in_bulk = true;
    for (size_t i = 0; i < sizeof folders / sizeof *folders; i++) {
        snprintf(path, sizeof path, "%s%s", folder, folders[i]);
        if (!folder_create(path)) return fail(err, n, "The folder %s cannot be made.", path);
    }
    Theme *themes = calloc(THEMES, sizeof *themes);
    Usage *u = calloc(1, sizeof *u);
    bool ok = themes && u;
    themes_unpack(themes);
    static StageMap s;
    for (int id = 0; id < FIELD_COUNT; id++) {
        stage_unpack(id, &s);
        count_usage(&s, theme_file(rom[stage_header_at(rom, id) + 3] % THEMES), u);
    }
    for (int i = 0; ok && i < FILES; i++) ok = numbers_export(folder, i, err, n);
    for (int t = 0; ok && t < THEMES; t++) if (theme_file(t) == t) ok = theme_export(folder, &themes[t], u, t, err, n);
    ok = ok && terrain_export(folder, err, n);
    for (int i = 0; ok && i < asset_count; i++) {
        const Asset *a = &assets[i];
        if (a->kind == A_GFX) ok = gfx_export(folder, themes, a, err, n);
        if (a->kind == A_SHEET && !a->check) ok = sheet_export(folder, a, err, n);
        if (a->kind == A_MAP) ok = stage_export(folder, themes, strtol(a->name + strlen("stages/"), NULL, 16), err, n);
    }
    ok = ok && sound_export(folder, err, n);
    files_in_bulk = false;
    free(themes); free(u);
    return ok;
}

/* Packed things go back to their old places if they fit, the others into the space that the pak has free: the places of the ROM's
 * program and the unused end of the last bank. */
typedef struct { const Asset *a; Bytes data; u32 at; } Blob;
static int bigger_first(const void *a, const void *b) {
    const Blob *x = *(const Blob *const *)a, *y = *(const Blob *const *)b;
    return x->data.size != y->data.size ? (x->data.size < y->data.size ? 1 : -1) : (x->a > y->a) - (x->a < y->a);
}
static bool blobs_place(Image *m, Blob *blob, int count, char *err, size_t n) {
    static u8 fixed[ROM_SIZE], taken[ROM_SIZE];
    memcpy(fixed, m->have, sizeof fixed);
    static u16 far[65536];
    for (int i = 0, k = far_indices(far); i < k; i++) fixed[rom_offset(0x808E05 + far[i])] = 1;
    for (int l = 0; l < loose_count; l++) for (int i = 0; i < loose[l].count; i++) fixed[loose[l].at + i * loose[l].step] = 1;
    for (int i = 0; i < asset_count; i++) if (assets[i].kind == A_BLANK || assets[i].kind == A_THEMES) memset(fixed + assets[i].at, 1, assets[i].size);
    Blob **order = calloc(count + 1, sizeof *order);
    if (!order) return fail(err, n, "There is not enough memory.");
    for (int i = 0; i < count; i++) order[i] = &blob[i];
    /* What still fits stays where it was. If there is no room for the rest then, all of them are laid out anew, the biggest first. */
    const Blob *homeless = NULL;
    for (int pass = 0; pass < 2; pass++) {
        homeless = NULL;
        memcpy(taken, fixed, sizeof taken);
        if (pass) qsort(order, count, sizeof *order, bigger_first);
        for (int i = 0; i < count; i++) {
            blob[i].at = !pass && blob[i].data.size <= blob[i].a->size ? blob[i].a->at : 0;
            if (blob[i].at) memset(taken + blob[i].at, 1, blob[i].data.size);
        }
        for (int i = 0; i < count && !homeless; i++) {
            Blob *b = order[i];
            size_t size = b->data.size, run = 0;
            if (b->at) continue;
            for (u32 at = ROM_SIZE; !b->at && at-- > 1; ) if ((run = taken[at] ? 0 : run + 1) == size) b->at = at;
            if (b->at) memset(taken + b->at, 1, size); else homeless = b;
        }
        if (!homeless) break;
    }
    free(order);
    if (homeless) return fail(err, n, "There is no room left for %s (%zu bytes packed). Something else must become simpler.", homeless->a->name, homeless->data.size);
    for (int i = 0; i < count; i++) image_put(m, blob[i].at, blob[i].data.data, blob[i].data.size);
    /* what points to them */
    for (int i = 0; i < count; i++) {
        const Asset *a = blob[i].a;
        u8 to[3];
        char list[400];
        put24(to, rom_address(blob[i].at));
        if (a->kind == A_MAP) image_put(m, stage_header_at(m->rom, strtol(a->name + strlen("stages/"), NULL, 16)), to, 3);
        if (a->kind == A_TILESET) {
            asset_text(a, "themes", list);
            for (char *p = strtok(list, ","); p; p = strtok(NULL, ",")) image_put(m, THEME_LIST + 8 * atoi(p) + (strstr(a->params, "part=b") ? 3 : 0), to, 3);
        }
        for (int k = 0; a->kind == A_SHEET && k < asset_count; k++)
            if (assets[k].kind == A_RECORD && asset_text(&assets[k], "sheet", list) && !strcmp(list, strchr(a->name, '/') + 1))
                image_put(m, assets[k].at + (assets[k].name[0] == 'm' ? 10 : 8), to, 3);
    }
    return true;
}

/* so many bytes in a row that nothing uses, in from..to; 0 = there are none */
static u32 room_for(const Image *m, u32 from, u32 to, size_t size) {
    static u16 far[65536];
    static u8 fixed[ROM_SIZE];
    memcpy(fixed, m->have, sizeof fixed);
    for (int i = 0, k = far_indices(far); i < k; i++) fixed[rom_offset(0x808E05 + far[i])] = 1;
    for (int l = 0; l < loose_count; l++) for (int i = 0; i < loose[l].count; i++) fixed[loose[l].at + i * loose[l].step] = 1;
    for (int i = 0; i < asset_count; i++) if (assets[i].kind == A_BLANK) memset(fixed + assets[i].at, 1, assets[i].size);
    size_t run = 0;
    for (u32 at = to; at-- > from; ) if ((run = fixed[at] ? 0 : run + 1) == size) return at;
    return 0;
}

/* Stages for the ids that the game has none for: only mods have them. Their headers go into free places of bank $81. */
bool stage_spare(int id) {
    char name[20];
    snprintf(name, sizeof name, "stages/%02X", id);
    return id >= 0 && id < FIELD_COUNT && !asset_find(A_MAP, name);
}
typedef struct { bool there; FieldHeader header; Bytes packed; } Extra;
static bool extra_parse(const char *folder, int id, Extra *e, Usage *u, char *err, size_t n) {
    static Stage s;
    char path[LAYER_NAME];
    JsonFile f;
    layered_path(path, folder, "stages/%02X.tmj", id);
    if (!stage_spare(id) || !file_exists(path)) return true;
    TRY(json_read(path, &f, err, n));
    bool ok = stage_parse(&f, &s, u, err, n);
    json_free(&f);
    if (!ok) return false;
    e->there = true;
    e->header = s.header;
    lz_pack((const u8 *)&s.map, MAP_BYTES, &e->packed);
    return true;
}
static bool stage_place(Image *m, int id, FieldHeader h, const Bytes *packed, char *err, size_t n) {
    u32 map = room_for(m, 0, ROM_SIZE, packed->size), header;
    if (map) image_put(m, map, packed->data, packed->size);
    header = !map ? 0 : stage_spare(id) ? room_for(m, 0x8000, 0x10000, sizeof h) : stage_header_at(m->rom, id);
    if (!header) return fail(err, n, "There is no room left for stage %02X (%zu bytes packed). Something else must become simpler.", id, packed->size);
    u8 to[2];
    put24(h.map, rom_address(map));
    image_put(m, header, (const u8 *)&h, sizeof h);
    put16(to, 0x8000 | (header & 0x7FFF));
    if (stage_spare(id)) image_put(m, STAGE_LIST + 2 * id, to, 2);
    return true;
}

static bool folder_image(const char *folder, Image *m, char *err, size_t n) {
    if (strlen(folder) > 1000) return fail(err, n, "The name of the folder is too long.");
    Theme *themes = calloc(THEMES, sizeof *themes);
    Usage *u = calloc(1, sizeof *u);
    Blob *blob = calloc(asset_count, sizeof *blob);
    int count = 0;
    static Extra extra[FIELD_COUNT];
    memset(extra, 0, sizeof extra);
    bool ok = m && themes && u && blob;
    static const u8 zeros[8 * THEMES];
    image_put(m, THEME_LIST, zeros, sizeof zeros);
    for (int i = FILES - 1; ok && i >= 0; i--) ok = numbers_build(folder, i, m, err, n);             /* the fixed ones first: the lists */
    for (int t = 0; ok && t < THEMES; t++) if (theme_file(t) == t) ok = theme_colours_build(folder, &themes[t], t, err, n);
    for (int i = 0; ok && i < asset_count; i++) {
        const Asset *a = &assets[i];
        if (a->kind != A_MAP) continue;
        blob[count].a = a;
        ok = stage_build(folder, strtol(a->name + strlen("stages/"), NULL, 16), m, u, &blob[count++].data, err, n);
    }
    for (int id = 0; ok && id < FIELD_COUNT; id++) ok = extra_parse(folder, id, &extra[id], u, err, n);
    for (int t = 0; ok && t < THEMES; t++) if (theme_file(t) == t) ok = theme_tiles_build(folder, &themes[t], u, t, err, n);
    for (int i = 0; ok && i < asset_count; i++) {
        const Asset *a = &assets[i];
        if (a->kind == A_GFX) ok = gfx_build(folder, themes, a, m, err, n);
        if (a->kind == A_SHEET && !a->check) { blob[count].a = a; ok = sheet_build(folder, a, &blob[count++].data, err, n); }
        if (a->kind == A_TILESET) {
            const Theme *t = &themes[a->name[strlen("themes/theme")] - '0'];
            static u8 part[THEME_A_BYTES];
            bool b = strstr(a->params, "part=b");
            for (int k = 0; !b && k < ROWS * 16; k++) put16(part + 2 * k, t->colour[k / 16][k % 16]);
            memcpy(part + (b ? 0 : 480), t->tile[b ? 1024 : 0], 0x8000);
            blob[count].a = a;
            lz_pack(part, b ? THEME_B_BYTES : THEME_A_BYTES, &blob[count++].data);
        }
    }
    for (int i = 0; ok && i < asset_count; i++)          /* the sheets without pictures stay where they are */
        for (int k = 0; assets[i].kind == A_SHEET && assets[i].check && k < asset_count; k++) {
            char name[400];
            if (assets[k].kind == A_RECORD && asset_text(&assets[k], "sheet", name) && !strcmp(name, strchr(assets[i].name, '/') + 1))
                put24(m->rom + assets[k].at + (assets[k].name[0] == 'm' ? 10 : 8), rom_address(assets[i].at));
        }
    ok = ok && sound_build(folder, m, err, n) && blobs_place(m, blob, count, err, n);
    for (int id = 0; id < FIELD_COUNT; id++) {
        ok = ok && (!extra[id].there || stage_place(m, id, extra[id].header, &extra[id].packed, err, n));
        bytes_free(&extra[id].packed);
    }
    ok = ok && image_check(m, err, n);
    for (int i = 0; i < count; i++) bytes_free(&blob[i].data);
    free(blob); free(u); free(themes);
    return ok;
}

bool assets_build(const char *folder, const char *pak, char *err, size_t n) {
    Image *m = calloc(1, sizeof *m);
    file_layers(NULL, 0);
    bool ok = m && folder_image(folder, m, err, n) && image_save(m, pak, err, n);
    free(m);
    return ok;
}
bool assets_load_folder(const char *folder, const char *const *mods, int count, char *err, size_t n) {
    Image *m = calloc(1, sizeof *m);
    file_layers(mods, count);
    bool ok = m && folder_image(folder, m, err, n);
    file_layers(NULL, 0);
    if (ok) image_use(m);
    free(m);
    return ok;
}

/* ================================================ stages one by one, for the editor (stage.h) ================================================ */

static Theme *the_themes(void) {                         /* of the loaded assets, until others are loaded */
    static Theme *themes;
    static unsigned of;
    if (!themes) themes = calloc(THEMES, sizeof *themes);
    else if (of == images_used) return themes;
    themes_unpack(themes);
    of = images_used;
    return themes;
}
static void doc_from_map(StageDoc *d, const FieldHeader *h, const StageMap *s) {
    u16 tile[1024];
    stage_tiles(s, tile);
    d->header = *h;
    memcpy(d->terrain, s->terrain, sizeof d->terrain);
    memcpy(d->palettes, s->info + 0x102, sizeof d->palettes);
    for (int i = 0; i < STAGE_CELLS; i++) {
        u16 w = s->cell[i];
        int row = (w >> 10 & 7) - 2;
        d->art[i] = !w || row < 0 ? (Art){ 0 } : (Art){ tile[w & 0x3FF], ((s->info[0x102 + row] - 1) & 15) + 1,
            (w & CELL_FRONT ? ART_FRONT : 0) | (w & CELL_FLIP_X ? ART_FLIP_X : 0) | (w & CELL_FLIP_Y ? ART_FLIP_Y : 0) };
    }
}
static bool doc_to_map(const StageDoc *d, StageMap *s, char *err, size_t n) {
    u8 used[THEME_TILES] = { 0 }, slot[16] = { 0 };
    int palettes = 0, count = 0, rank[THEME_TILES], blank = -1;
    static const u8 nothing[32];
    const Theme *t = &the_themes()[d->header.theme % THEMES];
    memset(s, 0, sizeof *s);
    memcpy(s->terrain, d->terrain, sizeof s->terrain);
    u8 *list = s->info + 0x102, wanted[16] = { 0 };
    for (int i = 0; i < STAGE_CELLS; i++) wanted[d->art[i].palette & 15] = 1;
    for (int i = 0; i < BLOCKS; i++) {
        int p = d->palettes[i] & 15;
        if (p && wanted[p] && !slot[p]) { list[i] = p; slot[p] = i + 1; }
    }
    for (int i = 0; i < STAGE_CELLS; i++) {
        const Art *a = &d->art[i];
        if (!a->palette) continue;
        if (!slot[a->palette & 15]) {
            while (palettes < BLOCKS && list[palettes]) palettes++;
            if (palettes == BLOCKS) return fail(err, n, "Too many colours: a stage can use %d of its theme's palettes at once, and this one needs more. Use fewer kinds of blocks and decoration.", BLOCKS);
            list[palettes] = a->palette;
            slot[a->palette & 15] = palettes + 1;
        }
        used[a->tile % THEME_TILES] = 1;
    }
    for (int i = 0; i < BLOCKS; i++) if (!list[i]) list[i] = d->palettes[i] ? d->palettes[i] : 1;
    for (int i = 0; i < THEME_TILES && blank < 0; i++) if (!memcmp(t->tile[i], nothing, 32)) blank = i;       /* the first in the list is what empty cells show */
    for (int i = 0; i < blank; i++) if (used[i]) return fail(err, n, "Tile %d of the theme cannot be used in a stage.", i);
    used[blank < 0 ? 0 : blank] = 1;
    for (int i = 0; i < THEME_TILES; i++) if (used[i]) { rank[i] = count++; s->info[2 + i / 8] |= 1 << (i & 7); }
    if (count > 1000) return fail(err, n, "Too many different tiles: %d, and about 900 are the most.", count);
    put16(s->info, count);
    for (int i = 0; i < STAGE_CELLS; i++) {
        const Art *a = &d->art[i];
        if (a->palette) s->cell[i] = rank[a->tile % THEME_TILES] | (slot[a->palette & 15] + 1) << 10 | (a->flags & ART_FRONT ? CELL_FRONT : 0)
                                     | (a->flags & ART_FLIP_X ? CELL_FLIP_X : 0) | (a->flags & ART_FLIP_Y ? CELL_FLIP_Y : 0);
    }
    return true;
}
bool stage_from_game(int id, StageDoc *d) {
    static StageMap s;
    stage_free(d);
    if (stage_spare(id) && stage_header_at(rom, id) == stage_header_at(rom, 0)) return false;
    stage_unpack(id, &s);
    doc_from_map(d, (const FieldHeader *)(rom + stage_header_at(rom, id)), &s);
    return true;
}
bool stage_read(const char *path, StageDoc *d, char *err, size_t n) {
    static Stage s;
    static Usage u;
    JsonFile f;
    TRY(json_read(path, &f, err, n));
    bool ok = stage_parse(&f, &s, &u, err, n);
    if (ok) {
        stage_free(d);
        doc_from_map(d, &s.header, &s.map);
        const char *notes = property_text(&f, "editor");
        if (*notes && (d->notes = malloc(strlen(notes) + 1))) strcpy(d->notes, notes);
    }
    json_free(&f);
    return ok;
}
bool stage_write(const char *path, const StageDoc *d, char *err, size_t n) {
    static StageMap s;
    return doc_to_map(d, &s, err, n) && stage_file(path, &d->header, &s, "../../../assets/stages/tiles", d->notes, err, n);
}
void stage_free(StageDoc *d) { free(d->notes); d->notes = NULL; }

/* The stage in a copy of everything, and that is checked as a whole */
static bool doc_image(const StageDoc *d, int id, Image *m, char *err, size_t n) {
    static StageMap s;
    Bytes packed = { 0 };
    FieldHeader h = d->header;
    if (!image_loaded(m)) return fail(err, n, "There is no game yet.");
    TRY(doc_to_map(d, &s, err, n));
    lz_pack((const u8 *)&s, MAP_BYTES, &packed);
    bool ok = stage_place(m, id, h, &packed, err, n) && image_check(m, err, n);
    bytes_free(&packed);
    return ok;
}
bool stage_check(const StageDoc *d, char *err, size_t n) {
    Image *m = malloc(sizeof *m);
    bool ok = m && doc_image(d, 0, m, err, n);
    free(m);
    return ok;
}
static Image *before_put;
bool stage_put(const StageDoc *d, int id, char *err, size_t n) {
    Image *m = malloc(sizeof *m);
    bool ok = m && doc_image(d, id, m, err, n);
    if (ok) {
        if (!before_put && (before_put = malloc(sizeof *before_put))) image_loaded(before_put);
        image_use(m);
        images_used--;                                   /* the themes are still the same */
        if (before_put) image_keep(before_put);          /* the next one is put into the game as it was */
    }
    free(m);
    return ok;
}
void stage_undo_put(void) {
    if (!before_put) return;
    image_use(before_put);
    images_used--;
    free(before_put);
    before_put = NULL;
}

/* ---- pictures ---- */
static u32 shown(u16 c) { return 0xFF000000 | rgb(c); }
void stage_theme(int theme, StageTheme *out) {
    const Theme *t = &the_themes()[theme % THEMES];
    for (int p = 0; p < ROWS; p++) for (int i = 0; i < 16; i++) out->argb[p][i] = i ? shown(t->colour[p][i]) : 0;
    for (int k = 0; k < THEME_TILES; k++)
        for (int i = 0; i < 64; i++) {
            const u8 *row = t->tile[k] + i / 8 * 2;
            int bit = 7 - i % 8;
            out->pixel[k][i] = (row[0] >> bit & 1) | (row[1] >> bit & 1) << 1 | (row[16] >> bit & 1) << 2 | (row[17] >> bit & 1) << 3;
        }
    u16 colour[16];
    palette_of(rom, "backdrop", colour);
    u32 backdrop = rom_offset(get24(rom + 0x645B + 4 * (theme % THEMES)));
    for (int y = 0; y < 224; y++)
        for (int x = 0; x < 512; x++) {
            int bx = x % 256 / 8, by = y / 8, k = bx / 16 * 448 + by * 16 + bx % 16, bit = 7 - x % 8;
            const u8 *row = rom + (backdrop + 32 * k) % ROM_SIZE + y % 8 * 2;
            out->backdrop[y][x] = shown(colour[(row[0] >> bit & 1) | (row[1] >> bit & 1) << 1 | (row[16] >> bit & 1) << 2 | (row[17] >> bit & 1) << 3]);
        }
}
static void picture_tile(StagePicture *p, int x, int y, const u8 *tile, const u16 *colour, bool fx, bool fy) {
    for (int i = 0; i < 64; i++) {
        const u8 *row = tile + i / 8 * 2;
        int bit = 7 - i % 8, c = (row[0] >> bit & 1) | (row[1] >> bit & 1) << 1 | (row[16] >> bit & 1) << 2 | (row[17] >> bit & 1) << 3;
        int to_x = x + (fx ? 7 - i % 8 : i % 8), to_y = y + (fy ? 7 - i / 8 : i / 8);
        if (c && to_x >= 0 && to_y >= 0 && to_x < p->w && to_y < p->h) p->argb[to_y * p->w + to_x] = shown(colour[c]);
    }
}
bool stage_picture(bool mover, int class, int frame, StagePicture *p) {
    u32 at = mover ? 0x10000 | get16(rom + MOVER_LIST + 2 * (class & 63)) % 0x8000 : 0x8000 | get16(rom + OBJECT_LIST + 2 * (class & 63)) % 0x8000;
    u32 sheet = get24(rom + at + (mover ? 10 : 8));
    Sheet s;
    *p = (StagePicture){ 0 };
    if (!(sheet & 0x8000) || !sheet_open(rom, NULL, rom_offset(sheet), &s) || !s.frame_count) return false;
    int choice = rom[at + (mover ? 13 : 11)] >> 4;     /* a second set of colours for the same animal */
    if (frame < 0) frame = mover ? rom[at + 14] : 0;  /* the one it begins with */
    frame %= (int)s.frame_count;
    u32 list = s.frames + get16(rom + s.frames + 2 + 4 * frame);
    int count = get16(rom + s.frames + 4 + 4 * frame) & 0x7FFF, left = 999, top = 999, right = -999, bottom = -999;
    u16 colour[8 * 16] = { 0 };
    for (u32 i = 0; i < 16 * s.palette; i++) colour[i] = get16(rom + s.at + 6 + 2 * i) & 0x7FFF;
    if (!s.palette) palette_of(rom, "girl", colour);
    for (int i = 0; i < count; i++) {
        const u8 *q = rom + list + 6 * i;
        int x = (s16)get16(q), y = (s16)get16(q + 2), size = get16(q + 4) & PIECE_BIG ? 16 : 8;
        if (x < -128 || y < -128 || x > 128 || y > 128) continue;
        left = x < left ? x : left; top = y < top ? y : top;
        right = x + size > right ? x + size : right; bottom = y + size > bottom ? y + size : bottom;
    }
    if (left > right) return false;
    *p = (StagePicture){ right - left, bottom - top, -left, -top, calloc((right - left) * (bottom - top), sizeof(u32)) };
    for (int i = count - 1; p->argb && i >= 0; i--) {
        const u8 *q = rom + list + 6 * i;
        int x = (s16)get16(q), y = (s16)get16(q + 2), attr = get16(q + 4), size = attr & PIECE_BIG ? 2 : 1;
        bool fx = attr & 0x4000, fy = attr & 0x8000;
        for (int k = 0; k < size * size; k++) {
            int tx = k % 2, ty = k / 2, tile = attr & PIECE_BIG ? (attr & 0x1FF) + (fx ? 1 - tx : tx) + 2 * (fy ? 1 - ty : ty) : 4 * (int)s.big + (attr & 0x1FF);
            if (tile < (int)(4 * s.big + s.small))
                picture_tile(p, x - left + 8 * tx, y - top + 8 * ty, rom + s.at + 6 + 32 * s.palette + 32 * tile, colour + 16 * (((attr >> 9 & 7) + choice) % (s.palette ? s.palette : 1)), fx, fy);
        }
    }
    return p->argb;
}
bool stage_girl(StagePicture *p) {                       /* standing, 24 x 32: four rows of three tiles in $8F:8000 */
    u16 colour[16];
    palette_of(rom, "girl", colour);
    *p = (StagePicture){ 24, 32, 12, 18, calloc(24 * 32, sizeof(u32)) };
    for (int i = 0; p->argb && i < 12; i++) picture_tile(p, i % 3 * 8, i / 3 * 8, rom + rom_offset(0x8F8000) + 32 * i, colour, false, false);
    return p->argb;
}
const char *stage_class_name(bool mover, int class) { return class_name(rom, mover, class & 63); }
