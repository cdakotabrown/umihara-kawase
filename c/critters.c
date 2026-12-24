/* Small moving things: minnows and butterflies (scenery), eggs, stones, fireballs and electric balls (they hurt).
 * They live in their own pool at $0A00, apart from the fish and other enemies. See docs/critters.md. */
#include "critters.h"
#include "kernel.h"
#include "line.h"
#include "objects.h"
#include "smallbody.h"

#define TILE_WORDS      0x2080                   /* the matching BG tilemap words */
#define BG_PRIORITY     0x2000

static u16 magnitude(s16 v) { return v < 0 ? -v : v; }
static s16 towards(s16 v, s16 target, s16 step) { return v == target ? v : (s16)(v - target) < 0 ? v + step : v - step; }
static u16 cell_at(u16 x, u16 y) { return (u16)(y - MAP_TOP) / TILE % 64 * 64 + x / TILE % 64; }

/* ------------------------------------------------------------------ slow noise */

/* func_81D270: the generators restart from the stage number, so a stage always plays the same (replays need this) */
void noise_reset(void) {
    RAM16(0x023C) = stage_id;
    for (int i = 0; i < 4; i++) noise_phase[i] = random_next();
}

/* func_81D298 */
void noise_step(void) {
    static const u8 speed[4] = { 0x44, 0x36, 0x54, 0x90 };
    for (int i = 0; i < 4; i++) noise_phase[i] += speed[i];
}

/* func_81D2C3: a smooth pseudo-random value 0-255 that wanders over seconds. Three sines, each bending the
 * phase of the next, then folded into a triangle wave. Callers use different offsets to get unrelated values. */
u16 slow_noise(u16 offset) {
    static const u8 depth[3] = { 0x7F, 0x60, 0x38 };
    u32 bend = 0;
    for (int i = 0; ; i++) {
        u16 p = noise_phase[i];
        u32 t = (u16)(p >> 8 << 1 | p << 9) + (bend & 0xFFFF) + (p >> 7 & 1);   /* asl of the swapped phase, carry added */
        u16 angle = (u16)(t + offset) & 0x1FF;
        if (i == 3) return angle & 0x100 ? angle ^ 0x1FF : angle;
        bend = sine(angle * 2) * depth[i] >> 8;
    }
}

/* func_81D361: random_next with its own state, for menus: it must not disturb the stage's sequence */
u16 random2_next(void) {
    u16 stage_state = RAM16(0x023C);
    RAM16(0x023C) = RAM16(0x023E);
    RAM16(0x023E) = random_next();
    RAM16(0x023C) = stage_state;
    return RAM16(0x023E);
}

/* ------------------------------------------------------------------ distances */

/* loc_81D209 */
u16 girl_distance(u16 x, u16 y) {
    u16 dx = (girl_x >= x ? girl_x - x : x - girl_x) / PIXEL;
    u16 dy = (girl_y >= y ? girl_y - y : y - girl_y) / PIXEL;
    return vector_length(dx < 0x80 ? dx : 0x7F, dy < 0x80 ? dy : 0x7F);
}

/* loc_81D246 */
u16 girl_distance_rough(u16 x, u16 y) {
    u16 dx = girl_x >= x ? girl_x - x : x - girl_x;
    u16 dy = girl_y >= y ? girl_y - y : y - girl_y;
    return (u16)(dx / 4 + dy / 4) / 16;
}

/* ------------------------------------------------------------------ splashes */

/* func_81D397, func_81D39D */
void splash_cooldown_reset(void) { splash_cooldown = 0; }
void splash_cooldown_tick(void) { if (splash_cooldown) splash_cooldown--; }

/* func_81D3A8: called for the girl and for each hook/fish before its new position is stored. Compares both the old and
 * new position with the old and new surface (the tide moves), so standing still in rising water splashes too. */
void splash_check(u16 object, u16 new_x, u16 new_y) {
    enum { SPLASH_SLOT = 7, SPLASH_CLASS = 2, SPLASH_PAUSE = 10 };
    bool was_above = RAM16(object + 6) <= water_y_before;
    bool is_above = new_y <= water_y;
    if (was_above == is_above || splash_cooldown || slot_class_id(SPLASH_SLOT) != SPLASH_CLASS) return;
    if (!object_create(SPLASH_SLOT, 0)) return;
    sound_effect(SFX_SPLASH);
    splash_cooldown = SPLASH_PAUSE;
}

/* func_81D1EF: the splash sits 2 pixels above the surface, at the x of whatever crossed it */
void splash_init(u16 object, u16 x) {
    RAM16(object) = 0xB001;
    RAM16(object + 4) = x;
    RAM16(object + 6) = water_y - 2 * PIXEL;
    RAM16(object + 0x1C) = 0;
}

/* ------------------------------------------------------------------ the pool */

/* func_81D998 */
void critters_reset(void) {
    for (int i = 0; i < CRITTER_COUNT; i++) critters[i].flags = 0;
}

static Critter *free_critter(void) {
    for (int i = 0; i < CRITTER_COUNT; i++)
        if (!(critters[i].flags & CRITTER_LIVE)) return &critters[i];
    return NULL;
}

/* func_81D9C6 (the game returns the slot itself in X) */
bool critter_slot_free(void) { return free_critter() != NULL; }

/* func_81D9AD: NULL if all 12 are in use */
Critter *critter_new(u16 class, u16 sprite_slot) {
    Critter *c = free_critter();
    if (!c) return NULL;
    u32 rec = 0x810000 | class;
    c->flags = rom16(rec + 2) | sprite_slot;
    c->class = class;
    c->unused02 = 0;
    c->vx = c->vy = c->px = c->py = 0;
    c->half_w = rom8(rec + 5);
    c->half_h = rom8(rec + 4);
    c->state = c->timer = c->aux = 0;                    /* c->frame is left over from the previous owner */
    return c;
}

/* func_81D9DF */
Critter *critter_new_from(u16 class, u16 object) { return critter_new(class, RAM16(object + 0x1E) & CRITTER_SPRITE); }

/* func_81D1C0: common to the two critters that are placed in the map. `cell` holds the marker (2 or 3),
 * the cell to its right the sprite slot; the critter appears in the middle of that second cell.
 * The game ignores a full pool here (it would write through a stale pointer); a map never holds that many. */
static Critter *place(u16 class, bool left, u16 cell, u16 sprite_slot) {
    Critter *c = critter_new(class, sprite_slot);
    if (!c) return NULL;
    c->state = left ? 0x8000 : 0;
    c->x = (cell + 1) % 64 * TILE + TILE / 2;
    c->y = (cell + 1) / 64 % 64 * TILE + MAP_TOP + TILE / 2;
    return c;
}

/* loc_81D169 */
void minnow_place(bool left, u16 cell, u16 sprite_slot) {
    Critter *c = place(CLASS_MINNOW, left, cell, sprite_slot);
    if (c) c->timer = random_next() & 0xFF;
}

/* Every frame's last step: whole-pixel position for drawing, removal below the map, and the hit test.
 * loc_81DAF9 */
static void finish(Critter *c) {
    c->px = (u16)(c->x + 0x4000) / PIXEL - 0x100;        /* x wraps so that the left margin comes out negative */
    if (c->y >= 0xF800) { c->flags = 0; return; }
    c->py = c->y / PIXEL - 0x100;
    if (c->flags & CRITTER_HARMLESS) return;
    u16 reach_x = c->half_w + girl_half_w, reach_y = c->half_h + girl_half_h;
    if ((u16)(c->px - girl_px + reach_x) > reach_x * 2) return;
    if ((u16)(c->py - girl_py + reach_y) > reach_y * 2) return;
    player_knock_down(c->vx < 0, 0x60);
    c->flags = 0;
}

/* The world is a 544-pixel wide loop: 512 visible and a margin of 16 on both sides. */
static void move_x(Critter *c) {
    u16 x = c->x + c->vx;
    if (x >= 0x8400 && x < 0xFC00) x += x & 0x4000 ? 0x8800 : -0x8800;
    c->x = x;
}

/* ------------------------------------------------------------------ minnows
 * Harmless little fish that live under the surface. state: bit 15 = faces left, bits 0-1 = what it does. */
enum MinnowState { MINNOW_IDLE, MINNOW_TURN, MINNOW_DART, MINNOW_SWIM, MINNOW_LEFT = 0x8000 };

/* func_81DD3C: water drags it to a stop, 1/8 pixel per frame per frame */
static s16 dragged(s16 v) {
    if (!v) return 0;
    s16 slower = v < 0 ? v + 8 : v - 8;
    return (slower ^ v) < 0 ? 0 : slower;
}
static void minnow_drag(Critter *c) { c->vx = dragged(c->vx); c->vy = dragged(c->vy); }

/* func_81DC59: tail left/right every 8 frames; true once the timer has run out */
static bool minnow_wiggle(Critter *c) {
    c->frame = (c->timer >> 3 & 1) << 8 | (c->state & MINNOW_LEFT ? 0 : 0x8000);
    return (s16)--c->timer < 0;
}

/* loc_81DB6B: move, staying between the surface (+4 pixels) and the bottom; bounce off both at half speed */
static void minnow_move(Critter *c) {
    move_x(c);
    c->y += water_speed_px * (PIXEL / 2) + c->vy;        /* follows the tide at half its speed */
    u16 top = water_level_px * PIXEL + MAP_TOP + 4 * PIXEL, bottom = 0xC400;
    if (c->y >= bottom || c->y < top) {
        c->y = c->y >= bottom ? bottom : top;
        c->vy = -(c->vy >> 1);
    }
    finish(c);
}

/* func_81DD0F: a short dash in any direction, slightly upwards on average */
static void minnow_dash(Critter *c) {
    c->timer = 20;
    SinCos dir = sine_cosine(random_next());
    c->vx = dir.cos >> 3;
    c->vy = (dir.sin >> 4) - 8;
}

/* loc_81DC71 */
static void minnow_begin(Critter *c, u16 what) {
    c->state = (c->state & ~3) | (what & 3);
    switch (what & 3) {
    case MINNOW_IDLE:
        c->timer = (random_next() & 0x1FF) + 90;
        break;
    case MINNOW_TURN:
        c->timer = 30;
        c->state ^= MINNOW_LEFT;
        c->vx = c->state & MINNOW_LEFT ? -0x60 : 0x60;
        break;
    case MINNOW_DART:
        c->aux = random_next() & 3;                      /* extra dashes */
        minnow_dash(c);
        break;
    case MINNOW_SWIM: {
        c->timer = (random_next() & 0x3F) + 40;
        c->vx = c->state & MINNOW_LEFT ? -0x40 : 0x40;
        u16 r = random_next();
        s16 v = (r & 0x1F) + 16;
        c->vy = r >= 0x2000 && r < 0x8000 ? v : -v;      /* down 3 times in 8 */
        break; }
    }
}

/* func_81DBD3 */
void minnow_update(Critter *c) {
    switch (c->state & 3) {
    case MINNOW_IDLE:
        minnow_drag(c);
        if (minnow_wiggle(c)) minnow_begin(c, random_next());
        break;
    case MINNOW_TURN: {
        minnow_drag(c);
        s16 t = c->timer - 23;                           /* side view for 7 frames, then the two head-on frames */
        u16 frame = t < 0 ? 0 : t & 4 ? 2 : 3;
        c->frame = frame << 8 | (c->state & MINNOW_LEFT ? 0 : 0x8000);
        if ((s16)--c->timer < 0) minnow_begin(c, MINNOW_IDLE);
        break; }
    case MINNOW_DART:
        if (!minnow_wiggle(c)) {
            if (c->timer < 8) minnow_drag(c);
        } else if ((s16)--c->aux >= 0) minnow_dash(c);
        else minnow_begin(c, MINNOW_IDLE);
        break;
    case MINNOW_SWIM:
        if (minnow_wiggle(c)) minnow_begin(c, MINNOW_IDLE);
        break;
    }
    minnow_move(c);
}

/* ------------------------------------------------------------------ butterflies
 * Harmless. They rest on marked cells of the map (the cell holds the butterfly's sprite slot while free)
 * and on the girl herself when she stands still. */
enum ButterflyState {
    FLY_RESTING, FLY_FLUTTER, FLY_GLIDE, FLY_TURN, FLY_LANDING,
    FLY_MODE = 0x0007,
    FLY_GIRL_PERCH = 0x0030,                             /* which of her 4 perches */
    FLY_ON_GIRL = 0x0040,                                /* resting on or landing on the girl, not the map */
    FLY_BEHIND = 0x0080,                                 /* second set of resting frames, see set_perch */
    FLY_HOME = 0x0700,                                   /* sprite slot = the cell id it looks for */
    FLY_LEFT = 0x8000,
};
enum { GLIDE_FRAME = 0x0900, FLAP_FRAME = 0x0600 };

static u16 girl_perch(const Critter *c) { return (c->state & FLY_GIRL_PERCH) >> 4; }
static u8 perch_bit(u16 perch) { return rom8(0x81E2C7 + perch * 4); }                     /* 1, 2, 4, 8 */
static void set_mode(Critter *c, u16 mode) { c->state = (c->state & ~FLY_MODE) | mode; }

/* func_81E299: top of the head, front, back of the head, and out along the rod */
static void girl_perch_position(u16 perch, u16 *x, u16 *y) {
    s16 dx = roms16(0x81E2B7 + perch * 4), dy = roms16(0x81E2B9 + perch * 4);
    *x = girl_x + (girl_flags & 1 ? dx : -dx);
    *y = girl_y + dy;
}

/* on the ground, not doing anything, and showing body picture 0 */
static bool girl_stands_still(void) { return (girl_flags & 0x9806) == 0x8002 && !(body_tiles & 0x7FFF); }

/* func_81E109: mark or clear the map cell the butterfly is in */
static void set_perch(const Critter *c, u8 id) { wram[FIELD_MAP + cell_at(c->x, c->y)] = id; }

/* second resting picture if the cell's BG tile has priority, i.e. is drawn in front of sprites */
static u16 perch_view(u16 cell) { return RAM16(TILE_WORDS + cell * 2) & BG_PRIORITY ? FLY_BEHIND : 0; }

static void rest(Critter *c) {
    c->timer = (random_next() & 0x3FF) + 240;            /* 4-21 seconds */
    c->aux = 0x8001;
}

/* loc_81D179: starts at rest on its own marker */
void butterfly_place(bool left, u16 cell, u16 sprite_slot) {
    Critter *c = place(CLASS_BUTTERFLY, left, cell, sprite_slot);
    if (!c) return;
    c->state |= (sprite_slot & 7) << 8;
    rest(c);
    c->state |= perch_view(cell);
    RAM16(FIELD_MAP + cell) = 0;
    girl_perches = 0;
}

/* loc_81DE49 */
static void butterfly_flutter(Critter *c) {
    set_mode(c, FLY_FLUTTER);
    u16 r = random_next();
    c->aux = (r >> 8 & 0x7F) - 0x49;                     /* wanted vertical speed / 16: mostly up */
    c->timer = (r & 0x3F) + 90;
}

/* loc_81DE1A */
static void butterfly_take_off(Critter *c) {
    c->vx = (random_next() & 0x3F) - 0x20;
    c->vy = -0x400;
    if (c->state & FLY_ON_GIRL) girl_perches &= ~perch_bit(girl_perch(c));
    else set_perch(c, c->state >> 8 & 7);                /* free for the next one */
    butterfly_flutter(c);
}

/* loc_81DD8B. aux bit 15: opening and closing the wings; both that and the pauses in between are counted in the rest */
static void butterfly_rest(Critter *c) {
    u16 base = c->state & FLY_BEHIND ? 0x300 : 0, step = 0;
    if ((s16)--c->aux < 0) step = (((c->frame - base) & 0x7FFF) + 0x40) % 0x300;
    c->frame = (base + step) | (~c->state & FLY_LEFT);
    if (!(c->aux & 0x7FFF)) c->aux = c->aux ? (random_next() & 0xFF) + 30 : 0x805A;
    if (c->state & FLY_ON_GIRL) {
        if (!girl_stands_still()) { butterfly_take_off(c); return; }
        girl_perch_position(girl_perch(c), &c->x, &c->y);
    }
    if (--c->timer == 0) butterfly_take_off(c);
}

/* func_81E276 */
static bool girl_offers_perch(u16 *perch, u16 *x, u16 *y) {
    if (!girl_stands_still()) return false;
    *perch = (random_next() & 0x0C) >> 2;
    if (girl_perches & perch_bit(*perch)) return false;
    girl_perch_position(*perch, x, y);
    return true;
}

/* func_81E16C: every 4th frame at full speed, look 38 pixels ahead for a place to land: first the girl (within 4 pixels
 * across and 32 up or down), then a free perch cell of its own kind within 2 cells up or down. If the vertical
 * acceleration needed to be there in 40 frames is reasonable, start landing. */
static void butterfly_look_for_perch(Critter *c) {
    if (c->timer & 3 || magnitude(c->vx) < 0x5E) return;
    u16 ahead = c->x + (c->vx < 0 ? -0x980 : 0x980);
    if (ahead & 0x8000) return;
    u16 perch, x, y, target = 0;
    s16 drop;
    if (girl_offers_perch(&perch, &x, &y) && (u16)(x - ahead + 0x100) <= 0x200 && (u16)(c->y - y + 0x800) <= 0x1000) {
        target = FLY_ON_GIRL | perch << 4;
        drop = y - c->y;
    } else {
        if ((s16)(c->y - MAP_TOP) < 0) return;
        u16 cell = cell_at(ahead, c->y);
        int row = -2;
        while (wram[FIELD_MAP + cell + row * 64] != (c->state >> 8 & 7)) if (++row > 2) return;
        drop = cell / 64 * TILE + row * TILE + MAP_TOP + TILE / 2 - c->y;
    }
    s16 accel = (s16)(drop - 2 * c->vy + 16) >> 5;
    if (accel < -0x30 || accel > 0x30) return;
    c->aux = accel;
    c->state = (c->state & (0x7F88)) | FLY_LANDING | (c->vx & FLY_LEFT) | target;
    c->timer = 40;
}

/* loc_81DF60: vy is in 1/16 of the usual unit */
static void butterfly_move(Critter *c) {
    enum { CEILING = 0x3800 };
    move_x(c);
    c->y += c->vy >> 4;
    u16 floor = water_level_px * PIXEL + CEILING;        /* 32 pixels above the water */
    if (c->y < CEILING) {
        c->y = CEILING;
        c->vy = 0x800;
    } else if (c->y >= floor) {
        c->aux = -0x20;                                  /* climb */
        if ((c->state & FLY_MODE) != FLY_FLUTTER) {
            set_mode(c, FLY_FLUTTER);
            c->timer = (random_next() & 0x3F) + 90;
        }
    }
}

static void flap(Critter *c) {
    c->frame = (FLAP_FRAME + ((c->frame - FLAP_FRAME + 0x60) & 0x1FF)) | (~c->state & FLY_LEFT);
}
static void accelerate_x(Critter *c, s16 wanted) { c->vx = towards(c->vx, wanted, 2); }
static void sink(Critter *c) { s16 v = c->vy + 0x10; c->vy = v < 0x200 ? v : 0x200; }     /* func_81E159 */

/* loc_81DFDF: brake while flying the computed arc; settle when the perch is reached */
static void butterfly_land(Critter *c) {
    c->vx = c->vx < 0 ? c->vx + 1 : c->vx - 1;           /* sic: 0 becomes -1, then 0 again */
    c->vy += c->aux;
    if (c->state & FLY_ON_GIRL) {
        u16 x, y;
        girl_perch_position(girl_perch(c), &x, &y);
        if ((u16)(c->x - x + 0x100) <= 0x200 && (u16)(c->y - y + 0x100) <= 0x200) {
            u8 bit = perch_bit(girl_perch(c));
            bool taken = girl_perches & bit;
            girl_perches |= bit;
            if (taken) { butterfly_flutter(c); return; }
            c->state = (c->state & ~(FLY_MODE | FLY_BEHIND)) | FLY_BEHIND;
            c->x = x; c->y = y;
            rest(c);
            return;
        }
    } else if ((s16)(c->y - MAP_TOP) >= 0 && !(c->x & 0x8000)) {
        u16 cell = cell_at(c->x, c->y);
        if (wram[FIELD_MAP + cell] < 8 && wram[FIELD_MAP + cell] == (c->state >> 8 & 7)) {
            if (random_next() < 0x4000) { butterfly_flutter(c); return; }      /* changed its mind */
            c->state = (c->state & 0xFF18) | perch_view(cell);
            c->x = (c->x & ~(TILE - 1)) + TILE / 2;
            c->y = (c->y & ~(TILE - 1)) + TILE / 2;
            set_perch(c, 0);
            rest(c);
            return;
        }
    }
    if ((s16)c->aux < 0) flap(c);
    else c->frame = (c->state & FLY_LEFT) | GLIDE_FRAME;
    if (--c->timer == 0) { butterfly_flutter(c); return; }
    butterfly_move(c);
}

/* func_81DD6D */
void butterfly_update(Critter *c) {
    s16 forward = c->state & FLY_LEFT ? -0x60 : 0x60;
    switch (c->state & FLY_MODE) {
    default:
        butterfly_rest(c);
        break;
    case FLY_FLUTTER:                                    /* loc_81DEF7 */
        flap(c);
        c->vy = towards(c->vy, c->aux << 4, 0x20);
        accelerate_x(c, forward);
        butterfly_look_for_perch(c);
        if (--c->timer == 0) {
            if (random_next() < 0xC000) {
                set_mode(c, FLY_GLIDE);
                c->timer = 60;
            } else {
                set_mode(c, FLY_TURN);
                c->timer = c->state & FLY_LEFT;          /* the side it turns away from */
            }
        }
        butterfly_move(c);
        break;
    case FLY_GLIDE:                                      /* loc_81DECA */
        c->frame = (c->state & FLY_LEFT) | GLIDE_FRAME;
        accelerate_x(c, forward);
        sink(c);
        butterfly_look_for_perch(c);
        if (--c->timer == 0) butterfly_flutter(c);
        else butterfly_move(c);
        break;
    case FLY_TURN: {                                     /* loc_81DE6F */
        u16 left = c->vx & FLY_LEFT;
        s16 wanted = c->timer & FLY_LEFT ? 0x30 : -0x30;
        c->frame = ((u16)(c->vx + 0x30) <= 0x60 ? 0x8800 : GLIDE_FRAME) ^ left;            /* seen from the front */
        c->state = (c->state & ~FLY_LEFT) | left;
        accelerate_x(c, wanted);
        sink(c);
        if ((u16)(c->vx - wanted + 1) < 3) {
            set_mode(c, FLY_GLIDE);
            c->timer = 30;
        }
        butterfly_move(c);
        break; }
    case FLY_LANDING:
        butterfly_land(c);
        break;
    }
    finish(c);
}

/* ------------------------------------------------------------------ things that are shot */

/* func_81E2D5: gravity 1/4 pixel per frame per frame, at most 4 pixels per frame */
static bool fall(Critter *c) {
    bool terminal = c->vy + 0x10 >= 0x100;
    c->vy = terminal ? 0x100 : c->vy + 0x10;
    return terminal;
}

/* loc_81DA8D: roe and the like. Breaks on a wall or after falling at full speed for 10 frames, else bounces.
 * state counts the frames at full speed. */
static void egg_move(Critter *c, s16 lost, s16 least) {
    if (fall(c)) c->state++;
    u16 x = c->x, y = c->y;
    u16 hit = point_move(&x, &y, c->vx, c->vy);
    if (hit & (MOVE_WALL_LEFT | MOVE_WALL_RIGHT)) { c->flags = 0; return; }
    if (hit & MOVE_GROUND) {
        if (c->state >= 10) { c->flags = 0; return; }
        c->state = 0;
        s16 up = -c->vy + lost;
        c->vy = up < least ? up : least;                 /* always bounces at least this high */
    }
    c->x = x; c->y = y;
    finish(c);
}

/* loc_81DA6D */
void egg_update(Critter *c) {
    c->frame = 0x800;
    egg_move(c, 0x10, -0x60);
}

/* loc_81DA83: the same, tumbling (frames 8-10), and lower bounces */
void egg_spinning_update(Critter *c) {
    u16 f = (c->frame - 0x800 + 0x60) & 0x3FF;           /* func_81DA52 */
    c->frame = 0x800 + (f < 0x300 ? f : f - 0x300);
    egg_move(c, 0x30, -0x30);
}

/* loc_81E2EB: a stone falls through everything until it leaves the map or hits the girl */
void stone_update(Critter *c) {
    c->frame = c->frame + 0x10 < 0x100 ? c->frame + 0x10 : 0x100;
    fall(c);
    c->y += c->vy;
    c->x += c->vx;
    finish(c);
}

/* Sparks: what a fireball or an electric ball turns into where it touches the terrain. They follow the outline of
 * the terrain, one pixel per frame, inside its outermost pixels. When one meets the pixel where the fishing
 * line touches the terrain it waits, then runs along the line to the girl. */
enum SparkState {
    SPARK_DIRECTION = 0x0003,                            /* 0 right, 1 down, 2 left, 3 up */
    SPARK_CLOCKWISE = 0x0004,                            /* turns right at an inner corner, else left */
    SPARK_WAS_REELED = 0x0100,                           /* the line is coming back, seen for a frame */
    SPARK_ON_LINE = 0x4000,
    SPARK = 0x8000,                                      /* clear while still flying */
};

/* func_81E60D: the position one pixel further, and whether it is still terrain */
static bool spark_probe(Critter *c, u16 direction, u16 *x, u16 *y) {
    direction &= SPARK_DIRECTION;
    c->vx = roms16(0x81E693 + direction * 4);
    u16 nx = c->x + c->vx;
    if (nx & 0x8000) return false;                       /* off the map; the caller keeps the old position */
    c->vy = roms16(0x81E695 + direction * 4);
    *x = nx; *y = c->y + c->vy;
    return terrain_probe_sub(*x, *y).solid;
}

/* loc_81E3D5 */
static void spark_crawl(Critter *c) {
    int turn = c->state & SPARK_CLOCKWISE ? 1 : -1;
    u16 x = 0, y = 0, direction = c->state;
    if (--c->aux == 0) { c->flags = 0; return; }
    if (spark_probe(c, direction + turn, &x, &y)) direction += turn;           /* inner corner */
    else if (!spark_probe(c, direction, &x, &y)) {
        int tries = 4;                                                          /* outer corner */
        do direction -= turn; while (!spark_probe(c, direction, &x, &y) && --tries);
        if (!tries) { c->flags = 0; return; }                                   /* the terrain is gone */
    }
    c->state = (c->state & ~SPARK_DIRECTION) | (direction & SPARK_DIRECTION);
    c->x = x;
    u16 px = x / PIXEL;
    if (px == 0 || px >= 511) { c->flags = 0; return; }
    c->y = y;
    u16 py = (u16)(y - MAP_TOP) / PIXEL;
    if (py >= 512) { c->flags = 0; return; }

    if (line.flags & LINE_OUT)
        for (int i = 0; i <= line.chain / 16; i++) {
            const LineNode *n = &line.node[i];
            bool touches = n->flags & NODE_VALID || (i == 0 && line.flags >= (LINE_OUT | LINE_HOOKED));
            if (!touches || n->anchor_x != px || n->anchor_y != py) continue;
            c->timer = 0;
            while (i > 0) c->timer += line.node[--i].length;                     /* distance from the hook */
            c->state = (c->state & ~SPARK_WAS_REELED) | SPARK_ON_LINE;
            c->aux = 80;                                                        /* frames until it starts */
            break;
        }
    finish(c);
}

/* the end of the rod for the girl's current arm pose, pixels (the same sums as at $80B6AD) */
static void rod_tip(s16 *x, s16 *y) {
    u16 pose = line.rod_angle;
    s16 dx = roms16(0x80B429 + pose);
    *x = line.rod_x + (girl_flags & 1 ? dx : 16 - dx);
    *y = line.rod_y + roms16(0x80B44B + pose);
}

/* from + (to - from) * distance / length, as the multiplier and divider compute it: the product is cut to 16 bits, so
 * on a piece longer than about 180 pixels the spark jumps. The two axes even disagree about the sign then. */
static s16 along(s16 from, s16 to, u8 distance, u8 length, bool vertical) {
    s16 d = to - from, product = d * distance;
    u16 q = length ? magnitude(product) / length : 0xFFFF;
    return from + ((vertical ? d : product) < 0 ? -q : q);
}

/* loc_81E4C8: timer = distance from the hook, pixels */
static void spark_ride_line(Critter *c) {
    if (!(line.flags & LINE_OUT)) { c->flags = 0; return; }
    if (line.flags < (LINE_OUT | LINE_FLYING)) {                                /* reeled in: the hook end gets shorter */
        if (!(c->state & SPARK_WAS_REELED)) c->state |= SPARK_WAS_REELED;
        else {
            if ((s16)(c->timer - 8) < 0) { c->flags = 0; return; }
            c->timer -= 8;
        }
    }
    if (c->aux) c->aux--;
    else c->timer++;
    if ((s16)(c->timer - 12 - line.length) >= 0) {
        player_knock_down(!(girl_flags & 1), 0x60);
        c->flags = 0;
        return;
    }
    s16 distance = c->timer;
    int i = 0, last = line.chain / 16;
    while ((s16)(distance - line.node[i].length) >= 0) {
        distance -= line.node[i].length;
        if (++i > last) { c->flags = 0; return; }
    }
    const LineNode *from = &line.node[i];
    s16 x = from[1].x, y = from[1].y;
    if (i == last) rod_tip(&x, &y);
    c->x = along(from->x, x, distance, from->length, false) * PIXEL;
    c->y = along(from->y, y, distance, from->length, true) * PIXEL + MAP_TOP;
    finish(c);
}

/* loc_81E3BB (frames 4-6) and loc_81E6A3 (frames 11-13) join here: loc_81E3CB */
static void spark_update(Critter *c) {
    if (c->state & SPARK_ON_LINE) spark_ride_line(c);
    else spark_crawl(c);
}

/* Fly until something is hit; then step one pixel into it and choose the direction to crawl.
 * Returns the table index of the surface hit (contact bits >> 12), 0 = still flying. */
static u16 fly_into_terrain(Critter *c) {
    fall(c);
    u16 surface = point_move(&c->x, &c->y, c->vx, c->vy) >> 12;
    if (surface) {
        c->x += roms16(0x81E63B + surface * 4);
        c->y = (c->y + roms16(0x81E63D + surface * 4)) & ~(PIXEL - 1);         /* sic: x keeps its fraction */
    }
    return surface;
}

/* loc_81E311: flies, burns for 15 frames where it hits, then splits into two sparks going opposite ways */
void fireball_update(Critter *c) {
    enum { BURNING = 0x0100, SPARK_LIFE = 360 };
    if (c->state & SPARK) {                                                     /* loc_81E3BB */
        c->frame = c->frame + 0x80 < 0x700 ? c->frame + 0x80 : 0x400;
        spark_update(c);
        return;
    }
    if (c->state == 0) {
        c->frame = 0;
        u16 surface = fly_into_terrain(c);
        if (surface) c->state = BURNING | rom8(0x81E67B + surface);
    } else if ((u16)(c->state + 0x100) < 0x1000) {
        c->state += 0x100;
        c->frame = c->state >> 2 & 0x300;
    } else {
        c->state = (c->state & 7) | SPARK;
        c->aux = SPARK_LIFE;
        c->frame = 0x300;
        Critter *twin = free_critter();
        if (twin) {
            *twin = *c;
            twin->state ^= SPARK_CLOCKWISE | 2;                                 /* the other way round */
        }
    }
    finish(c);
}

/* loc_81E6A3: the catfish's. Disappears after `aux` frames in the air; becomes a single spark at once */
void electric_ball_update(Critter *c) {
    c->frame = c->frame + 0x40 < 0xE00 ? c->frame + 0x40 : 0xB00;
    if (c->state & SPARK) { spark_update(c); return; }
    if (--c->aux == 0) { c->flags = 0; return; }
    u16 surface = fly_into_terrain(c);
    if (surface) {
        u16 direction = rom8(0x81E67B + surface);
        if (c->state & SPARK_CLOCKWISE) direction ^= SPARK_CLOCKWISE | 2;
        c->state = SPARK | 0x100 | direction;
        c->aux = 360;
    }
    finish(c);
}

/* ------------------------------------------------------------------ */

/* func_81DA2E */
void critters_update(void) {
    for (int i = 0; i < CRITTER_COUNT; i++) {
        Critter *c = &critters[i];
        if (!c->flags) continue;
        switch (rom16(0x810000 | c->class)) {
        case 0xDA83: egg_spinning_update(c); break;
        case 0xDA6D: egg_update(c); break;
        case 0xDBD3: minnow_update(c); break;
        case 0xDD6D: butterfly_update(c); break;
        case 0xE2EB: stone_update(c); break;
        case 0xE311: fireball_update(c); break;
        case 0xE6A3: electric_ball_update(c); break;
        }
    }
}
