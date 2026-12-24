/* What surrounds the girl and the fishing line on screen: loading a field, the camera, drawing the girl, her rod
 * and the line, leaving through a door, dying, and casting. See docs/scene.md. */
#include "objects.h"                    /* before scene.h: playermove.h's macro `body` would break its struct */
#include "scene.h"
#include "kernel.h"
#include "view.h"

#undef body
#define moving (*RAM_AT(Body, BODY_WORK))   /* the working copy at $A0 */

#define scroll_x_64  RAM16(0x0214)      /* 1/64 pixel, cut to whole pixels */
#define scroll_y_64  RAM16(0x0216)
#define camera_x     RAM16(0x0218)      /* 1/64 pixel, exact */
#define camera_y     RAM16(0x021A)
#define line_sprite  RAM16(0x021E)      /* number of the last 16x16 line sprite started; 0xFFFF none */
#define line_sprite_limit RAM16(0x0224)
#define look_x_hold  RAM16(0x0232)      /* how long L/R has been held, counts back down when released */
#define look_y_hold  RAM16(0x0234)
#define terrain_kind(id) RAM8(0x0470 + ((id) & 7))       /* 0x20: hooks do not hold */
#define door_tile(n) RAM16(0x04C2 + 2 * (n))             /* map index of each exit door */

enum { PAD_RIGHT = 0x0100, PAD_LEFT = 0x0200, PAD_DOWN = 0x0400, PAD_UP = 0x0800, PAD_CAST = 0x0080, PAD_LR = 0x0030 };
enum { MAP_W = 64, TERRAIN = 0x4100, SCENERY = 0x2000 };
enum { HIDDEN = 0xE000 };               /* y = 224: below the screen */

typedef struct { u16 pos, attr; } SpriteWords;               /* pos = y << 8 | x */
#define sprite(n) (RAM_AT(SpriteWords, 0x1BE0)[n])
#define sprite_bits(n) RAM16(0x1DE0 + (n) / 4)          /* x bit 8 and size, 2 bits per sprite */

static u16 swap(u16 v) { return v << 8 | v >> 8; }
static u16 divide(u16 n, u8 d, u16 *rem) { if (rem) *rem = d ? n % d : n; return d ? n / d : 0xFFFF; }  /* the hardware divider */

/* ================================ the line pulls the girl ================================ */

/* func_80A37C: the hooked line is a one-sided spring: only stretch pulls, along the line's last straight piece.
 * 2/64 pixel per frame of speed for each pixel of stretch, at most 30 pixels' worth (just under 1 pixel/frame^2). */
void line_pull_player(void) {
    s16 stretch = (line.length - line.rest) ^ 0x8000;     /* reeled in all the way, the rest length can be a little below 0 */
    if ((u16)(line.flags & (LINE_OUT | LINE_HOOKED)) != (LINE_OUT | LINE_HOOKED) || stretch <= 0) {
        girl.pull_x = girl.pull_y = 0;
        return;
    }
    u16 pull = stretch;
    if ((s16)line.target > 0) {                           /* something alive gives way: half, plus its weight / 256 */
        u16 share = (u8)((line.target_weight + 8) >> 4) * (u8)pull * 2 >> 8 & 0xFF;
        pull = (pull + share) >> 1;
    }
    LineNode *bend = &line.node[line.chain / 16];
    u16 angle = angle_of(bend[0].x - bend[1].x, bend[0].y - bend[1].y);
    s16 along_x = sine(angle + 256), along_y = sine(angle);

    /* walking away from the bend on the ground: 3/8 of the force, so she can lean into it and stretch the line */
    int pad_x = held >> 8 & 3;
    if ((moving.flags & (GIRL_GROUNDED | GIRL_WALKING)) == (GIRL_GROUNDED | GIRL_WALKING) && pad_x && (pad_x != 2) == (along_x < 0))
        pull = (pull >> 2) + (pull >> 3) + (pull >> 2 & 1);
    if (pull > 30) pull = 30;

    s32 fx = along_x * pull, fy = along_y * pull;
    girl.pull_x = (fx >> 8) + (fx >> 7 & 1);
    girl.pull_y = (fy >> 8) + (fy >> 7 & 1);
    moving.vx += girl.pull_x;
    moving.vy += girl.pull_y;
}

/* ================================ drawing the girl ================================ */

/* Tables indexed by the (even) pose number, from $809F3F, 77 words each */
#define POSE(table, pose) roms16((table) + (pose))
enum {
    BODY_Y = 0x809F3F, BODY_PICTURE = 0x809FD9, ROD_PICTURE = 0x80A073,      /* pictures: bit 15 set, 0 = no rod */
    HAND_X = 0x80A10D, HAND_Y = 0x80A1A7, ROD_X = 0x80A241, ROD_Y = 0x80A2DB
};
enum { POSE_LINE = 0x4A, POSE_EXIT = 0x6A, POSE_EXIT_TURN = 0x6E, POSE_SQUASHED = 0x90, POSE_DYING = 0x92, ROD_AT_REST = 32 };

static u16 screen_row(s16 y) { u16 r = y; return r < 0xE0 || r >= 0xFFE0 ? r : 0xE0; }      /* parked below if off screen */
static void show_picture(u16 *shown, u16 wanted) { if (wanted != *shown) *shown = wanted & 0x7FFF; }

/* loc_80A457: after a death only one 16x16 sprite is left, in three tilts */
static void draw_fluttering(void) {
    show_picture(&arm_tiles, rom16(0x80A451 + (girl.pose & 0xFE)));
    u16 y = screen_row(girl.py - bg1_scroll_y), x = girl.px - 8 - bg1_scroll_x;
    sprite(16) = (SpriteWords){ y << 8 | (x & 0xFF), 0x3040 };
    sprite_bits(16) = (sprite_bits(16) & 0xFFFC) | 2 | (x >= 0x100);
    view_slot(16, x, y);
    for (int i = 17; i <= 22; i++) sprite(i).pos = HIDDEN;
}

/* Turn the rod one 16th of a turn towards the last bend of the line (at once if within one step) */
static u16 aim_rod(void) {
    const LineNode *to = &line.node[line.chain / 16];
    if (to->length < 8 && line.chain == 16) to = &line.node[0];   /* very short: aim at the hook itself */
    s16 dx = girl.px - to->x, dy = girl.py - to->y;
    if (girl.flags & GIRL_LEFT) dx = 1 - dx;
    u16 target = ((angle_of(dx, dy) + 0x20) & 0x3C0) >> 5, now = line.rod_angle;
    if (now >= ROD_AT_REST) return target;
    u16 off = now - target;
    u16 distance = (off & 0x10 ? (off ^ 0xFF) + 1 : off) & 0x1E;
    if (distance < 4) return target;
    return (now + (off & 0x10 ? 2 : -2)) & 0x1E;
}

/* Choose the rod's picture; while hanging on the line the whole body follows it. Returns the rod's pose. */
static u16 choose_rod_pose(void) {
    bool helpless = girl.exit_timer | girl.exit_door || girl.death
        || ((girl.knockdown & 0xFF) && (girl.knockdown & 0xFF00)) || girl.flags & (GIRL_ON_LADDER | GIRL_ON_LEDGE);
    if (helpless) { line.rod_angle = ROD_AT_REST; return girl.pose; }
    u16 angle;
    if (line.catch_timer) {
        angle = line.catch_timer >> 5 & 0x7E;
        if (angle < 4) angle = 4;
        if (angle > 16) angle = 16;
    } else {
        if (!(line.flags & LINE_OUT)) return girl.pose;
        if (stage_flags & 0x0200) return line.rod_angle + POSE_LINE;           /* paused */
        angle = aim_rod();
    }
    line.rod_angle = angle;
    u16 rod = angle + POSE_LINE;
    if (line.reel_anim & 4 && angle < ROD_AT_REST) {        /* reeling: the rod jerks a step every 4 frames */
        line.rod_angle = (angle - 2) & 0x1E;
        rod = line.rod_angle + POSE_LINE;
    }
    if (!(girl.flags & GIRL_GROUNDED) && girl.crouch_or_fall >= 15 && (line.flags & 0xC000) == (LINE_OUT | LINE_HOOKED))
        girl.pose = angle + POSE_LINE;
    return rod;
}

/* func_80A4E1: rod (sprite 16) and girl_body, 24x32 pixels from two 16x16 and four 8x8 sprites (17-22) */
void player_draw(void) {
    if (!(girl.exit_timer | girl.exit_door) && (s16)girl.death < 0) { draw_fluttering(); return; }
    u16 rod = choose_rod_pose(), pose = girl.pose;
    girl.rod_pose = rod;
    if (POSE(ROD_PICTURE, rod) < 0) show_picture(&arm_tiles, POSE(ROD_PICTURE, rod));
    show_picture(&body_tiles, POSE(BODY_PICTURE, pose));

    bool left = girl.flags & GIRL_LEFT;            /* the art faces left */
    line.rod_y = girl.py + POSE(HAND_Y, pose);
    line.rod_x = girl.px + (left ? POSE(HAND_X, pose) : -POSE(HAND_X, pose)) - 8;
    u16 rod_x_bit = 0;
    if (POSE(ROD_PICTURE, pose)) {
        u16 y = screen_row(line.rod_y + POSE(ROD_Y, rod) - bg1_scroll_y);
        u16 x = line.rod_x + (left ? POSE(ROD_X, rod) : -POSE(ROD_X, rod)) - bg1_scroll_x;
        rod_x_bit = x >= 0x100;
        sprite(16).pos = y << 8 | (x & 0xFF);
        view_slot(16, x, y);
    } else sprite(16).pos = HIDDEN;
    sprite(16).attr = left ? 0x2040 : 0x6040;

    /* {tiles of sprites 17-22, x of the 16-wide part, x of the 8-wide part from there, x-bit flips} */
    u32 layout = girl.flags & GIRL_ON_LADDER ? 0x80A79D : left ? 0x80A775 : 0x80A789;
    u16 y = screen_row(girl.py + POSE(BODY_Y, pose) - bg1_scroll_y);
    u16 x = girl.px + rom16(layout + 12) - bg1_scroll_x, true_x = x, bits = 0x002A;      /* sizes: 16-18 large, 19-22 small */
    if (x >= 0x100) { bits = 0x157E; if (x < 0xFF80) x = 0x80; }           /* the same, left of the screen */
    x &= 0xFF;
    u16 wide = y << 8 | x, narrow = x + rom8(layout + 14);
    sprite(17).pos = wide;
    sprite(18).pos = wide + 0x1000;
    for (int i = 0; i < 4; i++) sprite(19 + i).pos = (y + 8 * i) << 8 | (narrow & 0xFF);
    for (int i = 0; i < 6; i++) sprite(17 + i).attr = rom16(layout + 2 * i);
    for (int i = 0; i < 2; i++) view_slot(17 + i, true_x, y + 16 * i);
    for (int i = 0; i < 4; i++) view_slot(19 + i, true_x + (s8)rom8(layout + 14), y + 8 * i);
    sprite_bits(16) = ((sprite_bits(16) & 0xC000) | bits) ^ rom16(layout + (narrow > 0xFF ? 18 : 16)) ^ rod_x_bit;
}

/* ================================ leaving through a door ================================ */

/* func_80A946: map index of the picture (3x4 tiles) of the door being used */
static u16 exit_picture_tile(void) { return door_tile(girl.exit_door) - 2 * MAP_W; }

/* func_80A958 */
static void save_door_picture(void) {
    for (int row = 0; row < 4; row++)
        memcpy(&wram[0x1B800 - 0x10000 + row * 6], &wram[SCENERY + 2 * (exit_picture_tile() + row * MAP_W)], 6);
}

/* func_80A907: point the door's 12 cells at the animated tiles $2A-$2F, $3A-$3F, in the door's own palette */
static void show_animated_door(u16 attributes) {
    u16 tile = (RAM16(0xB800) & 0x1C00) | attributes | 0x2A;
    for (int i = 0; i < 6; i++) { RAM16(0xC0 + 2 * i) = tile + i; RAM16(0xCC + 2 * i) = (tile | 0x30) + i; }
    redraw_cells(exit_picture_tile(), 0xC0, 3, 4);
}

/* loc_80A7EA: she walked into the door at this map index (moving.x is its left edge). Stand in it, let go of the line. */
void exit_begin(u16 door) {
    girl.y = (door & 0xFC0) * 8 + 0x40BF;
    girl.x = moving.x + 0x100;
    girl.flags &= 0xF8FF;
    stage_flags |= 0x0400;
    int n = 3;
    while (n > 0 && door != door_tile(n)) n--;            /* not found: door 0 (the original ends at -1, never seen) */
    if (n == 0 && door != door_tile(0)) n = -1;
    girl.exit_door = n < 0 ? 0xFF : n;
    girl.exit_timer = 1;
    girl.px = girl.x >> 6;                            /* func_809E43 */
    girl.py = (girl.y >> 6) - 0x100;
    line.flags |= (LINE_LOST | LINE_FORBIDDEN);
    save_door_picture();
    show_animated_door(0);
    line_sprite_limit = 9;                                /* fewer line tiles, to leave NMI time for the door */
    exit_tick();
}

/* loc_80A84B: 192 frames: the door opens (a picture every 8 frames), she turns and walks in, it closes */
void exit_tick(void) {
    enum { FRAMES = 192, GONE = 0x24 };
    int frame = girl.exit_timer - 1;
    if (frame == 0x18) sound_effect(SFX_DOOR_OPEN);
    if (frame == 0x78) sound_effect(SFX_DOOR_CLOSE);
    if (!(frame & 7)) {
        u16 source = rom16(0x80A9C0 + (frame & 0xF8) / 4) + rom16(0x80A9F0 + 2 * rom8((0x810000 | stage_header()) + STAGE_THEME)) + 0xF000;
        vram_queue_add(0x840000 | source, 0x02A0, 0xC0);
        vram_queue_add(0x840000 | (u16)(source + 0xC0), 0x03A0, 0xC0);
    }
    if (girl.exit_timer == FRAMES) { stage_flags |= 0xC000; return; }     /* field cleared */
    u16 step = girl.exit_timer >> 2 & 0xFE;
    if (step >= GONE) {
        memset(&wram[0x6000], 0, 0x180);                  /* her picture, built in RAM: nothing */
        step = GONE;
    }
    girl.pose = POSE_EXIT + step;
    if (girl.pose == POSE_EXIT_TURN) girl.flags |= GIRL_LEFT;
    girl.exit_timer++;
}

/* func_80A7B1: the field is over: put the door's own tiles back and hide her */
void exit_clear_door(void) {
    if (!(girl.exit_timer | girl.exit_door)) return;
    redraw_cells(exit_picture_tile(), 0xB800, 3, 4);
    for (int i = 16; i <= 22; i++) sprite(i).pos = HIDDEN;
}

/* ================================ dying ================================ */

/* func_80AB07 */
static void player_update_pixels(void) {
    girl.px = girl.x >> 6;
    girl.py = (u16)(girl.y - 0x4000) >> 6;
}

/* loc_80AA32: rising fast, then swinging down left and right like a falling leaf, 120 frames in all */
static void death_flutter(void) {
    enum { DIVING = 1, FIRST_RISE = 2 };
    if (!--*(u8 *)&girl.death) { stage_flags |= 0x8000; return; }
    if (girl.death_clock & DIVING) {
        girl.vy += 8;
        if (girl.vy >= 0x30) girl.death_clock &= ~(DIVING | FIRST_RISE);
    } else {
        girl.vy -= 2;
        if (girl.vy < 0) { girl.death_clock |= DIVING; girl.flags ^= GIRL_LEFT; }
    }
    girl.vx = 0x20;                                       /* sideways: half a pixel, faster the faster she falls */
    if (girl.vy >= 0 || girl.death_clock & FIRST_RISE) girl.vx += girl.vy;
    if (girl.flags & GIRL_LEFT) girl.vx = -girl.vx;
    u32 x = girl.x + (u16)girl.vx;
    girl.x = x;
    girl.y += girl.vy + (x >> 16);                    /* the x sum's carry leaks in */
    player_update_pixels();
    bool left = girl.flags & GIRL_LEFT;
    if (girl.death_clock & DIVING) girl.pose = left ? 0 : 4;
    else if (girl.vy >= 0x18) girl.pose = 2;
    else girl.pose = left ? 4 : 0;
}

/* loc_80AAD0: the body is done for: a puff of smoke in her place, and what is left of her flutters off */
static void death_start_flutter(void) {
    Object *puff = object_create(0, 0);
    if (puff) { puff->body.x = girl.x; puff->body.y = girl.y; }
    girl.flags &= ~(GIRL_SLOT | GIRL_GROUNDED);
    girl.death = DEATH_FLUTTER << 8 | 0x78;
    girl.vy = -0xA0;
    girl.death_clock = 3;
    death_flutter();
}

/* loc_80AB26: still a body: falls, lies on the ground */
static void death_fall(void) {
    if (!--*(u8 *)&girl.death) { death_start_flutter(); return; }
    memcpy(&moving, &girl, sizeof moving);
    if (moving.flags & GIRL_GROUNDED) moving.vx = 0;
    moving.vy += 0x12;                                      /* gravity, 9/32 pixel/frame^2 */
    if (moving.vy > 0x180) moving.vy = 0x180;
    u16 hit = body_move(&moving);
    if (!(hit & MOVE_CRUSHED)) {
        moving.flags &= ~GIRL_GROUNDED;
        if (hit & MOVE_GROUND) { moving.flags |= GIRL_GROUNDED; moving.vy = 0x40; }
        if (hit & MOVE_CEILING) moving.vy = 0;
        if (hit & (MOVE_WALL_LEFT | MOVE_WALL_RIGHT)) moving.vx = 0;
        if (moving.y >= 0xF800) moving.y = 0xF800;
        splash_check(0x0400, moving.x, moving.y);
        memcpy(&girl, &moving, sizeof moving);
    }
    player_update_pixels();
    u8 speed = rom8((moving.flags & GIRL_GROUNDED ? 0x80ABFA : 0x80AC02) + (u8)((girl.pose - POSE_DYING) & 0xFE));
    if (girl.death_clock < speed) { *(u8 *)&girl.pose += 2; girl.death_clock = 0x80; }
    else girl.death_clock -= speed;
}

/* func_80AC84: how many free pixels there are from her feet in one direction (step = +-0x40), up to max */
static u16 free_pixels(s16 step, u16 max, u16 *end) {
    u16 y = girl.y + 0x280, n = 0;
    while (n < max && !terrain_row_solid(girl.x, y)) { y += step; n++; }
    *end = y;
    return n;
}

/* loc_80AC0A: caught between floor and ceiling: her picture is squeezed into what space is left */
static void death_squash(void) {
    if (!--*(u8 *)&girl.death) { death_start_flutter(); return; }
    u16 end, height = free_pixels(-0x40, 32, &end);
    height += free_pixels(0x40, 8, &end);
    girl.y = end - 0x380;                               /* stand on the floor */
    player_update_pixels();
    if (height > 32) height = 32;
    u16 smallest = girl.death_clock | girl.turn_grace << 8;
    if (height <= smallest) {
        if (height < smallest) { girl.death_clock = height; girl.turn_grace = 0; }
        if (height >= 8) {
            squash_picture(height, 0x4680);
            girl.pose = POSE_SQUASHED;
            body_tiles = 0;
            return;
        }
    }
    girl.y += (32 - height) * 32;                       /* flat, or the gap opens again: move to its middle */
    player_update_pixels();
    death_start_flutter();
}

/* loc_80AA00 */
void death_tick(void) {
    switch (girl.death >> 8) {
    case DEATH_FALL: case DEATH_FALL3: case DEATH_FALL4: death_fall(); break;
    case DEATH_SQUASHED: death_squash(); break;
    case DEATH_FLUTTER: death_flutter(); break;
    default: stage_flags |= 0x8000; break;
    }
}

/* func_80ACAE: squeeze a 24x32 picture (bank $8F, 3x4 tiles, 4bpp) into `height` rows at the bottom of $7E6000,
 * and widen it as it flattens: 2 pixels below 29 rows, 6 below 25. */
void squash_picture(u16 height, u16 picture) {
    int from = 31;
    u16 acc = height >> 1;
    for (int to = 31; to >= 0; to--) {
        u16 out = 0x6000 + (to >> 3) * 0x60 + (to & 7) * 2;
        if (from < 0) { for (int t = 0; t < 6; t++) RAM16(out + t * 16) = 0; continue; }
        u32 in = 0x8F8000 + (u16)(picture + (from >> 3) * 0x60 + (from & 7) * 2);
        for (int plane = 0; plane < 4; plane++) {
            u32 p = in + (plane >> 1) * 16 + (plane & 1);
            u16 q = out + (plane >> 1) * 16 + (plane & 1);
            u8 l = rom8(p), m = rom8(p + 32), r = rom8(p + 64);
            if (height < 29) {                            /* outer columns move out, repeating their inner edge pixel */
                l = l << 1 | (l & 1);
                r = r >> 1 | (r & 0x80);
            }
            if (height < 25) {
                l = l << 1 | (l & 1);
                r = r >> 1 | (r & 0x80);
                m = (m << 1 & 0xE0) | (m & 0x18) | (m >> 1 & 7);
            }
            RAM8(q) = l; RAM8(q + 32) = m; RAM8(q + 64) = r;
        }
        for (acc += 32; acc >= height; acc -= height) if (--from < 0) break;
    }
}

/* ================================ loading a field ================================ */

/* A field file is: 4096 terrain ids, 64x64 tilemap words, then 264 bytes about its scenery set ($7E5400):
 * how many tiles it uses, a bitmap of which (2048 bits), and which 6 of the set's 15 palettes. */
enum { SET_USED = 0x5400, SET_BITMAP = 0x5402, SET_PALETTES = 0x5502, BG_PALETTES = 0x5240 };
static void sink_to_set(Unpack *u) { u->dest = SET_USED; u->left = 0x108; }                              /* 80AED3 */
static void sink_to_scenery(Unpack *u) { u->dest = SCENERY; u->left = 0x2000; u->next = sink_to_set; }   /* 80AEBE */

typedef struct { Unpack u; u16 vram, group; } SetUnpack;       /* where tiles go, and which 8 come next */

/* loc_80AF38: 8 more tiles of the set are at $7E5502; send the used ones to VRAM */
static void sink_tiles(Unpack *u) {
    SetUnpack *s = (SetUnpack *)u;
    u8 used = RAM8(SET_BITMAP + s->group++);
    for (int t = 0; t < 8 && used >> t; t++) {
        if (!(used >> t & 1)) continue;
        hw_write16(0x2116, s->vram);
        s->vram += 16;
        for (int i = 0; i < 16; i++) hw_write16(0x2118, RAM16(0x5502 + t * 32 + 2 * i));
    }
    u->dest = 0x5502; u->left = 0x100;
}
/* loc_80AEE8: the set starts with 15 palettes (at $7E5600); copy the field's six to BG palettes 2-7 */
static void sink_palettes(Unpack *u) {
    for (int i = 0; i < 6; i++)
        memmove(&wram[BG_PALETTES + 32 * i], &wram[0x55E0 + 32 * (RAM8(SET_PALETTES + i) & 15)], 32);
    hw_write8(0x2115, 0x80);
    u->next = sink_tiles; u->dest = 0x5502; u->left = 0x100;
    ((SetUnpack *)u)->vram = map_first_tile * 16; ((SetUnpack *)u)->group = 0;
}

/* func_80AF87: unpack field $025B, load its scenery, and place the girl, doors and enemies */
void field_load(void) {
    u32 header = 0x810000 | stage_header();
    Unpack u = { TERRAIN, 0x1000, sink_to_scenery };
    unpack(rom24(header + STAGE_MAP), &u);

    map_first_tile = 0x3F2 - RAM16(SET_USED);               /* loaded at the top of the 1024 BG tiles */
    for (int i = 0; i < 0x1000; i++) RAM16(SCENERY + 2 * i) += map_first_tile;

    u32 set = 0x80AE80 + 8 * (rom8(header + STAGE_THEME) & 7);      /* two ROM addresses: a set may be in two packed parts */
    SetUnpack s = { { 0x5600, 0x1E0, sink_palettes } };
    unpack(rom24(set), &s.u);
    if (rom16(set + 3)) { s.u.dest = 0x5502; s.u.left = 0x100; unpack(rom24(set + 3), &s.u); }

    map_extend_edges();
    field_scan_markers();
}

/* func_80B15B: 4 more rows above and below the map, continuing its top and bottom rows' slopes as full or empty */
void map_extend_edges(void) {
    for (int x = 0; x < MAP_W; x++) {
        u8 top = RAM8(TERRAIN + x), bottom = RAM8(TERRAIN + 63 * MAP_W + x);
        for (int row = 0; row < 4; row++) {
            RAM8(TERRAIN - 4 * MAP_W + row * MAP_W + x) = rom8(0x80B1AB + (top >> 3)) | (top & 7);
            RAM8(TERRAIN + 64 * MAP_W + row * MAP_W + x) = rom8(0x80B1CB + (bottom >> 3)) | (bottom & 7);
        }
    }
}

/* func_80B08A: door. Parameter 0: probably decoration or the way in, not an exit */
static void marker_door(u16 at) {
    if (RAM16(TERRAIN + at) == 0x0001) { RAM16(TERRAIN + at) = 0x0301; return; }
    int n = (RAM8(TERRAIN + at + 1) - 1) & 3;
    while (door_tile(n)) host_busy();                         /* two doors with one number: the original hangs */
    door_tile(n) = at;
    RAM16(TERRAIN + at) = 0x0302;
}

/* func_80B0B7 (facing left), func_80B0D0 (facing right): the girl's start, or an enemy when a parameter follows */
static void marker_start_or_enemy(u16 at, bool left) {
    u8 kind = RAM8(TERRAIN + at + 1);
    if (!kind) {
        girl.flags = (girl.flags & ~GIRL_LEFT) | left;
        RAM16(TERRAIN + at) = 0;
        while (girl.y) host_busy();                         /* two starts: hang */
        girl.x = (at & 63) << 9;
        girl.y = ((at & 0xFC0) << 3) + 0x4000;
        return;
    }
    kind &= 7;
    RAM16(TERRAIN + at) = 0x0303;
    if (kind == 7) return;
    if (kind < 5) spawn_pressure += spawn_weight(kind - 1);      /* kind 0 cannot get here */
    if (slot_class(kind)) object_place(slot_class_id(kind), left, at, kind);
}

/* 80B01D-80B083: ids 1-7 in the terrain map are not terrain but markers */
void field_scan_markers(void) {
    girl.y = 0;
    for (int n = 0; n < 4; n++) door_tile(n) = 0;
    for (int at = 0; at < 0x1000; at++) {
        u8 id = RAM8(TERRAIN + at);
        if (id == 0 || id >= 8) continue;
        if (id >= 4) {
            if (RAM16(0x0670 + 2 * id)) movers_register(id, at);         /* the field has such a mover */
            continue;
        }
        if (id == 1) marker_door(at); else marker_start_or_enemy(at, id == 2);
        at++;                                             /* the parameter */
    }
    while (!girl.y) host_busy();                            /* no start: hang */
}

/* func_80B1EB: with the screen off, send 32 rows of the map around the camera to VRAM (64x32 tilemap) */
void map_draw_screen(void) {
    hw_write8(0x2115, 0x80);
    u16 from = ((bg1_scroll_y - 16) & 0x1F8) << 4, row = from >> 2 & 0x3E0;
    for (int n = 0; n < 32; n++, from = (from + 0x80) & 0x1F80, row = (row + 0x20) & 0x3E0)
        for (int half = 0; half < 2; half++) {
            hw_write16(0x2116, 0x4000 + half * 0x400 + row);
            for (int i = 0; i < 32; i++) hw_write16(0x2118, RAM16(SCENERY + from + half * 0x40 + 2 * i));
        }
}

/* ================================ camera ================================ */

/* One axis. The camera moves only when the girl leaves a zone round the screen's centre (+-16 pixels), at most
 * 5 pixels per frame. Once a look button has been held 15 frames, the view slides 2 pixels per frame and the zone grows
 * by as much, up to +-80 (y: +-64), so she can be well off centre; the hold time counts back down after release. */
static void camera_axis(u16 *camera, u16 *hold, bool looking, int direction, u16 hold_max, u16 target, u16 centre, u16 back, u16 max) {
    enum { TOP_SPEED = 0x140 };
    int h = *hold - 1 + (looking ? 2 : 0);
    *hold = h < 0 ? 0 : h < hold_max ? h : hold_max;
    int lead = *hold - 7;
    if (lead < 8) lead = 8;
    else *camera += (s16)rom16(0x80B253 + direction);     /* 0, +0x80, -0x80, 0 */
    u16 size = lead * 256 + 1;
    u16 off = target - *camera - (centre - (size >> 1) - 1);
    if (!(off & 0x8000)) off = off < size ? 0 : off - size;
    if (off >= TOP_SPEED && off < (u16)-TOP_SPEED) off = off >= back ? -TOP_SPEED : TOP_SPEED;
    u16 c = *camera + off;
    *camera = c < max ? c : (u16)(c - max) & 0x8000 ? 0 : max;
}

/* func_80B25B: follow the girl; L/R look sideways, and while paused the d-pad looks in all directions */
void camera_update(void) {
    u16 old_y = bg1_scroll_y, look = pad1_raw;
    RAM16(0x008E) = old_y;                                /* scratch that line_draw can find: LEFT_POSITION in metasprites.c */
    bool paused = stage_flags & 0x0200;
    if (paused) look |= pad1_raw >> 4 & PAD_LR;           /* d-pad right/left as R/L */
    camera_axis(&camera_x, &look_x_hold, look & PAD_LR, (look & PAD_LR) >> 3, 47, girl.x, 0x2000, 0x8000, 0x4000);
    scroll_x_64 = camera_x & 0xFFC0;
    bg1_scroll_x = camera_x >> 6;
    u16 look_y = paused ? pad1_raw & (PAD_UP | PAD_DOWN) : 0;
    camera_axis(&camera_y, &look_y_hold, look_y, look_y >> 9, 39, girl.y, 0x5C00, 0xC000, 0x4800);
    scroll_y_64 = camera_y & 0xFFC0;
    bg1_scroll_y = camera_y >> 6;

    /* the map is as wide as the VRAM tilemap, so only rows have to be filled in */
    if (!((bg1_scroll_y ^ old_y) & 0x1F8)) return;
    u16 edge = ((bg1_scroll_y - old_y) & 0x100 ? bg1_scroll_y : bg1_scroll_y + 0xE0) & 0x1F8;
    u16 vram = 0x4000 + (edge << 2 & 0x3E0), words = SCENERY + edge * 16;
    vram_queue_add(0x7E0000 | words, vram, 0x40);
    vram_queue_add(0x7E0000 | (words + 0x40), vram + 0x400, 0x40);
}

/* ================================ drawing the line ================================ */

/* The line is drawn pixel by pixel into up to 12 sprites of 16x16, each a 64-byte picture at $1000: 16 rows of a
 * left and a right column, 2 bits per pixel. It is striped in two colours along its length. */
typedef struct {
    u16 tiles;                                            /* picture of the current sprite */
    s16 x, y;                                             /* its corner on screen */
    int col, row;
} Pen;

/* func_80BCB7: start a new sprite with the pen at (x, y); going up, y is its bottom row. False: none left. */
static bool pen_new_sprite(Pen *p, bool up) {
    if (++line_sprite >= 12) { line_sprite = 11; return false; }
    int n = line_sprite + 2;
    p->col = 0;
    p->row = up ? 15 : 0;
    u16 x = p->x, y = p->y - p->row, pos = HIDDEN;
    if (x < 0x100 || x >= 0xFFF0) {
        if (x >= 0x100) sprite_bits(n) |= rom8(0x80BD8E + (n & 3));
        if (y < 0xE0 || y >= 0xFFF0) pos = y << 8 | (x & 0xFF);
    }
    sprite(n).pos = pos;
    view_slot(n, x, y);
    p->tiles = 0x1000 + line_sprite * 64;
    memset(&wram[p->tiles], 0, 64);
    return true;
}

/* func_80B86E: a straight piece, Bresenham from the left end, with `stripes` sixteenths of a stripe on it, the
 * first starting at `phase`. The stripes belong to the line's material, so they spread when it stretches. */
void line_raster(s16 x0, s16 y0, s16 x1, s16 y1, u8 stripes, u8 phase) {
    bool swapped = (s16)(x1 - x0) < 0;
    if (swapped) { s16 t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
    u16 dx = x1 - x0, dy = y1 - y0;
    bool up = (s16)dy < 0;
    if (up) dy = -dy;
    Pen p = { 0, x0, y0 };
    if (!pen_new_sprite(&p, up)) return;

    bool shallow = dx >= dy && dx;
    u16 major = shallow ? dx : dy, minor = shallow ? dy : dx;
    u8 error = major >> 1;

    /* func_80B8D9: colour and length of the first stripe. Length per stripe = pixels * 16 / stripes. */
    u16 rest, per_stripe = divide((major + 1) * 16, stripes, &rest);
    phase = swapped ? phase + stripes : phase ^ 0x0F;
    int colour = phase & 0x10 ? 0 : 1;
    u16 first = (s16)(per_stripe * 8) * (((phase & 15) + 1) * 2) >> 8;
    u16 left = major + 1, run;                            /* pixels after this run; only its low byte is kept up to date */
    u8 fraction = 0;
    if (first > left) { run = left; left &= 0xFF00; }
    else {
        left = (left & 0xFF00) | (u8)(left - first);
        run = first;
        if (!run) { run = 1; left = (left & 0xFF00) | (u8)(left - 1); }
    }
    for (;;) {
        u8 *row = &wram[p.tiles + (p.col & 8 ? 32 : 0) + p.row * 2 + colour];
        *row |= 0x80 >> (p.col & 7);
        if (!--run) {                                     /* func_80B944: next stripe, other colour */
            colour ^= 1;
            if (!(left & 0xFF)) return;
            run = per_stripe;
            if (fraction >= (u8)rest) fraction -= rest;
            else { fraction += stripes - rest; run++; }
            int after = (u8)left - (u8)per_stripe - (run != per_stripe);
            if (after < 0) { run = left; left &= 0xFF00; }
            else {
                left = (left & 0xFF00) | after;
                if (!run) { run = 1; left = (left & 0xFF00) | (u8)(left - 1); }
            }
        }
        bool side = error < (u8)minor;                    /* one step along, maybe one aside; 8 bits: no line is 256 long */
        error += (side ? major : 0) - minor;
        int down = up ? -1 : 1;
        if (shallow) { p.col++; if (side) p.row += down; }
        else { p.row += down; if (side) p.col++; }
        if (shallow ? p.col > 15 : p.row < 0 || p.row > 15) {
            p.x += shallow ? 16 : p.col;
            p.y += shallow ? p.row - (up ? 15 : 0) : 16 * down;
            if (!pen_new_sprite(&p, up)) return;
        }
    }
}

/* loc_80B78C: hook (16x16, 64 angles, 24 pictures plus flips) and a small marker for its tip */
static void draw_hook(LoosePose h) {
    int a = (h.angle & 0xFC) >> 2;
    u16 look = rom16(0x80B56D + 2 * a);                   /* picture number, sprite attributes */
    u16 y = screen_row(h.at.y + rom16(0x80B4ED + 2 * a) - 16 - bg1_scroll_y);
    u16 x = h.at.x + rom16(0x80B46D + 2 * a) - 16 - bg1_scroll_x, true_x = x, bits = 8;
    if (x >= 0x100) { bits = 0xC; if (x < 0xFFE0) x = 0xFFE0; }
    sprite(1) = (SpriteWords){ y << 8 | (x & 0xFF), (look & 0xFF00) | 0x42 };
    view_slot(1, true_x, y);
    y = screen_row(h.at.y - 3 - bg1_scroll_y);
    x = h.at.x - 3 - bg1_scroll_x;
    sprite(0) = (SpriteWords){ y << 8 | (x & 0xFF), 0x2010 };
    view_slot(0, x, y);
    sprite_bits(0) = (sprite_bits(0) & 0xFFF0) | bits | (x >= 0x100);
    show_picture(&hook_tiles, 0x8100 + (look & 0xFF) * 128);
    show_picture(&hook_tiles2, 0x8000 | (h.frame & 7) * 32);
}

/* func_80B5ED */
void line_draw_enable(void) { line_sprite_limit = 12; }

/* func_80B604: draw line and hook into sprites 0-13 */
void line_draw(void) {
    line_tiles_end = line_tiles_end2 = 0;
    line_sprite = 0xFFFF;
    sprite(0).pos = sprite(1).pos = HIDDEN;
    for (int i = 0; i < 12; i++) sprite(2 + i) = (SpriteWords){ HIDDEN, (i < 6 ? 0x2404 : 0x2418) + 2 * i };
    for (int i = 0; i < 14; i++) view_slot(i, 0, HIDDEN >> 8);
    sprite_bits(0) = 0xAAAA;                              /* all 16x16 */
    sprite_bits(8) = (sprite_bits(8) & 0xF000) | 0x0AAA;
    LoosePose pose = { .angle = RAM16(0x008C), .frame = RAM16(0x008E) };       /* used as it is if the hook has just fallen off the map */
    LineNode *hook = &line.node[0];
    if (!(line.flags & LINE_OUT)) {
        if (line.loose_angle & 0x8000) { loose_hook_update(&pose); draw_hook(pose); }
        return;
    }

    /* unstretched pixels per pixel, 8.8 fixed point (half pixels in the divisor) */
    u8 phase = 0xFF;
    u16 scale = 0;
    if (line.rest & 0x8000 && line.rest != 0x8000) {
        s16 rest = (line.rest & 0x7FFF) - 4;
        if (rest < 0) rest = 0;
        phase = ~rest;                                    /* so that the pattern is fixed to the hook */
        scale = divide(swap(rest), (u16)(line.length - 8) >> 1, 0);
    }

    /* from the rod's tip to the last bend, then bend by bend to the hook */
    bool left = girl.flags & GIRL_LEFT;
    s16 tip = roms16(0x80B429 + line.rod_angle);
    s16 x = line.rod_x + (left ? tip : 16 - tip) - bg1_scroll_x;
    s16 y = line.rod_y + roms16(0x80B44B + line.rod_angle) - bg1_scroll_y;
    LineNode *node = &line.node[line.chain / 16], *first = node;
    for (; node >= &line.node[1]; node--) {
        u8 stripes;
        if (node != first && (node->flags & (NODE_VALID | NODE_KIND)) == (NODE_VALID | NODE_PAIRED)) stripes = scale >> 9;    /* length 1, not drawn */
        else {
            s16 length = node->length;
            if (node == first) { length -= 8; if (length < 0) length = 0; }                  /* the rod's part */
            else { x = node[1].x - bg1_scroll_x; y = node[1].y - bg1_scroll_y; }
            stripes = (s16)scale * (s8)((length & 0xFF) >> 1) >> 8;
            line_raster(x, y, node->x - bg1_scroll_x, node->y - bg1_scroll_y, stripes, phase);
        }
        phase += stripes;
    }

    u16 n = line_sprite < line_sprite_limit ? line_sprite : line_sprite_limit;
    n = n * 32 + 0x60;
    if (n >= 0x100) { line_tiles_end2 = n + 0x140; n = 0x100; }
    line_tiles_end = n;

    pose = (LoosePose){ { hook->x, hook->y }, hook->flags, line.flags };
    if (line.flags & LINE_TORN) loose_hook_update(&pose);       /* the torn-off one instead */
    draw_hook(pose);
}

/* ================================ casting ================================ */

/* func_80BE73 */
void line_reset(void) {
    line.flags = line.target = line.catch_timer = line.rod_angle = line.rod_x = line.rod_y = 0;
    line.cast_anim = line.strain = line.loose_angle = 0;
}

/* func_80BFBB: something (an enemy, probably) cut the line this frame? */
bool line_check_cut(void) {
    if (!(line.flags & LINE_CUT)) return false;
    line.flags = (line.flags & ~LINE_CUT) | LINE_TORN;
    loose_hook_tear();
    sound_effect(3);
    return true;
}

/* func_80BEA2, when no line is out: throw the hook in the pad's direction, or straight ahead */
static void line_cast(void) {
    u8 dir = rom8(0x80BE23 + (line.cast_pad >> 8 & 15));  /* eighths of a turn, 0 = right, 2 = down; 0xFF none */
    if (dir >= 8) dir = girl.flags & GIRL_LEFT ? 4 : 0;
    line.flags = LINE_OUT | LINE_FLYING | dir;
    u32 offset = 0x80BE53 + 4 * dir;                      /* starts 6 pixels off her centre (4,4 diagonally) */
    LineNode *hook = &line.node[0], *eye = &line.node[1];
    s16 x = girl.px - (girl.flags & GIRL_LEFT) + rom16(offset), y = girl.py + rom16(offset + 2);
    hook->x = hook->anchor_x = eye->x = eye->anchor_x = x;
    hook->y = hook->anchor_y = eye->y = eye->anchor_y = y;
    hook->flags = dir * 32 ^ 0x80;                        /* the hook points back */
    line.step_frac = 0x80;
    line.rest = 0x8000;
    line.length = 0;
    line.chain = 0x10;
    line.reel_key = line.pad607 = 0;
    line.target = line.target_weight = line.rod_angle = 0;
    line.cast_anim = 1;
    line.reel_anim = line.strain = line.loose_angle = 0;
    sound_effect(4);
    if (!line_update(0)) { line.flags &= LINE_PRESSED; return; }      /* no room: gone again */
    line.rest = line.length ^ 0x8000;
    line_check_cut();
}

/* func_80BEA2: once per frame. A press of the cast button is remembered, with the direction, while it is held. */
void line_frame(void) {
    if (pad1_pressed & PAD_CAST) { line.flags |= LINE_PRESSED; line.cast_pad = pad1_held; }
    if (!(pad1_held & PAD_CAST)) line.flags &= ~LINE_PRESSED;
    if (line.flags & LINE_OUT) { line_state(); return; }

    u16 t = line.cast_anim;                              /* runs out within 3 frames after the line is back */
    if (t) line.cast_anim = t >= 29 ? 0 : t >= 4 ? 3 : t - 1;

    if (!(line.flags & LINE_PRESSED)) return;
    if (girl.flags & (GIRL_ON_LADDER | GIRL_ON_LEDGE) || line.catch_timer || girl.knockdown >= 0x50) return;
    if (girl.exit_timer | girl.exit_door || girl.death) return;
    line_cast();
}
