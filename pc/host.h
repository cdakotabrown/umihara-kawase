/* The machine under the readable C (c/): registers, DMA, vblank, the water line interrupt, battery RAM and the
 * coroutine (coro.h) that lets the game's one task wait for a frame from any depth. The picture comes from snes/ppu.c and the
 * sound from snes/apu_glue.c. */
#ifndef HOST_H
#define HOST_H
#include "../c/game.h"

extern u32 *ppu_fb;                       /* 256 x 224 XRGB to draw into, NULL = do not draw */
extern bool host_parity;                  /* pads and time come from a log of the real game (parity.h) */
extern unsigned long host_yields;         /* logic frames finished by the game's task */
extern void (*host_on_field_over)(bool cleared);      /* host_field_alone (c/game.h): an attempt has ended */

void host_load_image(const u8 *image, size_t size);   /* fills rom[] from a raw 1 MiB LoROM image; else use assets_load */
void host_init(const u8 *image, size_t size);         /* the same if image is not NULL */
void host_run(void);                                  /* power on; returns after host_quit() */
void host_quit(void);
void host_reset(void);                                /* start over at the next frame */
void host_draw(void);                                 /* the present picture into ppu_fb once more; the game does not move on */
extern const double host_frame_rate;                  /* pictures per second */
extern void (*host_poke)(void);                       /* for tests: called at every vblank after the pads are read, may change wram */

/* The Enhanced picture (docs/video.md): only while a field runs, never in parity mode. The game's memory stays the same with it. */
extern bool host_early;                   /* show what the logic has just done, not one frame later as the console does */
extern bool host_steady_water;            /* with host_early: the water neither flickers nor jumps in brightness */

/* the front end supplies these */
void frontend_frame(void);                /* a picture is complete: show it, keep time, take the sound */
u16 frontend_pad(int player);             /* SNES pad bits as in $4218: B Y Select Start up down left right A X L R 0000 */
bool frontend_pad_connected(int player);  /* only asked about the second pad */
void frontend_yield(void);                /* the game's task finished a logic frame */
void frontend_checkpoint(void);           /* before every logic frame: state_save, state_load, state_rewind_step (state.h) are allowed here */
void host_fail(const char *what);
extern void (*host_message)(const char *);            /* the program ends because of this */
extern void (*host_notice)(const char *);             /* something to tell the player while the game goes on; NULL: stderr */

/* A frame of the game's logic that turns its loops (host_busy, c/game.h) more often than this is given up: docs/state.md. For tests. */
enum { HOST_MOST_TURNS = 1000000 };
extern unsigned host_most_turns;
extern unsigned host_turns_seen;                      /* the most in one frame so far */
#endif
