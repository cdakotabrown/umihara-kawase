/* Small moving things ("critters"): minnows, butterflies, bouncing eggs, fireballs, electric sparks.
 * Also the splash trigger and the slow noise that steers spawning. See docs/critters.md. */
#ifndef CRITTERS_H
#define CRITTERS_H
#include "terrain.h"

/* Positions are as for all bodies (terrain.h). Velocities are 1/64 pixel per frame. */
enum { MAP_TOP = Y_ORIGIN };

typedef struct {                /* 12 of these at $0A00 */
    u16 flags;                  /* 00 enum CritterFlags; 0 = free */
    u16 unused02;
    u16 x, y;                   /* 04 */
    s16 vx, vy;                 /* 08 (butterflies keep vy in 1/1024 pixel) */
    s16 px, py;                 /* 0C whole pixels, set every frame for drawing and the hit test */
    u16 half_w, half_h;         /* 10 hit box, pixels */
    u16 unused14;
    u16 class;                  /* 16 CritterClass in bank $81 */
    u16 frame;                  /* 18 8.8 animation frame, bit 15 = draw the mirrored version */
    u16 state;                  /* 1A these three depend on the class */
    u16 timer;
    u16 aux;
} Critter;

enum CritterFlags {
    CRITTER_LIVE = 0x8000,
    CRITTER_HARMLESS = 0x2000,  /* does not hurt the girl */
    CRITTER_SPRITE = 0x0007,    /* sprite sheet slot (1-7), see c/metasprites.c */
};
enum { CRITTERS = 0x0A00, CRITTER_COUNT = 12 };
#define critters RAM_AT(Critter, CRITTERS)

typedef struct __attribute__((packed)) { u16 update, flags; u8 half_h, half_w; } CritterClass;
enum {                          /* the class records in bank $81 */
    CLASS_EGG_SPINNING = 0xD96E, CLASS_EGG = 0xD974, CLASS_MINNOW = 0xD97A, CLASS_BUTTERFLY = 0xD980,
    CLASS_STONE = 0xD986, CLASS_FIREBALL = 0xD98C, CLASS_ELECTRIC_BALL = 0xD992,
};

/* globals: names in cfg/ram.d/critters.txt */
#define noise_phase      (&RAM16(0x04B8))        /* [4] */
#define girl_perches     RAM8(0x025C)            /* bit n = a butterfly sits on perch n of the girl */
#define splash_cooldown  RAM16(0x0BC8)
#define water_level_px   RAMS16(0x0BB2)
#define water_speed_px   RAMS16(0x0BBA)
#define water_y          RAM16(0x0BBC)           /* the surface now and a frame ago, 1/64 pixel */
#define water_y_before   RAM16(0x0BBE)

/* the pool */
void critters_reset(void);                                   /* func_81D998 */
void critters_update(void);                                  /* func_81DA2E */
bool critter_slot_free(void);                                /* func_81D9C6 */
Critter *critter_new(u16 class, u16 sprite_slot);            /* func_81D9AD */
Critter *critter_new_from(u16 class, u16 object);            /* func_81D9DF: with the sprite slot of an object */
void minnow_place(bool left, u16 cell, u16 sprite_slot);    /* loc_81D169 */
void butterfly_place(bool left, u16 cell, u16 sprite_slot); /* loc_81D179 */

/* class handlers (reached through CritterClass.update) */
void egg_spinning_update(Critter *c);                        /* loc_81DA83 */
void egg_update(Critter *c);                                 /* loc_81DA6D */
void minnow_update(Critter *c);                              /* func_81DBD3 */
void butterfly_update(Critter *c);                           /* func_81DD6D */
void stone_update(Critter *c);                               /* loc_81E2EB */
void fireball_update(Critter *c);                            /* loc_81E311 */
void electric_ball_update(Critter *c);                       /* loc_81E6A3 */

/* water splash (an ordinary object of class 2, always in slot 7) */
void splash_cooldown_reset(void);                            /* func_81D397 */
void splash_cooldown_tick(void);                             /* func_81D39D */
void splash_check(u16 object, u16 new_x, u16 new_y);         /* func_81D3A8 */
void splash_init(u16 object, u16 x);                         /* func_81D1EF */

/* slow noise */
void noise_reset(void);                                      /* func_81D270 */
void noise_step(void);                                       /* func_81D298 */
u16 slow_noise(u16 offset);                                  /* func_81D2C3: 0-255 */
u16 random2_next(void);                                      /* func_81D361: a second generator, at $023E */

/* distance to the girl, for the objects' AI */
u16 girl_distance(u16 x, u16 y);                             /* loc_81D209: true distance, pixels */
u16 girl_distance_rough(u16 x, u16 y);                       /* loc_81D246: |dx| + |dy|, pixels */

#endif
