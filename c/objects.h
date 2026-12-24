/* The object pool: every enemy, boss, frog, ink blob and splash. How they live, get hooked, are reeled in, die, and
 * how new ones are chosen. Behaviour of each class: c/enemies.c. See docs/objects.md. */
#ifndef OBJECTS_H
#define OBJECTS_H
#include "terrain.h"

/* 12 of these at $0800. While one runs, its first 12 bytes live in a working copy at $A0 (`Body *b`), which is
 * written back afterwards; the fields in the pool then still hold last frame's values. */
typedef struct {
    Body body;                  /* 00 flags (enum ObjectFlags), foot_gap, x, y, vx, vy */
    s16 px, py;                 /* 0C position in whole pixels, field coordinates */
    u16 half_w, half_h;         /* 10 hit box, pixels */
    u16 unused14[2];
    s16 hooked;                 /* 18 0 = free; > 0 dizzy for that many frames; < 0 on the hook (see HOOKED_) */
    u16 class;                  /* 1A ObjectClass in bank $81 */
    u16 frame;                  /* 1C 8.8 animation frame, bit 15 = flicker */
    u16 slot;                   /* 1E which of the field's 8 enemy slots it belongs to: sprites and population count */
    u16 state, timer, aux, aux2; /* 20 meaning depends on the class */
    s16 hit_dy;                 /* 28 hit box offset, pixels */
} Object;

enum ObjectFlags {
    OBJ_LEFT = 0x0001,          /* faces left */
    OBJ_GROUNDED = 0x0002,
    OBJ_FROZEN = 0x0800,        /* not updated (a frog waiting in its shark or bucket) */
    OBJ_NO_HOOK = 0x1000,       /* the hook passes through */
    OBJ_HARMLESS = 0x2000,      /* no contact with the girl */
    OBJ_ANCHORED = 0x4000,      /* cannot be put in the rucksack: hurts even while dizzy */
    OBJ_LIVE = 0x8000,
};
enum { HOOKED_FRESH = -1, HOOKED_HELD = -16 };   /* counts down from the bite, then stays */

/* Class records, bank $81. Handlers are 16-bit addresses in the same bank. Rare classes have a cut-off record. */
typedef struct __attribute__((packed)) {
    u16 update;                 /* 00 every frame while free */
    u16 appear;                 /* 02 find a place for a randomly appearing one; carry = failed */
    u16 move;                   /* 04 one of the terrain movers: MoveResult */
    u16 dizzy;                  /* 06 every frame after coming off the hook */
    u8  sprites[3];             /* 08 packed sprite sheet */
    u8  palette;                /* 0B low nibble: which colours; high nibble: second set of the same animal */
    u8  hook_dx, hook_dy;       /* 0C how far from the centre the hook can sit, pixels */
    s16 weight;                 /* 0E added to the line's stretch before it pulls: HIGHER is lighter */
    s16 score;                  /* 10 points, BCD; negative = an extra life instead */
    s16 stars_dy;               /* 12 where the dizzy stars circle; 0 or 1 = none */
    u16 place;                  /* 14 create from a marker in the field map */
    u16 birth;                  /* 16 initialise as another object's child; carry = failed */
    u8  half_h, half_w;         /* 18 hit box */
    u16 on_hook;                /* 1A every frame while hooked */
    u16 touch;                  /* 1C the girl walked into it */
} ObjectClass;
#define object_class(o) ((const ObjectClass *)&rom[0x8000 + ((o)->class & 0x7FFF)])

enum { OBJECTS = 0x0800, OBJECT_COUNT = 12 };
#define objects RAM_AT(Object, OBJECTS)
#define object_at(address) RAM_AT(Object, address)
static inline u16 object_address(const Object *o) { return (const u8 *)o - wram; }
enum { CLASS_TABLE = 0x81D3E9,  /* 64 pointers: class id (field header) -> record */
       CLASS_PUFF = 0xD47C };   /* class 0/1: the puff of smoke something appears from or vanishes into */

/* --- globals (cfg/ram.d/objects.txt) --- */
#define object_current   RAM16(0x0090)
#define object_new       RAM16(0x0092)
#define object_count     RAM16(0x026B)
#define slot_class_id(s) RAM16(0x0480 + 2 * (s))     /* slot 0 = puff, 1-6 from the field header, 7 = splash */
#define slot_class(s)    RAM16(0x0490 + 2 * (s))     /* their records */
#define spawn_wait(s)    RAM16(0x04A0 + 2 * (s))     /* these four have an entry per random slot: 0-3 = slots 1-4 */
#define spawn_weight(s)  RAM16(0x04A8 + 2 * (s))
#define spawn_limit(s)   RAM16(0x04B0 + 2 * (s))
#define spawn_pressure   RAM16(0x04C0)               /* sum of the weights of everything alive */
#define girl_y_clock     RAM16(0x04DC)
#define girl_y_mean      RAM16(0x04DE)               /* her y averaged over the last 64 frames */
#define girl_y_log(i)    RAM16(0x04E0 + 2 * (i))     /* 16 samples, a sixteenth of y each */

/* The parts of the girl ($0400) and the line ($0600) used here; full layouts: playermove.h, line.h */
#define girl_flags       RAM16(0x0400)
#define girl_x           RAM16(0x0404)
#define girl_y           RAM16(0x0406)
#define girl_vx          RAMS16(0x0408)
#define girl_px          RAMS16(0x040C)
#define girl_py          RAMS16(0x040E)
#define girl_half_w      RAM16(0x0410)
#define girl_half_h      RAM16(0x0412)
#define line_mode        RAM16(0x0600)               /* $10 = the hook is on something and the line has no bend */
#define line_length      RAM16(0x0602)
#define line_rest_length RAM16(0x0604)               /* length at which it is slack, bit 15 inverted */
#define line_flags       RAM16(0x0608)
#define line_catch       RAM16(0x060C)               /* the object on the hook */
#define line_catch_give  RAM16(0x060E)               /* how freely the catch follows: $800 = fully */
#define hook_dx          RAMS16(0x0610)              /* hook relative to the catch, pixels */
#define hook_dy          RAMS16(0x0612)
#define reel_in          RAM16(0x0614)               /* catch spiralling into the rucksack: radius * 16, 0 = not */
#define rucksack_px      RAMS16(0x0618)
#define rucksack_py      RAMS16(0x061A)

/* pool */
void object_pool_clear(void);                        /* func_819A88 */
void object_pool_update(void);                       /* func_819AA0 */
void object_update(Object *o);                       /* func_819AC3 */
void object_finish(Object *o, Body *b);              /* $819AEF: the second half of it */
void object_remove(Object *o);                       /* loc_819BF7 */
void object_release_slot(u16 slot);                  /* func_819C22 */
void object_to_puff(Object *o, Body *b);             /* loc_81A0A7 */

/* random appearances */
void spawn_reset(void);                              /* func_81CB6D */
void spawn_update(void);                             /* func_81CBD0 */
u16  spawn_noise(u16 offset);                        /* func_81CBBF */
bool spawn_find_place(u16 *x, u16 *y);               /* func_81CD23 */

/* creation. NULL = no free object or no room */
Object *object_create(u16 slot, u16 appearing_slot); /* func_81CC76, func_81CC72 */
Object *object_create_child(u16 slot, const Body *parent);       /* func_81CC8A */
Object *object_place_common(bool left, u16 cell, u16 slot);     /* func_81CEFD: from a map marker; c/placements.c */
void object_place_marker(u16 handler, bool left, u16 cell, u16 slot);

/* movement shared by the behaviours. MoveResult bits */
void object_friction(Body *b);                       /* func_819F12 */
void object_gravity(Body *b);                        /* func_819F90 */
void object_wall_gravity(Body *b);                   /* loc_819FA6 */
void object_drift(Body *b);                          /* loc_819FCD */
u16  object_move(Object *o, Body *b);                /* the class's own mover */
u16  body_drift(Object *o, Body *b);                 /* func_81972B: a mover that ignores the terrain */
u16  body_move_as_point(Object *o, Body *b);         /* func_819748: the hook's tip stops at the terrain, while hooked */
u16  object_land(Body *b, u16 result);               /* loc_819FFB */
u16  object_fall(Object *o, Body *b);                /* func_819FDE */
u16  object_step(Object *o, Body *b);                /* func_819FF3: the same without gravity */
void object_stop_at(Body *b, u16 result);            /* func_81A018 */
void object_dizzy_sound(Object *o);                  /* func_819D45 */
void object_reel_in(Object *o, Body *b);             /* loc_819C9E */

/* the usual handlers */
void object_dizzy(Object *o, Body *b);               /* loc_819C70 */
void object_shake_off(Object *o, Body *b);           /* loc_819C5C */
void object_pulled(Object *o, Body *b);              /* loc_819DAA */
void puff_update(Object *o, Body *b);                /* func_81A033 */
void splash_update(Object *o, Body *b);              /* func_81A0D0 */

/* c/enemies.c: runs the handler at $81:address. False if we have no C for it. */
typedef void ObjectHandler(Object *o, Body *b);
ObjectHandler *enemy_handler(u16 address);

/* How far the line is pulled beyond its rest length, pixels */
static inline s16 line_stretch(void) { return line_length - (line_rest_length ^ 0x8000); }

/* small signed helpers used all over */
static inline s16 clamp(s16 v, s16 low, s16 high) { return v < low ? low : v > high ? high : v; }
static inline s16 toward_zero(s16 v, s16 step) {
    if (v > 0) return v > step ? v - step : 0;
    return v < -step ? v + step : 0;
}

/* other areas */
extern bool object_place(u16 class, bool left, u16 cell, u16 slot);          /* c/placements.c */
extern u16  slow_noise(u16 offset);                  /* $81D2C3: 0-255 */
extern void score_add(u16 points);                   /* $80E820: BCD */
extern void lives_add(void);                         /* $80E8F4 */
extern void player_touch_deadly(void);               /* $80914E */
extern void player_knock_down(u16 direction, u16 speed);         /* $8091D4: bit 0 = to the left */
extern void player_stun(u16 frames);                 /* $809241 */
#endif
