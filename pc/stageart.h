/* How the stages of a theme are drawn, learned from these stages when the program runs: so nothing of the game's art is in this source.
 * With it the editor needs only shapes ("a block of this kind here") and finds the tiles itself. How: docs/editor.md */
#ifndef STAGEART_H
#define STAGEART_H
#include "stage.h"

enum { MATERIALS = 40, STAMPS = 160, STAMP_SIDE = 24, NO_MATERIAL = -1 };
typedef struct { Art fill; bool wall; int cells, inner, plain; u32 shapes; } Material;  /* wall: scenery behind her, no terrain. inner: cells with only
                                                       * their own around them, plain: those with the tile `fill`. shapes: bit s = there are pictures for shape s */
typedef struct { u8 w, h; u16 cells; Art *art; u8 *shape; } Stamp;       /* rocks and plants to put down as they are, w x h; shape 0 = scenery */
typedef struct {
    int materials, stamps;
    Material material[MATERIALS];                     /* the most used first */
    Stamp stamp[STAMPS];
    bool door_known, ladder_known;
    bool belt_known, spikes_known;
    Art spikes;                                       /* in the cell above deadly ground */
    u8 mover_used[64];                                /* classes in this theme's stages */
    Art door[4][4];                                   /* its marker is at column 1, row 2 */
} ArtBook;
const ArtBook *art_book(int theme);                   /* learned at the first call */

/* Which cells belong together: one panel is drawn as one block with its border around it. */
typedef struct { u16 panel[STAGE_CELLS]; s8 material[STAGE_CELLS]; } Panels;             /* panel 0: none */
void art_panels(const StageDoc *s, Panels *p);        /* of a stage as it is drawn now */
/* Draws the cells of a panel in `redraw` anew, for their shapes and neighbours. */
void art_draw(StageDoc *s, const Panels *p, const u8 redraw[STAGE_CELLS]);
/* the cells of moving belts among `redraw`, and spikes above the deadly ones */
void art_surfaces(StageDoc *s, const u8 redraw[STAGE_CELLS]);
enum { ON_BELT = 1, ON_SPIKES, ON_ICE };
int surface_kind(int mover_class);                    /* 0 = none of these */
bool art_same_around(const StageDoc *a, const Panels *p, const StageDoc *b, const Panels *q, int cell);
void art_ladder(StageDoc *s, int column, int top, int rows);
#endif
