/* The stage editor's hands (pc/stageedit.c) with random work, without a window: tools/check_editor.py builds and runs this.
 *   editor_test assets SEED CHANGES out-folder      stages worked on at random are written there, to be played */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../pc/stageedit.h"
#include "../pc/assets.h"
#include "../pc/host.h"
void frontend_frame(void) {} u16 frontend_pad(int p) { (void)p; return 0; } bool frontend_pad_connected(int p) { (void)p; return 0; }
void frontend_yield(void) {} void frontend_checkpoint(void) {}

static int wrong;
#define NEED(what, ...) do { if (!(what)) { printf("WRONG: " __VA_ARGS__); printf("\n"); wrong++; } } while (0)
static unsigned long long seed;
static int below(int n) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return (seed >> 33) % n; }
static Thing list[THINGS];
static int find(ThingKind k) { int n = things_find(list), c = 0; for (int i = 0; i < n; i++) c += list[i].kind == k; return c; }

static const char *work(char *what) {
    static const int creatures[] = { 4, 13, 5, 15, 16, 7, 33, 3, 8, 9, 17, 18, 19, 20, 22, 23, 24, 28, 47 };
    static const int movers[] = { 8, 9, 32, 33, 14, 15, 11, 12, 24, 25, 46, 47 }, ground[] = { 4, 5, 6, 7, 41, 42, 0 };
    static Piece piece;
    const ArtBook *b = art_book(doc.header.theme);
    int x = below(64), y = below(64), u = x + below(14) - 3, v = y + below(10) - 2, m = below(b->materials), n = things_find(list), t = n ? below(n) : -1, op = below(16);
    sprintf(what, "operation %d at %d,%d to %d,%d", op, x, y, u, v);
    switch (op) {
    case 0: case 1: paint_blocks(x, y, u, v, m, panel_for(x, y, m)); return NULL;
    case 2: case 3: if (!b->material[m].wall) paint_slope(x, y, u, v, m, panel_for(x, y, m), below(2)); return NULL;
    case 4: erase_blocks(x, y, u, v); return NULL;
    case 5: if (b->stamps) paint_stamp(x - 4, y - 4, &b->stamp[below(b->stamps)]); return NULL;
    case 6: return put_girl(x, y, below(2));
    case 7: return put_door(-1, x, y);
    case 8: return put_ladder(x, y, 1 + below(12));
    case 9: case 10: return put_creature(creatures[below(19)], x, y, below(2));
    case 11: return put_mover(movers[below(12)], x, y, 2 + below(20), below(2) ? y + below(10) : -1);
    case 12: return paint_surface(x, y, u, v, ground[below(7)]);
    case 13: if (t >= 0) thing_remove(&list[t]); return NULL;
    case 14: return t >= 0 ? thing_move(&list[t], x, y) : NULL;
    default: piece_take(&piece, x, y, u, v); if (below(3) == 0) piece_erase(x, y, u, v); return piece_put(&piece, below(60), below(60));
    }
}
int main(int argc, char **argv) {
    static StageDoc s, again, first;
    static char err[1000], what[200], path[600];
    if (argc < 5 || !assets_load_folder(argv[1], NULL, 0, err, sizeof err)) { puts(argc < 5 ? "see the top of tools/editor_test.c" : err); return 2; }
    seed = strtoull(argv[2], NULL, 10) * 0x9E3779B97F4A7C15ull;
    int changes = atoi(argv[3]), refused = 0, too_much = 0, checked = 0;
    static int left_alone;
    for (int id = 0; id < FIELD_COUNT; id++) {        /* just opening a stage must not change it, and moving a thing to where it is neither */
        if (!stage_from_game(id, &s)) continue;
        doc_begin(&s);
        NEED(!memcmp(doc.art, s.art, sizeof s.art) && !memcmp(doc.terrain, s.terrain, sizeof s.terrain), "stage %02X is changed by opening it", id);
        NEED(find(THING_GIRL) == 1, "stage %02X: %d girls", id, find(THING_GIRL));
        left_alone++;
    }
    for (int round = 0; round < 7; round++) {
        if (round == 3) continue;                     /* no stage has this theme */
        if (below(3) == 0) NEED(doc_blank(round), "no new stage with theme %d", round);
        else { do ; while (!stage_from_game(below(64), &s) || s.header.theme != round); doc_begin(&s); }
        first = doc;
        for (int i = 0; i < changes; i++) {
            doc_step();
            again = doc;
            const char *why = work(what);
            if (why) { refused++; NEED(!memcmp(again.terrain, doc.terrain, sizeof doc.terrain) && !memcmp(again.art, doc.art, sizeof doc.art) && !memcmp(&again.header, &doc.header, sizeof doc.header), "refused (%s), but it changed something: %s", why, what); }
            NEED(find(THING_GIRL) == 1, "%d girls after %s", find(THING_GIRL), what);
            for (int c = 0; c < STAGE_CELLS; c++) if (doc.terrain[c] >= 0xC0) { NEED(0, "terrain %02X after %s", doc.terrain[c], what); break; }
            if (wrong > 5) return 1;
            if (i % 5 == 0) {
                DocUsage usage = doc_usage();
                checked++;
                if (!stage_check(&doc, err, sizeof err)) {
                    bool fair = strstr(err, "oo many") || strstr(err, "no room");
                    NEED(fair, "after %s: %s", what, err);
                    too_much++;
                    for (int k = below(30) + 1; k-- && doc_undo(); i++) ;
                } else NEED(usage.palettes <= 6, "%d palettes and nobody minds", usage.palettes);
            }
        }
        while (!stage_check(&doc, err, sizeof err) && doc_undo()) ;
        snprintf(path, sizeof path, "%s/%s_%d.tmj", argv[4], argv[2], round);
        NEED(stage_write(path, &doc, err, sizeof err), "writing: %s", err);
        NEED(stage_read(path, &again, err, sizeof err), "reading: %s", err);
        NEED(!memcmp(again.terrain, doc.terrain, sizeof doc.terrain) && !memcmp(again.art, doc.art, sizeof doc.art), "read again it is another stage: %s", path);
        while (doc_undo()) ;
        NEED(doc_steps() == 0, "undo does not end");
        if (changes < 300) NEED(!memcmp(first.terrain, doc.terrain, sizeof doc.terrain) && !memcmp(first.art, doc.art, sizeof doc.art) && !memcmp(&first.header, &doc.header, sizeof doc.header), "undoing everything does not lead back");
    }
    printf("%d stages opened, 6 worked on, %d changes refused, %d of %d checks found too much in a stage\n", left_alone, refused, too_much, checked);
    return wrong != 0;
}
