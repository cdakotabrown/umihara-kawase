/* The object pool: life cycle, the hook, reeling in, random appearances. See docs/objects.md. */
#include "objects.h"
#include "kernel.h"
#include "smallbody.h"

enum { SFX_APPEAR = 0x0D };
enum { GRAVITY = 0x12, FALL_MAX = 0x180, STANDING_VY = 0x30 };   /* standing bodies keep pressing on the ground */
enum { LINE_HOLDS_CATCH = 0x6000, LINE_TRAILING = 0x8000 };      /* line_flags, probably */
enum { SLOPE_BITS = MOVE_FALLS_RIGHT | MOVE_RISES_RIGHT };
#define body_slot(b) ((b)->flags >> 8 & 7)

/* ---------------------------------------------------------------- the pool ---- */

/* func_819A88 */
void object_pool_clear(void) {
    object_count = 0;
    spawn_pressure = 0;
    memset(objects, 0, OBJECT_COUNT * sizeof(Object));
}

/* func_819AA0 */
void object_pool_update(void) {
    for (int i = 0; i < OBJECT_COUNT; i++) {
        if (!(objects[i].body.flags & OBJ_LIVE)) continue;
        object_current = object_address(&objects[i]);
        object_update(&objects[i]);
    }
}

/* func_819C22: a dead or caught enemy makes room for another one */
void object_release_slot(u16 slot) {
    int i = (slot & 0xFF) - 1;
    if (i < 0 || i >= 4) return;
    s16 left = spawn_pressure - spawn_weight(i);
    spawn_pressure = left < 0 ? 0 : left;
}

/* loc_819BF7 */
void object_remove(Object *o) {
    if (object_address(o) == line_catch) line_flags &= ~LINE_HOLDS_CATCH;
    if (o->hooked) sound_effect(SFX_STOP_DIZZY);
    o->body.flags = 0;
    object_release_slot(o->slot);
    object_count--;
}

/* loc_81A0A7: vanish in a puff of smoke */
void object_to_puff(Object *o, Body *b) {
    object_release_slot(o->slot);
    o->class = CLASS_PUFF;
    o->slot = 0;
    b->flags = OBJ_LIVE | OBJ_HARMLESS | OBJ_NO_HOOK | 0x0020;
    o->frame = o->aux = o->aux2 = 0;
    bool was_held = o->hooked < 0;
    o->hooked = 0;
    if (was_held && object_address(o) == line_catch) line_flags &= ~LINE_HOLDS_CATCH;
}

static void object_call(u16 handler, Object *o, Body *b) {
    ObjectHandler *f = enemy_handler(handler);
    if (f) f(o, b);
}

/* $819B4E: do the hit boxes of the girl and the object overlap? */
static bool touches_girl(const Object *o) {
    u16 reach_x = o->half_w + girl_half_w, reach_y = o->half_h + girl_half_h;
    return (u16)(o->px - girl_px + reach_x) < 2 * reach_x + 1
        && (u16)(o->py + o->hit_dy - girl_py + reach_y) < 2 * reach_y + 1;
}

/* $819BD7: she walked into a dizzy or hooked one: into the rucksack with it */
static void object_catch(Object *o) {
    reel_in = 0x200;
    o->body.flags |= OBJ_NO_HOOK;
    o->hooked = HOOKED_HELD;
    line_flags &= ~LINE_TRAILING;
    sound_effect(SFX_CATCH);
}

/* func_819AC3 */
void object_update(Object *o) {
    Body *b = RAM_AT(Body, BODY_WORK);
    *b = o->body;
    if (o->hooked) {
        if (o->hooked > 0) {
            if (--o->hooked == 0) sound_effect(SFX_STOP_DIZZY);
            object_call(object_class(o)->dizzy, o, b);
        } else {
            /* $819D64: count from the bite */
            if (o->hooked > HOOKED_HELD && --o->hooked == HOOKED_HELD) object_dizzy_sound(o);
            if (reel_in) {
                object_reel_in(o, b);
            } else {
                hook_dx = toward_zero(hook_dx, 1);       /* the hook slides to its middle */
                hook_dy = toward_zero(hook_dy, 1);
                line_catch_give = 0x800;
                object_call(object_class(o)->on_hook, o, b);
            }
        }
    } else if (!(b->flags & OBJ_FROZEN)) {
        object_call(object_class(o)->update, o, b);
    }
    object_finish(o, b);
}

/* $819AEF: write the working copy back, then see to the girl. Some touch handlers come back here. */
void object_finish(Object *o, Body *b) {
    if (!(b->flags & OBJ_LIVE)) { object_remove(o); return; }
    o->body = *b;
    o->px = ((u16)(b->x + 0x4000) >> 6) - 0x100;
    if (b->y >= 0xF800) { object_remove(o); return; }    /* fell out of the field */
    o->py = (b->y >> 6) - 0x100;

    if (o->hooked > 0 || (o->hooked < 0 && (line_mode != 0x10 || reel_in))) return;
    if (!touches_girl(o)) return;
    if (o->hooked && !(b->flags & OBJ_ANCHORED)) object_catch(o);
    else if (!(b->flags & OBJ_HARMLESS)) object_call(object_class(o)->touch, o, b);
}

/* ---------------------------------------------------------------- on the hook ---- */

/* func_819D45: only for those that can be caught and have a place for the stars */
void object_dizzy_sound(Object *o) {
    if (!(o->body.flags & OBJ_ANCHORED) && (u16)object_class(o)->stars_dy >= 2) sound_effect(SFX_DIZZY);
}

/* loc_819C9E: the catch flies over her head, a half circle of 16 pixels from before her to the rucksack behind her.
 * reel_in is the angle; light ones are quicker. */
void object_reel_in(Object *o, Body *b) {
    s16 left = reel_in - (clamp(object_class(o)->weight + 8, 0, 15) + 1);
    if (left <= 0) {
        reel_in = 0;
        if (!(stage_flags & 0x0100)) {                   /* not after the field is finished, probably */
            if (object_class(o)->score >= 0) score_add(object_class(o)->score);
            else { lives_add(); game_flags |= 1; }       /* an extra life can be had once */
        }
        b->flags = 0;
        return;
    }
    reel_in = left;
    u16 step = left >> 4 & 0xFF;
    SinCos at = sine_cosine((step < 32 ? step : 32) << 4);
    s16 ahead = girl_flags & OBJ_LEFT ? -at.cos : at.cos;
    b->x = (rucksack_px + 8) * SUBPIXELS - 2 * ahead;
    b->y = (rucksack_py + 8) * SUBPIXELS + Y_ORIGIN - 2 * at.sin;
}

/* loc_819DAA: the usual behaviour on the hook: pulled along the line by up to 27/64 pixel per frame per frame */
void object_pulled(Object *o, Body *b) {
    s16 pull = line_stretch() + object_class(o)->weight;
    s16 force = clamp(pull, 0, 0x36) / 2;
    const s16 *segment = RAM_AT(s16, line_mode == 0x10 ? 0x0500 : 0x0510);   /* the piece of line next to the hook */
    SinCos along = sine_cosine(angle_of(segment[8] - segment[0], segment[9] - segment[1]));
    b->vx = clamp(b->vx + ((along.cos * force + 128) >> 8), -FALL_MAX, FALL_MAX);
    b->vy = clamp(b->vy + ((along.sin * force + 128) >> 8), -FALL_MAX, FALL_MAX);
    object_friction(b);
    object_gravity(b);
    u16 result = object_move(o, b);
    if (result & MOVE_CRUSHED) {
        object_to_puff(o, b);
        o->hooked = 0;
        line_flags &= ~LINE_HOLDS_CATCH;
        return;
    }
    if (result & MOVE_GROUND && b->vy >= 0) {
        b->flags |= OBJ_GROUNDED;
        b->y = (b->y & ~0x3F) | 0x30;
        b->vy = 0;
    } else {
        b->flags &= ~OBJ_GROUNDED;
    }
    object_stop_at(b, result);

    /* tell the line how much the catch resists: less when it moves, more when the pull is strong */
    u16 moved = vector_length(o->body.x - b->x, o->body.y - b->y);
    if (moved > 0x400) moved = 0x400;
    u8 strain = clamp((s8)pull, 0, 0x40) >> 1;
    u16 given = strain ? (u16)(moved << 5) / strain : 0xFFFF;
    line_catch_give = given < 0x800 ? 0x800 - given : 0;
}

/* loc_819C70: the usual behaviour while dizzy: lies about */
void object_dizzy(Object *o, Body *b) {
    object_friction(b);
    object_gravity(b);
    u16 result = object_move(o, b);
    if (result & MOVE_CRUSHED) { object_to_puff(o, b); o->hooked = 0; }
    else object_land(b, result);
}

/* loc_819C5C: ... or carries on at once */
void object_shake_off(Object *o, Body *b) {
    o->hooked = 0;
    if (!(b->flags & OBJ_FROZEN)) object_call(object_class(o)->update, o, b);
}

/* ---------------------------------------------------------------- movement ---- */

/* func_819F12: on the ground, speed approaches that of the ground (conveyors) by 8, on ice by 1 */
void object_friction(Body *b) {
    if (!(b->flags & OBJ_GROUNDED)) return;
    u8 surface = surface_flags(body_slot(b));
    s16 grip = 8;
    if (surface & SURFACE_SLIPPERY) {
        u16 slope = b->flags & SLOPE_BITS;
        if (!(surface & SURFACE_NO_SLIDE) && slope && slope != SLOPE_BITS) {
            s16 faster = b->vx + (slope == MOVE_RISES_RIGHT ? -3 : 3);
            if (faster >= -0x100 && faster <= 0x100) b->vx = faster;
        }
        grip = 1;
    }
    s16 ground = surface_velocity_x(body_slot(b));
    b->vx = ground + toward_zero(b->vx - ground, grip);
}

/* func_819F90 */
void object_gravity(Body *b) { b->vy = b->vy + GRAVITY < FALL_MAX ? b->vy + GRAVITY : FALL_MAX; }

/* loc_819FA6: for those that cling to a wall behind their back */
void object_wall_gravity(Body *b) {
    b->vx = clamp(b->vx + (b->flags & OBJ_LEFT ? GRAVITY : -GRAVITY), -0x100, 0x100);
}

/* loc_819FCD */
void object_drift(Body *b) { b->x += b->vx; b->y += b->vy; }

/* func_81A018 */
void object_stop_at(Body *b, u16 result) {
    if (result & MOVE_CEILING && b->vy < 0) b->vy = 0;
    if (result & (MOVE_WALL_LEFT | MOVE_WALL_RIGHT)) b->vx = 0;
}

/* loc_819FFB */
u16 object_land(Body *b, u16 result) {
    if (result & MOVE_GROUND && b->vy >= 0) {
        b->flags |= OBJ_GROUNDED;
        b->y |= 0x3F;
        b->vy = STANDING_VY;
    } else {
        b->flags &= ~OBJ_GROUNDED;
    }
    object_stop_at(b, result);
    return result;
}

/* func_819FF3 */
u16 object_step(Object *o, Body *b) { return object_land(b, object_move(o, b)); }

/* func_819FDE */
u16 object_fall(Object *o, Body *b) { object_gravity(b); return object_step(o, b); }

/* func_81972B: flies through everything, unless it is on the hook */
u16 body_drift(Object *o, Body *b) {
    if (o->hooked < 0) return body_move_as_point(o, b);
    RAM16(0x008E) = b->y;                             /* scratch that line_draw can find: LEFT_POSITION in metasprites.c */
    object_drift(b);
    return 0;
}

/* func_819748: on the hook, it is the hook that must not enter the terrain */
u16 body_move_as_point(Object *o, Body *b) {
    if (o->hooked >= 0) return point_move(&b->x, &b->y, b->vx, b->vy);
    u16 tip_x = RAM16(0x0500) * SUBPIXELS, tip_y = RAM16(0x0502) * SUBPIXELS + Y_ORIGIN;
    u16 dx = hook_dx * SUBPIXELS, dy = hook_dy * SUBPIXELS;
    u16 result = point_move(&tip_x, &tip_y, b->x + dx + b->vx - tip_x, b->y + dy + b->vy - tip_y);
    b->x = tip_x - dx;
    b->y = tip_y - dy;
    return result;
}

/* the class's own mover (record offset $04) */
u16 object_move(Object *o, Body *b) {
    switch (object_class(o)->move) {
    case 0x8B6C: return body_place(b);                   /* 14 x 28 pixels */
    case 0x930A: return small_body_place(b);             /* 12 x 12 */
    case 0x972B: return body_drift(o, b);
    case 0x9748: return body_move_as_point(o, b);
    }
    return 0;
}

/* ---------------------------------------------------------------- puffs and splashes ---- */

/* func_81A033: smoke for 40 frames. If something is waiting in it (aux2 = slot, aux = its flags), that appears then,
 * unless the girl has come within 32 pixels. */
void puff_update(Object *o, Body *b) {
    o->frame += 0x50;
    if (o->frame < 0x0D00) {
        if (o->frame >= 0x0C00) o->frame -= 0x30;
        return;
    }
    b->flags = o->aux & 0xF83D;
    o->slot = o->aux2 & 0xFF;
    o->frame = o->aux = o->aux2 = 0;
    o->class = slot_class(o->slot);
    if (!(b->flags & OBJ_LIVE)) { b->flags = 0; return; }
    bool girl_near = (u16)(b->x - girl_x + 0x800) <= 0x1000 && (u16)(b->y - girl_y + 0x800) <= 0x1000;
    if (girl_near || object_move(o, b) & MOVE_CRUSHED) {
        object_release_slot(o->slot);                    /* quirk: removing it releases the slot a second time */
        b->flags = 0;
    }
}

/* func_81A0D0 */
void splash_update(Object *o, Body *b) {
    b->y = RAM16(0x0BBC) - 2 * SUBPIXELS;                /* water surface */
    if (o->frame + 0x40 < 0x600) o->frame += 0x40;
    else b->flags = 0;
}

/* ---------------------------------------------------------------- random appearances ---- */

/* func_81CB6D */
void spawn_reset(void) {
    girl_y_clock = 0;
    girl_y_mean = girl_y & 0xFFF0;
    for (int i = 0; i < 16; i++) girl_y_log(i) = girl_y >> 4;
    u16 rules = stage_header() + 0x0C;                   /* four pairs of weight and limit */
    for (int i = 0; i < 4; i++) {
        spawn_wait(i) = 60 + 30 * i;
        spawn_weight(i) = rom8(0x810000 + rules + 2 * i);
        spawn_limit(i) = rom8(0x810001 + rules + 2 * i);
    }
}

/* func_81CBBF: a different, slowly changing number for each slot */
u16 spawn_noise(u16 offset) { return slow_noise(offset + (u16)(object_current << 8 | object_current >> 8) / 4); }

/* func_81CBD0: a slot sends its enemy when noise + everything alive stays below the slot's limit */
void spawn_update(void) {
    if (!(++girl_y_clock & 3)) {
        int i = girl_y_clock >> 2 & 15;
        u16 without = girl_y_mean - girl_y_log(i);
        girl_y_log(i) = girl_y >> 4;
        girl_y_mean = without + girl_y_log(i);
    }
    for (int i = 0; i < 4; i++) {
        object_current = 2 * i;
        if (!slot_class_id(i + 1)) continue;
        if (spawn_wait(i)) { spawn_wait(i)--; continue; }
        if ((u16)(spawn_noise(0) + spawn_pressure) >= spawn_limit(i)) continue;
        Object *o = object_create(0, i + 1);
        if (!o) continue;
        const ObjectClass *class = (const ObjectClass *)&rom[0x8000 + (slot_class(i + 1) & 0x7FFF)];
        o->half_w = class->half_w;
        o->half_h = class->half_h;
        spawn_wait(i) = 60;
        spawn_pressure += spawn_weight(i);
        sound_effect(SFX_APPEAR);
    }
}

/* func_81CD23: a random tile near where the girl has been lately, then up or down to the nearest floor, at least 48
 * pixels away from her. Gives the corner of the floor tile. */
bool spawn_find_place(u16 *x, u16 *y) {
    *x = ((spawn_noise(0x80) - 0x80) * 64 + girl_x) & 0xFE00;
    if (*x >= 0x7E00) return false;
    s16 away = spawn_noise(0x100) - 0x80;
    u16 row = (away * 64 + girl_y_mean - Y_ORIGIN) & 0xFE00;
    if (row >= 0x8000) row = row & 0x4000 ? 0 : 0x7E00;
    *y = row + Y_ORIGIN;
    int down = away < 0 ? 1 : -1;                        /* towards her height */
    u16 cell = (row >> 9) * 64 + (*x >> 9);
    for (int tries = 0; tries < 10; tries++) {
        if (wram[FIELD_MAP + cell] >= 8 && wram[FIELD_MAP + cell - 64] == 0)
            return (u16)(*x - girl_x + 0xC00) > 0x1800 || (u16)(*y - girl_y + 0xC00) > 0x1800;
        cell += 64 * down;
        *y += 0x200 * down;
        if (cell >= 0x1000) return false;
    }
    return false;
}

/* ---------------------------------------------------------------- creation ---- */

/* func_81CCB4 */
static Object *object_allocate(u16 slot) {
    for (int i = 0; i < OBJECT_COUNT; i++) {
        Object *o = &objects[i];
        if (o->body.flags & OBJ_LIVE) continue;
        object_new = object_address(o);
        o->body.foot_gap = o->body.vx = o->body.vy = 0;
        o->px = o->py = 0;
        o->hooked = 0;
        o->frame = 0;
        o->slot = slot;
        o->state = o->timer = o->aux = o->aux2 = 0;
        o->hit_dy = 0;
        o->class = slot_class(slot);
        o->half_w = object_class(o)->half_w;
        o->half_h = object_class(o)->half_h;
        return o;
    }
    return NULL;
}

/* loc_81CE88: live, and facing her */
static void face_girl_at_birth(Object *o) { o->body.flags = OBJ_LIVE | (o->body.x >= girl_x); }

/* func_81CE49: drop a tall body from 20 pixels above the floor */
static bool appear_tall(Object *o) {
    Body *b = RAM_AT(Body, BODY_WORK);
    u16 x, y;
    if (!spawn_find_place(&x, &y)) return false;
    o->body.x = b->x = x;
    o->body.y = b->y = y - 20 * SUBPIXELS;
    b->foot_gap = b->vx = 0;
    b->vy = 6 * SUBPIXELS;
    if (body_blocked(b) || !(body_move(b) & MOVE_GROUND)) return false;
    o->body.foot_gap = b->foot_gap;
    o->body.x = b->x;
    o->body.y = b->y;
    face_girl_at_birth(o);
    return true;
}

/* func_81CEC1: the same with a small one from 6 pixels */
static bool appear_small(Object *o) {
    Body *b = RAM_AT(Body, BODY_WORK);
    u16 x, y;
    if (!spawn_find_place(&x, &y)) return false;
    o->body.x = b->x = x;
    o->body.y = b->y = y - 6 * SUBPIXELS;
    if (small_body_blocked(b)) return false;
    b->vx = 0;
    b->vy = 4 * SUBPIXELS;
    if (!(small_body_move(b) & MOVE_GROUND)) return false;
    o->body.x = b->x;
    o->body.y = b->y;
    face_girl_at_birth(o);
    return true;
}

/* The appear and birth handlers (record offsets $02 and $16). `state` is mostly how many more times a walker turns
 * round before it vanishes again. False: did not work out, the object stays free. */
static bool object_begin(u16 handler, Object *o, u16 appearing_slot) {
    switch (handler) {
    case 0xCDF0:                                         /* 0: the puff something appears from */
        o->aux2 = appearing_slot;
        if (appearing_slot) {
            const ObjectClass *class = (const ObjectClass *)&rom[0x8000 + (slot_class(appearing_slot) & 0x7FFF)];
            if (!object_begin(class->appear, o, appearing_slot)) return false;
            o->aux = o->body.flags;
        }
        o->body.flags = OBJ_LIVE | OBJ_HARMLESS | OBJ_NO_HOOK;
        return true;
    case 0xCE17: if (!appear_tall(o)) return false; o->state = 1; return true;                      /* 4, 13 */
    case 0xCE2F: if (!appear_tall(o)) return false; o->state = 2; return true;                      /* 5, 15, 16 */
    case 0xCE49: return appear_tall(o);                                                             /* 8, 12 */
    case 0xCFEC:                                                                                    /* 9 */
        if (!appear_tall(o)) return false;
        o->body.flags |= OBJ_HARMLESS;
        o->state = 1;
        o->timer = 180;
        return true;
    case 0xCEA0:                                                                                    /* 6 */
        if (!appear_small(o)) return false;
        o->body.flags |= OBJ_GROUNDED;
        o->state = 2;
        return true;
    case 0xCEB3: if (!appear_small(o)) return false; o->state = 0x10; return true;                  /* 7, 10, 11, 33 */
    case 0xD1EF:                                                                                    /* 2, 54: splash */
        o->body.flags = OBJ_LIVE | OBJ_HARMLESS | OBJ_NO_HOOK | 1;
        o->body.x = RAM_AT(Body, BODY_WORK)->x;          /* of whoever crossed the surface */
        o->body.y = RAM16(0x0BBC) - 2 * SUBPIXELS;
        o->frame = 0;
        return true;
    }
    return false;                                        /* $81D46A */
}

static bool object_be_born(u16 handler, Object *o, const Body *parent) {
    if (handler == 0xCDF0) return object_begin(handler, o, RAM16(0x0082));       /* quirk: whatever is left there */
    if (handler == 0xD46A) return false;
    o->body.x = parent->x;                               /* func_81CD0E */
    o->body.y = parent->y;
    o->body.flags = OBJ_LIVE;
    switch (handler) {
    case 0xCE23: o->state = 1; break;
    case 0xCE3B: o->state = 2; break;
    case 0xCF9C: o->body.y += 10 * SUBPIXELS; o->body.flags |= OBJ_HARMLESS; break;                 /* 47 */
    }
    return true;
}

/* func_81CC76, func_81CC72 */
Object *object_create(u16 slot, u16 appearing_slot) {
    Object *o = object_allocate(slot);
    if (!o || !object_begin(object_class(o)->appear, o, appearing_slot)) return NULL;
    object_count++;
    return o;
}

/* func_81CC8A */
Object *object_create_child(u16 slot, const Body *parent) {
    Object *o = object_allocate(slot);
    if (!o || !object_be_born(object_class(o)->birth, o, parent)) return NULL;
    int i = (int)o->slot - 1;
    if (i >= 0 && i < 4) spawn_pressure += spawn_weight(i);
    object_count++;
    return o;
}

/* func_81CEFD. The original hangs if the pool is full. */
Object *object_place_common(bool left, u16 cell, u16 slot) {
    Object *o = object_allocate(slot);
    if (!o) return NULL;
    RAM16(0x0086) = &objects[OBJECT_COUNT] - o;          /* free ones at most, this one included: staggers buckets */
    o->body.flags = OBJ_LIVE | left;
    o->body.x = ((cell + 1) & 0x3F) << 9;                 /* the cell's right edge */
    o->body.y = (((cell + 1) & 0x0FC0) << 3) + Y_ORIGIN;
    object_count++;
    return o;
}

/* the last step of loc_80AFFA (c/scene.c); the placing routines ($81CF66-$81D168) are in c/placements.c */
void object_place_marker(u16 handler, bool left, u16 cell, u16 slot) { object_place(slot_class_id(slot), left, cell, slot); }
