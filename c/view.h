/* What a picture wider than the console's needs to know beyond its sprite table: the sprites left out or misplaced there
 * because they are off the original 256 pixels. For the renderer (pc/video.c) only: nothing in the game reads it, so
 * the game runs the same at any width. See docs/video.md. */
#ifndef VIEW_H
#define VIEW_H
#include "game.h"

enum ViewKind {
    VIEW_SCREEN,                                 /* logo, title, menus, game over: made for 256 pixels */
    VIEW_STAGE,                                  /* a field, 512 pixels wide */
    VIEW_ENDING,                                 /* the last field, with the staff roll in front of it */
    VIEW_BARE,                                   /* a technique demonstration: a few blocks on black */
};
enum {
    VIEW_PIECES = 192, VIEW_SLOTS = 24,
    VIEW_REACH = 176,                            /* pixels kept on either side of the original screen: all of a wide view can lie
                                                  * on one side of it when the camera is at the field's edge */
};

/* Fixed-width fields only: save states hold a View as it is. */
typedef struct { s16 x; u16 attr; u8 y, big, before, in_front; } ViewPiece;     /* 8 bytes */
typedef struct { s16 x; u16 y, oam_pos; u16 used; } ViewSlot;                    /* 8 bytes */
typedef struct {
    ViewPiece piece[VIEW_PIECES];                /* sprites left out of the table, in the order they were drawn. Such a piece
                                                  * comes just before table entry `before` in priority */
    ViewSlot slot[VIEW_SLOTS];                   /* line and girl: where sprites 0-23 really are, as long as the table's
                                                  * entry still has the position `oam_pos` */
    u16 pieces, unused;
} ViewSprites;
typedef struct {
    ViewSprites drawn, shown;                    /* by the game for the next picture; what goes with the PPU's table now */
    u16 kind, unused;                            /* enum ViewKind of the picture shown */
} View;

#ifdef UMIHARA_PROGRAM
extern View view;
void view_begin(void);                                                       /* the objects are about to be drawn again */
void view_piece(s16 x, s16 y, u16 attr, bool big, int before, bool in_front); /* not in the table: too far left or right */
void view_slot(int n, s16 x, u16 y);                                         /* after writing sprite n (0-23) */
#else                                            /* the test programs draw nothing */
static inline void view_begin(void) {}
static inline void view_piece(s16 x, s16 y, u16 attr, bool big, int before, bool in_front) {}
static inline void view_slot(int n, s16 x, u16 y) {}
#endif
#endif
