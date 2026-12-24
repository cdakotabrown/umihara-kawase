/* The renderer: draws the picture from the PPU's memory and registers (host.c), at the original 256 pixels or wider.
 * It also provides the functions host.c calls, declared in snes/snes.h: ppu_frame_start, ppu_line, ...
 * See docs/video.md. */
#ifndef VIDEO_H
#define VIDEO_H
#include "../c/game.h"

enum { VIEW_MAX = 432, VIEW_MIN = 256, VIEW_HEIGHT = 224 };
extern int view_width;                    /* 256 = the original picture; even, up to VIEW_MAX. ppu_fb is view_width x 224 XRGB
                                           * without gaps. Change it only between pictures; host_draw() then redraws */
extern bool video_sprite_limit;           /* at most 32 sprites and 34 tiles of them on a line, as on the console: sprites
                                           * flicker or lose parts. Only at width 256; always in parity mode */
extern bool video_hud_edges;              /* wide pictures: score, lives and time near the edges (else in the middle 256) */

extern bool video_stretch_backdrop;       /* wide pictures: the field's photograph over the whole width (else its mirror image at the sides) */
extern bool video_half_waves;             /* host.c: the waves on the water half transparent */

/* The width that fills a screen of this shape. Pixels are 1.0 wide if square; 7/6 is a 4:3 television's */
int video_width_for(double screen_aspect, double pixel_aspect);

void video_vblank(void);                  /* host.c, just before nmi_handler: the sprites drawn for the next picture */
#endif
