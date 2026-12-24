/* The art of a theme, learned from its stages (stageart.h). A stage is panels: solid cells side by side in the same palette, with no border
 * between them. A tile that often lies next to empty space on one side has a border on that side. The kind of block (material) is named
 * by the tile that fills it. For each cell of a panel we remember what is around it and how it is drawn; drawing a new one looks for the
 * most similar memory. */
#include <stdlib.h>
#include <string.h>
#include "stageart.h"
#include "assets_inside.h"

enum { NOTHING = 0xFFFFFFFF, SOLID = 8, REGULAR = 22 };              /* percent: blocks are filled with one tile, rocks and plants are not */
enum { UP, DOWN, LEFT, RIGHT };
static const s8 side_x[4] = { 0, 0, -1, 1 }, side_y[4] = { -1, 1, 0, 0 }, corner_x[4] = { -1, 1, -1, 1 }, corner_y[4] = { -1, -1, 1, 1 };

struct SpikeVote { Art art; int count; };
typedef struct { u8 shape, side[4], corner[4]; } Around;                 /* shapes of the neighbours in the same panel, 0 = another one */
typedef struct { Around around; u32 left, up; Art art; int count; } Example;
typedef struct { Example *list; int count, room; } Memory;
typedef struct {
    ArtBook book;
    Memory memory[MATERIALS];
    u8 border[2][THEME_TILES][4];                     /* [flipped]: sides with a border */
    struct { Art above[2], art[2]; u8 role; int count; } rung[64];       /* role: 1 = the top, 2 = the bottom */
    int rungs;
    struct { u8 shape, side[4]; Art art; int count; } belt[256];          /* side: 0 free, 1 belt, 2 other ground */
    int belts;
    bool learned;
} Known;
static Known known[STAGE_THEMES];

static u32 art_key(Art a) { return a.palette ? a.tile | a.palette << 16 | (u32)(a.flags & 6) << 24 : NOTHING; }
static bool same_art(Art a, Art b) { return a.tile == b.tile && a.palette == b.palette && a.flags == b.flags; }
static int shape_of(u8 terrain) { return terrain >> 3; }

/* what lies there for a door or a ladder is neither block nor scenery */
static void furniture(const StageDoc *s, u8 taken[STAGE_CELLS]) {
    memset(taken, 0, STAGE_CELLS);
    for (int i = 0; i < STAGE_CELLS - 1; i++) {
        if (s->terrain[i] < 1 || s->terrain[i] > 3) continue;
        int x = i % MAP_W, y = i / MAP_W;
        if (s->terrain[i] == 1 && !s->terrain[i + 1]) taken[i] = taken[i + 1] = 1;
        if (s->terrain[i] == 1 && s->terrain[i + 1])
            for (int dy = -2; dy < 2; dy++) for (int dx = -1; dx < 3; dx++)
                if (x + dx >= 0 && x + dx < MAP_W && y + dy >= 0 && y + dy < MAP_H) taken[(y + dy) * MAP_W + x + dx] = 1;
        i++;
    }
}
/* 1 = terrain, 2 = scenery behind her, 0 = neither */
static void layers_of(const StageDoc *s, u8 layer[STAGE_CELLS]) {
    furniture(s, layer);
    for (int i = 0; i < STAGE_CELLS; i++) layer[i] = !s->art[i].palette ? 0 : shape_of(s->terrain[i]) ? 1 : layer[i] ? 0 : 2;
}

static int each_stage(int theme, int *id, StageDoc *s) {                  /* the next stage of the game with this theme */
    while (++*id < FIELD_COUNT) if (!stage_spare(*id) && stage_from_game(*id, s) && s->header.theme == theme) return 1;
    return 0;
}

static void learn_borders(Known *k, int theme) {
    static StageDoc s;
    static u8 layer[STAGE_CELLS];
    static int open[2][THEME_TILES][4], seen[2][THEME_TILES];
    memset(open, 0, sizeof open); memset(seen, 0, sizeof seen);
    for (int id = -1; each_stage(theme, &id, &s); ) {
        layers_of(&s, layer);
        for (int i = 0; i < STAGE_CELLS; i++) {
            if (!layer[i] || (layer[i] == 1 && shape_of(s.terrain[i]) != SOLID)) continue;
            int f = s.art[i].flags & ART_FLIP_X ? 1 : 0, t = s.art[i].tile;
            seen[f][t]++;
            for (int d = 0; d < 4; d++) {
                int x = i % MAP_W + side_x[d], y = i / MAP_W + side_y[d];
                if (x < 0 || y < 0 || x >= MAP_W || y >= MAP_H) continue;
                int j = y * MAP_W + x;
                open[f][t][d] += layer[i] == 1 ? !shape_of(s.terrain[j]) : !s.art[j].palette && !shape_of(s.terrain[j]);
            }
        }
    }
    for (int f = 0; f < 2; f++) for (int t = 0; t < THEME_TILES; t++) for (int d = 0; d < 4; d++) k->border[f][t][d] = open[f][t][d] >= 2 && open[f][t][d] * 25 > seen[f][t] * 3;
}

static int root(u16 *own, int i) { while (own[i] != i) i = own[i] = own[own[i]]; return i; }
static void find_panels(const Known *k, const StageDoc *s, const u8 *layer, u16 panel[STAGE_CELLS]) {
    static u16 own[STAGE_CELLS];
    for (int i = 0; i < STAGE_CELLS; i++) own[i] = i;
    for (int i = 0; i < STAGE_CELLS; i++) {
        if (!layer[i]) continue;
        for (int d = RIGHT; d >= DOWN; d -= 2) {
            if (d == RIGHT ? i % MAP_W == MAP_W - 1 : i >= STAGE_CELLS - MAP_W) continue;
            int j = i + (d == RIGHT ? 1 : MAP_W);
            Art a = s->art[i], b = s->art[j];
            if (layer[j] != layer[i] || a.palette != b.palette) continue;
            if (k->border[!!(a.flags & ART_FLIP_X)][a.tile][d] || k->border[!!(b.flags & ART_FLIP_X)][b.tile][d - 1]) continue;
            own[root(own, j)] = root(own, i);
        }
    }
    for (int i = 0; i < STAGE_CELLS; i++) panel[i] = layer[i] ? root(own, i) + 1 : 0;
}

/* `solid`: scenery goes on behind terrain */
static Around around(const StageDoc *s, const u16 *panel, int i) {
    Around a = { 0 };
    int x = i % MAP_W, y = i / MAP_W;
    bool wall = !shape_of(s->terrain[i]);
    a.shape = wall ? SOLID : shape_of(s->terrain[i]);
    for (int d = 0; d < 8; d++) {
        int nx = x + (d < 4 ? side_x[d] : corner_x[d - 4]), ny = y + (d < 4 ? side_y[d] : corner_y[d - 4]);
        nx = nx < 0 ? 0 : nx >= MAP_W ? MAP_W - 1 : nx; ny = ny < 0 ? 0 : ny >= MAP_H ? MAP_H - 1 : ny;       /* it goes on outside */
        int j = ny * MAP_W + nx, there = shape_of(s->terrain[j]);
        u8 v = wall ? (panel[j] == panel[i] || there ? SOLID : 0) : panel[j] == panel[i] ? there : 0;
        if (d < 4) a.side[d] = v; else a.corner[d - 4] = v > 0;
    }
    return a;
}
static bool enclosed(const Around *a) { for (int d = 0; d < 4; d++) if (!a->side[d] || !a->corner[d]) return false; return true; }

static void remember(Memory *m, const Around *a, u32 left, u32 up, Art art) {
    for (int i = 0; i < m->count; i++) {
        Example *e = &m->list[i];
        if (e->left == left && e->up == up && same_art(e->art, art) && !memcmp(&e->around, a, sizeof *a)) { e->count++; return; }
    }
    if (m->count == m->room) {
        Example *more = realloc(m->list, (m->room + 256) * sizeof *more);
        if (!more) return;
        m->list = more; m->room += 256;
    }
    m->list[m->count++] = (Example){ *a, left, up, art, 1 };
}

typedef struct { Art fill; int cells, inner, plain; bool wall, some; } PanelInfo;
/* the most frequent of the tiles with nothing but their own panel around them */
static void panel_infos(const StageDoc *s, const u16 *panel, PanelInfo info[STAGE_CELLS + 1]) {
    typedef struct { u16 panel; u32 key; Art art; int count; } Vote;
    static Vote vote[8192];
    static int at[8192];
    int votes = 0;
    memset(info, 0, (STAGE_CELLS + 1) * sizeof *info);
    memset(at, -1, sizeof at);
    for (int i = 0; i < STAGE_CELLS; i++) {
        if (!panel[i]) continue;
        PanelInfo *p = &info[panel[i]];
        p->cells++;
        p->wall = !shape_of(s->terrain[i]);
        Around a = around(s, panel, i);
        if (!enclosed(&a)) continue;
        p->inner++;
        Art art = s->art[i];
        art.flags &= ART_FLIP_X | ART_FLIP_Y;
        u32 key = art_key(art), h = (key * 2654435761u ^ panel[i] * 40503u) % 8192;
        while (at[h] >= 0 && (vote[at[h]].panel != panel[i] || vote[at[h]].key != key)) h = (h + 1) % 8192;
        if (at[h] < 0) { at[h] = votes; vote[votes++] = (Vote){ panel[i], key, art, 0 }; }
        vote[at[h]].count++;
    }
    static int best[STAGE_CELLS + 1];
    memset(best, 0, sizeof best);
    for (int i = 0; i < votes; i++) if (vote[i].count > best[vote[i].panel]) { best[vote[i].panel] = vote[i].count; info[vote[i].panel].fill = vote[i].art; info[vote[i].panel].some = true; info[vote[i].panel].plain = vote[i].count; }
}
static int material_named(const ArtBook *b, Art fill, bool wall) {
    for (int m = 0; m < b->materials; m++) if (b->material[m].wall == wall && art_key(b->material[m].fill) == art_key(fill)) return m;
    return NO_MATERIAL;
}

int surface_kind(int c) { return c >= 1 && c <= 7 ? ON_BELT : c == 41 || c == 43 ? ON_SPIKES : c == 42 ? ON_ICE : 0; }
static int slot_kind(const StageDoc *s, u8 terrain) { return shape_of(terrain) && terrain & 7 ? surface_kind(s->header.mover[(terrain & 7) - 1]) : 0; }
static void belt_around(const StageDoc *s, int i, u8 side[4]) {
    for (int d = 0; d < 4; d++) {
        int x = i % MAP_W + side_x[d], y = i / MAP_W + side_y[d];
        u8 t = x < 0 || y < 0 || x >= MAP_W || y >= MAP_H ? s->terrain[i] : s->terrain[y * MAP_W + x];
        side[d] = slot_kind(s, t) == ON_BELT ? 1 : shape_of(t) ? 2 : 0;
    }
}
static void learn_surfaces(Known *k, const StageDoc *s, struct SpikeVote *vote) {
    for (int i = 0; i < 7; i++) if (s->header.mover[i] < 64) k->book.mover_used[s->header.mover[i]] = 1;
    for (int i = 0; i < STAGE_CELLS; i++) {
        int kind = slot_kind(s, s->terrain[i]);
        if (kind == ON_SPIKES && i >= MAP_W && !shape_of(s->terrain[i - MAP_W]) && s->art[i - MAP_W].palette) {
            int at = 0;
            while (at < 63 && vote[at].count && !same_art(vote[at].art, s->art[i - MAP_W])) at++;
            vote[at].art = s->art[i - MAP_W]; vote[at].count++;
        }
        if (kind != ON_BELT || !s->art[i].palette) continue;
        u8 side[4];
        int at = 0;
        belt_around(s, i, side);
        while (at < k->belts && (k->belt[at].shape != shape_of(s->terrain[i]) || memcmp(k->belt[at].side, side, 4) || !same_art(k->belt[at].art, s->art[i]))) at++;
        if (at == 256) continue;
        if (at == k->belts) { k->belts++; k->belt[at].shape = shape_of(s->terrain[i]); memcpy(k->belt[at].side, side, 4); k->belt[at].art = s->art[i]; }
        k->belt[at].count++;
    }
}

static int more_cells(const void *a, const void *b) { return ((const Material *)b)->cells - ((const Material *)a)->cells; }
static int nicer(const void *a, const void *b) { const Stamp *x = a, *y = b; return y->cells != x->cells ? y->cells - x->cells : y->w - x->w; }

static void learn_stamps(Known *k, const StageDoc *s, const u8 *layer) {
    static u8 seen[STAGE_CELLS];
    static u16 queue[STAGE_CELLS];
    ArtBook *b = &k->book;
    memset(seen, 0, sizeof seen);
    #define SCENERY(i) layer[i]
    for (int start = 0; start < STAGE_CELLS; start++) {
        if (seen[start] || !SCENERY(start)) continue;
        int x0 = 64, x1 = 0, y0 = 64, y1 = 0, n = 0;
        queue[n++] = start;
        seen[start] = 1;
        for (int q = 0; q < n; q++) {
            int x = queue[q] % MAP_W, y = queue[q] / MAP_W;
            x0 = x < x0 ? x : x0; x1 = x > x1 ? x : x1; y0 = y < y0 ? y : y0; y1 = y > y1 ? y : y1;
            for (int d = 0; d < 4; d++) {
                int nx = x + side_x[d], ny = y + side_y[d], j = ny * MAP_W + nx;
                if (nx >= 0 && ny >= 0 && nx < MAP_W && ny < MAP_H && !seen[j] && SCENERY(j)) { seen[j] = 1; queue[n++] = j; }
            }
        }
        int w = x1 - x0 + 1, h = y1 - y0 + 1;
        if (n < 4 || w > STAMP_SIDE || h > STAMP_SIDE || b->stamps == STAMPS) continue;
        Art *art = calloc(w * h, sizeof *art + 1);
        if (!art) return;
        u8 *shape = (u8 *)(art + w * h);
        for (int q = 0; q < n; q++) {
            int to = (queue[q] / MAP_W - y0) * w + queue[q] % MAP_W - x0;
            art[to] = s->art[queue[q]]; shape[to] = shape_of(s->terrain[queue[q]]);
        }
        bool known_already = false;
        for (int i = 0; i < b->stamps && !known_already; i++) known_already = b->stamp[i].w == w && b->stamp[i].h == h && !memcmp(b->stamp[i].art, art, w * h * (sizeof *art + 1));
        if (known_already) free(art); else b->stamp[b->stamps++] = (Stamp){ w, h, n, art, shape };
    }
    #undef SCENERY
}
typedef struct { Art art[4][4]; int count; } DoorVote;
static void learn_furniture(Known *k, const StageDoc *s, DoorVote *vote, int *votes) {
    for (int i = 0; i < STAGE_CELLS - 1; i++) {
        int x = i % MAP_W, y = i / MAP_W;
        if (s->terrain[i] < 1 || s->terrain[i] > 3) continue;
        if (s->terrain[i] == 1 && s->terrain[i + 1] && x > 0 && x < MAP_W - 2 && y > 1 && y < MAP_H - 1) {
            DoorVote v = { 0 };
            int at = 0;
            bool whole = true;
            for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) { v.art[r][c] = s->art[(y - 2 + r) * MAP_W + x - 1 + c]; whole &= v.art[r][c].palette > 0; }
            while (at < *votes && memcmp(vote[at].art, v.art, sizeof v.art)) at++;
            if (whole && at < 64) { if (at == *votes) vote[(*votes)++] = v; vote[at].count++; }
        }
        if (s->terrain[i] == 1 && !s->terrain[i + 1] && s->art[i].palette) {
            bool top = y == 0 || s->terrain[i - MAP_W] != 1, bottom = y == MAP_H - 1 || s->terrain[i + MAP_W] != 1;
            Art above[2] = { { 0 } }, *a = (Art *)&s->art[i];
            if (!top) memcpy(above, &s->art[i - MAP_W], sizeof above);
            int at = 0, role = top ? 1 : bottom ? 2 : 0;
            while (at < k->rungs && (k->rung[at].role != role || memcmp(k->rung[at].above, above, sizeof above) || memcmp(k->rung[at].art, a, sizeof above))) at++;
            if (at < 64) {
                if (at == k->rungs) { k->rungs++; memcpy(k->rung[at].above, above, sizeof above); memcpy(k->rung[at].art, a, sizeof above); k->rung[at].role = role; }
                k->rung[at].count++;
            }
        }
        i++;
    }
}

static void learn(Known *k, int theme) {
    static StageDoc s;
    static u8 layer[STAGE_CELLS];
    static u16 panel[STAGE_CELLS];
    static PanelInfo info[STAGE_CELLS + 1];
    static DoorVote vote[64];
    static Material found[1024];
    static struct SpikeVote spikes[64];
    int votes = 0, count = 0;
    ArtBook *b = &k->book;
    for (int m = 0; m < MATERIALS; m++) free(k->memory[m].list);
    for (int i = 0; i < b->stamps; i++) free(b->stamp[i].art);
    memset(k, 0, sizeof *k);
    memset(vote, 0, sizeof vote); memset(spikes, 0, sizeof spikes);
    learn_borders(k, theme);
    /* which materials there are */
    for (int id = -1; each_stage(theme, &id, &s); ) {
        layers_of(&s, layer);
        find_panels(k, &s, layer, panel);
        panel_infos(&s, panel, info);
        for (int p = 1; p <= STAGE_CELLS; p++) {
            if (!info[p].some) continue;
            int m = 0;
            while (m < count && (found[m].wall != info[p].wall || art_key(found[m].fill) != art_key(info[p].fill))) m++;
            if (m == 1024) continue;
            if (m == count) found[count++] = (Material){ info[p].fill, info[p].wall };
            found[m].cells += info[p].cells; found[m].inner += info[p].inner; found[m].plain += info[p].plain;
        }
        learn_furniture(k, &s, vote, &votes);
        learn_surfaces(k, &s, spikes);
    }
    qsort(found, count, sizeof *found, more_cells);
    for (int i = 0; i < count && b->materials < MATERIALS; i++) if (found[i].cells >= 24 && found[i].plain * 100 >= found[i].inner * REGULAR) b->material[b->materials++] = found[i];
    /* and how their cells are drawn */
    for (int id = -1; each_stage(theme, &id, &s); ) {
        layers_of(&s, layer);
        find_panels(k, &s, layer, panel);
        panel_infos(&s, panel, info);
        for (int i = 0; i < STAGE_CELLS; i++) {
            if (!panel[i] || !info[panel[i]].some) continue;
            int m = material_named(b, info[panel[i]].fill, info[panel[i]].wall);
            if (m < 0) continue;
            Around a = around(&s, panel, i);
            b->material[m].shapes |= 1u << a.shape;
            remember(&k->memory[m], &a, i % MAP_W && panel[i - 1] == panel[i] ? art_key(s.art[i - 1]) : NOTHING, i >= MAP_W && panel[i - MAP_W] == panel[i] ? art_key(s.art[i - MAP_W]) : NOTHING, s.art[i]);
        }
    }
    static u8 block[THEME_TILES][16];                 /* tiles of blocks, by palette */
    memset(block, 0, sizeof block);
    for (int m = 0; m < b->materials; m++) for (int i = 0; i < k->memory[m].count; i++) if (k->memory[m].list[i].count > 2) block[k->memory[m].list[i].art.tile][k->memory[m].list[i].art.palette] = 1;
    for (int i = 0; i < k->rungs; i++) for (int c = 0; c < 2; c++) block[k->rung[i].art[c].tile][k->rung[i].art[c].palette] = 1;
    for (int id = -1; each_stage(theme, &id, &s); ) {
        layers_of(&s, layer);
        for (int i = 0; i < STAGE_CELLS; i++) if (block[s.art[i].tile][s.art[i].palette]) layer[i] = 0;
        learn_stamps(k, &s, layer);
    }
    qsort(b->stamp, b->stamps, sizeof *b->stamp, nicer);
    int best = 0;
    for (int i = 0; i < votes; i++) if (vote[i].count > best) { best = vote[i].count; memcpy(b->door, vote[i].art, sizeof b->door); b->door_known = true; }
    best = 0;
    for (int i = 0; i < 64; i++) if (spikes[i].count > best) { best = spikes[i].count; b->spikes = spikes[i].art; b->spikes_known = true; }
    b->belt_known = k->belts > 0;
    b->ladder_known = k->rungs > 0;
    k->learned = true;
}
static Known *the_known(int theme) {
    static unsigned of;
    if (of != images_used) for (int t = 0; t < STAGE_THEMES; t++) known[t].learned = false;
    of = images_used;
    Known *k = &known[theme % STAGE_THEMES];
    if (!k->learned) learn(k, theme % STAGE_THEMES);
    return k;
}
const ArtBook *art_book(int theme) { return &the_known(theme)->book; }

void art_panels(const StageDoc *s, Panels *p) {
    static u8 layer[STAGE_CELLS];
    static PanelInfo info[STAGE_CELLS + 1];
    static s8 of[STAGE_CELLS + 1];
    Known *k = the_known(s->header.theme);
    const ArtBook *b = &k->book;
    layers_of(s, layer);
    find_panels(k, s, layer, p->panel);
    panel_infos(s, p->panel, info);
    for (int i = 1; i <= STAGE_CELLS; i++) of[i] = info[i].some ? material_named(b, info[i].fill, info[i].wall) : NO_MATERIAL;
    /* one too thin for a middle: the material that its tiles are known from */
    for (int q = 1; q <= STAGE_CELLS; q++) {
        if (!info[q].cells || of[q] >= 0 || info[q].cells > 400) continue;
        int most = 0;
        for (int m = 0; m < b->materials; m++) {
            int hits = 0;
            if (b->material[m].wall != info[q].wall) continue;
            for (int i = q - 1; i < STAGE_CELLS; i++) {
                if (p->panel[i] != q || s->art[i].palette != b->material[m].fill.palette) continue;
                for (int e = 0; e < k->memory[m].count; e++) if (art_key(k->memory[m].list[e].art) == art_key(s->art[i])) { hits++; break; }
            }
            if (hits > most) { most = hits; of[q] = m; }
        }
    }
    for (int i = 0; i < STAGE_CELLS; i++) p->material[i] = p->panel[i] ? of[p->panel[i]] : NO_MATERIAL;
}

static Art most_similar(const Known *k, int material, const Around *a, u32 left, u32 up, Art otherwise) {
    const Material *want = &k->book.material[material];
    float best = -1;
    for (int shape = a->shape; ; shape = SOLID) {
        for (int m = 0; m < k->book.materials; m++) {     /* the same blocks in other colours know shapes that these do not */
            const Material *other = &k->book.material[m];
            if (other->fill.tile != want->fill.tile || other->wall != want->wall) continue;
            for (int i = 0; i < k->memory[m].count; i++) {
                const Example *e = &k->memory[m].list[i];
                if (e->around.shape != shape || (m != material && e->art.palette != other->fill.palette)) continue;
                float score = (e->count < 50 ? e->count : 50) / (m == material ? 60.f : 300.f);
                for (int d = 0; d < 4; d++) {
                    score += !e->around.side[d] == !a->side[d] ? 6 : 0;
                    score += e->around.side[d] == a->side[d] ? 1.5f : 0;
                    score += e->around.corner[d] == a->corner[d] ? 2 : 0;
                }
                score += (e->left == left ? 1.2f : 0) + (e->up == up ? 1.2f : 0);
                if (score > best) { best = score; otherwise = e->art; if (m != material) otherwise.palette = want->fill.palette; }
            }
        }
        if (best >= 0 || shape == SOLID) return otherwise;
    }
}
void art_draw(StageDoc *s, const Panels *p, const u8 redraw[STAGE_CELLS]) {
    Known *k = the_known(s->header.theme);
    for (int i = 0; i < STAGE_CELLS; i++) {
        int m = p->material[i];
        if (!redraw[i] || !p->panel[i] || m < 0 || m >= k->book.materials) continue;
        Around a = around(s, p->panel, i);
        s->art[i] = most_similar(k, m, &a, i % MAP_W && p->panel[i - 1] == p->panel[i] ? art_key(s->art[i - 1]) : NOTHING,
                                 i >= MAP_W && p->panel[i - MAP_W] == p->panel[i] ? art_key(s->art[i - MAP_W]) : NOTHING, k->book.material[m].fill);
    }
}
void art_surfaces(StageDoc *s, const u8 redraw[STAGE_CELLS]) {
    const Known *k = the_known(s->header.theme);
    for (int i = 0; i < STAGE_CELLS; i++) {
        int kind = redraw[i] ? slot_kind(s, s->terrain[i]) : 0;
        if (kind == ON_SPIKES && k->book.spikes_known && i >= MAP_W && s->terrain[i - MAP_W] < 8 && !s->art[i - MAP_W].palette) s->art[i - MAP_W] = k->book.spikes;
        if (kind != ON_BELT || !k->belts) continue;
        u8 side[4];
        int best = -1, score = -1;
        belt_around(s, i, side);
        for (int e = 0; e < k->belts; e++) {
            int v = (k->belt[e].count < 90 ? k->belt[e].count : 90) + 500 * (k->belt[e].shape == shape_of(s->terrain[i]));
            for (int d = 0; d < 4; d++) v += 100 * (k->belt[e].side[d] == side[d]) + 100 * ((k->belt[e].side[d] == 1) == (side[d] == 1));
            if (v > score) { score = v; best = e; }
        }
        s->art[i] = k->belt[best].art;
    }
}
bool art_same_around(const StageDoc *a, const Panels *p, const StageDoc *b, const Panels *q, int i) {
    if (p->material[i] != q->material[i] || !p->panel[i] != !q->panel[i]) return false;
    if (!p->panel[i]) return true;
    Around x = around(a, p->panel, i), y = around(b, q->panel, i);
    return !memcmp(&x, &y, sizeof x);
}
void art_ladder(StageDoc *s, int column, int top, int rows) {
    const Known *k = the_known(s->header.theme);
    Art above[2] = { { 0 } };
    for (int r = 0; r < rows; r++) {
        int role = r == 0 ? 1 : r == rows - 1 ? 2 : 0, best = -1, score = -1;
        for (int i = 0; i < k->rungs; i++) {
            int v = k->rung[i].count + 1000 * !memcmp(k->rung[i].above, above, sizeof above) + 500 * (k->rung[i].role == role);
            if (v > score) { score = v; best = i; }
        }
        if (best < 0) return;
        memcpy(above, k->rung[best].art, sizeof above);
        memcpy(&s->art[(top + r) * MAP_W + column], above, sizeof above);
    }
}
