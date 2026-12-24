/* Changing a stage (stage.h): what the editor's window calls. No drawing in here, so that tests can use it. docs/editor.md */
#ifndef STAGEEDIT_H
#define STAGEEDIT_H
#include "stage.h"
#include "stageart.h"

typedef enum { THING_GIRL, THING_DOOR, THING_LADDER, THING_CREATURE, THING_MOVER } ThingKind;
typedef struct {
    ThingKind kind;
    int x, y, w, h;                                   /* cells it takes; a mover: its marks */
    int slot;                                         /* creature 1-6, mover 4-7, door 0-3 */
    int class;                                        /* creature, mover */
    int second;                                       /* mover: row or column of the mark beside the others, -1 = none */
    bool right;                                       /* girl, creature: looks to the right */
} Thing;
enum { THINGS = 512, LADDER_WIDTH = 2 };

extern StageDoc doc;                                  /* the one being edited */
extern Panels panels;
extern unsigned doc_changes;                          /* goes up with every change */

void doc_begin(const StageDoc *s);                    /* takes it (and its notes); forgets what could be undone */
bool doc_blank(int theme);                            /* a floor, the girl and a door */
void doc_step(void);                                  /* before a change that the player will see as one */
void doc_step_back(void);                             /* as if doc_step's change had never been: while dragging */
void doc_step_drop(void);                             /* the same, and forget the step */
bool doc_undo(void);
bool doc_redo(void);
int  doc_steps(void);

int  things_find(Thing out[THINGS]);
int  thing_at(const Thing *list, int count, int x, int y);        /* -1 */
typedef enum { FREE, SOLID_GROUND, OCCUPIED } CellUse;
CellUse cell_use(int x, int y);

/* Rectangles of blocks. `joined`: part of the panel at from_x, from_y if that is of the same material; else a panel of its own. */
void paint_blocks(int x0, int y0, int x1, int y1, int material, u16 panel);
u16  panel_for(int x, int y, int material);           /* the panel there, or a new one */
/* from one corner to the other, one down for two across; ground below it to the lower row. ceiling: the other way round */
void paint_slope(int x0, int y0, int x1, int y1, int material, u16 panel, bool ceiling);
void erase_blocks(int x0, int y0, int x1, int y1);
void paint_stamp(int x, int y, const Stamp *stamp);
/* class 0 = plain ground again. NULL, or a sentence why it cannot be */
const char *paint_surface(int x0, int y0, int x1, int y1, int mover_class);

/* All return NULL or a sentence for the player. x, y: the cell she is held over; things that stand look for the floor. */
const char *put_girl(int x, int y, bool right);
const char *put_door(int number, int x, int y);       /* number -1: the first free one */
const char *put_ladder(int x, int y, int rows);
const char *put_creature(int class, int x, int y, bool right);
const char *put_mover(int class, int x, int y, int rows, int second);
void thing_remove(const Thing *t);
const char *thing_move(const Thing *t, int x, int y);
const char *thing_turn(const Thing *t);
bool creature_stands(int class);
bool mover_across(int class);                         /* its marks are a row, not a column */

/* pieces, for copy and paste, also between stages of a theme */
typedef struct { int w, h, theme; u8 terrain[STAGE_CELLS]; Art art[STAGE_CELLS]; u8 enemy[6], mover[7]; u16 panel[STAGE_CELLS]; s8 material[STAGE_CELLS]; } Piece;
void piece_take(Piece *p, int x0, int y0, int x1, int y1);
const char *piece_put(const Piece *p, int x, int y);
void piece_erase(int x0, int y0, int x1, int y1);     /* everything but the girl */

typedef struct { int tiles, palettes; } DocUsage;
DocUsage doc_usage(void);
#endif
