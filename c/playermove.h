/* How the girl moves: walking, jumping, ladders, ledges, being hurt. See docs/playermove.md. */
#ifndef PLAYERMOVE_H
#define PLAYERMOVE_H
#include "terrain.h"

/* Positions are 1/64 pixel, y with Y_ORIGIN added; speeds are 1/64 pixel per frame, y down (see terrain.h). */

/* $0400: everything about her. (c/scene.h describes the same bytes from the drawing side.) */
typedef struct {
    u16 flags;                  /* 00 GIRL_* */
    u16 sink;                   /* 02 written by the terrain code: how deep her feet stand in a sloped tile */
    u16 x, y;                   /* 04 centre */
    s16 vx, vy;                 /* 08 */
    u16 px, py;                 /* 0C the same position in map pixels */
    u16 half_w, half_h;         /* 10 hit box for enemies: 6 and 10 pixels */
    u16 unused14[6];
    u16 pose;                   /* 20 body picture (even) */
    u16 unused22;
    u16 walk_phase;             /* 24 high byte: walking picture, 0-11 */
    u16 crouch_or_fall;         /* 26 on the ground: 0-4, how far she has crouched; in the air: frames, up to 15 */
    u16 air_speed_limit;        /* 28 fastest steering in the air: speed at take-off, between 32 and 96 */
    s16 dangle;                 /* 2A pull of the line built up while crouching (over an edge) */
    s16 pull_x, pull_y;         /* 2C speed the line added this frame */
    s16 last_vy; u16 rod_pose;  /* 30 last_vy: vy before this frame: how hard she lands on a moving platform */
    u16 knockdown;              /* 34 low byte: frames left; high byte: 1 = sliding, 0 = sitting dizzy */
    u16 ledge;                  /* 36 climbing onto a ledge: progress 0-39; otherwise frames until she can grab one */
    u16 safe_time;              /* 38 frames of invulnerability */
    u8 exit_timer, exit_door;   /* 3A leaving through a door: frame + 1, and which door */
    u16 death;                  /* 3C dying: low byte frames left, high byte kind */
    u8 death_clock;             /* 3E */
    u8 turn_grace;              /* 3F after pressing left/right: while it runs, up/down stops her (to aim the cast) */
} Girl;
#define girl (*RAM_AT(Girl, 0x0400))

enum {
    GIRL_LEFT = 0x0001,         /* facing left */
    GIRL_GROUNDED = 0x0002,
    GIRL_WALKING = 0x0004,
    GIRL_LADDER_TOP = 0x0010,   /* on the last rungs: may step off sideways */
    GIRL_LADDER_ODD = 0x0020,   /* parity of the ladder's top tile, so the rungs match her hands */
    GIRL_FLOOR = 0x07C0,        /* what she stands on, from the terrain code: */
    GIRL_FALLS_RIGHT = 0x0040,  /*   slope falling to the right */
    GIRL_FALLS_LEFT = 0x0080,   /*   slope falling to the left */
    GIRL_SLOT = 0x0700,         /*   which platform slot (0 = plain terrain) */
    GIRL_ON_LADDER = 0x0800,
    GIRL_ON_LEDGE = 0x1000,     /* hanging from a ledge and climbing up */
    GIRL_ACTIVE = 0x8000,
};

/* $A0: the working copy that the terrain and line code act on; her first 12 bytes go here and back each frame */
#define girl_body (*RAM_AT(Body, BODY_WORK))
#define held    RAM16(0x00F8)   /* her view of the pad: nothing while she is knocked down */
#define pressed RAM16(0x00FA)

/* per platform slot: speed in x, drift in y, and properties ($0470 is an array of bytes) */
#define slot_speed_x(slot) RAMS16(0x0450 + (slot) * 2)
#define slot_drift_y(slot) RAMS16(0x0440 + (slot) * 2)
#define slot_flags(slot)   RAM8(0x0470 + (slot))
enum { SLOT_WET_ONLY = 0x04, SLOT_LEVEL = 0x08, SLOT_SLIPPERY = 0x40, SLOT_DEADLY = 0x80 };


void player_init(void);                          /* func_8090AF */
void player_update(void);                        /* func_80972F */
void player_store_pixels(void);                  /* func_809E43 */
void player_touch_deadly(void);                  /* func_80914E */
void player_knock_down(u16 direction, u16 speed);        /* func_8091D4: direction bit 0 = pushed to the left */
void player_stun(u16 frames);                    /* $809241 */

/* other areas */
extern void line_pull_player(void);              /* $80A37C (scene): adds the line's pull to girl_body.vx, vy */
extern void exit_begin(u16 door_tile);           /* $80A7EA (scene) */
extern void exit_tick(void);                     /* $80A84B (scene) */
extern void death_tick(void);                    /* $80AA00 (scene) */
extern void sound_effect(u8 sfx);                /* $808968 (kernel) */
#endif
