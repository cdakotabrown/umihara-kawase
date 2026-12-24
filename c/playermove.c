/* How the girl moves: walking, jumping, ladders, ledges, being hurt. Overview: docs/playermove.md. */
#include "playermove.h"

/* $81CC76 (objects.h, whose field names clash with the `girl_body` macro here): NULL = no free object */
extern void *object_create(u16 slot, u16 appearing_slot);

#define stage_flags     RAM16(0x0202)
#define stage_frame     RAM16(0x0250)
#define line_flags      RAM16(0x0608)
#define landing_catch   RAM16(0x0614)       /* nonzero while a caught fish is being swung into the backpack */
#define rod_angle       RAM16(0x0616)       /* 0-30 even, relative to the way she faces; 32 = at rest */
#define cast_frames     RAM16(0x061C)
#define water_surface   RAM16(0x0BBC)       /* same units as girl_body.y */
#define water_surface_before RAM16(0x0BBE)
#define water_drift_x   RAM16(0x0BB8)       /* pixels per frame */
#define splash_wait     RAM16(0x0BC8)

enum { PAD_JUMP = 0x8000, PAD_UP = 0x0800, PAD_DOWN = 0x0400, PAD_LEFT = 0x0200, PAD_RIGHT = 0x0100,
       PAD_SIDES = PAD_LEFT | PAD_RIGHT, PAD_UPDOWN = PAD_UP | PAD_DOWN, PAD_ALL = 0x0F00 };
enum { LINE_BUSY = 0xA000, LINE_IN_USE = 0xE000, LINE_FORBIDDEN = 0x0080, STAGE_CLOCK_STOPPED = 0x0400 };
enum { SFX_MISS = 5, SFX_CRUSHED = 6, SFX_DIZZY = 8, SFX_SPLASH = 11, SFX_STOP_DIZZY = 0x1B };

enum {                                      /* 1/64 pixel per frame (per frame) */
    GRAVITY = 18, FALL_LIMIT = 6 * PIXEL, JUMP_SPEED = -4 * PIXEL,
    WALK_LIMIT = 96, WALK_ACCEL = 16, FRICTION = 8, ICE_ACCEL = 4, ICE_FRICTION = 1, ICE_SLIDE = 3,
    AIR_ACCEL = 4, AIR_LIMIT_MIN = 32, LADDER_SPEED = 64, SPEED_LIMIT = 6 * PIXEL,
    STICK_TO_GROUND = 80,                   /* downward speed that keeps her feet on falling slopes */
};
enum {                                      /* girl.pose; the ladder's and ledge's come from tables or progress */
    POSE_CROUCH = 0x0C, POSE_CROUCH_DEEP = 0x0E, POSE_CAST = 0x26, POSE_STAND = 0x2A, POSE_FALL = 0x2C,
    POSE_LEDGE = 0x34, POSE_THROWN_UP = 0x3E, POSE_THROWN_DOWN = 0x40, POSE_DYING = 0x92,
};
enum { AIR_FRAMES = 15, LEDGE_STEPS = 40, LEDGE_WAIT = 8 };

static s16 towards_zero(s16 v, s16 by) { return v < 0 ? (v + by < 0 ? v + by : 0) : (v - by > 0 ? v - by : 0); }
static s16 clamp(s32 v, s16 lo, s16 hi) { return v < lo ? lo : v > hi ? hi : v; }
static u16 map_pixel_y(u16 y) { return (y - Y_ORIGIN) >> 6; }
static u8 room_id(u16 tile) { return wram[FIELD_MAP + tile]; }

/* ================================================ entering, leaving ================================================ */

/* func_8090AF: the map loader has put her at girl.x, y (and chosen the way she faces) */
void player_init(void) {
    girl.flags = (girl.flags & GIRL_LEFT) | GIRL_ACTIVE;
    girl.sink = girl.vx = girl.vy = girl.last_vy = girl.px = girl.py = 0;
    girl.half_w = 6;
    girl.half_h = 10;
    girl.pose = girl.walk_phase = girl.crouch_or_fall = 0;
    girl.air_speed_limit = AIR_LIMIT_MIN;
    girl.dangle = girl.pull_x = girl.pull_y = 0;
    girl.knockdown = girl.ledge = girl.safe_time = 0;
    girl.exit_timer = girl.exit_door = 0;
    girl.death = 0;
    girl.death_clock = girl.turn_grace = 0;

    /* drop her up to 6 pixels onto the floor */
    girl_body = (Body){ girl.flags, 0, girl.x, girl.y, 0, 6 * PIXEL };
    if (body_place(&girl_body) & MOVE_GROUND) girl_body.flags |= GIRL_GROUNDED;
    girl.flags = girl_body.flags;
    girl.vx = slot_speed_x(girl_body.flags >> 8 & 7);
    girl.x = girl_body.x;
    girl.y = girl_body.y;
    girl.sink = girl_body.foot_gap;
}

/* func_809E43 */
void player_store_pixels(void) {
    girl.px = girl.x >> 6;
    girl.py = (girl.y >> 6) - (Y_ORIGIN >> 6);
}

/* ================================================ being hurt ================================================ */

/* func_8091AB: false if she is already dying or walking out */
static bool begin_death(void) {
    if (girl.exit_timer | girl.exit_door | girl.death) return false;
    line_flags |= LINE_FORBIDDEN;
    stage_flags |= STAGE_CLOCK_STOPPED;
    girl.knockdown = 0;
    girl.death = 60;
    return true;
}

/* func_80914E: deadly ground, and the end of the countdown */
void player_touch_deadly(void) {
    if (!begin_death()) return;
    sound_effect(SFX_MISS);
    girl.death = 60;
    girl.pose = POSE_DYING;
    girl.death_clock = 0x80;
}

/* $809170: below the map */
static void fall_out(void) {
    if (begin_death()) girl.death = 3;
    player_update();
}

/* $80917E: terrain left her no room */
static void crushed(void) {
    if (begin_death()) {
        sound_effect(SFX_CRUSHED);
        girl.death = 1 << 8 | 60;
        girl.flags = girl_body.flags;
        girl.x = girl_body.x;
        girl.y = girl_body.y;
        girl.death_clock = 0x20;
    }
    player_update();
}

static bool untouchable(void) { return girl.safe_time | girl.exit_timer | girl.exit_door | girl.death; }

/* $80922F / $80926B */
static void drop_line(void) { line_flags |= LINE_FORBIDDEN; }

/* func_8091D4: hit by an enemy or a shot. She flies off at `speed` and slides, then sits dizzy (player_update).
 * Bit 15 of speed: a hard hit, which also turns her that way and leaves her sliding. */
void player_knock_down(u16 direction, u16 speed) {
    if (untouchable()) { girl.safe_time = 2; return; }
    girl.safe_time = 60;
    s16 vx = speed & 0x7FFF;
    girl.vx = direction & 1 ? -vx : vx;
    girl.vy = JUMP_SPEED;
    u16 frames = 120;
    if (speed & 0x8000) {
        girl.flags = (girl.flags & ~GIRL_LEFT) | (direction & 1);
        frames |= 0x100;
    }
    if (!(girl.knockdown & 0xFF)) {
        girl.knockdown = frames;
        sound_effect(SFX_DIZZY);
    }
    drop_line();
}

/* $809241: knocked down for `frames` without being thrown; turns her round */
void player_stun(u16 frames) {
    if (untouchable()) { girl.safe_time = 2; return; }
    girl.safe_time = 30;
    girl.knockdown = frames | 0x100;
    sound_effect(SFX_DIZZY);
    girl.flags ^= GIRL_LEFT;
    drop_line();
}

static bool sliding(void) { return girl.knockdown & 0xFF && girl.knockdown & 0xFF00; }

/* $809752: count the knockdown; the pad is dead meanwhile */
static void knockdown_step(void) {
    if (!girl.knockdown) return;
    if (girl.knockdown & 0xFF00) girl.safe_time = 60;
    held = pressed = 0;
    girl.knockdown = (girl.knockdown & 0xFF00) | ((girl.knockdown - 1) & 0xFF);
    if (girl.knockdown & 0xFF) return;
    if (girl.knockdown & 0xFF00) { girl.knockdown = 96; return; }      /* stops sliding, sits dizzy */
    girl.knockdown = 0;
    sound_effect(SFX_STOP_DIZZY);
    girl.crouch_or_fall = 8;                /* gets up from a crouch */
}

/* $809DBD: pictures while knocked down */
static void knockdown_pose(void) {
    if (!girl.knockdown) return;
    if (girl.knockdown & 0xFF00) girl.pose = rom8(0x809DEB + (girl.knockdown >> 3 & 0xFF) % 6);
    else girl.pose = girl_body.vy < 0 ? POSE_THROWN_UP : POSE_THROWN_DOWN;
}

/* ================================================ end of a frame ================================================ */

/* func_81D3A8, another area's leaf: a splash when her centre and the water surface have changed places. Fields
 * without water have no splash object ($048E). */
static void check_splash(void) {
    bool was_above = water_surface_before >= girl.y;
    if (was_above ? water_surface >= girl_body.y : water_surface < girl_body.y) return;
    if (splash_wait || RAM16(0x048E) != 2) return;
    if (!object_create(7, 0)) return;
    sound_effect(SFX_SPLASH);
    splash_wait = 10;
}

/* $809E00 */
static void finish(void) {
    if (girl_body.y >= 0xF800) { fall_out(); return; }
    u16 slot = girl.flags >> 8 & 7;         /* the ground she stood on before this frame */
    if (girl.flags & GIRL_GROUNDED && slot && slot_flags(slot) & SLOT_DEADLY) player_touch_deadly();
    check_splash();
    *RAM_AT(Body, 0x0400) = girl_body;
    player_store_pixels();
}

/* ================================================ ladders and doors ================================================ */

static bool ladder_tile(u16 x, u16 y) {
    return y < 0x8000 && room_id((y & 0x7E00) >> 3 | ((x - 0x100) >> 9 & 63)) == MARK_LADDER;
}

/* $8093A2: standing room above the ladder? Gives the distance from her y to where she would stand, or -1. */
static s16 ladder_top_distance(void) {
    u16 y = girl_body.y - 0x3C80;
    if (y >= 0x8000) return -1;
    u16 tile = (y & 0x7E00) >> 3 | (girl_body.x & 0x7E00) >> 9;
    for (int i = 0; i < 2; i++, tile -= 64) {
        bool solid = (room_id(tile - 1) | room_id(tile)) & 0xF8;
        bool clear_above = !((wram[FIELD_MAP - 65 + tile] | wram[FIELD_MAP - 64 + tile]) & 0xF8);
        if (!solid || !clear_above) continue;
        s16 distance = ((tile & 0x0FC0) << 3) + 0x4000 - girl_body.y;
        return (u16)distance < 0x400 ? distance : -1;
    }
    return -1;
}

/* $80936E: hands and feet follow her height; near the top she climbs over the edge */
static void ladder_pose(void) {
    u16 height = girl_body.y ^ (girl_body.flags & GIRL_LADDER_ODD) << 4;
    girl.pose = rom16(0x809487 + ((height & 0x3C0) >> 6) * 2);
    s16 distance = ladder_top_distance();
    if (distance >= 0) {
        girl.pose = rom16(0x8094A7 + (distance >> 6) * 2);
        girl_body.flags |= GIRL_LADDER_TOP;
    } else
        girl_body.flags &= ~GIRL_LADDER_TOP;
    finish();
}

/* $8093FA: step or fall off, unless there is no room here */
static void ladder_leave(void) {
    if (body_blocked(&girl_body)) { ladder_pose(); return; }
    Body here = girl_body;
    girl_body.vy = PIXEL;                        /* is there ground just below? */
    u16 hit = body_move(&girl_body);
    girl_body.x = here.x; girl_body.y = here.y; girl_body.vy = here.vy;
    girl_body.foot_gap = 0;
    if (hit & MOVE_CRUSHED) { ladder_pose(); return; }
    bool step_off = true;
    if (hit & MOVE_GROUND)
        girl_body.flags = (girl_body.flags & ~GIRL_ON_LADDER) | GIRL_GROUNDED;
    else {
        if (held & PAD_UP) { girl_body.y = girl.y; ladder_pose(); return; }   /* top of a ladder in mid-air */
        girl_body.flags &= ~(GIRL_ON_LADDER | GIRL_GROUNDED);
        step_off = !girl.knockdown;
    }
    if (step_off) {
        girl.turn_grace = 0;
        girl_body.vx = girl_body.vy = 0;
        if (held & PAD_LEFT)       { girl_body.flags |= GIRL_LEFT;  girl_body.vx = -64; }
        else if (held & PAD_RIGHT) { girl_body.flags &= ~GIRL_LEFT; girl_body.vx = 64; }
    }
    girl.crouch_or_fall = 6;
    girl.dangle = 0;
    finish();
}

/* $8092C2: a frame on the ladder */
static void ladder_step(void) {
    if (girl.knockdown) { ladder_leave(); return; }
    girl_body.vx = 0;
    u16 pad = held;
    if ((pad & PAD_ALL) == PAD_LEFT || (pad & PAD_ALL) == PAD_RIGHT) {
        if (!(girl_body.flags & GIRL_LADDER_TOP)) { ladder_leave(); return; }
        pad = PAD_UP;                       /* at the top, sideways finishes the climb */
    }
    if (pad & PAD_UPDOWN) {
        bool down = pad & PAD_DOWN;
        u16 y = girl_body.y + (down ? LADDER_SPEED : -LADDER_SPEED);
        if (line_flags & 0x8000) {          /* with the line out, terrain at her centre stops her */
            u16 px = girl_body.x >> 7 << 1 & 0x1FE;
            if (girl_body.flags & GIRL_LEFT) px--;
            if (terrain_solid_at(px, (s16)((y >> 6) - 0x100))) y = girl_body.y;
        }
        girl_body.y = y;
        if (!ladder_tile(girl_body.x, y + (down ? 0xC180 : 0xBFC0))) { ladder_leave(); return; }
    }
    ladder_pose();
}

/* $809276: reached the middle of a ladder or door */
static void take_ladder_or_door(u16 tile, u16 middle, bool door) {
    girl_body.x = middle;
    girl_body.vx = girl_body.vy = 0;
    if (door) { exit_begin(tile); return; }
    girl_body.flags = (girl_body.flags & (GIRL_ACTIVE | 0x7000 | GIRL_LADDER_ODD | 0x0008 | GIRL_LEFT)) | GIRL_ON_LADDER;
    girl_body.y &= ~63;
    s16 top = tile;
    do top -= 64; while (top >= 0 && (room_id(top) & 0xF8 || room_id(top) == MARK_LADDER));
    girl_body.flags = (girl_body.flags & ~GIRL_LADDER_ODD) | (top & 64) >> 1;
    ladder_step();
}

/* $8097C6: Up or Down in front of a ladder, or Up at a door. She first walks to its middle by herself.
 * Returns true if that took over the frame; *walking_there is set while she is on her way. */
static bool try_ladder_or_door(bool *walking_there) {
    if (!(held & PAD_UPDOWN) || (line_flags & LINE_IN_USE) >= LINE_BUSY || landing_catch) return false;
    u16 y = girl_body.y + ((held & PAD_UPDOWN) == PAD_DOWN ? 0xC200 : 0xC000);
    if (y & 0x8000 || girl_body.x & 0x8000) return false;
    u16 tile = (y & 0x7E00) >> 3 | girl_body.x >> 9;
    u8 id = room_id(tile);
    if (id != MARK_LADDER && id != MARK_DOOR) id = room_id(--tile);    /* both are two tiles wide */
    if (id != MARK_LADDER && id != MARK_DOOR) return false;
    if (id == MARK_DOOR && !(held & PAD_UP && girl_body.flags & GIRL_GROUNDED)) return false;

    *walking_there = true;
    u16 middle = ((tile & 63) << 9) + TILE, flags = girl_body.flags;
    s16 side_before = girl_body.x - girl_body.vx - middle;
    if (flags & GIRL_GROUNDED) {
        bool right_of_it = (s16)(girl_body.x - middle) >= 0;
        flags = right_of_it ? flags | GIRL_LEFT : flags & ~GIRL_LEFT;
        girl_body.vx = right_of_it ? -64 : 64;
    }
    u16 distance = girl_body.x + girl_body.vx - middle + 64;
    if (distance <= 0xC0 || (s16)(distance ^ side_before) < 0) {
        take_ladder_or_door(tile, middle, id == MARK_DOOR);
        return true;
    }
    girl_body.flags = flags;
    return false;
}

/* ================================================ ledges ================================================ */

/* $80967E: let go, or stand up on top */
static void ledge_leave(void) {
    girl_body.flags &= 0xE8F9;
    girl.turn_grace = 0;
    if ((s16)girl.ledge >= LEDGE_STEPS) girl_body.flags |= GIRL_GROUNDED;
    girl.ledge = LEDGE_WAIT;
    girl.crouch_or_fall = 8;
    finish();
}
static void ledge_drop(void) { girl_body.vx = girl_body.vy = 0; ledge_leave(); }

/* func_8096FA. MOVED means the terrain did not let her go exactly where the climb wanted. */
enum { CLIMB_OK, CLIMB_MOVED, CLIMB_CRUSHED };
static int ledge_move(u16 *old_x, u16 *old_y) {
    *old_x = girl_body.x;
    *old_y = girl_body.y;
    if (body_move(&girl_body) & MOVE_CRUSHED) return CLIMB_CRUSHED;
    bool exact = (u16)(*old_x + girl_body.vx) == girl_body.x && (u16)(*old_y + girl_body.vy) == girl_body.y;
    return exact ? CLIMB_OK : CLIMB_MOVED;
}

/* $809666: blocked: settle where she was, then drop */
static void ledge_blocked(u16 old_x, u16 old_y) {
    girl_body.x = old_x;
    girl_body.y = old_y;
    girl_body.vx = girl_body.vy = 0;
    if (body_move(&girl_body) & MOVE_CRUSHED) crushed();
    else ledge_drop();
}

/* $809521: hanging from a ledge. Up or the direction of the wall climbs, Down or away lowers; girl.ledge counts it,
 * and every 8 steps the picture changes and she moves by a table. The ledge may be part of a moving platform. */
static void ledge_step(void) {
    if (girl.knockdown) { ledge_leave(); return; }
    girl_body.flags &= ~GIRL_GROUNDED;
    bool left = girl_body.flags & GIRL_LEFT;

    /* find the corner she holds again, following the platform */
    u32 grip = 0x8096D2 + (girl.ledge & ~7) + (left ? 0 : 4);
    u16 x = (girl_body.x >> 6) + rom16(grip), first_y = map_pixel_y(girl_body.y) + rom16(grip + 2), y = first_y;
    int tries = 3;
    for (; tries; tries--) {
        TerrainPoint p = terrain_probe(x, y);
        if (!p.solid) break;
        y += slot_drift_y(p.id & 7);
    }
    if (!tries) { ledge_drop(); return; }
    TerrainPoint corner = { 0 };
    for (tries = 3; tries; tries--, y++) {
        corner = terrain_probe(x, y + 1);
        if (corner.solid) break;
    }
    if (!tries) { ledge_drop(); return; }
    girl_body.flags = (girl_body.flags & ~GIRL_SLOT) | (corner.id & 7) << 8;

    u16 old_x, old_y;
    if (y != first_y) {                     /* it moved: go along */
        girl_body.vx = 0;
        girl_body.vy = (y - first_y) << 6;
        int r = ledge_move(&old_x, &old_y);
        if (r == CLIMB_CRUSHED) { crushed(); return; }
        if (r == CLIMB_MOVED) { ledge_blocked(old_x, old_y); return; }
    }

    girl_body.vx = girl_body.vy = 0;
    s16 climb = 0;
    if (held & PAD_UP) climb = 1;
    if (held & PAD_DOWN) climb = -1;
    if (held & PAD_LEFT) climb = left ? 1 : -1;      /* she faces the wall */
    if (held & PAD_RIGHT) climb = left ? -1 : 1;
    if (girl.ledge & 2) climb *= 2;         /* 3 steps out of 8 at double pace */
    u16 before = girl.ledge;
    girl.ledge += climb;
    if ((girl.ledge ^ before) & ~7) {
        if (girl.ledge >= LEDGE_STEPS) { ledge_drop(); return; }       /* all the way up, or (negative) down */
        u32 step = 0x8096AA + (girl.ledge & ~7) + (climb < 0 ? 4 : 0);
        girl_body.vx = left ? -roms16(step) : roms16(step);
        girl_body.vy = roms16(step + 2);
    }
    int r = ledge_move(&old_x, &old_y);
    if (r == CLIMB_CRUSHED) { crushed(); return; }
    if (r == CLIMB_MOVED) { ledge_blocked(old_x, old_y); return; }
    girl_body.vx = girl_body.vy = 0;
    girl.pose = POSE_LEDGE + (girl.ledge >> 3) * 2;
    finish();
}

/* $809CC4: airborne against a wall while pushing towards it: is there a corner to hold? */
static void try_ledge(u16 hit) {
    if (girl_body.vy < 0 || landing_catch || girl.ledge || hit & MOVE_GROUND || held & PAD_DOWN) return;
    u16 towards = hit >> 4 & held & PAD_SIDES;      /* the wall bits line up with the pad's */
    if (!towards) return;
    bool right = towards & PAD_RIGHT;

    /* the tile at her hands must be solid and the one above free */
    u16 x = girl_body.x + (right ? 0x181 : -0x1C1), y = girl_body.y - TILE;
    if (terrain_probe_sub(x, y).solid) return;
    TerrainPoint edge = terrain_probe_sub(x, girl_body.y);
    if (!edge.solid) return;
    u16 corner_y = girl_body.y;
    u32 mask = 0x8199C8 + (edge.id & 0xF8);
    if (right ? rom8(mask) & 0x80 : rom8(mask) & 0x01) {     /* solid up to its top edge: look one higher */
        edge = terrain_probe_sub(x, y);
        corner_y = y;
    }
    u16 shape = (edge.id & 0xF8) >> 2 | (right ? 0 : 0x40);  /* her height for each shape, per side */
    u16 old_y = girl_body.y;
    girl_body.y = (corner_y & 0xFE00) + rom16(0x809E60 + shape);
    if (body_blocked(&girl_body)) { girl_body.y = old_y; return; }
    Body above = girl_body;                      /* and is there room to stand on top? */
    above.x += right ? PIXEL : -PIXEL;
    above.y -= 0x500;
    if (body_blocked(&above)) { girl_body.y = old_y; return; }
    girl_body.flags = (girl_body.flags | GIRL_ON_LEDGE | GIRL_LEFT) ^ (right ? 1 : 0);
    girl.ledge = 0;
}

/* ================================================ walking and jumping ================================================ */

/* the slope under her as a direction: -1 falls to the left, 1 to the right, 0 level (or both) */
static int downhill(void) {
    u16 slope = girl_body.flags & (GIRL_FALLS_RIGHT | GIRL_FALLS_LEFT);
    return slope == GIRL_FALLS_LEFT ? -1 : slope == GIRL_FALLS_RIGHT ? 1 : 0;
}
/* ground that is slippery only under water (SLOT_WET_ONLY) counts when her feet are below the surface */
static bool slippery(u8 ground) {
    return ground & SLOT_SLIPPERY && (!(ground & SLOT_WET_ONLY) || (u16)(girl.y + 0x380) >= water_surface);
}

/* func_809EE0: taking off from or landing on a slippery slope gives a push downhill */
static void slope_push(void) {
    u8 ground = slot_flags(girl_body.flags >> 8 & 7);
    if (!slippery(ground) || ground & SLOT_LEVEL) return;
    if ((u16)(girl_body.vx + 128) > 256 || !downhill()) return;
    girl_body.vx = clamp(girl_body.vx + downhill() * PIXEL, -128, 128);
}

/* $80984D */
static void steer_in_air(void) {
    girl.turn_grace = 0;
    if (girl.crouch_or_fall == AIR_FRAMES) girl.air_speed_limit = WALK_LIMIT;
    s16 vx = girl_body.vx, limit = girl.air_speed_limit;
    if ((stage_frame & 3) == 0) vx = towards_zero(vx, 1);
    if (held & PAD_LEFT) {                  /* swinging on the line can be faster: then steering does nothing */
        if (vx >= -limit) vx = vx - AIR_ACCEL < -limit ? -limit : vx - AIR_ACCEL;
    } else if (held & PAD_RIGHT) {
        if (vx <= limit) vx = vx + AIR_ACCEL > limit ? limit : vx + AIR_ACCEL;
    }
    girl_body.vx = vx;
    if (girl.crouch_or_fall < AIR_FRAMES) girl.crouch_or_fall++;
    girl.pose = POSE_FALL + (girl.crouch_or_fall >> 1 & ~1);
}

/* turning round flips the rod, which then comes over a sixteenth of a turn further */
static void face(bool left) {
    if (landing_catch || !(girl_body.flags & GIRL_LEFT) == !left) return;
    girl_body.flags ^= GIRL_LEFT;
    if (rod_angle < 32) rod_angle = ((rod_angle ^ 0xFE) + 0x12) & 0x1E;
}

/* $8098E9: on the ground. Her speed relative to the ground is what friction and walking change. */
static void walk(bool walking_there) {
    if ((held & PAD_ALL) == PAD_DOWN) { if (girl.crouch_or_fall < 4) girl.crouch_or_fall++; }
    else if (girl.crouch_or_fall) girl.crouch_or_fall--;

    u16 slot = girl_body.flags >> 8 & 7;
    u8 ground = slot_flags(slot);
    s16 ground_speed = slot_speed_x(slot);
    u16 accel = WALK_ACCEL, friction = FRICTION;
    if (slippery(ground)) {
        bool level = ground & SLOT_LEVEL;
        if (ground & SLOT_WET_ONLY) {
            ground_speed += water_drift_x * PIXEL;
            level = ground_speed & SLOT_LEVEL;     /* original bug: tests the speed, still in A, not the flags */
        }
        if (!level && downhill()) {
            s16 slid = girl_body.vx + downhill() * ICE_SLIDE;
            if (slid >= -256 && slid <= 256) girl_body.vx = slid;
        }
        accel = ICE_ACCEL;
        friction = ICE_FRICTION;
    }
    if (girl.crouch_or_fall) friction *= 2;
    else if (landing_catch) friction += friction / 2;

    s16 speed = towards_zero(girl_body.vx - ground_speed, friction);
    u16 stride = speed < 0 ? -speed : speed;
    stride += stride / 2;

    if (held & PAD_UPDOWN) { if (girl.turn_grace) accel = 0; }
    else if (held & PAD_SIDES) { if (girl.turn_grace) girl.turn_grace--; }
    else girl.turn_grace = 8;

    if (!walking_there && accel) {
        if (held & PAD_LEFT) {
            stride = 128;
            if (speed >= -WALK_LIMIT) speed = clamp(speed - accel, -WALK_LIMIT, 32767);
            face(true);
        } else if (held & PAD_RIGHT) {
            stride = 128;
            if (speed <= WALK_LIMIT) speed = clamp(speed + accel, -32768, WALK_LIMIT);
            face(false);
        }
    }
    if (sliding()) {                        /* thrown: slides on in jerks, one strong push every 8 frames */
        s16 push = girl.knockdown & 7 ? 16 : 128;
        speed = girl_body.flags & GIRL_LEFT ? -push : push;
    }
    girl_body.vx = speed + ground_speed;
    u16 pace = girl_body.vx < 0 ? -girl_body.vx : girl_body.vx;
    girl.air_speed_limit = pace < AIR_LIMIT_MIN ? AIR_LIMIT_MIN : pace > WALK_LIMIT ? WALK_LIMIT : pace;

    if (speed == 0) {
        girl_body.flags &= ~GIRL_WALKING;
        girl.pose = POSE_STAND;
        if (cast_frames && cast_frames != 32)      /* the throw: 25 frames after a 4 frame start; then follow-through */
            girl.pose = (u16)(cast_frames - 4) < 25 ? POSE_CAST + 2 : POSE_CAST;
    } else {
        girl_body.flags |= GIRL_WALKING;
        girl.walk_phase += stride;
        if (girl.walk_phase >= 12 << 8) girl.walk_phase = 0;
        girl.pose = girl.walk_phase >> 8 & 0xFE;
    }
    if (girl.crouch_or_fall) girl.pose = girl.crouch_or_fall < 4 ? POSE_CROUCH : POSE_CROUCH_DEEP;

    if (pressed & PAD_JUMP) {
        girl_body.vy = JUMP_SPEED;
        slope_push();
        if (walking_there && !(held & PAD_SIDES)) girl_body.vx = 0;
    }
}

/* $809BD2: feet on the ground after the move. Returns what is left of `hit`: on the frame she lands the original reuses
 * the register that holds it, so a wall or ceiling touched on that very frame is ignored and she keeps her speed */
static u16 on_ground(u16 hit) {
    bool landed = !(girl_body.flags & GIRL_GROUNDED);
    girl_body.y |= 63;
    girl_body.vy = GRAVITY;
    girl_body.flags |= (hit & GIRL_FLOOR) | GIRL_GROUNDED;
    if (landed) {
        slope_push();
        bool ducks = (held & PAD_ALL) == PAD_DOWN;
        girl.pose = ducks ? POSE_CROUCH : POSE_STAND;
        girl.crouch_or_fall = ducks ? 4 : 0;
        girl.dangle = 0;
        hit = 0;
        if (girl.knockdown && !(girl.knockdown & 0xFF00)) {   /* dizzy: bounces, less each time */
            u16 bounce = girl.knockdown * 2 + 64;
            if (bounce >= 128) girl_body.vy = -(bounce < 256 ? bounce : 256);
        }
    }
    if (!girl.crouch_or_fall) { girl.dangle = 0; return hit; }
    /* crouching with the line pulling up: the pull collects here instead of lifting her at once */
    s16 dangle = 0;
    if (girl.pull_y < 0) {
        u16 sum = girl.pull_y + girl.dangle;
        dangle = sum < 0xFA00 ? 0xFA00 : sum;
    }
    girl.dangle = dangle;
    girl_body.vy = (u16)(dangle << 3) >> 8 & 63;
    return hit;
}

/* $809B69: apply the speed */
static void move_and_collide(void) {
    line_pull_player();
    if (girl_body.flags & GIRL_GROUNDED && (u16)girl_body.vy < STICK_TO_GROUND) girl_body.vy = STICK_TO_GROUND;
    girl_body.vx = clamp(girl_body.vx, -SPEED_LIMIT, SPEED_LIMIT);
    girl_body.vy = clamp(girl_body.vy, -SPEED_LIMIT, SPEED_LIMIT);
    u16 hit = body_move(&girl_body);
    if (hit & MOVE_CRUSHED) { crushed(); return; }

    girl_body.flags &= ~GIRL_FLOOR;
    if (hit & MOVE_GROUND && girl_body.vy >= 0)
        hit = on_ground(hit);
    else if (girl_body.flags & GIRL_GROUNDED) {  /* walked over an edge, or jumped */
        girl_body.flags &= ~GIRL_GROUNDED;
        girl.pose = POSE_FALL;
        girl.crouch_or_fall = 0;
        if (girl.knockdown & 0xFF00) girl_body.vx = girl_body.flags & GIRL_LEFT ? -32 : 32;
    }
    if (hit & MOVE_CEILING && girl_body.vy < 0) {
        girl_body.y &= ~63;
        girl_body.vy = 0;
    }
    if (hit & (MOVE_WALL_LEFT | MOVE_WALL_RIGHT)) {
        if (sliding())                      /* bounces off, by turning round */
            girl_body.flags = (girl_body.flags & ~GIRL_LEFT) | (hit & MOVE_WALL_RIGHT) >> 12;
        else {
            girl_body.vx = 0;
            try_ledge(hit);
        }
    }
    knockdown_pose();
    finish();
}

/* func_80972F: once per frame */
void player_update(void) {
    if (girl.exit_timer | girl.exit_door) { exit_tick(); return; }
    if (girl.death) { death_tick(); return; }
    held = RAM16(0x0240);
    pressed = RAM16(0x0244);
    knockdown_step();
    if (girl.safe_time) girl.safe_time--;
    girl_body = *RAM_AT(Body, 0x0400);
    girl.last_vy = girl_body.vy;
    if (girl_body.flags & GIRL_ON_LADDER) { ladder_step(); return; }
    if (girl_body.flags & GIRL_ON_LEDGE) { ledge_step(); return; }
    if (girl.ledge) girl.ledge--;

    bool walking_there = false;
    if (try_ladder_or_door(&walking_there)) return;
    girl_body.vy = girl_body.vy + GRAVITY > FALL_LIMIT ? FALL_LIMIT : girl_body.vy + GRAVITY;
    if (girl_body.flags & GIRL_GROUNDED) walk(walking_there);
    else steer_in_air();
    move_and_collide();
}
