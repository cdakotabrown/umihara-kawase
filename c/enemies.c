/* What each enemy does. Descriptions, pictures and where they live: docs/objects.md.
 * Every handler gets the object and the working copy of its body (see objects.h); vx, vy are 1/64 pixel per frame,
 * `frame` is picture << 8 | fraction, timers count frames. */
#include "objects.h"
#include "kernel.h"
#include "smallbody.h"
#include "critters.h"

enum { SFX_TEAR = 0x10, SFX_THROW = 0x0E, SFX_SQUIRT = 0x0F, SFX_CROAK = 0x11, SFX_THUD = 0x12, SFX_FLOOR_BREAKS = 0x13,
       SFX_BIG_SPLASH = 0x0C, SFX_ENEMY = 0x0D };
enum { FIELD_CLEARED = 0x0002 };                        /* stage_flags: the boss is beaten */
extern void redraw_cells(u16 cell, u16 source, int width, int rows);            /* $8283FF, c/movers.c */
extern void blank_cells(u16 cell, int width, int rows);                             /* $8284BE, c/movers.c */
#define girl_stunned RAM16(0x0434)                      /* frames, set by player_stun */
#define TABLE16(address, i) rom16(0x810000 + (address) + 2 * (i))
#define TABLE16S(address, i) ((s16)TABLE16(address, i))
#define TABLE8(address, i) rom8(0x810000 + (address) + (i))

#define is_left(b) ((b)->flags & OBJ_LEFT)
static s16 forward(const Body *b, s16 v) { return is_left(b) ? -v : v; }
static void turn_round(Body *b) { b->flags ^= OBJ_LEFT; }
static void face_left(Body *b, bool left) { b->flags = (b->flags & ~OBJ_LEFT) | left; }
static bool girl_is_left_of(const Body *b) { return (s16)(girl_x - b->x) < 0; }
static void face_girl(Body *b) { face_left(b, girl_is_left_of(b)); }
static s16 rounded(s16 v, int bits) { return (v + (1 << (bits - 1))) >> bits; }
static u16 angle_to_girl(const Object *o, s16 below) { return angle_of(girl_px - o->px, girl_py + below - o->py); }
static u16 looped(u16 frame, u16 step, u16 mask) { return (frame + step) & mask; }

/* creates a child and makes the noise of it */
static Object *throw_child(u16 slot, const Body *b, u8 sound) {
    Object *child = object_create_child(slot, b);
    if (child) sound_effect(sound);
    return child;
}

/* Those holding on to something: a pull of `strength` pixels on the line tears them off. */
static bool torn_off(u16 *flags, s16 strength) {
    if (line_stretch() < strength) return false;
    sound_effect(SFX_TEAR);
    *flags |= 0x4000;
    return true;
}

/* walls the usual way for those clinging to one: only the outside stops them */
static bool cling(Object *o, Body *b, u16 *result) {
    *result = body_place(b);
    if (*result & MOVE_CRUSHED) { object_to_puff(o, b); return false; }
    return true;
}

/* ================================================================ 3: bamboo blind ==== */
/* Hangs there; every 5 to 10 seconds it lets an enemy of the slot before its own slide down behind it. */
enum { BLIND_TORN = 0x8000 };                           /* state. timer: to the next one; aux: the one coming down */

/* loc_81A154 */
static void blind_update(Object *o, Body *b) {
    u16 noise_at = 0;
    if (o->timer) {
        o->timer--;
        if (o->timer > 0x40) { o->frame = 0; return; }
        if (o->timer == 0x40) {
            Object *child = object_create_child(o->slot - 1, b);
            if (!child) { noise_at = 0x09F8; goto rest; }        /* quirk: the noise offset is what was left in A */
            o->aux = object_address(child);
            child->body.flags |= OBJ_HARMLESS | OBJ_NO_HOOK | OBJ_FROZEN | ((s16)(child->body.x - girl_x) >= 0);
        }
        Object *child = object_at(o->aux);
        child->body.y = (0x30 - o->timer) * 32 + o->body.y;
        if (o->timer) goto animate;
        child->body.flags &= ~(OBJ_HARMLESS | OBJ_NO_HOOK | OBJ_FROZEN);
        noise_at = child->body.flags;
        o->aux = 0;
    }
rest:
    o->timer = slow_noise(noise_at) + 0x130;
animate:
    o->frame += 0x40;
    if (o->frame >= 0x500) o->frame = (o->frame & 0xFF) | 0x100;
}

/* func_81A102: torn down, whatever was coming goes up in smoke */
static void blind_hooked(Object *o, Body *b) {
    if (!(o->state & BLIND_TORN)) {
        if (line_stretch() < 0x1E) { blind_update(o, b); return; }
        sound_effect(SFX_TEAR);
        b->flags &= ~OBJ_ANCHORED;
        o->state |= BLIND_TORN;
        if (o->aux) {
            Object *child = object_at(o->aux);
            object_release_slot(child->slot);
            child->class = CLASS_PUFF;
            child->slot = 0;
            child->body.flags = OBJ_LIVE | OBJ_HARMLESS | OBJ_NO_HOOK;
            child->frame = child->aux = child->aux2 = 0;
        }
    }
    object_pulled(o, b);
}

/* func_81A0EC */
static void blind_dizzy(Object *o, Body *b) {
    if (!(o->state & BLIND_TORN)) o->hooked = 0;
    else if (o->hooked) object_dizzy(o, b);
    else object_to_puff(o, b);
}

/* ================================================================ 4, 5, 13, 15, 16: fish on legs ==== */
/* state: times left to turn round before vanishing, negative = for ever.
 * timer: to the next look for the girl, or (negative) 0x8000 + frames left of an attack.
 * aux: frames before it may turn round at an edge again. */
typedef struct __attribute__((packed)) {
    u16 wiggle_until, begin, fire[3];                   /* all counted like timer */
    u16 shot;                                           /* critter class */
    s16 dx, dy, vx, vy;                                 /* where and how fast it leaves, facing left */
    u16 pause;                                          /* least time between attacks */
} WalkerAttack;
#define walker_attack(address) ((const WalkerAttack *)&rom[address])
enum { ATTACK_SHARK = 0xA1F3, ATTACK_TROUT = 0xA283, ATTACK_EEL = 0xA29E };

/* loc_81A3C9: falls, turns round at walls and edges */
static void walker_move(Object *o, Body *b) {
    u16 result = object_fall(o, b);
    if (result & MOVE_CRUSHED) { object_to_puff(o, b); return; }
    if (result & MOVE_GROUND) {
        u16 walls = result & (MOVE_WALL_LEFT | MOVE_WALL_RIGHT);
        if (walls == MOVE_WALL_RIGHT) b->flags |= OBJ_LEFT;
        if (walls == MOVE_WALL_LEFT) b->flags &= ~OBJ_LEFT;
        if (o->aux) {
            o->aux--;
        } else if (!terrain_probe_sub(b->x + forward(b, 4 * PIXEL), b->y + 18 * PIXEL).solid) {
            turn_round(b);
            o->aux = 4;
        }
    }
    if ((o->body.flags ^ b->flags) & OBJ_LEFT && !(o->state & 0x8000) && --o->state & 0x8000) object_to_puff(o, b);
}

/* loc_81A3BC */
static void walker_walk(Object *o, Body *b) {
    b->vx = forward(b, 0x30);
    walker_move(o, b);
}

/* func_81A1D9: 4, 13: only walks */
static void goldfish_update(Object *o, Body *b) {
    if (!(b->flags & OBJ_GROUNDED)) { walker_move(o, b); return; }
    o->frame = looped(o->frame, 0x30, 0x3FF);
    walker_walk(o, b);
}

/* loc_81A38F: attack if the girl is on the right side and within 48 pixels above or below, else look again soon */
static void walker_look(Object *o, Body *b, const WalkerAttack *attack) {
    if (o->timer) {
        o->timer--;
    } else {
        bool shoots_left = (s16)((b->x - girl_x) ^ attack->vx) < 0;
        if (shoots_left != is_left(b) || (u16)(b->y - girl_y + 0xC00) >= 0x1800) o->timer = 30;
        else o->timer = attack->begin;
    }
    walker_walk(o, b);
}

/* loc_81A374 */
static void walker_rest(Object *o, Body *b, const WalkerAttack *attack) {
    if (o->timer != 0x8000) { walker_move(o, b); return; }
    o->timer = (slow_noise(0) >> 2) + attack->pause;
    walker_walk(o, b);
}

/* func_81A2B4, func_81A299: 5 spits spinning eggs forwards, 15 lays three behind it */
static void walker_shoot_update(Object *o, Body *b, u16 which) {
    const WalkerAttack *attack = walker_attack(which);
    if (!(b->flags & OBJ_GROUNDED)) { walker_move(o, b); return; }
    o->frame = looped(o->frame, 0x30, 0x3FF);
    if (!(o->timer & 0x8000)) { walker_look(o, b, attack); return; }

    u16 t = --o->timer, since = t - attack->wiggle_until;
    b->vx = 0;
    bool wiggle = t >= attack->wiggle_until;
    if (which == ATTACK_TROUT)
        for (int i = 0; i < 3 && !wiggle; i++) wiggle = (since = t - attack->fire[i]) < 16;
    o->frame = !wiggle ? 0x600 : since & 8 ? 0x400 : 0x500;

    if (t != attack->fire[0] && t != attack->fire[1] && t != attack->fire[2]) { walker_rest(o, b, attack); return; }
    Critter *shot = critter_new_from(attack->shot, object_address(o));
    if (shot) {
        sound_effect(SFX_THROW);
        shot->x = b->x + (is_left(b) ? attack->dx : -attack->dx);
        shot->y = b->y + attack->dy;
        shot->vx = is_left(b) ? attack->vx : -attack->vx;
        shot->vy = attack->vy;
    }
    walker_move(o, b);
}
static void eel_update(Object *o, Body *b)   { walker_shoot_update(o, b, ATTACK_EEL); }
static void trout_update(Object *o, Body *b) { walker_shoot_update(o, b, ATTACK_TROUT); }

/* func_81A209: 16 throws the enemy of the next slot (17) */
static void shark_update(Object *o, Body *b) {
    const WalkerAttack *attack = walker_attack(ATTACK_SHARK);
    if (!(b->flags & OBJ_GROUNDED)) { walker_move(o, b); return; }
    o->frame = looped(o->frame, 0x30, 0x3FF);
    if (!(o->timer & 0x8000)) { walker_look(o, b, attack); return; }
    u16 t = --o->timer;
    b->vx = 0;
    o->frame = t >= 0x8018 ? 0x400 : t & 0x10 ? 0x500 : 0x600;
    if (t != 0x8010) { walker_rest(o, b, attack); return; }
    Object *child = throw_child(o->slot + 1, b, SFX_THROW);
    if (child) {
        child->body.vx = forward(b, 0x80);
        child->body.vy = -0x140;
        child->body.flags |= is_left(b);
    }
    walker_move(o, b);
}

/* ================================================================ 6: scallop ==== */
/* On the ground it opens and shuts, the faster the nearer the girl is, then takes off and flaps after her.
 * timer on the ground: bits 0-10 fill up to 0x780, bits 11-14 a step of the opening and shutting.
 * timer in flight: 0x8000, 0x1000 = just taking off, bits 8-11 count down a flap, bits 0-2 = heading: 0 fast left ... 5 fast
 * right. aux: frames since the last flap. aux2: flaps, one more at full speed; down again after 11.
 * state: openings left before it vanishes, negative = for ever. */
enum { SCALLOP_FLYING = 0x8000, SCALLOP_TAKING_OFF = 0x1000, SCALLOP_FLAP = 0x0F00 };

static void scallop_wait(Object *o, Body *b) {
    b->vx = toward_zero(b->vx, 4);
    b->vy = b->vy + 2 < 0x60 ? b->vy + 2 : 0x60;        /* sinks */
    if (object_step(o, b) & MOVE_CRUSHED) object_to_puff(o, b);
}

/* loc_81A4FB */
static void scallop_fly(Object *o, Body *b) {
    if (o->timer & SCALLOP_TAKING_OFF) {
        o->frame = 0x100;
        o->timer -= 0x100;
        if (!(o->timer & SCALLOP_FLAP)) o->timer &= 0xE0FF;
        scallop_wait(o, b);
        return;
    }
    u16 period = clamp(((s16)(girl_y - b->y) >> 8) + 0x44, 0x30, 0x60) >> 1;     /* flaps faster below her */
    o->aux++;
    if (o->aux >= period) {
        o->timer |= SCALLOP_FLAP;
        if ((u16)(b->y - girl_y + 0x1000) < 0x1800) {
            u8 heading = clamp((s8)((o->timer & 0xFF) + (b->x >= girl_x ? -1 : 1)), 0, 5);
            o->timer = (o->timer & 0xFF00) | heading;
            if (heading != 3) face_left(b, heading < 3);
        }
        o->aux2++;
        u16 heading = o->timer & 7;
        if (heading == 0 || heading >= 5) o->aux2++;
        o->aux = 0;
        if (o->aux2 >= 11) { o->timer = 0x7800; return; }
    }
    s16 vy = b->vy;
    if (o->aux < 0x10) {
        s16 speed = (o->timer & 7) * 32 - 0x50;
        if (speed < 0) speed -= 0x20;
        b->vx = speed + 0x10;
        vy -= 0x12;
    }
    vy += 8;
    if (vy < -0x60) vy += 8;
    if (vy >= 0xC0) vy -= 8;
    b->vy = vy;
    b->vx = toward_zero(b->vx, 8);
    if (o->timer & SCALLOP_FLAP) o->timer -= 0x100;
    o->frame = TABLE16(0xA639, o->timer >> 8 & 15);
    if (object_step(o, b) & MOVE_CRUSHED) { object_to_puff(o, b); return; }
    if (b->flags & OBJ_GROUNDED) b->vy = 0;
}

/* func_81A43F */
static void scallop_update(Object *o, Body *b) {
    if (o->timer & SCALLOP_FLYING) { scallop_fly(o, b); return; }
    o->frame = 0;
    u16 near = 0xC0 - girl_distance_rough(b->x, b->y);  /* quirk: exactly on top of her counts as far away */
    if (near >= 0xC0) near = 0;
    near >>= 2;
    u16 ripe = (o->timer + (near < 0x20 ? near : 0x21)) & 0x7FF;
    if (ripe >= 0x780) {
        o->frame = 0x100;
        o->aux2 = 0;
        o->timer = 0x9800 | (is_left(b) ? 0 : 5);
    } else {
        u16 step = 0x7800;
        if (b->flags & OBJ_GROUNDED) {
            step = o->timer & 0x7800;
            if (step && !(step -= 0x800) && !(o->state & 0x8000) && --o->state == 0) { object_to_puff(o, b); return; }
        }
        o->timer = step | ripe;
        o->frame = TABLE16(0xA659, step >> 11);
    }
    scallop_wait(o, b);
}

/* ================================================================ 7, 33: snails ==== */
/* Crawls round everything. state: */
enum {
    SNAIL_SURFACE = 3,          /* it is on the 0 top, 1 left..., 2 underside, 3 of a block; odd = upright */
    SNAIL_TO_LEFT = 4,          /* other way round */
    SNAIL_ATTACHED = 8,
    SNAIL_BESIDE = 0x10,        /* there was ground ahead a frame ago */
    SNAIL_FOREVER = 0x80,
    SNAIL_TURNS = 0xF000        /* corners taken, one way minus the other; vanishes at +5 or -5 */
};
/* timer: frames left of taking a corner, aux: picture for that, aux2: animation */

/* func_81A8E7 */
static void snail_picture(Object *o, const Body *b, u16 direction) {
    o->aux2 = (o->aux2 + 0x40) & 0x3FF;
    if (o->aux2 >= 0x300) o->aux2 -= 0x300;
    o->frame = (TABLE8(0xA972, direction * 2 + is_left(b)) << 8) + o->aux2;
}

/* func_81A9A6: go on along another surface. False: it has been round its block five times. */
static bool snail_turn(Object *o, Body *b, u16 surface) {
    u16 before = o->state;
    o->state = (before & ~SNAIL_SURFACE) | (surface & SNAIL_SURFACE);
    b->vx = TABLE16(0xA699, (o->state & 7) * 2);
    b->vy = TABLE16(0xA699, (o->state & 7) * 2 + 1);
    o->timer = 12;
    if (o->state & SNAIL_FOREVER) return true;
    u8 turn = (o->state - before) & 2 ? 0x10 : 0xF0;
    if (!is_left(b)) turn = -turn;
    o->state += turn << 8;
    u16 turns = o->state & SNAIL_TURNS;
    return turns != 0x5000 && turns != 0xB000;
}

/* loc_81A70A: what it bumped into is what it crawls on from now on */
static void snail_attach(Object *o, Body *b, u16 result) {
    if (result & MOVE_CRUSHED) { object_to_puff(o, b); return; }
    if (!(result & 0xF000)) return;
    u16 surface = rom16(0x81A6B9 + (result >> 12));     /* quirk: a word from a byte table: spoils the count of turns */
    o->state = (o->state & 0xFFF0) | surface | (is_left(b) ? SNAIL_TO_LEFT : 0);
    o->timer = 0;
}

/* loc_81A7D5: is there still ground beside it? Returns false when it went round an outer corner (or vanished). */
static bool snail_follow(Object *o, Body *b) {
    int way = o->state & 7;
    u16 x = b->x + TABLE16(0xA912, way), y = b->y + TABLE16(0xA922, way);
    for (int i = 0; i < 4; i++, x += TABLE16(0xA932, way), y += TABLE16(0xA942, way))
        if (terrain_probe_sub(x, y).solid) { o->state |= SNAIL_BESIDE; return true; }
    if (!(o->state & SNAIL_BESIDE)) return true;
    o->state &= ~SNAIL_BESIDE;
    Body there = *b;
    there.x += TABLE16(0xA952, way);
    there.y += TABLE16(0xA962, way);
    if (small_body_blocked(&there)) return true;
    b->x = there.x;
    b->y = there.y;
    u16 before = o->state;
    if (!snail_turn(o, b, before + (before & SNAIL_TO_LEFT ? -1 : 1))) { object_to_puff(o, b); return false; }
    o->aux = (before & 3) | 12;
    snail_picture(o, b, o->aux);
    return false;
}

/* func_81A6F3 */
static void snail_update(Object *o, Body *b) {
    if (!(o->state & SNAIL_ATTACHED)) {
        o->frame = 0;
        object_gravity(b);
        snail_attach(o, b, small_body_move(b));
        return;
    }
    if (o->timer) {
        o->timer--;
        snail_picture(o, b, o->aux);
        b->vx = b->vy = 0;
        snail_attach(o, b, small_body_move(b));
        return;
    }
    int way = o->state & 7;
    b->vx = TABLE16(0xA679, way * 2);                   /* also presses it onto its surface */
    b->vy = TABLE16(0xA679, way * 2 + 1);
    u16 result = small_body_move(b);
    if (result & MOVE_CRUSHED) { object_to_puff(o, b); return; }
    if (!(result & 0xF000)) { o->state &= ~SNAIL_ATTACHED; o->frame = 0; return; }

    if (result & TABLE16(0xA6C9, way)) {                /* something in the way: an inner corner */
        u16 before = o->state, next = before + (before & SNAIL_TO_LEFT ? 1 : -1);
        bool field_edge = next & 1 && (next & 2 ? b->x >= 0x7E80 : b->x < 0x01C0);
        if (!field_edge) {
            if (!snail_turn(o, b, next)) { object_to_puff(o, b); return; }
            o->aux = (before & 3) | 8;
            snail_picture(o, b, o->aux);
            return;
        }
        o->state ^= SNAIL_TO_LEFT;
        turn_round(b);
    }
    if (!snail_follow(o, b)) return;

    /* on slopes, a tilted picture */
    u16 picture = 0;
    if (!(o->state & 1)) {
        u16 under = o->state & 2, y = b->y + TABLE16(0xA9A2, under / 2);
        for (int side = 0; side < 2 && !picture; side++) {
            TerrainPoint at = terrain_probe_sub(b->x + (side ? 5 * PIXEL : -6 * PIXEL), y);
            if (at.solid && at.id >= 0x80) picture = TABLE8(0xA992 + side, (at.id & 0x30) >> 2 | under);
        }
    }
    snail_picture(o, b, (picture ? picture : o->state << 1) & 7);
}

/* func_81A6D9 */
static void snail_dizzy(Object *o, Body *b) {
    if (o->hooked) { object_dizzy(o, b); return; }
    o->frame = 0;
    o->state &= ~SNAIL_ATTACHED;
    o->timer = 0;
}

/* ================================================================ 8, 9: buckets ==== */
/* Tip over every few seconds and throw three of the next slot's enemy: 10 flying fish, 11 frogs. timer: up. */
enum { BUCKET_FIXED = 0x8000, BUCKET_ONCE = 0x0001 };   /* state */

/* func_81AAE2. False: crushed */
static bool bucket_stand(Body *b) {
    object_gravity(b);
    object_friction(b);
    u16 result = body_place(b);
    if (result & MOVE_CRUSHED) return false;
    if (result & MOVE_GROUND) {
        b->y |= 0x3F;
        b->vy = 0x30;
        b->flags |= OBJ_GROUNDED;
    } else {
        b->flags &= ~OBJ_GROUNDED;
    }
    return true;
}

/* func_81AB0E: shakes before it throws */
static void bucket_picture(Object *o) {
    u16 shaking = o->timer - 180;
    o->frame = shaking < 48 ? ((shaking >> 2 & 3) + 1) << 8 : 0;
}

/* func_81AAA8 */
static Object *bucket_throw(Object *o, Body *b) {
    Object *child = throw_child(o->slot + 1, b, SFX_THROW);
    if (!child) return NULL;
    bool left = (s16)(child->body.x - girl_x) >= 0;
    child->body.vx = left ? -0x40 : 0x40;
    child->body.vy = -0x180;
    child->body.flags |= left;
    return child;
}

/* loc_81AA18 */
static void fish_bucket_run(Object *o, Body *b) {
    if (o->timer == 0xF0 || o->timer == 0xF8 || o->timer == 0x100) {
        Object *child = bucket_throw(o, b);
        if (child) child->body.vx += child->body.vx >> 1;
    } else if (o->timer == 0x144) {
        o->timer = 0;
    }
}
/* func_81AA0B */
static void fish_bucket_update(Object *o, Body *b) {
    o->timer++;
    if (!(o->state & BUCKET_FIXED)) {
        if (!bucket_stand(b)) { object_to_puff(o, b); return; }
        bucket_picture(o);
    }
    fish_bucket_run(o, b);
}
/* func_81A9FD */
static void fish_bucket_hooked(Object *o, Body *b) {
    object_pulled(o, b);
    o->timer++;
    bucket_picture(o);
    fish_bucket_run(o, b);
}

/* loc_81AA64 */
static void frog_bucket_run(Object *o, Body *b) {
    bucket_picture(o);
    if (o->timer == 0xF0 || o->timer == 0x104 || o->timer == 0x118) {
        bool near = (u16)(girl_y - b->y + 0x2000) < 0x3800 && (u16)(girl_x - b->x + 0x2000) < 0x4000;
        if (near) bucket_throw(o, b);
    } else if (o->timer == 0x168) {
        o->timer = 0;
        if (o->state & BUCKET_ONCE) object_to_puff(o, b);
    }
}
/* func_81AA5B */
static void frog_bucket_update(Object *o, Body *b) {
    o->timer++;
    if (!bucket_stand(b)) { object_to_puff(o, b); return; }
    frog_bucket_run(o, b);
}
/* func_81AA4D */
static void frog_bucket_hooked(Object *o, Body *b) {
    object_pulled(o, b);
    o->timer++;
    frog_bucket_run(o, b);
}

/* ================================================================ 10, 11, 17: what is thrown ==== */

/* rising, level or falling */
static u16 picture_by_speed(s16 vy, s16 limit) { return vy < -limit ? 0x000 : vy < limit ? 0x100 : 0x200; }

/* func_81AB28: bounces along the bottom of the field, through everything */
static void flying_fish_update(Object *o, Body *b) {
    b->vy = b->vy + 14 < 0x180 ? b->vy + 14 : 0x180;
    object_drift(b);
    if ((u16)(b->x + 0x400) >= 0x8800) {                /* loc_81A0A1; released twice, as in puff_update */
        object_release_slot(o->slot);
        b->flags = 0;
        return;
    }
    if (b->y >= 0xC400) b->vy = -0x1C0;
    o->frame = picture_by_speed(b->vy, 0x80);
}

/* func_81AB7C. Wriggles for a second after its first landing, then crawls until it has met two walls.
 * timer: that second, then 0x8000; state: walls met */
static void frog_update(Object *o, Body *b) {
    u16 result = object_fall(o, b);
    if (result & MOVE_CRUSHED) { object_to_puff(o, b); return; }
    if (!(result & MOVE_GROUND)) {
        if ((s16)(o->timer - 1) < 0) { o->frame = picture_by_speed(b->vy, 0x80); return; }
    } else if (o->timer & 0x8000) {
        if (result & (MOVE_WALL_LEFT | MOVE_WALL_RIGHT)) {
            turn_round(b);
            if (++o->state >= 2) { object_to_puff(o, b); return; }
        }
        b->vx = forward(b, 0x60);
        o->frame = looped(o->frame, -0x2A0, 0x1FF) + 0x300;
        return;
    } else if (o->timer < 60) {
        b->vx = (random_next() & 0x7F) - 0x40;
        b->vy = (random_next() & 0x3F) - 0xC0;
    } else {
        o->timer = 0x8000;
    }
    o->timer++;
    o->frame = b->vy < 0 ? 0x600 : 0x500;
}
/* func_81AB73 */
static void frog_dizzy(Object *o, Body *b) { o->timer = 0; object_dizzy(o, b); }

/* 17 is a frog-like fish that also waits under ceilings (aux2, set when placed from the map): */
enum { LURK = 0x8000, LURK_MEASURED = 0x4000, LURK_LETTING_GO = 0x2000 };       /* low byte: to the next blink */

/* func_81ADE8. aux: free height below it, then the countdown to letting go */
static void lurker_update(Object *o, Body *b) {
    if (!(o->aux2 & LURK)) { frog_update(o, b); return; }
    o->frame = 0x700;
    if (!(o->aux2 & LURK_MEASURED)) {
        o->aux2 |= LURK_MEASURED;
        u16 cell = ((u16)(b->y - Y_ORIGIN) >> 9 & 63) * 64 + (b->x >> 9 & 63), free = 0;
        while (free < 16 && !(wram[FIELD_MAP + cell] & 0xF8)) {
            cell += 64;
            if (cell >= 0x1000) break;
            free++;
        }
        o->aux = free << 9;
    }
    if (o->aux2 & LURK_LETTING_GO) {
        o->frame = o->aux & 4 ? 0x800 : 0x700;
        if (--o->aux == 0) { b->vx = b->vy = 0; o->timer = 0; o->aux2 = 0; }
        return;
    }
    s16 sway = sine(stage_frame << 4);                  /* so that standing still at its edge does not help */
    if ((u16)(sway + b->x - girl_x + 0x200) <= 0x400 && (u16)(girl_y - b->y) < o->aux) {
        o->aux2 |= LURK_LETTING_GO;
        o->aux = 31;
        return;
    }
    u8 blink = o->aux2;
    o->aux2 = (o->aux2 & 0xFF00) | (u8)(blink - 1);
    if (blink >= 4) return;
    o->frame = 0x800;
    if (blink) return;
    u16 next = slow_noise(object_address(o)) >> 2;
    if (next >= 16) next += 44;
    o->aux2 = (o->aux2 & 0xFF00) | (u8)(next + 8);
}
/* func_81ADDD */
static void lurker_dizzy(Object *o, Body *b) { o->timer = 0; o->aux2 = 0; object_dizzy(o, b); }

/* ================================================================ 12: pufferfish (unused) ==== */
/* Swims along the ground or ceiling in waves, or up and down shafts. timer: how long nothing was in reach, 0x8000 + when
 * going back. aux: frames before it may turn; -56...-1 while turning. */
enum { PUFFER_LEFT = 1, PUFFER_FLOATS = 2, PUFFER_VERTICAL = 4 };        /* state */

/* func_81AC2B */
static void pufferfish_update(Object *o, Body *b) {
    if (!(o->aux & 0x8000) && ++o->aux >= 60) o->aux = 0xFFFF;
    u16 result;
    u16 ahead_y = o->state & PUFFER_FLOATS ? MOVE_CEILING : MOVE_GROUND;
    if (!(o->state & PUFFER_VERTICAL)) {
        s16 sink = o->state & PUFFER_FLOATS ? -2 : 2;
        u16 y = b->y + sink * 0x400;
        bool reach = (s16)(y - Y_ORIGIN) < 0 || terrain_probe_sub(b->x, y).solid;
        if (reach) {
            o->timer = 0;
            sink = -sink;
        } else {
            u16 t = o->timer + 1;
            if (t & 0x8000 && t < 0x8028) sink = -sink;
            else if (t & 0x8000) t = 20;
            else if (t >= 60) t = 0x8000;
            o->timer = t;
        }
        b->vy = clamp(b->vy + sink, -0x28, 0x28);
        b->vx = clamp(b->vx + (o->state & PUFFER_LEFT ? -2 : 2), -0x20, 0x20);
        if (o->aux & 0x8000 && o->aux != 0xFFFF) { o->aux++; b->vx = 0; }
        result = body_move(b);
        if (result & ahead_y) { o->timer = 0x8000; b->vy = 0; }
        if (result & (MOVE_WALL_LEFT | MOVE_WALL_RIGHT)) {
            if (o->aux & 0x8000) { o->state ^= PUFFER_VERTICAL | PUFFER_FLOATS; o->aux = 0; }
            else { o->state ^= PUFFER_LEFT; b->vx = 0; o->aux = (u16)-57; }
        }
    } else {
        b->vy = clamp(b->vy + (o->state & PUFFER_FLOATS ? -2 : 2), -0x20, 0x20);
        b->vx = toward_zero(b->vx, 1);
        result = body_move(b);
        if (b->y < 0x4400) result |= MOVE_CEILING;
        else if (b->y > 0xBC00) result |= MOVE_GROUND;
        if (result & ahead_y) {
            if (o->aux & 0x8000) { o->state ^= PUFFER_VERTICAL; o->aux = 0; b->vx = 0; }
            else o->state ^= PUFFER_FLOATS;
        }
    }
    if (o->aux & 0x8000 && o->aux != 0xFFFF) {
        u16 picture = TABLE16(0xADCF, ((o->aux + 1 + 0x38) & 0x38) >> 3);    /* bit 15 = mirrored */
        o->frame = picture << 1;
        face_left(b, (picture >> 15 ^ o->state) & 1);
    } else {
        o->frame = looped(o->frame, 0x30, 0x3FF);
    }
}

/* ================================================================ 18: flat silver fish ==== */
/* Lies there gasping. When the girl comes near (or it is hooked) it flops about four to seven times.
 * timer: patience, negative = flopping; aux: flops left, or time to the next gasp */

/* loc_81AEFC */
static void flatfish_run(Object *o, Body *b, bool on_ground) {
    if (!(o->timer & 0x8000)) {
        s16 far = girl_distance(b->x, b->y) - 0x20;
        o->timer += clamp(far, 0, 0x7F) / 16 - 8;
        if (!(o->timer & 0x8000)) {
            o->frame = 0;
            if (--o->aux == 0) {
                u16 r = random_next() & 15;
                o->aux = (r >= 3 ? r + 50 : r) + 6;
            }
            if (o->aux < 4) o->frame = 0x100;
            return;
        }
        o->aux = (random_next() & 3) + 4;
        on_ground = false;                              /* quirk: the distance was computed in the same register */
    }
    if (on_ground) {
        if (--o->aux == 0) {
            o->timer = slow_noise(object_address(o)) * 2 + 720;
            o->aux = 1;
            b->vx = b->vy = 0;
            return;
        }
        b->vx = (random_next() & 0x7F) - 0x40;
        b->vy = (random_next() & 0x3F) - 0x100;
    }
    o->frame = b->vy < 0 ? 0x300 : 0x200;
}
/* func_81AEEB */
static void flatfish_update(Object *o, Body *b) {
    object_gravity(b);
    object_friction(b);
    u16 result = body_move(b);
    if (result & MOVE_CRUSHED) { object_to_puff(o, b); return; }
    flatfish_run(o, b, result & MOVE_GROUND);
}
/* func_81AECD */
static void flatfish_hooked(Object *o, Body *b) {
    object_pulled(o, b);
    o->timer = 0xFFFF;
    o->aux = 2;
    flatfish_run(o, b, b->flags & OBJ_GROUNDED);
}

/* ================================================================ 19, 20, 34: octopuses ==== */
/* 19 on the floor, 20 on a wall (behind its back), 34 squirts upwards (unused). state: */
enum { OCTOPUS_WAY = 1,         /* walking left / up */
       OCTOPUS_TORN = 0x4000, OCTOPUS_ON_WALL = 0x8000 };
/* timer: squirts left, then 0x8000 + frames left to walk; aux: to the next squirt */

static void octopus_stop(Object *o, Body *b, bool wall) {
    o->timer = 3;
    o->aux = 1;
    if (wall) b->vy = 0; else b->vx = 0;
}

/* The same after bumping into something. Quirk: the choice between vx and vy was in $94, which body_place has used since for
 * the box's place in the tile map (row and column, or the row alone if it ended on ground); so its speed stays and some
 * other word of RAM is cleared, for instance part of the girl's record when it bumps in field rows 9 to 13. */
static void octopus_bump(Object *o, Body *b, u16 result) {
    o->timer = 3;
    o->aux = 1;
    RAM16(0x00A8 + RAM16(0x0094)) = 0;
}

/* loc_81B1B7 */
static void octopus_walk(Object *o, Body *b, bool wall) {
    o->timer--;
    if (!(o->timer & 0x7FFF)) { octopus_stop(o, b, wall); return; }
    bool back = o->state & OCTOPUS_WAY;
    if (wall) b->vy = back ? -0x20 : 0x20; else b->vx = back ? -0x20 : 0x20;
    o->frame = looped(o->frame, 0x20, 0x3FF);

    bool upright = o->state & OCTOPUS_ON_WALL;
    u16 x = b->x, y = b->y;
    if (upright) {
        y += back ? -0x200 : 0x200;
        x += is_left(b) ? 0x81C4 : 0x7E3C;              /* quirk: meant 7 pixels behind it; this is outside the field, */
    } else {                                            /* which is solid, so it does walk off walls */
        x += back ? -0x200 : 0x200;
        y += 18 * PIXEL;
    }
    if (!terrain_probe_sub(x, y).solid) { octopus_stop(o, b, wall); return; }

    u16 result;
    if (!upright) {
        object_gravity(b);
        if (!cling(o, b, &result)) return;
        object_land(b, result);
        if (result & (MOVE_WALL_LEFT | MOVE_WALL_RIGHT)) octopus_bump(o, b, result);
    } else {
        object_wall_gravity(b);
        if (!cling(o, b, &result)) return;
        if (result & (MOVE_GROUND | MOVE_CEILING)) octopus_bump(o, b, result);
        else if (result & (MOVE_WALL_LEFT | MOVE_WALL_RIGHT)) b->vx = 0;
    }
}

/* $81B0EF: the ink is the enemy of the next slot (of the one before, for 20) */
static void octopus_squirt(Object *o, Body *b, bool wall, bool upwards) {
    if (girl_stunned) return;
    Object *ink = throw_child(o->slot + (wall ? -1 : 1), b, SFX_SQUIRT);
    if (!ink) return;
    ink->timer = 180;
    ink->body.flags |= OBJ_NO_HOOK;
    if (upwards) { ink->body.vy = -0x40; return; }
    ink->body.vx = forward(b, 0x40);
    ink->body.vy = 0;
    ink->body.flags |= is_left(b);
    if (o->state & OCTOPUS_ON_WALL) {
        ink->body.y += 4 * PIXEL;
        ink->body.x += forward(b, 4 * PIXEL);
    }
}

/* loc_81B043 */
static void octopus_run(Object *o, Body *b, bool wall, bool upwards) {
    b->flags |= OBJ_ANCHORED;
    if (o->timer & 0x8000) { octopus_walk(o, b, wall); return; }
    bool upright = o->state & OCTOPUS_ON_WALL;
    o->frame = o->hooked ? 0x700 + ((o->aux & 8) << 5) : 0;
    if (--o->aux == 0) {
        if (--o->timer == 0) { o->timer = 0x8078; octopus_walk(o, b, wall); return; }
        o->aux = (slow_noise(object_address(o)) >> 3) + 154;
    } else {
        if (o->aux == 64) {                             /* turn to the girl; then this is the last squirt */
            if (!upright && girl_is_left_of(b) != is_left(b)) {
                turn_round(b);
                o->state = (o->state & ~OCTOPUS_WAY) | is_left(b);
                o->timer = 1;
            } else if (upright && ((s16)(girl_y - b->y) < 0) != (o->state & OCTOPUS_WAY)) {
                o->state ^= OCTOPUS_WAY;
                o->timer = 1;
            }
        }
        if (o->aux < 32) {
            if (!upright && !(b->flags & OBJ_GROUNDED)) o->aux++;        /* not in mid-air */
            if (o->aux == 20) octopus_squirt(o, b, wall, upwards);
            o->frame = o->aux >= 28 ? 0x400 : o->aux >= 12 ? 0x500 : 0x600;
        }
    }
    u16 result;
    if (!upright) {
        object_gravity(b);
        object_friction(b);
        if (cling(o, b, &result)) object_land(b, result);
    } else {
        object_wall_gravity(b);
        b->vy = toward_zero(b->vy, 8);
        if (!cling(o, b, &result)) return;
        if (result & (MOVE_GROUND | MOVE_CEILING)) b->vy = 0;
        if (result & (MOVE_WALL_LEFT | MOVE_WALL_RIGHT)) b->vx = 0;
    }
}

/* func_81B021, func_81B018, func_81B030 */
static void octopus_update(Object *o, Body *b)      { o->state &= ~OCTOPUS_TORN; octopus_run(o, b, false, false); }
static void octopus_up_update(Object *o, Body *b)   { o->state &= ~OCTOPUS_TORN; octopus_run(o, b, false, true); }
static void octopus_wall_update(Object *o, Body *b) {
    if (o->state & OCTOPUS_TORN) object_to_puff(o, b);
    else octopus_run(o, b, true, false);
}

/* loc_81AFCC: holds on at first and squirts */
static void octopus_hooked(Object *o, Body *b, ObjectHandler *update) {
    if (!(o->state & OCTOPUS_TORN)) {
        if (o->timer & 0x8000 || o->aux >= 124) { o->aux = 124; o->timer = 3; }
        if (!torn_off(&o->state, 27)) { update(o, b); return; }
        b->flags &= ~OBJ_ANCHORED;
    }
    object_pulled(o, b);
}
/* func_81AFB9, func_81AFC7, func_81AFC0 */
static void octopus_floor_hooked(Object *o, Body *b) { octopus_hooked(o, b, octopus_update); }
static void octopus_up_hooked(Object *o, Body *b)    { octopus_hooked(o, b, octopus_up_update); }
static void octopus_wall_hooked(Object *o, Body *b)  { octopus_hooked(o, b, octopus_wall_update); }

/* func_81AFA8 */
static void octopus_wall_dizzy(Object *o, Body *b) {
    object_dizzy(o, b);
    if (!(o->state & OCTOPUS_TORN)) o->hooked = 0;
}

/* ================================================================ 21, 53: ink ==== */
/* Flies straight on; on touching the girl it sticks to her for two seconds (stunning her). state: 0x8000 = the big one.
 * timer: life; aux, aux2: how far from her it still is */
enum { INK_STUCK = OBJ_HARMLESS, INK_MIRRORS = 0xC000 };

/* func_81B287 */
static void ink_touch(Object *o, Body *b) {
    o->timer = 120;
    player_stun(120);
    o->body.flags |= INK_STUCK;
    o->aux = o->body.x - girl_x;
    o->aux2 = o->body.y - girl_y + 4 * PIXEL;
}

/* func_81B2B7 */
static void ink_update(Object *o, Body *b) {
    if (b->flags & INK_STUCK) {
        if (!girl_stunned && o->timer >= 12) o->timer = 12;
        o->aux = toward_zero(o->aux, 0x80);
        o->aux2 = toward_zero(o->aux2, 0x80);
        b->x = girl_x + o->aux;
        b->y = girl_y - 4 * PIXEL + o->aux2;
    } else {
        b->x += b->vx;
        if ((u16)(b->x + 0x400) >= 0x8800) { b->flags = 0; return; }
        b->y += b->vy;
    }
    if (--o->timer == 0) { b->flags = 0; return; }
    if (o->timer < 12) {                                /* shrinks away */
        o->frame = (o->frame & INK_MIRRORS) | (o->timer >> 2) << 8;
        return;
    }
    u16 next = (o->frame + 0x30) | 0x8000, picture = next & ~INK_MIRRORS, loop = 0;
    if (!(o->state & 0x8000)) {
        if (picture >= 0x600) loop = 0x300;
    } else if (picture >= 0xA00) {
        loop = 0x700;
    } else if (picture >= 0x300 && picture < 0x400) {
        loop = 0x600;                                   /* pictures 0-2, then on to 6 */
    }
    o->frame = loop ? (next & INK_MIRRORS) | loop : next;
}

/* ================================================================ 28, 29, 32: sea anemones ==== */
/* Rooted; aims at the girl and shoots. state: where it points, 64 to the turn; its byte 1: swaying. aux2: where it wants to
 * point. timer: the nearer she is the faster it runs out, then 0x8000 + aiming. aux: ANEMONE_ flags */
enum { ANEMONE_TORN = 0x4000 };
typedef struct __attribute__((packed)) {
    u16 rest;                                           /* it can point this far and a quarter turn on */
    u16 move, aim;                                      /* on the floor or on a wall */
    u8 muzzle[4];
    u16 shot;
} AnemoneKind;
enum { ANEMONE_FLOOR = 0xB3F1, ANEMONE_WALL_LEFT = 0xB3FD, ANEMONE_WALL_RIGHT = 0xB409, ANEMONE_PURPLE = 0xB415 };

/* func_81B5F0: first picture of the four for the direction it points in (five directions) */
static u16 anemone_picture(const Object *o, const AnemoneKind *kind, u16 address) {
    u16 n = (o->state - kind->rest + 2) & 0x3C;
    if (n >= 0x14) n = 0x10;
    return address == ANEMONE_WALL_LEFT ? 0x10 - n : n;
}

/* loc_81B50F */
static void anemone_shoot(Object *o, Body *b, const AnemoneKind *kind) {
    o->timer = 0x438;
    Critter *shot = critter_new_from(kind->shot, object_address(o));
    if (!shot) return;
    sound_effect(SFX_THROW);
    shot->frame = 0;
    shot->flags++;                                      /* the sheet in the next sprite slot */
    SinCos aim = sine_cosine((o->state & 0x3F) << 4);
    /* quirk: the y offset is read a byte too early, so shots start 8 pixels too low (or 4 off on a wall) */
    shot->x = b->x + (kind->muzzle[0] | kind->muzzle[1] << 8);
    shot->y = b->y + (kind->muzzle[1] | kind->muzzle[2] << 8);
    shot->vx = aim.cos >> 2;
    shot->vy = (aim.sin >> 2) - 0x80;
}

static void anemone_run(Object *o, Body *b, u16 address) {
    const AnemoneKind *kind = (const AnemoneKind *)&rom[address];
    b->flags |= OBJ_ANCHORED;
    if (o->aux & ANEMONE_TORN) { object_to_puff(o, b); return; }

    bool swaying = true;
    if (!(o->timer & 0x8000)) {
        s16 far = (girl_distance_rough(b->x, b->y) >> 3) - 12;
        o->timer += clamp(far, 0, 12) - 12;
        if (o->timer & 0x8000) {
            o->timer = 0x805A;
            u16 angle;
            if (kind->aim == 0xB484) {                  /* never below the horizontal */
                s16 dy = girl_py - o->py - 16;
                angle = angle_of(girl_px - o->px, dy < 0 ? dy : -dy);
            } else {
                angle = angle_to_girl(o, -24);
            }
            o->aux2 = (angle + 8) >> 4 & 0x3F;
        }
    } else if ((--o->timer & 0x7FFF) == 0) {
        anemone_shoot(o, b, kind);
        swaying = false;
    } else {
        if (!(o->timer & 1) && (o->state - o->aux2) & 0x3F) {
            u16 to = o->state + ((o->state - o->aux2) & 0x20 ? 1 : -1);
            u16 beyond = (to - kind->rest) & 0x3F;
            if (beyond >= 0x10) {
                to = beyond & 0x20 ? kind->rest : kind->rest + 0x10;
                o->aux2 = to;
                to |= o->state & 0xFFC0;
            }
            o->state = to;
        }
        if (o->timer < 0x8018) {
            o->frame = (anemone_picture(o, kind, address) + TABLE16(0xB5E4, o->timer >> 2 & 7)) << 8;
            swaying = false;
        }
    }
    if (swaying) {
        o->state = (o->state & 0xFF) | ((o->state + 0x1000) & 0xFF00);
        o->frame = (anemone_picture(o, kind, address) + (o->state >> 15)) << 8;
    }
    if (kind->move == 0xB4E7) {
        if (object_fall(o, b) & MOVE_CRUSHED) object_to_puff(o, b);
        return;
    }
    object_wall_gravity(b);
    u16 result;
    if (!cling(o, b, &result)) return;
    if (result & (MOVE_GROUND | MOVE_CEILING)) b->vy = 0;
    if (result & (MOVE_WALL_LEFT | MOVE_WALL_RIGHT)) b->vx = 0;
}
/* func_81B428, func_81B42F, func_81B421 */
static void anemone_update(Object *o, Body *b)        { anemone_run(o, b, ANEMONE_FLOOR); }
static void anemone_wall_update(Object *o, Body *b)   { anemone_run(o, b, is_left(b) ? ANEMONE_WALL_LEFT : ANEMONE_WALL_RIGHT); }
static void anemone_purple_update(Object *o, Body *b) { anemone_run(o, b, ANEMONE_PURPLE); }

/* func_81B3BC */
static void anemone_hooked(Object *o, Body *b) {
    if (!(o->aux & ANEMONE_TORN) && !torn_off(&o->aux, 25)) {
        ObjectHandler *update = enemy_handler(object_class(o)->update);
        if (update) update(o, b);
        return;
    }
    b->flags &= ~OBJ_ANCHORED;
    object_pulled(o, b);
}
/* func_81B3A7 */
static void anemone_dizzy(Object *o, Body *b) {
    if (o->aux & ANEMONE_TORN) { object_dizzy(o, b); return; }
    o->hooked = 0;
    b->vx = b->vy = 0;
}

/* ================================================================ 35: thunder fish (unused) ==== */
/* Looks at the girl, hops towards her, and when near lets off two electric balls. state: 0x8000 charged, 0x4000 has given a
 * shock through the line. timer: to the next action; 0x8000 | hops << 8 | frames; 0xC000 + frames of the discharge */
enum { CATFISH_CHARGED = 0x8000, CATFISH_SHOCKED = 0x4000, CATFISH_DISCHARGE = 0xC000 };

/* func_81B7D1 */
static void catfish_shoot(Object *o, Body *b) {
    sound_effect(SFX_THROW);
    for (int i = 0; i < 2; i++) {
        Critter *ball = critter_new_from(CLASS_ELECTRIC_BALL, object_address(o));
        if (!ball) return;
        ball->x = b->x + TABLE16(0xB7C8, 2 * i + is_left(b));
        ball->y = b->y - 12 * PIXEL;
        ball->vx = i ? 0x40 : -0x40;
        ball->vy = -0x100;
        ball->frame = 0x0B00;
        ball->state = i ? 0 : 4;
        ball->aux = 120;
    }
}

/* loc_81B671 */
static void catfish_run(Object *o, Body *b) {
    if (!(o->timer & 0x8000)) {
        if (!(++o->aux & 7)) {                          /* the eyes follow her */
            u16 angle = angle_of(forward(b, girl_px - o->px), o->py - girl_py);
            o->frame = (angle + 0x80) & 0x300;
        }
        if (b->flags & OBJ_GROUNDED) {
            b->vx = 0;
            u16 far = girl_distance_rough(b->x, b->y);
            o->timer += clamp((far >> 3) - 12, 0, 12) - 12;
            if (o->timer & 0x8000) o->timer = far < 0x60 ? CATFISH_DISCHARGE : 0x8342;
        }
    } else if (!(o->timer & 0x4000)) {
        if (!(b->flags & OBJ_GROUNDED)) {
            o->frame = 0x500;
        } else {
            b->vx = 0;
            u16 left = --o->timer & 0xFF;
            if (left == 0) {
                if (girl_distance_rough(b->x, b->y) < 0x50) {
                    o->timer = CATFISH_DISCHARGE;
                } else {
                    u16 hops = (o->timer - 0x100) & 0x3F00;
                    o->timer = hops ? hops | 0x8024 : 0x438;
                    if (!hops) o->frame = 0;
                }
            } else {
                o->frame = left < 6 ? 0x600 : 0x400;    /* crouches, jumps */
                if (left == 6) {
                    face_girl(b);
                    b->vx = is_left(b) ? -0x20 : 0x30;  /* quirk: not the same */
                    b->vy = -0x1C0;
                }
            }
        }
    } else {
        u16 t = ++o->timer & 0x3FFF;
        if (t == 0xA2) { o->timer = 0x438; o->frame = 0; }
        else if (t < 6 || t >= 0x9C) o->frame = 0x400;
        else if (t < 0x24) o->frame = 0x700;
        else {
            if (t == 0x7E) catfish_shoot(o, b);
            o->frame = 0x800 | (t & 2) << 7;
            b->flags |= OBJ_ANCHORED;
            o->state |= CATFISH_CHARGED;
        }
    }
    object_fall(o, b);
}
/* func_81B661 */
static void catfish_update(Object *o, Body *b) {
    b->flags &= ~OBJ_ANCHORED;
    o->state &= 0x3FFF;
    catfish_run(o, b);
}
/* func_81B627: charged, it sends a ball along the line */
static void catfish_hooked(Object *o, Body *b) {
    if (!(o->state & CATFISH_CHARGED)) { object_pulled(o, b); return; }
    if (o->timer == 0xC09C) o->timer = 0xC098;          /* does not stop while hooked */
    if (!(o->state & CATFISH_SHOCKED)) {
        o->state |= CATFISH_SHOCKED;
        Critter *ball = critter_new_from(CLASS_ELECTRIC_BALL, object_address(o));
        if (ball) { ball->frame = 0x0B00; ball->state = 0xC100; ball->aux = 0; }
    }
    catfish_run(o, b);
}
/* func_81B614 */
static void catfish_dizzy(Object *o, Body *b) {
    if (o->state & CATFISH_CHARGED) { object_shake_off(o, b); return; }
    o->state &= 0x3FFF;
    object_dizzy(o, b);
}

/* ================================================================ 47: pink creature, an extra life ==== */
/* func_81A02D */
static void extra_life_update(Object *o, Body *b) { object_friction(b); object_fall(o, b); }

/* ================================================================ 48: giant tadpole (boss) ==== */
/* Jumps in from above and hops to the left edge (after six rounds it leaves and the field is cleared), spits froglets
 * going right. timer: 2 * rounds; state: to the next hop; aux: hops before it stops. */

static void tadpole_picture(Object *o, u16 t) {         /* func_81B9BC */
    u16 n = t >> 3 & 3;
    o->frame = 0x400 + ((n ? n : 2) << 8);
}

/* func_81B9CF: a froglet out of its mouth */
static void tadpole_spit(Object *o, Body *b) {
    Object *child = throw_child(o->slot + 1, b, SFX_THROW);
    if (!child) return;
    child->body.flags |= OBJ_NO_HOOK | OBJ_LEFT;
    child->hit_dy = -5;
    child->body.x -= 32 * PIXEL;
    child->body.y += 16 * PIXEL;
    child->body.vx = (random_next() & 0x3F) - 0x44;
    child->state = 0x8014;
}

static void tadpole_go_right(Object *o, Body *b);

static void tadpole_go_left(Object *o, Body *b) {
    if (!(b->flags & OBJ_GROUNDED)) { o->frame = b->vy < 0 ? 0x400 : 0x100; return; }
    if (!o->state) {
        if (b->x >= 0x1E00) {
            b->vx = rom16(0x81B87B + o->timer);
            o->frame = looped(o->frame, rom16(0x81B889 + o->timer), 0x3FF);
            return;
        }
        o->state = o->timer < 12 ? 120 : 30;
    }
    b->vx = 0;
    o->frame = 0x600;
    if (--o->state || b->x & 0x4000) return;
    if (o->timer >= 12) {                               /* six rounds: it leaps away */
        b->vx = -0x60;
        b->vy = -0x200;
        score_add(object_class(o)->score);
        stage_flags |= FIELD_CLEARED;
        return;
    }
    o->state = 1;
    o->aux = 4;
    o->frame = 0x400;
    b->flags &= ~OBJ_LEFT;
    tadpole_go_right(o, b);
}

static void tadpole_go_right(Object *o, Body *b) {
    if (!(b->flags & OBJ_GROUNDED)) { o->frame = b->vy < 0 ? 0x400 : 0x100; return; }
    if (b->x >= 0x7C00) {
        o->state = 90;
        o->timer += 2;
        b->flags |= OBJ_LEFT;
        tadpole_go_left(o, b);
        return;
    }
    b->vx = b->vy = 0;
    o->frame = 0x600;
    if ((s16)(o->state - 90) >= 0) tadpole_picture(o, o->state - 90);
    o->state--;
    if (o->state & 0x8000) {                            /* spitting: once every 32 frames */
        u16 t = o->state & 0x7FFF;
        if (!t) { o->state = 60; return; }
        if (!(t & 0x1F)) tadpole_spit(o, b);
        tadpole_picture(o, t & 0x1F);
    } else if (!o->state) {
        b->vy = -0x200;
        b->vx = 0x40;
        o->state = --o->aux ? 30 : rom16(0x81B989 + o->timer);
    }
}

/* func_81B849 */
static void tadpole_update(Object *o, Body *b) {
    if (is_left(b)) tadpole_go_left(o, b); else tadpole_go_right(o, b);
    object_gravity(b);
    b->y += 18 * PIXEL;                                 /* the box that meets the ground is at its bottom */
    u16 result = body_place(b);
    b->y -= 18 * PIXEL;
    object_land(b, result);
    if ((o->body.flags ^ OBJ_GROUNDED) & b->flags & OBJ_GROUNDED) sound_effect(SFX_THUD);
    if (water_y_before >= o->body.y && water_y < b->y) {
        object_create(o->slot + 2, 0);                  /* 54: its splash */
        sound_effect(SFX_BIG_SPLASH);
    }
}

/* func_81BA34 */
static void big_splash_update(Object *o, Body *b) {
    b->y = water_y - 2 * PIXEL;
    if (o->frame + 0x30 < 0x500) o->frame += 0x30;
    else b->flags = 0;
}

/* ================================================================ 49: froglet ==== */
/* Comes out of the tadpole head first (state 0x8010-0x8014 rising, below that turning), then swims and hops.
 * state on land: frames to the next hop, croaking; timer: a kick of the legs */

static void froglet_fall(Object *o, Body *b) {          /* loc_81BAFC */
    if (object_fall(o, b) & MOVE_CRUSHED) object_to_puff(o, b);
}

static void froglet_emerge(Object *o, Body *b) {
    if (o->state >= 0x8010 && water_y_before < b->y) o->state = 0x800F;         /* under water at once */
    if (o->state < 0x8010) {
        o->frame = rom16(0x81BAB6 + (o->state & 14));
        s16 odd = RAMS16(0x0008);                       /* quirk: slows down direct page $08; $A8 (vx) was meant */
        if (odd < 0) RAM16(0x0008) = odd + 4 < 0 ? odd + 4 : 0;
        o->state--;
        if (!(o->state & 0x8000)) { o->state = 0x40; b->flags &= ~OBJ_NO_HOOK; }
    } else {
        o->frame = 0x600;
        if (b->flags & OBJ_GROUNDED) {
            s16 left = --o->state - 0x8010;
            if (left < 0) b->vx = 0;
            else b->vy = (-(left << 4) - 0x20) * 2;     /* bounces lower and lower */
        }
    }
    froglet_fall(o, b);
}

static void froglet_swim(Object *o, Body *b) {
    s16 depth = o->py - water_level_px;
    s16 lift = depth - 12 < 6 ? depth - 12 : 6;
    s16 vy = clamp(b->vy - lift, -0x60, 0x60);
    if (vy < 0 && b->vy >= 0) {                         /* sank deep enough: a stroke, perhaps the other way */
        if (b->vx == 0 || random_next() < 0x3000) turn_round(b);
        b->vx = forward(b, 0x50);
        o->timer = 10;
    }
    if (vy >= 0 && b->vy < 0 && random_next() < 0x6000) vy = -0x100;     /* leaps out */
    b->vy = vy;
    b->vx = toward_zero(b->vx, 1);
    o->frame = 0x300;
    if (o->timer) { o->timer--; o->frame = 0x500; }
    object_step(o, b);
}

/* func_81BA80 */
static void froglet_update(Object *o, Body *b) {
    if (o->state & 0x8000) { froglet_emerge(o, b); return; }
    if (!(b->flags & OBJ_GROUNDED)) {
        if ((u16)o->py >= (u16)water_level_px) { froglet_swim(o, b); return; }
        o->frame = 0x200 + picture_by_speed(b->vy, 0x40);
        froglet_fall(o, b);
        return;
    }
    o->state--;
    o->frame = 0;
    if (!(o->state & 0x8000)) {
        b->vx = b->vy = 0;
        u16 t = o->state & 0x1F;
        if (t == 0x1F) sound_effect(SFX_CROAK);
        if (t >= 0x10) o->frame = (t >> 2 & 1) << 8;
    } else {
        u16 r = random_next();
        o->state = r < 0x4000 ? 0x60 : 0x10;
        if ((r & 0xFF) < 0x40) turn_round(b);
        b->vx = forward(b, 0x40);
        b->vy = -0x120;
    }
    froglet_fall(o, b);
}
/* func_81BA50: floats while dizzy */
static void froglet_dizzy(Object *o, Body *b) {
    s16 depth = o->py - water_level_px;
    if (depth >= 0) {
        s16 lift = depth / 2 < 8 ? depth / 2 : 8;
        s16 vy = b->vy - lift;
        b->vy = (vy < -0x80 ? -0x80 : vy) - 0x12;       /* and no gravity */
    }
    object_dizzy(o, b);
}

/* ================================================================ 50: giant seahorse (boss) ==== */
/* state: 0 idle; counts down through an attack: 0x138 wait, 0x10A big ink, 0xD8 0xB0 0x88 three babies, 0x7F-0 swim on;
 * 0x8010 turning round. timer: position 0-4, and 0x8000 while the girl stands on the boss's ground (slot 7). */

/* func_81BD2E */
static void seahorse_spit(Object *o, Body *b) {
    Object *child = throw_child(o->slot + 1, b, SFX_THROW);
    if (!child) return;
    child->body.y += 24 * PIXEL;
    child->state = is_left(b) ? 0x1C0 : 0x040;
    SinCos aim = sine_cosine(child->state);
    child->body.vx = rounded(aim.cos, 1);
    child->body.vy = rounded(aim.sin, 1);
    child->body.flags = (child->body.flags & ~OBJ_LEFT) | is_left(b);
    child->timer = 30;
    child->aux = 8;
}

/* func_81BD90: aimed at her, but only within a range of 192/1024 turn in front of it */
static void seahorse_big_ink(Object *o, Body *b) {
    Object *ink = throw_child(o->slot - 1, b, SFX_SQUIRT);
    if (!ink) return;
    u16 angle = angle_of((is_left(b) ? 14 : -14) + girl_px - o->px, girl_py + 38 - o->py);
    u16 limit = is_left(b) ? 0x260 : 0x060, short_of = (limit - angle) & 0x3FF;
    if (short_of > 0xC0) angle = short_of & 0x200 ? limit : limit - 0xC0;
    SinCos aim = sine_cosine(angle);
    ink->body.vx = rounded(aim.cos, 3);
    ink->body.vy = rounded(aim.sin, 3);
    ink->body.x += forward(b, 14 * PIXEL);
    ink->body.y -= 38 * PIXEL;
    ink->body.flags |= OBJ_NO_HOOK;
    ink->timer = 240;
    ink->state = 0x8000;
    ink->half_w = ink->half_h = 20;
}

/* func_81BC3D, on the hook as well: it does not care */
static void giant_seahorse_update(Object *o, Body *b) {
    enum { GIRL_ON_SOMETHING = 0x1002 };
    if (girl_flags & GIRL_ON_SOMETHING && (girl_flags & MOVE_SLOT) == MOVE_SLOT) o->timer |= 0x8000;
    else o->timer &= 0x7FFF;
    o->frame = looped(o->frame, 0x30, 0x3FF);
    if (!o->state) {
        if (!(o->timer & 0x8000)) return;
        o->state = girl_is_left_of(b) != is_left(b) ? 0x8010 : 0x138;
    }
    if (o->state & 0x8000) {
        b->vx = 0;
        o->state--;
        if (o->state & 0x8000) {
            if (o->state == 0x8006) turn_round(b);
            o->frame = 0x600;
            object_drift(b);
            return;
        }
        o->state = 0x138;
    }
    u16 t = o->state--;
    if (t == 0x80) {
        u16 next = o->timer + (is_left(b) ? 1 : -1);
        if ((next & 7) >= 5) { o->state = 0; return; }  /* at the end of its beat */
        o->timer = next;
    }
    if (t <= 0x80) {
        b->vx = forward(b, 0x10);
    } else {
        b->vx = 0;
        if (t == 0x88 || t == 0xB0 || t == 0xD8) seahorse_spit(o, b);
        if (t >= 0x100 && t < 0x118) {
            if (t == 0x10A) seahorse_big_ink(o, b);
            o->frame = rom16(0x81BD04 + ((t - 0x100) >> 1 & 0xFE));
        }
    }
    object_drift(b);
}

/* ================================================================ 51, 52: seahorses ==== */
/* func_81BEE9 */
static void seahorse_squirt(Object *o, Body *b) {
    Object *child = throw_child(o->slot + 1, b, SFX_SQUIRT);
    if (!child) return;
    child->body.vx = forward(b, 0x40);
    child->body.vy = 0;
    child->body.x += forward(b, 10 * PIXEL);
    child->body.y -= 22 * PIXEL;
    child->body.flags |= OBJ_NO_HOOK;
    child->timer = 180;
}

/* func_81BE54: bobs up and down; being hooked makes it squirt. A lift, really. state: phase of the bobbing, aux2: its
 * remainder, timer: of the squirting */
static void seahorse_update(Object *o, Body *b) {
    o->frame = looped(o->frame, 0x30, 0x3FF);
    if (o->timer) {
        if (o->timer & 0x8000) {
            if (o->hooked) return;
            o->timer = 0xBA;
        }
        u16 t = --o->timer;
        if (t >= 0x60) return;
        if (t == 8) seahorse_squirt(o, b);
        o->frame = rom16(0x81BE97 + (t < 0x20 ? t >> 2 & 14 : 8));
        return;
    }
    s16 speed = sine(o->state << 2) + o->aux2;
    b->vy = rounded(speed, 3);
    o->aux2 = ((speed & 7) ^ 4) - 4;
    object_drift(b);
    if (o->hooked && !(o->state & 0xFF)) o->timer = 0x8000;
    else o->state++;
}

/* func_81BF33: swims after her in eight dashes. state: heading, timer: of this dash, aux: dashes left */
static void baby_seahorse_update(Object *o, Body *b) {
    o->frame = looped(o->frame, 0x40, 0x1FF);
    o->timer--;
    if (o->timer & 0x8000) {
        if (--o->aux == 0) { object_to_puff(o, b); return; }
        o->timer = 30;
        s16 off = (((angle_to_girl(o, 0) - o->state) & 0x3FF) ^ 0x200) - 0x200;
        if (off) o->state = (o->state + clamp(off, -0xE0, 0xE0)) & 0x3FF;
        SinCos aim = sine_cosine(o->state);
        b->vx = rounded(aim.cos, 2);
        b->vy = rounded(aim.sin, 2);
        face_girl(b);
    } else {
        b->vx -= rounded(b->vx, 4);
        b->vy -= rounded(b->vy, 4);
    }
    object_drift(b);
}

/* ================================================================ 55: giant crab (boss) ==== */
/* Goes to and fro. In the left half (state 0x8000) it stamps the floor to pieces; on the right it blows bubbles.
 * state: bits 0-2 = phase, bits 8-11 = rounds left, bit 7 = girl was above it. aux2: speed of the legs, or a pause. */
enum { CRAB_LEFT_HALF = 0x8000 };
#define crab_round(o) ((o)->state >> 8 & 15)
#define crab_hole(o)  TABLE16S(0xC016, crab_round(o))    /* cell in the row it stamps on; negative = none this round */
#define crab_hole_width(o) TABLE16(0xC036, crab_round(o))        /* in pairs of cells */

static void crab_legs(Object *o) { o->aux2 = TABLE16(0xBFF6, crab_round(o)); }        /* func_81C2E0 */

/* func_81C24B: a step of 5 pixels whenever the picture changes */
static void crab_walk(Object *o, Body *b) {
    u16 before = o->frame, next = before + o->aux2;
    if ((next ^ before) & 0xFF00) next = (next + 0x100) & 0x7FF;
    o->frame = next;
    if (!((next ^ before) & 0xFF00)) return;
    b->vx = forward(b, 5 * PIXEL);
    b->vy = 0;
    object_drift(b);
}

/* func_81C297: true when it has got to x. It decides where to go when that is less than 64 pixels ahead (timer) */
static bool crab_go_to(Object *o, Body *b, u16 x) {
    if (!o->timer) {
        bool beyond = (s16)(b->x + forward(b, 64 * PIXEL) - x) < 0;
        if (beyond == is_left(b)) o->timer = x;
    } else {
        if (!(stage_frame & 1)) o->aux2 = (u16)(o->aux2 - 1) < 0x18 ? 0x18 : o->aux2 - 1;         /* faster and faster */
        if (((s16)(o->timer - b->x) < 0) != is_left(b)) return true;
    }
    crab_walk(o, b);
    return false;
}

/* func_81C2EE */
static void crab_blow_bubble(Object *o, Body *b) {
    Object *bubble = throw_child(o->slot + 1, b, SFX_THROW);
    if (!bubble) return;
    bubble->body.flags |= OBJ_ANCHORED | OBJ_LEFT;
    u16 r = random_next();
    SinCos aim = sine_cosine(r);
    bubble->body.vx = rounded(aim.cos, 3);
    bubble->body.vy = rounded(aim.sin, 3);
    bubble->frame = 0;
    bubble->timer = 90;
    bubble->state = r < 0x4000;                         /* one in four has a frog in it */
    bubble->hit_dy = -8;
}

/* func_81C350 */
static void crab_break_floor(Object *o, Body *b) {
    if (crab_hole(o) < 0) return;
    u16 cell = crab_hole(o) + 0x0B00, pairs = crab_hole_width(o);
    for (int row = 0; row < 2; row++) memset(&wram[FIELD_MAP + cell + 64 * row], 0, 2 * pairs);
    blank_cells(cell, 2 * pairs, 2);
    u16 x = (cell & 0x3F) << 9, y = ((cell & 0x0FC0) << 3) + Y_ORIGIN;
    u16 piece = 0;
    for (u16 left = pairs; left; left--, piece++) {
        x += 16 * PIXEL;
        if (left == 1) piece = 2;
        Object *rubble = object_create_child(o->slot + 2, b);
        if (!rubble) continue;
        rubble->body.flags |= OBJ_ANCHORED | OBJ_HARMLESS | OBJ_NO_HOOK;
        rubble->body.x = x;
        rubble->body.y = y;
        u16 r = random_next();
        rubble->state = (r & 4) | piece;
        rubble->timer = r << 8 | r >> 8;
        rubble->body.vy = (r >> 8) - 0x60;
        rubble->body.vx = 8 * piece - 8;
        rubble->aux2 = 90;
    }
    sound_effect(SFX_FLOOR_BREAKS);
}

/* loc_81C0DA: waves its claws, jumps, stamps. timer: up. True when done. */
static bool crab_stamp(Object *o, Body *b) {
    u16 t = ++o->timer;
    if (t < 0x40) {
        if (t == 1) face_girl(b);
        if (!(t & 7)) turn_round(b);
        o->frame = 0xA00;
        return false;
    }
    if (t == 0x5E && crab_hole(o) < 0) t = o->timer = 0xA6;      /* nothing to break */
    if (t < 0x5E) {
        o->frame = 0x900;
    } else if (t < 0x6E || (t >= 0x96 && t < 0xA6)) {
        u16 beat = t < 0x6E ? (t - 0x6E) & 8 : ((t - 0xA6) & 8) ^ 8;
        o->frame = beat ? 0xB00 : 0xA00;
    } else if (t < 0x96) {
        if (t == 0x6E) crab_break_floor(o, b);
        o->frame = 0xC00;
    } else if (t == 0xC4) {
        turn_round(b);
        o->timer = 0x40;
        return --o->aux == 0;
    } else {
        o->frame = 0x900;
    }
    return false;
}

static void crab_next(Object *o, Body *b, bool left) {
    face_left(b, left);
    crab_legs(o);
    o->state++;
}

static void crab_pause(Object *o) { if (--o->aux2 == 0) o->state++; }

/* func_81C056 */
static void crab_update(Object *o, Body *b) {
    u16 phase = o->state & 7;
    if (o->state & CRAB_LEFT_HALF) {
        switch (phase) {
        case 1: {
            u16 column = crab_hole(o) + crab_hole_width(o);
            u16 x = crab_hole(o) < 0 ? girl_x : (column << 8 | column >> 8) << 1;
            if (!crab_go_to(o, b, x)) return;
            o->state = (o->state & ~0x80) | (girl_y < b->y ? 0x80 : 0);
            o->state++;
            o->timer = 0;
            o->aux = 1;
            o->aux2 = 60;
            return; }
        case 2: crab_pause(o); return;
        case 3: if (crab_stamp(o, b)) crab_next(o, b, false); return;
        case 4:
            if ((u16)(b->x - 0x8C00) >= 0x400) { crab_walk(o, b); return; }
            if (o->state & 0x0F00) o->state -= 0x100;
            o->state &= 0x7FF8;
            o->timer = 120;
            return;
        }
        o->frame = 0x900;                               /* phase 0: comes in from the side */
        if (--o->timer) return;
        crab_next(o, b, false);
        o->frame = 0x100;
        o->timer = 0;
        return;
    }
    switch (phase) {
    case 1:
        random_next();
        if (!crab_go_to(o, b, girl_x)) return;
        o->timer = 0;
        o->state++;
        o->aux2 = 60;
        return;
    case 2: crab_pause(o); return;
    case 3: {
        o->timer++;
        o->frame = o->timer & 8 ? 0xD00 : 0x800;
        s16 t = o->timer - 0x30;
        if (t == 0xC0) { o->aux2 = 60; o->state++; }
        else if (t >= 0 && !(t & 0x1F)) crab_blow_bubble(o, b);
        return; }
    case 4:
        if (--o->aux2) return;
        o->frame = 0;
        crab_next(o, b, true);
        return;
    case 5:
        if ((u16)(b->x - 0xF000) >= 0x400) { crab_walk(o, b); return; }
        o->state = (o->state & 0x7FF8) | CRAB_LEFT_HALF;
        o->timer = 120;
        return;
    }
    o->frame = 0x800;
    if (--o->timer) return;
    o->frame = 0;
    crab_next(o, b, true);
}

/* 61, func_81C457: state = which piece, timer = tumbling, aux2 = life */
static void rubble_update(Object *o, Body *b) {
    o->timer++;
    if (--o->aux2 == 0) { b->flags = 0; return; }
    o->frame = TABLE16(0xC414, (o->state & 7) << 2 | (o->timer >> 2 & 3));
    object_gravity(b);
    object_drift(b);
}

/* ================================================================ 56: bubble ==== */
/* Drifts, then makes for where the girl is; pops when touched or hooked. One in four has a frog in it. state: */
enum { BUBBLE_FROG = 1, BUBBLE_AIMED = 0x2000, BUBBLE_POPPING = 0x4000, BUBBLE_IS_FROG = 0x8000 };
/* aux, aux2: where it is heading, pixels */

/* func_81C4B8 */
static void bubble_pop(Object *o, Body *b) {
    if (o->state & BUBBLE_IS_FROG) { object_to_puff(o, b); return; }
    b->flags |= OBJ_HARMLESS;
    o->hooked = 0;
    o->state |= o->state & BUBBLE_FROG ? BUBBLE_POPPING | BUBBLE_IS_FROG : BUBBLE_POPPING;
    o->timer = 6;
}

/* loc_81C5FC */
static void bubble_frog_update(Object *o, Body *b) {
    if (o->state & BUBBLE_POPPING) {
        o->frame = 0x600;
        if (--o->timer == 0) return;                    /* quirk: the wrong way round, so it does not wait */
        o->state &= ~BUBBLE_POPPING;
        b->flags = (b->flags & 0x8FFC) | girl_is_left_of(b);
        b->vx = b->vy = 0;
        return;
    }
    if (b->flags & OBJ_GROUNDED) {
        b->vx = forward(b, 0x30);
        o->frame = looped(o->frame, -0x6C0, 0x1FF) + 0x700;
    } else {
        o->frame = 0x700;
    }
    object_gravity(b);
    u16 result = 0;
    if (terrain_probe_sub(b->x, b->y).solid) object_drift(b);    /* set free inside the terrain: falls out of it */
    else result = point_move(&b->x, &b->y, b->vx, b->vy);
    if (result & MOVE_GROUND) {
        b->flags |= OBJ_GROUNDED;
        b->y |= 0x3F;
        b->vy = 0x30;
    } else {
        b->flags &= ~OBJ_GROUNDED;
    }
    if (result & (MOVE_WALL_LEFT | MOVE_WALL_RIGHT)) {
        b->vx = 0;
        face_left(b, result & MOVE_WALL_RIGHT);
    }
}

static void bubble_steer(s16 *v, s16 wanted) { if (*v != wanted) *v += *v < wanted ? 8 : -8; }

/* func_81C4F7 */
static void bubble_update(Object *o, Body *b) {
    if (o->state & BUBBLE_IS_FROG) { bubble_frog_update(o, b); return; }
    if (o->state & BUBBLE_POPPING) {
        o->frame = 0x500;
        if (--o->timer == 0) b->flags = 0;
        object_drift(b);
        return;
    }
    u16 next = o->frame + 0x20;
    if (!(o->state & BUBBLE_FROG)) { if (next < 0x300) o->frame = next; }
    else o->frame = next < 0x500 ? next : (next & 0xFF) | 0x300;

    bool steering = true;
    if (!(o->state & BUBBLE_AIMED)) {
        steering = --o->timer == 0;
        if (steering) {
            o->state |= BUBBLE_AIMED;
            o->aux = girl_px;
            o->aux2 = girl_py;
            o->timer = 150;
        }
    }
    if (steering) {
        if (!o->timer) { bubble_pop(o, b); return; }
        u16 t = o->timer--;
        if (t >= 30 && !(t & 3)) {
            SinCos aim = sine_cosine(angle_of(o->aux - o->px, o->aux2 - o->py));
            bubble_steer(&b->vx, aim.cos >> 1);
            bubble_steer(&b->vy, aim.sin >> 1);
        }
    }
    object_drift(b);
    if (b->x >= 0xA000 && b->x < 0xE000) b->flags = 0;  /* 128 pixels outside the field */
}
/* func_81C4A7 */
static void bubble_hooked(Object *o, Body *b) {
    if (o->state & BUBBLE_IS_FROG) { object_pulled(o, b); return; }
    line_flags |= 0x0080;                               /* the hook comes off */
    bubble_pop(o, b);
}
/* func_81C490 */
static void bubble_dizzy(Object *o, Body *b) { o->hooked = 0; bubble_pop(o, b); }

/* ================================================================ 57-60: schools of fish (bosses) ==== */
/* An invisible leader (57, 59) sends waves of 58 striped beakfish / 60 sea bass and is itself the last one to go.
 * Leader: state = as below + position in its list of waves * 2, aux2 = fish of this wave still to come, timer = to the next
 * (then the turning of the formation), aux = its heading, or the fish that came last. */
enum {
    WAVE_FORMATION = 0x4000,    /* they circle round the leader, which goes for the girl; else a chain, each after the last */
    WAVE_CIRCLES = 0x2000,      /* the formation turns by itself */
    WAVE_SHAPE = 0x0700,        /* which formation */
    WAVE_COUNT = 0x000F,
};
/* A heading: bits 0-7 = direction, 256 to the turn; bits 8-11 = frames before it may turn at its fastest again... bits 12-15
 * = frames before it steers again. */
static u8 direction8(s16 dx, s16 dy) { return (angle_of(dx, dy) + 2) >> 2; }
static u8 direction_to_girl(const Object *o) { return direction8(girl_px - o->px, girl_py - o->py); }

/* loc_81CA59: turn towards a point by at most 128 - low; when that is not enough, look again in half the time */
static void fish_steer(Object *o, s16 px, s16 py, u16 wait, u8 low, u8 high) {
    u16 heading = o->aux - 0x1000;
    if (o->aux >= 0x1000) { o->aux = heading; return; }
    u16 patience = heading & 0x0F00;
    if (patience) patience -= 0x100;
    u8 turn = (direction8(px - o->px, py - o->py) - o->aux) ^ 0x80;
    if (turn >= low && turn < high) {
        patience = 0x0F00;
    } else {
        turn = turn < low ? low : high;
        if (!patience) wait = wait >> 1 & 0xF000;
    }
    o->aux = (u8)((turn ^ 0x80) + o->aux) | patience | wait;
}

/* func_81CAD1: 3/4 of 64/64 pixel per frame */
static void fish_swim(Object *o, Body *b) {
    SinCos aim = sine_cosine(o->aux << 2);
    s16 vx = rounded(aim.cos, 3), vy = rounded(aim.sin, 3);
    b->vx = vx - rounded(vx, 2);
    b->vy = vy - rounded(vy, 2);
    object_drift(b);
}

/* loc_81CB2A: 16 directions of two pictures */
static void fish_picture(Object *o, u16 heading) {
    u16 n = (u16)(heading + 4) >> 3;
    o->frame = looped(o->frame, 0x40, 0x1FF) | (((n << 8 | n >> 8) + 0x1800) & 0x1E00);
}

/* loc_81C86D */
static void school_lead(Object *o, Body *b) {
    if (!(o->state & WAVE_FORMATION)) return;
    if (!(o->state & WAVE_CIRCLES)) o->state = (o->state | ((o->state & 0xF0) < 0x30)) & 0xFF0F;  /* 1: nobody kept up */
    else o->timer += TABLE16(0xC685, o->state >> 8 & 15);
    fish_steer(o, girl_px, girl_py, 0x2000, 0x7F, 0x81);
    fish_swim(o, b);
}

/* $81C7EC */
static void school_send(Object *o, Body *b) {
    o->timer = 31;
    Object *fish = object_create_child(o->slot + 1, b);
    if (!fish) return;
    fish->body.flags |= OBJ_LEFT;
    fish->state = o->state & (WAVE_FORMATION | WAVE_CIRCLES | WAVE_SHAPE);
    if (!(o->state & WAVE_FORMATION)) {
        Object *last = object_at(o->aux);
        bool follow = o->aux && last->body.flags & OBJ_LIVE && last->slot == fish->slot;
        fish->aux2 = follow ? o->aux : 0;
        /* quirk: was to head for the last one, but the test looks at stale flags, so it is always for the girl */
        fish->aux = 0x9000 | direction_to_girl(o);
        o->aux = object_address(fish);
    } else {
        fish->timer = 0;
        fish->aux = o->aux2 - 1;                        /* its place */
        fish->aux2 = object_address(o);
        o->timer = 1;
    }
    if (--o->aux2 == 0) {
        o->state = (o->state & 0xFF0E) | 0x30;
        o->timer = direction_to_girl(o) << 2;
    }
}

static void school_run(Object *o, Body *b, u16 waves) {
    if (!o->state) {
        if ((girl_flags & (MOVE_SLOT | OBJ_GROUNDED)) != (MOVE_SLOT | OBJ_GROUNDED)) return;     /* on the boss's ground */
        o->state = 0x7FFE;
        o->aux = o->aux2 = 0;
    }
    if (!o->aux2) {
        if (object_count != 1) { school_lead(o, b); return; }
        o->state += 2;                                  /* all gone: the next wave */
        u16 wave = rom16(0x810000 + waves + (o->state & 14));
        if (!wave) {
            stage_flags |= FIELD_CLEARED;
            b->flags = 0;
            score_add(object_class(o)->score);
            return;
        }
        o->timer = 120;
        o->state = (o->state & 0x980E) | (wave & 0x6700);
        o->aux2 = wave & WAVE_COUNT;
        o->aux = 0;
        if (o->state & WAVE_FORMATION) { b->x = girl_x; b->y = girl_y; }
        return;
    }
    if (--o->timer == 0) { school_send(o, b); return; }
    if (o->timer != 60) return;
    if (o->state & WAVE_FORMATION) o->aux = direction_to_girl(o);
    sound_effect(SFX_ENEMY);
    Object *puff = object_create(0, 0);
    if (puff) { puff->body.x = b->x; puff->body.y = b->y; }
}
/* func_81C725, func_81C72C */
static void beakfish_school_update(Object *o, Body *b) { school_run(o, b, 0xC677); }
static void bass_school_update(Object *o, Body *b)     { school_run(o, b, 0xC67D); }

/* rounds v/64 to whole pixels, but one too few unless it was just below zero (a carry left over) */
static s16 behind(s16 v) { return (s8)((4 * v + 0x80) >> 8) - !((u16)(4 * v) >= 0xFF80); }

/* loc_81C901: after the tail of the one in front */
static void fish_follow(Object *o, Body *b, const Object *front) {
    SinCos back = sine_cosine((front->aux << 2) ^ 0x200);
    fish_steer(o, front->px + behind(back.cos), front->py + behind(back.sin), 0x4000, 0x7B, 0x85);
    fish_swim(o, b);
    fish_picture(o, o->aux);
}

/* loc_81C96D: its place on a ring round the leader */
static void fish_keep_formation(Object *o, Body *b, Object *leader) {
    u16 turned;
    if (leader->state & WAVE_CIRCLES) {
        turned = leader->timer;
    } else if (leader->state & 1 && !leader->aux2) {
        /* fewer than three left: each for itself. Quirk: takes its heading from the leader's aux2 as if that were an
         * object, but it is 0, so direct page is read instead */
        const Object *nobody = object_at(0);
        o->state &= ~WAVE_FORMATION;
        o->aux = (nobody->aux & 0x3FF) | 0x9000;
        o->aux2 = 0;
        fish_follow(o, b, nobody);
        return;
    } else {
        leader->state = (leader->state & 0xFF0F) | ((leader->state + 0x10) & 0xF0);      /* counts who is still there */
        turned = leader->aux << 2;
    }
    u16 place = TABLE16(0xC695, o->state >> 8 & 7) + 4 * (o->aux & 15);
    u16 at = rom16(0x810000 + place), radius = rom16(0x810002 + place);
    if (o->timer != radius) {                           /* spreads out from the middle */
        o->timer += (radius >> 4) + 1;
        if (o->timer >= radius) o->timer = radius;
    }
    SinCos aim = sine_cosine((at << 2) + turned);
    b->x = leader->body.x + ((s16)(aim.cos << 5) * (s8)o->timer >> 8);
    b->y = leader->body.y + ((s16)(aim.sin << 5) * (s8)o->timer >> 8);
    fish_picture(o, leader->aux);
}

/* func_81C8D2. aux: heading, or its place in the formation; aux2: whom it follows */
static void school_fish_update(Object *o, Body *b) {
    Object *leader = object_at(o->aux2);
    if (o->state & WAVE_FORMATION) { fish_keep_formation(o, b, leader); return; }
    if (o->aux2 && leader->body.flags & OBJ_LIVE && !leader->hooked && leader->slot == o->slot) {
        fish_follow(o, b, leader);
        return;
    }
    o->aux2 = 0;
    fish_steer(o, girl_px, girl_py, 0x9000, 0x7B, 0x85);
    fish_swim(o, b);
    fish_picture(o, o->aux);
}

/* func_81C8B0: comes to a second and a half before the usual time, and is on its own then */
static void school_fish_dizzy(Object *o, Body *b) {
    object_dizzy(o, b);
    if ((u16)o->hooked >= 90) return;
    o->hooked = 0;
    o->state &= ~WAVE_FORMATION;
    o->aux = direction_to_girl(o) | 0x9000;
    o->aux2 = 0;
}

/* ================================================================ touching the girl ==== */

/* func_819BC2: knocks her the way it was going relative to her */
static void knock(const Body *b, u16 speed) {
    s16 relative = b->vx - girl_vx;
    player_knock_down(relative ? relative < 0 : is_left(b), speed);
}
static void touch_deadly(Object *o, Body *b)       { player_touch_deadly(); }                            /* func_819B9E */
static void touch_knock(Object *o, Body *b)        { knock(b, 0x0070); }                                 /* func_819BA4 */
static void touch_knock_strong(Object *o, Body *b) { knock(b, 0x8070); }                                 /* func_819BAD */
static void touch_burst(Object *o, Body *b)        { knock(b, 0x0070); object_to_puff(o, b); object_finish(o, b); }      /* func_819BB6 */
static void touch_bubble(Object *o, Body *b)       { knock(b, 0x0070); bubble_pop(o, b); object_finish(o, b); }          /* func_81C499 */

/* ================================================================ */
ObjectHandler *enemy_handler(u16 address) {
    switch (address) {
    case 0x9B9E: return touch_deadly;           case 0x9BA4: return touch_knock;
    case 0x9BAD: return touch_knock_strong;     case 0x9BB6: return touch_burst;
    case 0x9C5C: return object_shake_off;       case 0x9C70: return object_dizzy;
    case 0x9DAA: return object_pulled;
    case 0xA02D: return extra_life_update;      case 0xA033: return puff_update;
    case 0xA0D0: return splash_update;
    case 0xA0EC: return blind_dizzy;            case 0xA102: return blind_hooked;
    case 0xA154: return blind_update;
    case 0xA1D9: return goldfish_update;        case 0xA209: return shark_update;
    case 0xA299: return trout_update;           case 0xA2B4: return eel_update;
    case 0xA43F: return scallop_update;
    case 0xA6D9: return snail_dizzy;            case 0xA6F3: return snail_update;
    case 0xA9FD: return fish_bucket_hooked;     case 0xAA0B: return fish_bucket_update;
    case 0xAA4D: return frog_bucket_hooked;     case 0xAA5B: return frog_bucket_update;
    case 0xAB28: return flying_fish_update;
    case 0xAB73: return frog_dizzy;             case 0xAB7C: return frog_update;
    case 0xAC2B: return pufferfish_update;
    case 0xADDD: return lurker_dizzy;           case 0xADE8: return lurker_update;
    case 0xAECD: return flatfish_hooked;        case 0xAEEB: return flatfish_update;
    case 0xAFA8: return octopus_wall_dizzy;     case 0xAFB9: return octopus_floor_hooked;
    case 0xAFC0: return octopus_wall_hooked;    case 0xAFC7: return octopus_up_hooked;
    case 0xB018: return octopus_up_update;      case 0xB021: return octopus_update;
    case 0xB030: return octopus_wall_update;
    case 0xB287: return ink_touch;              case 0xB2B7: return ink_update;
    case 0xB3A7: return anemone_dizzy;          case 0xB3BC: return anemone_hooked;
    case 0xB421: return anemone_purple_update;  case 0xB428: return anemone_update;
    case 0xB42F: return anemone_wall_update;
    case 0xB614: return catfish_dizzy;          case 0xB627: return catfish_hooked;
    case 0xB661: return catfish_update;
    case 0xB849: return tadpole_update;         case 0xBA34: return big_splash_update;
    case 0xBA50: return froglet_dizzy;          case 0xBA80: return froglet_update;
    case 0xBC3D: return giant_seahorse_update;  case 0xBE54: return seahorse_update;
    case 0xBF33: return baby_seahorse_update;
    case 0xC056: return crab_update;            case 0xC457: return rubble_update;
    case 0xC490: return bubble_dizzy;           case 0xC499: return touch_bubble;
    case 0xC4A7: return bubble_hooked;          case 0xC4F7: return bubble_update;
    case 0xC725: return beakfish_school_update; case 0xC72C: return bass_school_update;
    case 0xC8B0: return school_fish_dizzy;      case 0xC8D2: return school_fish_update;
    }
    return NULL;
}
