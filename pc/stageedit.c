/* The editor's hands (stageedit.h): every change to a stage goes through here and keeps it one the game can load. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stageedit.h"

StageDoc doc;
Panels panels;
unsigned doc_changes;

#define AT(x, y) ((y) * MAP_W + (x))
static bool inside(int x, int y) { return x >= 0 && y >= 0 && x < MAP_W && y < MAP_H; }
static void order(int *a, int *b) { if (*a > *b) { int t = *a; *a = *b; *b = t; } }
static void clip(int *x0, int *y0, int *x1, int *y1) {
    order(x0, x1); order(y0, y1);
    if (*x0 < 0) *x0 = 0;
    if (*y0 < 0) *y0 = 0;
    if (*x1 > MAP_W - 1) *x1 = MAP_W - 1;
    if (*y1 > MAP_H - 1) *y1 = MAP_H - 1;
}

/* ================================================ undo ================================================ */

typedef struct { StageDoc doc; Panels panels; } Moment;
enum { STEPS = 300 };
static Moment *step[STEPS];                           /* states before changes; redo: after them */
static int steps, redos;
static Moment *again[STEPS];

static Moment *moment(void) {
    Moment *m = malloc(sizeof *m);
    if (!m) return NULL;
    m->doc = doc; m->panels = panels;
    m->doc.notes = NULL;
    return m;
}
static void go_to(const Moment *m) {
    char *notes = doc.notes;
    doc = m->doc; panels = m->panels;
    doc.notes = notes;
    doc_changes++;
}
static void forget(Moment **list, int *count) { while (*count) free(list[--*count]); }
void doc_begin(const StageDoc *s) {
    forget(step, &steps); forget(again, &redos);
    if (doc.notes != s->notes) stage_free(&doc);
    doc = *s;
    art_panels(&doc, &panels);
    doc_changes++;
}
void doc_step(void) {
    Moment *m = moment();
    if (!m) return;
    forget(again, &redos);
    if (steps == STEPS) { free(step[0]); memmove(step, step + 1, (STEPS - 1) * sizeof *step); steps--; }
    step[steps++] = m;
}
void doc_step_back(void) { if (steps) go_to(step[steps - 1]); }
void doc_step_drop(void) {
    if (!steps) return;
    doc_step_back();
    free(step[--steps]);
}
bool doc_undo(void) {
    if (!steps) return false;
    again[redos] = moment();
    if (again[redos]) redos++;
    go_to(step[--steps]);
    free(step[steps]);
    return true;
}
bool doc_redo(void) {
    if (!redos) return false;
    step[steps] = moment();
    if (step[steps]) steps++;
    go_to(again[--redos]);
    free(again[redos]);
    return true;
}
int doc_steps(void) { return steps; }

/* ================================================ things ================================================ */

bool mover_across(int c) { return c == 16 || c == 17 || c == 24 || c == 25 || (c >= 28 && c <= 31); }

/* The markers are read in pairs from left to right, as the game does (c/scene.c, field_scan_markers). `use`: what each cell is for. */
static u8 dull[STAGE_CELLS];                          /* where a pair without a meaning begins */
static int scan(Thing *out, u8 use[STAGE_CELLS]) {
    int n = 0;
    memset(dull, 0, sizeof dull);
    static u8 mark[STAGE_CELLS];
    memset(mark, 0, sizeof mark);
    for (int i = 0; i < STAGE_CELLS; i++) use[i] = doc.terrain[i] >= 8 ? SOLID_GROUND : FREE;
    for (int i = 0; i < STAGE_CELLS; i++) {
        int k = doc.terrain[i], v = i < STAGE_CELLS - 1 ? doc.terrain[i + 1] : 0, x = i % MAP_W, y = i / MAP_W;
        if (k >= 4 && k < 8) { mark[i] = k; continue; }
        if (k < 1 || k > 3) continue;
        Thing t = { .x = x, .y = y, .w = 2, .h = 1, .second = -1, .right = k == 3 };
        if (k == 1 && v) { t.kind = THING_DOOR; t.slot = (v - 1) & 3; t.x--; t.y -= 2; t.w = t.h = 4; }
        else if (k == 1) t.kind = THING_LADDER;
        else if (!v) { t.kind = THING_GIRL; t.y--; t.h = 3; }
        else if (v < 7 && doc.header.enemy[v - 1]) { t.kind = THING_CREATURE; t.slot = v; t.class = doc.header.enemy[v - 1]; }
        else { dull[i] = 1; i++; continue; }          /* 3,7: beside things in the original stages, means nothing */
        i++;
        if (t.kind == THING_LADDER) {                 /* one for all its rungs */
            int up = -1;
            for (int q = n - 1; q >= 0 && up < 0; q--) if (out[q].kind == THING_LADDER && out[q].x == x && out[q].y + out[q].h == y) up = q;
            if (up >= 0) { out[up].h++; use[AT(x, y)] = use[AT(x, y) + 1] = OCCUPIED; continue; }
        }
        if (n < THINGS) out[n++] = t;
        for (int dy = 0; dy < t.h; dy++) for (int dx = 0; dx < t.w; dx++) if (inside(t.x + dx, t.y + dy) && use[AT(t.x + dx, t.y + dy)] == FREE) use[AT(t.x + dx, t.y + dy)] = OCCUPIED;
    }
    for (int i = 0; i < STAGE_CELLS; i++) {
        int k = mark[i], x = i % MAP_W, y = i / MAP_W;
        if (!k) continue;
        int class = doc.header.mover[k - 1];
        if (!class || surface_kind(class)) { use[i] = FREE; continue; }                /* the original stages keep random creatures off some places so */
        bool across = mover_across(class);
        Thing t = { .kind = THING_MOVER, .x = x, .y = y, .w = 1, .h = 1, .slot = k, .class = class, .second = -1 };
        while (across ? inside(x + t.w, y) && mark[i + t.w] == k : inside(x, y + t.h) && mark[i + t.h * MAP_W] == k) if (across) t.w++; else t.h++;
        if (!across && t.h == 1 && x < MAP_W - 1 && mark[i + 1] == k) continue;      /* the left one of a shutter: the column beside it takes it */
        for (int q = 0; q < (across ? t.w : t.h); q++) { int j = across ? i + q : i + q * MAP_W; mark[j] = 0; use[j] = OCCUPIED; }
        for (int q = 0; !across && q < t.h; q++)
            for (int side = 1; side >= -1; side -= 2) {
                int j = i + q * MAP_W + side;
                if (!inside(x + side, y) || mark[j] != k || t.second >= 0) continue;
                if ((y + q > 0 && mark[j - MAP_W] == k) || (y + q < MAP_H - 1 && mark[j + MAP_W] == k)) continue;             /* another column */
                mark[j] = 0; use[j] = OCCUPIED;
                t.second = y + q;
                t.right = side > 0;
            }
        if (n < THINGS) out[n++] = t;
    }
    return n;
}
static u8 used[STAGE_CELLS];
static Thing found[THINGS];
static int found_count;
static void look(void) { found_count = scan(found, used); }
int things_find(Thing out[THINGS]) { return scan(out, used); }
CellUse cell_use(int x, int y) { return inside(x, y) ? used[AT(x, y)] : SOLID_GROUND; }
int thing_at(const Thing *list, int count, int x, int y) {
    int best = -1, size = 99999;
    for (int i = 0; i < count; i++) {
        const Thing *t = &list[i];
        /* she and the creatures stand with their middle on the left edge of their cell */
        if (t->kind == THING_GIRL ? x < t->x - 2 || x > t->x + 1 || y < t->y - 1 || y > t->y + 2
            : t->kind == THING_CREATURE ? x < t->x - 2 || x > t->x + 1 || y < t->y - 1 || y > t->y + 1
            : t->kind == THING_MOVER ? x < t->x || x > t->x + (mover_across(t->class) ? t->w - 1 : 3) || y < t->y || y > t->y + t->h
            : x < t->x || y < t->y || x >= t->x + t->w || y >= t->y + t->h) continue;
        int s = t->w * t->h;
        if (s < size) { size = s; best = i; }
    }
    return best;
}

/* ================================================ drawing what has changed ================================================ */

static Moment before;                                 /* as it was when the change began */
static u8 dull_before[STAGE_CELLS], written[STAGE_CELLS];         /* written: by put_pair, perhaps with what was there */
static void change_begin(void) { before.doc = doc; before.panels = panels; look(); memcpy(dull_before, dull, sizeof dull); memset(written, 0, sizeof written); }
static void change_end(void) {
    static u8 redraw[STAGE_CELLS], surface[STAGE_CELLS];
    for (int i = 0; i < STAGE_CELLS - 1; i++) {       /* half a pair would make one with its new neighbour */
        if (!dull_before[i]) continue;
        bool a = written[i] || doc.terrain[i] != before.doc.terrain[i], b = written[i + 1] || doc.terrain[i + 1] != before.doc.terrain[i + 1];
        if (a && !b) doc.terrain[i + 1] = 0;
        if (b && !a) doc.terrain[i] = 0;
    }
    for (int i; (i = stage_spoilt_pair(doc.terrain, &doc.header)) >= 0; ) doc.terrain[i] = doc.terrain[i + 1] = 0;
    for (int i = 0; i < STAGE_CELLS; i++) {           /* bridges are made of planks two cells wide, and would cover what is beside an odd one */
        int k = doc.terrain[i], w = 0;
        if (k >= 1 && k <= 3) { i++; continue; }
        if (k < 4 || k > 7 || !mover_across(doc.header.mover[k - 1])) continue;
        while (i % MAP_W + w < MAP_W && doc.terrain[i + w] == k) w++;
        if (w % 2 && (i % MAP_W + w == MAP_W || doc.terrain[i + w])) doc.terrain[i + --w] = 0;
        if (w) i += w - 1;
    }
    for (int i = 0; i < STAGE_CELLS; i++) {
        redraw[i] = panels.panel[i] && !art_same_around(&before.doc, &before.panels, &doc, &panels, i);
        surface[i] = redraw[i] || doc.terrain[i] != before.doc.terrain[i];
    }
    for (int i = 0; i < STAGE_CELLS; i++) {           /* a belt looks different when what is beside it changes */
        if (doc.terrain[i] == before.doc.terrain[i]) continue;
        for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) if (inside(i % MAP_W + dx, i / MAP_W + dy)) surface[i + dy * MAP_W + dx] = 1;
    }
    art_draw(&doc, &panels, redraw);
    art_surfaces(&doc, surface);
    doc_changes++;
}
/* Where a thing was, the wall behind it goes on, if there is one around. */
static void heal(int x0, int y0, int x1, int y1) {
    clip(&x0, &y0, &x1, &y1);
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) if (doc.terrain[AT(x, y)] < 8) { doc.terrain[AT(x, y)] = 0; doc.art[AT(x, y)] = (Art){ 0 }; panels.panel[AT(x, y)] = 0; panels.material[AT(x, y)] = NO_MATERIAL; }
    const ArtBook *b = art_book(doc.header.theme);
    int cells = 0, at = -1;
    for (int y = y0 - 1; y <= y1 + 1; y++) for (int x = x0 - 1; x <= x1 + 1; x++) {
        if ((x >= x0 && x <= x1 && y >= y0 && y <= y1) || !inside(x, y)) continue;
        int m = panels.material[AT(x, y)];
        if (m < 0 || !b->material[m].wall) continue;
        int same = 0;
        for (int v = y0 - 1; v <= y1 + 1; v++) for (int u = x0 - 1; u <= x1 + 1; u++) same += inside(u, v) && panels.panel[AT(u, v)] == panels.panel[AT(x, y)];
        if (same > cells) { cells = same; at = AT(x, y); }
    }
    if (at < 0 || cells * 3 < (x1 - x0 + y1 - y0 + 2)) return;
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++)
        if (!doc.terrain[AT(x, y)]) { panels.panel[AT(x, y)] = panels.panel[at]; panels.material[AT(x, y)] = panels.material[at]; }
}

/* ================================================ blocks ================================================ */

u16 panel_for(int x, int y, int material) {
    u16 most = 0;
    if (inside(x, y) && panels.panel[AT(x, y)] && panels.material[AT(x, y)] == material) return panels.panel[AT(x, y)];
    for (int i = 0; i < STAGE_CELLS; i++) if (panels.panel[i] > most) most = panels.panel[i];
    if (most < 65000) return most + 1;
    static u8 taken[65536];                           /* after very many changes: use the gaps */
    memset(taken, 0, sizeof taken);
    for (int i = 0; i < STAGE_CELLS; i++) taken[panels.panel[i]] = 1;
    for (most = 1; taken[most]; ) most++;
    return most;
}
static void set_block(int x, int y, int shape, int material, u16 panel) {
    int i = AT(x, y);
    if (used[i] == OCCUPIED) return;                  /* a door or the girl is in the way: it goes around them */
    doc.terrain[i] = shape << 3;
    panels.panel[i] = panel; panels.material[i] = material;
}
static void wall_cell(int x, int y, int material, u16 panel) {
    int i = AT(x, y);
    if (doc.terrain[i] >= 8 || (used[i] == OCCUPIED && doc.art[i].palette)) return;      /* behind what is there */
    panels.panel[i] = panel; panels.material[i] = material;
}
void paint_blocks(int x0, int y0, int x1, int y1, int material, u16 panel) {
    bool wall = art_book(doc.header.theme)->material[material].wall;
    clip(&x0, &y0, &x1, &y1);
    change_begin();
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) if (wall) wall_cell(x, y, material, panel); else set_block(x, y, 8, material, panel);
    change_end();
}
void paint_slope(int x0, int y0, int x1, int y1, int material, u16 panel, bool ceiling) {
    bool rising = (x1 > x0) == (y1 < y0);             /* seen from left to right */
    clip(&x0, &y0, &x1, &y1);
    change_begin();
    int rows = y1 - y0 + 1, wide = (x1 - x0 + 1) / 2;
    if (wide < rows) rows = wide < 1 ? 1 : wide;
    for (int r = 0; r < rows; r++) {                  /* r counts from the thin end, two columns each */
        int x = rising != ceiling ? x0 + 2 * r : x1 - 1 - 2 * r, y = ceiling ? y0 + r : y1 - r;
        if (x < x0 || x + 1 > x1) break;
        int first = ceiling ? rising ? 22 : 20 : rising ? 16 : 18;
        set_block(x, y, first, material, panel); set_block(x + 1, y, first + 1, material, panel);
        for (int v = ceiling ? y0 : y + 1; ceiling ? v < y : v <= y1; v++) { set_block(x, v, 8, material, panel); set_block(x + 1, v, 8, material, panel); }
    }
    for (int x = rising != ceiling ? x0 + 2 * rows : x0; x <= (rising != ceiling ? x1 : x1 - 2 * rows); x++)
        for (int y = ceiling ? y0 : y1 - rows + 1; y <= (ceiling ? y0 + rows - 1 : y1); y++) set_block(x, y, 8, material, panel);
    change_end();
}
void erase_blocks(int x0, int y0, int x1, int y1) {
    clip(&x0, &y0, &x1, &y1);
    change_begin();
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        int i = AT(x, y);
        if (used[i] == OCCUPIED) continue;
        doc.terrain[i] = 0; doc.art[i] = (Art){ 0 };
        panels.panel[i] = 0; panels.material[i] = NO_MATERIAL;
        if (y > 0 && surface_kind(before.doc.terrain[i] >= 8 && before.doc.terrain[i] & 7 ? doc.header.mover[(before.doc.terrain[i] & 7) - 1] : 0) == ON_SPIKES && doc.terrain[i - MAP_W] < 8 && !panels.panel[i - MAP_W])
            doc.art[i - MAP_W] = (Art){ 0 };
    }
    change_end();
}
void paint_stamp(int x, int y, const Stamp *s) {
    change_begin();
    for (int r = 0; r < s->h; r++) for (int c = 0; c < s->w; c++) {
        int k = r * s->w + c, i = AT(x + c, y + r);
        if (!s->art[k].palette || !inside(x + c, y + r) || used[i] == OCCUPIED) continue;
        if (!s->shape[k] && doc.terrain[i] >= 8) continue;                       /* plants stay behind the ground */
        doc.terrain[i] = s->shape[k] << 3; doc.art[i] = s->art[k];
        panels.panel[i] = 0; panels.material[i] = NO_MATERIAL;
    }
    change_end();
}

/* ================================================ slots ================================================ */

/* The original stages have marks for slots without a class. They do nothing, until the slot gets one: so they go before that. */
static void marks_clear(bool mover, int slot) {
    for (int i = 0; i < STAGE_CELLS - 1; i++) {
        u8 *t = &doc.terrain[i];
        if (*t < 1 || *t > 7) continue;
        if (*t > 3) { if (mover && *t == slot) *t = 0; continue; }
        if (!mover && *t > 1 && t[1] == slot) t[0] = t[1] = 0;
        i++;
    }
}
static bool enemy_in_use(int slot) {                  /* placed, comes by itself, or is sent by the one before */
    if (slot <= 4 && (doc.header.spawn[slot - 1].weight || doc.header.spawn[slot - 1].limit) && doc.header.enemy[slot - 1]) return true;
    for (int i = 0; i < STAGE_CELLS - 1; i++) {
        if (doc.terrain[i] < 1 || doc.terrain[i] > 3) continue;
        if (doc.terrain[i] > 1 && doc.terrain[i + 1] == slot) return true;
        i++;
    }
    return false;
}
/* who sends whom: the companion has to be in the slot behind it, or before it */
static int companion(int class) {
    switch (class) {
    case 8: return 10; case 9: return 11; case 16: return 17; case 19: case 20: case 34: return 21;
    case 28: return 31; case 29: return 30; case 32: return 30; case 51: return 53; case 48: return 49; case 50: return 52; case 55: return 56;
    }
    return 0;
}
static bool critter(int class) { return class == 22 || class == 23 || class == 24 || class == 47; }
static bool slot_free(int s) {
    if (s < 1 || s > 6 || (doc.header.enemy[s - 1] && enemy_in_use(s))) return false;
    if (s > 1 && companion(doc.header.enemy[s - 2]) == doc.header.enemy[s - 1] && enemy_in_use(s - 1)) return false;
    return true;
}
static int enemy_slot(int class, const char **why) {
    int need = companion(class), last = critter(class) ? 6 : 4;
    for (int s = 1; s <= 6; s++) if (doc.header.enemy[s - 1] == class && (!need || (s < 6 && doc.header.enemy[s] == need))) return s;
    for (int k = 0; k < last; k++) {
        int s = critter(class) ? 6 - k : 1 + k;
        if (!slot_free(s)) continue;
        if (class == 3 && (s == 1 || !doc.header.enemy[s - 2])) continue;         /* the blind sends the one before it */
        if (need && !(s < 6 && (doc.header.enemy[s] == need || slot_free(s + 1)))) continue;
        if (!doc.header.enemy[s - 1]) marks_clear(false, s);
        if (need && !doc.header.enemy[s]) marks_clear(false, s + 1);
        doc.header.enemy[s - 1] = class;
        if (s <= 4) doc.header.spawn[s - 1].weight = doc.header.spawn[s - 1].limit = 0;
        if (need) { doc.header.enemy[s] = need; if (s < 4) doc.header.spawn[s].weight = doc.header.spawn[s].limit = 0; }
        return s;
    }
    *why = class == 3 ? "The bamboo blind sends the creature in the slot before its own: put another creature into the stage first."
                      : critter(class) ? "There are six kinds of creatures in this stage already, which is the most." : "There are four kinds of enemies in this stage already, which is the most (some bring a second kind along).";
    return 0;
}
static bool mover_in_use(int slot) {
    for (int i = 0; i < STAGE_CELLS; i++) {
        int t = doc.terrain[i];
        if (t >= 8 && (t & 7) == slot) return true;
        if (t >= 1 && t <= 3) { i++; continue; }
        if (t == slot && doc.header.mover[slot - 1]) return true;
    }
    return slot > 1 && doc.header.mover[slot - 2] && (doc.header.mover[slot - 2] == 16 || doc.header.mover[slot - 2] == 17 || doc.header.mover[slot - 2] == 24 || doc.header.mover[slot - 2] == 25) && mover_in_use(slot - 1);
}
static int mover_slot(int class, const char **why) {  /* bridges and waves need the next one too */
    bool surface = surface_kind(class) || class == 34, two = class == 16 || class == 17 || class == 24 || class == 25;
    for (int s = 1; s <= 7; s++) if (doc.header.mover[s - 1] == class && (surface || s >= 4)) return s;
    for (int s = surface ? 1 : 4; s <= 7 - two; s++) {
        if (mover_in_use(s) || (two && mover_in_use(s + 1))) continue;
        marks_clear(true, s);
        if (two) marks_clear(true, s + 1);
        doc.header.mover[s - 1] = class;
        if (two) doc.header.mover[s] = 0;
        return s;
    }
    *why = surface ? "There are seven kinds of moving and special ground in this stage already, which is the most." : "There is no room for another kind of moving part: four kinds are the most.";
    return 0;
}
const char *paint_surface(int x0, int y0, int x1, int y1, int class) {
    const char *why = NULL;
    int slot = 0, hits = 0;
    clip(&x0, &y0, &x1, &y1);
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) hits += doc.terrain[AT(x, y)] >= 8;
    if (!hits) return class ? "This goes on blocks: draw some first, then paint over them." : NULL;
    if (class && !(slot = mover_slot(class, &why))) return why;
    change_begin();
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        int i = AT(x, y), kind = doc.terrain[i] >= 8 && doc.terrain[i] & 7 ? surface_kind(doc.header.mover[(doc.terrain[i] & 7) - 1]) : 0;
        if (doc.terrain[i] < 8) continue;
        if (kind == ON_SPIKES && surface_kind(class) != ON_SPIKES && y > 0 && doc.terrain[i - MAP_W] < 8 && !panels.panel[i - MAP_W]) doc.art[i - MAP_W] = (Art){ 0 };
        doc.terrain[i] = (doc.terrain[i] & 0xF8) | slot;
        if (panels.material[i] == NO_MATERIAL)        /* a belt of the original stage: now a part of the block beside it */
            for (int d = 0; d < 4 && kind == ON_BELT && panels.material[i] == NO_MATERIAL; d++) {
                int nx = x + (d == 2) - (d == 3), ny = y + (d == 0) - (d == 1);
                if (inside(nx, ny) && doc.terrain[AT(nx, ny)] >= 8 && panels.material[AT(nx, ny)] >= 0) { panels.panel[i] = panels.panel[AT(nx, ny)]; panels.material[i] = panels.material[AT(nx, ny)]; }
            }
        if (kind == ON_BELT && surface_kind(class) != ON_BELT) before.panels.material[i] = -2;       /* so that it is drawn as a block again */
    }
    change_end();
    return NULL;
}

/* ================================================ placing ================================================ */

static bool pair_free(int x, int y) { return inside(x, y) && inside(x + 1, y) && used[AT(x, y)] == FREE && used[AT(x + 1, y)] == FREE
           && (y < 1 || doc.terrain[AT(x, y - 1)] < 4 || doc.terrain[AT(x, y - 1)] > 7); }                 /* not right below a shaft: change_end */
bool creature_stands(int c) { return !(c == 22 || c == 23 || c == 24 || c == 17 || c == 3 || c == 20 || c == 51 || c == 48 || c == 57 || c == 59 || c == 50); }
static bool stand(int x, int *y, int far) {           /* two cells above the floor under it */
    int start = *y;
    while (inside(x, start) && doc.terrain[AT(x, start)] >= 8 && start > *y - 6) start--;                     /* held into the ground a little */
    for (int f = start + 1; f < MAP_H && f <= start + far; f++)
        if (doc.terrain[AT(x, f)] >= 8 || (x < MAP_W - 1 && doc.terrain[AT(x + 1, f)] >= 8)) { *y = f - 2; return inside(x, *y); }
    return false;
}
/* the nearest free place for a pair of markers */
static bool near_free(int *x, int *y) {
    for (int r = 0; r < 6; r++) for (int dy = -r; dy <= r; dy++) for (int dx = -r; dx <= r; dx++)
        if ((abs(dx) == r || abs(dy) == r) && pair_free(*x + dx, *y + dy)) { *x += dx; *y += dy; return true; }
    return false;
}
static void put_pair(int x, int y, int a, int b) {
    int i = AT(x, y);
    doc.terrain[i] = a; doc.terrain[i + 1] = b;
    written[i] = written[i + 1] = 1;
}
const char *put_girl(int x, int y, bool right) {
    Moment kept = { doc, panels };
    change_begin();
    for (int i = 0; i < found_count; i++) if (found[i].kind == THING_GIRL) doc.terrain[AT(found[i].x, found[i].y + 1)] = doc.terrain[AT(found[i].x, found[i].y + 1) + 1] = 0;
    look();
    stand(x, &y, 64);
    if (y > MAP_H - 2) y = MAP_H - 2;
    if (y < 1) y = 1;
    if (x > MAP_W - 2) x = MAP_W - 2;
    if (x < 0) x = 0;
    if (!near_free(&x, &y)) { doc = kept.doc; panels = kept.panels; return "There is no room for her here."; }
    put_pair(x, y, right ? 3 : 2, 0);
    change_end();
    return NULL;
}
const char *put_door(int number, int x, int y) {
    const ArtBook *b = art_book(doc.header.theme);
    look();
    for (int d = 0; number < 0 && d < 4; d++) {
        bool there = false;
        for (int i = 0; i < found_count; i++) there |= found[i].kind == THING_DOOR && found[i].slot == d;
        if (!there) number = d;
    }
    if (number < 0) return "Four doors are the most.";
    if (!b->door_known) return "This theme has no door.";
    if (x < 1) x = 1;
    if (x > MAP_W - 3) x = MAP_W - 3;
    if (!stand(x, &y, 64)) y = y > MAP_H - 2 ? MAP_H - 2 : y;
    if (y < 2) y = 2;
    for (int r = -2; r < 2; r++) for (int c = -1; c < 3; c++) if (cell_use(x + c, y + r) == OCCUPIED || (c >= 0 && c < 2 && cell_use(x + c, y + r) != FREE)) return "There is no room for a door here: it needs 4 x 4 cells.";
    for (int r = -2; r < 2; r++) for (int c = -1; c < 3; c++) if (cell_use(x + c, y + r) == SOLID_GROUND) return "There is no room for a door here: it needs 4 x 4 cells.";
    change_begin();
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) {
        int i = AT(x - 1 + c, y - 2 + r);
        doc.terrain[i] = 0; panels.panel[i] = 0; panels.material[i] = NO_MATERIAL;
        doc.art[i] = b->door[r][c];
    }
    put_pair(x, y, 1, number + 1);
    change_end();
    if (doc.header.door[number] == FIELD_NONE && number) doc.header.door[number] = doc.header.door[0];
    return NULL;
}
const char *put_ladder(int x, int y, int rows) {
    look();
    if (!art_book(doc.header.theme)->ladder_known) return "This theme has no ladder.";
    if (x > MAP_W - 2) x = MAP_W - 2;
    if (x < 0) x = 0;
    if (y < 0) { rows += y; y = 0; }
    if (y + rows > MAP_H) rows = MAP_H - y;
    if (rows < 1) return "There is no room for a ladder here.";
    for (int r = 0; r < rows; r++) for (int c = 0; c < 2; c++) if (cell_use(x + c, y + r) == OCCUPIED) return "Something else is in the way of the ladder.";
    change_begin();
    for (int r = 0; r < rows; r++) for (int c = 0; c < 2; c++) { panels.panel[AT(x + c, y + r)] = 0; panels.material[AT(x + c, y + r)] = NO_MATERIAL; }
    for (int r = 0; r < rows; r++) put_pair(x, y + r, 1, 0);
    art_ladder(&doc, x, y, rows);
    change_end();
    return NULL;
}
const char *put_creature(int class, int x, int y, bool right) {
    const char *why = NULL;
    look();
    if (x > MAP_W - 2) x = MAP_W - 2;
    if (x < 0) x = 0;
    if (creature_stands(class) && !stand(x, &y, 64)) return "It needs a floor below it.";
    if (class == 17 || class == 3) {                  /* under a ceiling */
        while (y > 0 && doc.terrain[AT(x, y)] < 8) y--;
        if (doc.terrain[AT(x, y)] < 8) return "It hangs from a ceiling: put it under some blocks.";
        y += 2;
    }
    if (!inside(x, y) || !near_free(&x, &y)) return "There is no room for it here.";
    Moment kept = { doc, panels };
    int slot = enemy_slot(class, &why);
    if (!slot) return why;
    change_begin();
    before.doc = kept.doc;
    put_pair(x, y, right ? 3 : 2, slot);
    change_end();
    return NULL;
}
const char *put_mover(int class, int x, int y, int rows, int second) {
    const char *why = NULL;
    bool across = mover_across(class), loop = class == 8 || class == 9 || (class >= 38 && class <= 39) || (class >= 44 && class <= 51) || class == 54 || class == 55 || class == 58 || class == 59;
    look();
    if (x < 0 || y < 0 || x >= MAP_W || y >= MAP_H) return "That is outside the stage.";
    if (across ? x + rows > MAP_W : y + rows > MAP_H) rows = across ? MAP_W - x : MAP_H - y;
    int same = 0, slot;
    for (int i = 0; i < found_count; i++) {
        if (found[i].kind != THING_MOVER || found[i].class != class) continue;
        same++;
        if (!across && !loop && found[i].h != rows) rows = found[i].h;            /* all shafts of one kind are equally high */
    }
    if (same >= 6) return "Six of the same kind are the most.";
    if (rows < (class == 12 ? 2 : 3)) rows = class == 12 ? 2 : 3;
    if (across ? x + rows > MAP_W : y + rows > MAP_H) { if (across) x = MAP_W - rows; else y = MAP_H - rows; }
    for (int q = 0; q < rows; q++) if (cell_use(across ? x + q : x, across ? y : y + q) != FREE) return across ? "It needs a free row." : "It needs a free column: there is something in the way.";
    if (!across && second >= 0 && (second < y || second >= y + rows || cell_use(x + 1, second) != FREE)) second = -1;
    if (class == 12 && second < 0) second = y + rows - 1;
    if (second >= 0 && cell_use(x + 1, second) != FREE) return "There must be a free cell to the right of it.";
    for (int i = 0; i < found_count && !across; i++)
        if (found[i].kind == THING_CREATURE && found[i].x == x && found[i].y == y + rows) return "There is a creature right below it: leave a free row between them.";
    if (!(slot = mover_slot(class, &why))) return why;
    change_begin();
    for (int q = 0; q < rows; q++) doc.terrain[across ? AT(x + q, y) : AT(x, y + q)] = slot;
    if (!across && second >= 0) doc.terrain[AT(x + 1, second)] = slot;
    change_end();
    return NULL;
}
void thing_remove(const Thing *t) {
    if (t->kind == THING_GIRL) return;
    change_begin();
    if (t->kind == THING_DOOR || t->kind == THING_LADDER) heal(t->x, t->y, t->x + t->w - 1, t->y + t->h - 1);
    else if (t->kind == THING_CREATURE) doc.terrain[AT(t->x, t->y)] = doc.terrain[AT(t->x, t->y) + 1] = 0;
    else {
        bool across = mover_across(t->class);
        for (int q = 0; q < (across ? t->w : t->h); q++) doc.terrain[across ? AT(t->x + q, t->y) : AT(t->x, t->y + q)] = 0;
        if (t->second >= 0) doc.terrain[AT(t->x + (t->right ? 1 : -1), t->second)] = 0;
    }
    change_end();
}
const char *thing_move(const Thing *t, int x, int y) {        /* x, y: where its corner would go */
    static Moment kept;
    const char *why = NULL;
    if (x == t->x && y == t->y) return NULL;
    kept.doc = doc; kept.panels = panels;
    if (t->kind == THING_GIRL) return put_girl(x, y + 1, t->right);
    thing_remove(t);
    if (t->kind == THING_DOOR) why = put_door(t->slot, x + 1, y + 2);
    if (t->kind == THING_LADDER) why = put_ladder(x, y, t->h);
    if (t->kind == THING_CREATURE) why = put_creature(t->class, x, y, t->right);
    if (t->kind == THING_MOVER) why = put_mover(t->class, x, y, mover_across(t->class) ? t->w : t->h, t->second < 0 ? -1 : t->second + y - t->y);
    if (why) { char *notes = doc.notes; doc = kept.doc; panels = kept.panels; doc.notes = notes; doc_changes++; }
    return why;
}
const char *thing_turn(const Thing *t) {
    int i = AT(t->x, t->kind == THING_GIRL ? t->y + 1 : t->y);
    if (t->kind != THING_GIRL && t->kind != THING_CREATURE) return "Only Umihara and creatures can look the other way.";
    doc.terrain[i] ^= 1;
    doc_changes++;
    return NULL;
}

/* ================================================ pieces ================================================ */

void piece_take(Piece *p, int x0, int y0, int x1, int y1) {
    clip(&x0, &y0, &x1, &y1);
    look();
    memset(p, 0, sizeof *p);
    p->w = x1 - x0 + 1; p->h = y1 - y0 + 1; p->theme = doc.header.theme;
    memcpy(p->enemy, doc.header.enemy, 6); memcpy(p->mover, doc.header.mover, 7);
    for (int y = 0; y < p->h; y++) for (int x = 0; x < p->w; x++) {
        int i = AT(x0 + x, y0 + y), k = y * p->w + x;
        p->terrain[k] = doc.terrain[i]; p->art[k] = doc.art[i]; p->panel[k] = panels.panel[i]; p->material[k] = panels.material[i];
    }
    for (int y = y0; y <= y1; y++) for (int x = x0 - 1; x <= x1; x++) {          /* half of a pair without a meaning */
        if (x < 0 || !dull[AT(x, y)] || (x >= x0 && x < x1)) continue;
        if (x >= x0) p->terrain[(y - y0) * p->w + x - x0] = 0; else p->terrain[(y - y0) * p->w] = 0;
    }
    for (int i = 0; i < found_count; i++) {           /* she stays; what is cut in half does not come along */
        const Thing *t = &found[i];
        int my = t->kind == THING_GIRL ? t->y + 1 : t->kind == THING_DOOR ? t->y + 2 : t->y, mx = t->kind == THING_DOOR ? t->x + 1 : t->x;
        bool whole = t->x >= x0 && t->y >= y0 && t->x + t->w - 1 <= x1 && t->y + t->h - 1 <= y1 && (t->second < 0 || t->x + (t->right ? 1 : -1) <= x1);
        if (t->kind == THING_LADDER || (whole && t->kind != THING_GIRL)) continue;
        for (int r = 0; r < (t->kind == THING_MOVER ? t->h : 1); r++) for (int c = 0; c < (t->kind == THING_MOVER ? t->w + 1 : 2); c++)
            if (mx + c >= x0 && mx + c <= x1 && my + r >= y0 && my + r <= y1 && p->terrain[(my + r - y0) * p->w + mx + c - x0] < 8) p->terrain[(my + r - y0) * p->w + mx + c - x0] = 0;
    }
}
void piece_erase(int x0, int y0, int x1, int y1) {
    clip(&x0, &y0, &x1, &y1);
    look();
    static Thing list[THINGS];
    int count = found_count;
    memcpy(list, found, sizeof list);
    for (int i = 0; i < count; i++) if (list[i].x >= x0 && list[i].y >= y0 && list[i].x + list[i].w - 1 <= x1 && list[i].y + list[i].h - 1 <= y1) thing_remove(&list[i]);
    erase_blocks(x0, y0, x1, y1);
}
const char *piece_put(const Piece *p, int x0, int y0) {
    const char *why = NULL;
    int enemy[7] = { 0 }, mover[8] = { 0 }, doors[5] = { 0 };
    if (p->theme != doc.header.theme) return "The piece is from a stage with another theme, whose blocks look different. It does not fit here.";
    static Moment kept;
    kept.doc = doc; kept.panels = panels;
    look();
    /* slots may be numbered differently here */
    for (int i = 0; i < p->w * p->h && !why; i++) {
        int t = p->terrain[i], v = i % p->w < p->w - 1 ? p->terrain[i + 1] : 0;
        if (t == 2 || t == 3) { if (v && v < 7 && !enemy[v] && p->enemy[v - 1]) enemy[v] = enemy_slot(p->enemy[v - 1], &why); i++; continue; }
        if (t == 1) {
            if (v) for (int d = 1; d <= 4 && !doors[v & 7]; d++) {
                bool there = false;
                for (int q = 0; q < found_count; q++) there |= found[q].kind == THING_DOOR && found[q].slot == d - 1;
                for (int q = 1; q < 5; q++) there |= doors[q] == d;
                if (!there) doors[v & 7] = d;
            }
            if (v && !doors[v & 7]) why = "Four doors are the most.";
            i++;
            continue;
        }
        int s = t >= 4 && t < 8 ? t : t >= 8 ? t & 7 : 0;
        if (s && !mover[s] && p->mover[s - 1]) mover[s] = mover_slot(p->mover[s - 1], &why);
    }
    if (why) { char *notes = doc.notes; doc = kept.doc; panels = kept.panels; doc.notes = notes; return why; }
    u16 base = panel_for(-1, -1, 0);
    static u16 new_id[65536];
    memset(new_id, 0, sizeof new_id);
    change_begin();
    before.doc = kept.doc; before.panels = kept.panels;
    for (int y = 0; y < p->h; y++) for (int x = 0; x < p->w; x++) {
        int k = y * p->w + x, i = AT(x0 + x, y0 + y), t = p->terrain[k];
        if (!inside(x0 + x, y0 + y) || used[i] == OCCUPIED || (!t && !p->art[k].palette)) continue;
        if (t >= 1 && t <= 3) {                       /* a pair: whole or not at all */
            int v = x + 1 < p->w ? p->terrain[k + 1] : -1;
            bool room = v >= 0 && inside(x0 + x + 1, y0 + y) && used[i + 1] != OCCUPIED;
            if (v > 0) v = t == 1 ? doors[v & 7] : v < 7 ? enemy[v] : v;
            if (room && (v > 0 || t == 1)) put_pair(x0 + x, y0 + y, t, v); else { doc.terrain[i] = 0; written[i] = 1; }
            for (int c = 0; c < 2; c++) {
                if (c && (x + 1 >= p->w || !inside(x0 + x + 1, y0 + y) || used[i + 1] == OCCUPIED)) break;
                if (c && !(room && (v > 0 || t == 1))) { doc.terrain[i + 1] = 0; written[i + 1] = 1; }
                doc.art[i + c] = p->art[k + c];
                panels.panel[i + c] = 0; panels.material[i + c] = NO_MATERIAL;
            }
            x++;
            continue;
        }
        if (t >= 8) t = (t & 0xF8) | mover[t & 7];
        else if (t >= 4) t = mover[t];
        doc.terrain[i] = t; doc.art[i] = p->art[k];
        written[i] = 1;
        if (p->panel[k] && !new_id[p->panel[k]]) new_id[p->panel[k]] = base++;
        panels.panel[i] = new_id[p->panel[k]]; panels.material[i] = p->material[k];
        before.panels.panel[i] = panels.panel[i]; before.panels.material[i] = panels.material[i]; before.doc.terrain[i] = t;       /* its pictures come along */
    }
    change_end();
    return NULL;
}

/* ================================================ the whole stage ================================================ */

bool doc_blank(int theme) {
    static StageDoc s;
    int id = 0;
    for (; id < FIELD_COUNT; id++) if (!stage_spare(id) && stage_from_game(id, &s) && s.header.theme == theme) break;
    if (id == FIELD_COUNT) return false;
    FieldHeader h = s.header;
    stage_free(&s);
    memset(&s, 0, sizeof s);
    s.header = h;
    memset(s.header.enemy, 0, sizeof s.header.enemy); memset(s.header.spawn, 0, sizeof s.header.spawn); memset(s.header.mover, 0, sizeof s.header.mover);
    memset(s.header.door, 0, sizeof s.header.door);
    s.header.water_level = 496;
    s.header.time_limit = 0x500;
    doc_begin(&s);
    const ArtBook *b = art_book(theme);
    int m = 0;
    while (m < b->materials && b->material[m].wall) m++;
    if (m == b->materials) return false;
    paint_blocks(0, 58, 63, 63, m, panel_for(-1, -1, m));
    put_girl(6, 50, true);
    put_door(0, 56, 50);
    forget(step, &steps); forget(again, &redos);
    return true;
}
DocUsage doc_usage(void) {
    static u8 tile[2048];
    u16 palettes = 0;
    DocUsage u = { 1, 0 };
    memset(tile, 0, sizeof tile);
    for (int i = 0; i < STAGE_CELLS; i++) if (doc.art[i].palette) { palettes |= 1 << (doc.art[i].palette & 15); if (!tile[doc.art[i].tile]) { tile[doc.art[i].tile] = 1; u.tiles++; } }
    for (; palettes; palettes &= palettes - 1) u.palettes++;
    return u;
}
