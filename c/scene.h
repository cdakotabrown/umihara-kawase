/* What surrounds the girl and the line on screen: camera, drawing them, doors, dying, loading a field, casting.
 * See docs/scene.md. */
#ifndef SCENE_H
#define SCENE_H
#include "playermove.h"
#include "line.h"

/* girl.death, high byte: what death_tick does. Low byte: frames left. */
enum { DEATH_FALL = 0, DEATH_SQUASHED = 1, DEATH_AT_ONCE = 2, DEATH_FALL3 = 3, DEATH_FALL4 = 4, DEATH_FLUTTER = 0xFF };

void line_pull_player(void);
void player_draw(void);
void exit_begin(u16 door_tile);
void exit_tick(void);
void exit_clear_door(void);
void death_tick(void);
void squash_picture(u16 height, u16 picture);
void field_load(void);
void field_scan_markers(void);
void map_extend_edges(void);
void map_draw_screen(void);
void camera_update(void);
void line_draw_enable(void);
void line_draw(void);
void line_raster(s16 x0, s16 y0, s16 x1, s16 y1, u8 stripes, u8 phase);
void line_reset(void);
void line_frame(void);
bool line_check_cut(void);

/* other areas */
extern void splash_check(u16 object, u16 new_x, u16 new_y);     /* 81D3A8 (critters): the water surface was crossed */
extern void redraw_cells(u16 cell, u16 source, int width, int rows);     /* 8283FF (movers) */
extern void movers_register(int slot, u16 cell);         /* 828593 (movers) */
extern bool object_place(u16 class_id, bool left, u16 cell, u16 slot);     /* the class record + $14 (placements) */
#endif
