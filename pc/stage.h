/* A stage as a document: read from the game or from a Tiled file, written to one, and put into the running game to be played. The editor
 * (ui_editor.c) works on these. Formats: docs/fields.md (the game's), docs/assets.md (the file's). */
#ifndef STAGE_H
#define STAGE_H
#include "../c/fields.h"

enum { STAGE_CELLS = MAP_W * MAP_H, STAGE_THEMES = 7, STAGE_COLOURS = 6 };
enum { ART_FRONT = 1, ART_FLIP_X = 2, ART_FLIP_Y = 4 };
typedef struct { u16 tile; u8 palette, flags; } Art;  /* one of the theme's 2048 tiles in one of its palettes 1-15; palette 0 = nothing here */
typedef struct {
    FieldHeader header;                               /* its map pointer means nothing */
    u8 terrain[STAGE_CELLS];                          /* ids and markers as in the packed map */
    Art art[STAGE_CELLS];
    u8 palettes[STAGE_COLOURS];                       /* the order the stage had them in, 0 = none; kept as far as it goes */
    char *notes;                                      /* the editor's own, or NULL: text without quotes and line ends */
} StageDoc;

bool stage_from_game(int id, StageDoc *s);            /* false: there is no such stage */
bool stage_spare(int id);                             /* one of the 14 ids the game has no stage for: a file in a mod makes one */
bool stage_read(const char *path, StageDoc *s, char *err, size_t n);
bool stage_write(const char *path, const StageDoc *s, char *err, size_t n);
bool stage_check(const StageDoc *s, char *err, size_t n);         /* can the game show and run it? The sentence says what is too much */
bool stage_put(const StageDoc *s, int id, char *err, size_t n);   /* checked, and into rom[] as this id until the assets are read again */
void stage_undo_put(void);                            /* rom[] as it was before */
void stage_free(StageDoc *s);

typedef struct { u32 argb[15][16]; u8 pixel[2048][64]; u32 backdrop[224][512]; } StageTheme;    /* pixel: colour 0-15, 0 = see-through */
void stage_theme(int theme, StageTheme *t);

/* A creature or mover as it stands there. argb: malloc'ed, w x h, 0 = nothing; its middle is at x, y. False: it has no picture. */
typedef struct { int w, h, x, y; u32 *argb; } StagePicture;
bool stage_picture(bool mover, int class, int frame, StagePicture *p);
bool stage_girl(StagePicture *p);
const char *stage_class_name(bool mover, int class);
int stage_spoilt_pair(const u8 terrain[4096], const FieldHeader *h);       /* a pair that a pillar or shutter beside it would spoil, or -1 (assets.c) */
#endif
