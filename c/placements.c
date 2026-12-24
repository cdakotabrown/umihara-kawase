/* Placing objects from the map's markers, one case per routine at $81CF66-$81D168 and $81D169/$81D179.
 * All first call object_place_common, which puts the object's middle on the top edge of the marked cell. */
#include "placements.h"
#include "critters.h"
#include "kernel.h"
#include "objects.h"

/* The map loader reaches these through ObjectClass.place */
bool object_place(u16 class, bool left, u16 cell, u16 slot) {
    u16 routine = ((const ObjectClass *)&rom[0x8000 | (rom16(CLASS_TABLE + class * 2) & 0x7FFF)])->place;
    if (routine == 0xD469) return false;                         /* a bare rtl: only ever spawned by others */
    if (routine == 0xD169) { minnow_place(left, cell, slot); return true; }
    if (routine == 0xD179) { butterfly_place(left, cell, slot); return true; }
    if (routine == 0xCF81 && game_flags & GAME_LIFE_TAKEN) return true;      /* the extra life is gone for good */

    Object *o = object_place_common(left, cell, slot);
    switch (routine) {
    case 0xCF66: /* 3 blind */
        o->body.x += 4 * PIXEL; o->body.y += 5 * PIXEL; o->body.flags |= OBJ_ANCHORED | OBJ_HARMLESS; break;
    case 0xCF81: /* 47 extra life */ o->body.y += 10 * PIXEL; o->body.flags |= OBJ_HARMLESS; break;
    case 0xCFB2: /* 4 5 13 15 16 fish */ o->body.y += 2 * PIXEL; o->state = 0xFFFF; break;
    case 0xCFC3: /* 6 scallop */ o->body.y += 11 * PIXEL - 1; o->body.flags |= OBJ_GROUNDED; o->state = 0xFFFF; break;
    case 0xCFDB: /* 7 33 snails */ o->body.y += 10 * PIXEL; o->state = 0x0090; break;
    case 0xD004: /* 8 bucket */
        o->body.flags |= OBJ_HARMLESS;
        o->body.y += 2 * PIXEL;
        o->timer = 180;
        if (o->body.x == 1 * TILE || o->body.x == 63 * TILE) {             /* at the map's edge: another mode */
            o->state |= 0x8000;
            o->body.flags |= OBJ_NO_HOOK;
            o->frame = 0x0500;
        }
        break;
    case 0xD03B: /* 9 bucket */ {
        o->body.flags |= OBJ_HARMLESS;
        o->body.y += 2 * PIXEL;
        u16 i = (OBJECT_COUNT - (o - objects)) & 7;              /* left over from the search for a free object */
        o->timer = ((i << 3 | i) & 0x1C) * 8 - 112;              /* staggers neighbours: -112 to 112 frames */
        o->aux = 0;
        break; }
    case 0xD068: /* 12 blowfish */ o->state = o->body.flags & OBJ_LEFT; break;
    case 0xD073: /* 17 */ o->aux2 = 0x8000; break;
    case 0xD07C: /* 18 */
        o->body.y += 2 * PIXEL;
        o->body.flags |= OBJ_ANCHORED;
        o->timer = slow_noise(object_address(o)) * 2 + 720;         /* frames */
        o->aux = 0;
        break;
    case 0xD09D: /* 19 34 octopus */
        o->body.y += 2 * PIXEL; o->state = o->body.flags & OBJ_LEFT; o->timer = 0x8001; break;
    case 0xD0B8: /* 20 octopus on a wall */ o->body.y += 2 * PIXEL; o->timer = 0x8001; o->state = 0x8000; break;
    case 0xD0CE: /* 29 anemone on a wall */
    case 0xD0D8: /* 28 32 anemone */
        o->body.flags |= OBJ_LEFT;
        o->body.y += 2 * PIXEL;
        o->frame = 0x0800;
        o->state = 0x0030;
        o->timer = 0x0438;
        if (routine == 0xD0CE) o->aux = 0x8000;
        break;
    case 0xD0FA: /* 35 catfish */ o->body.y += 2 * PIXEL; o->timer = 0x0438; break;
    case 0xD10B: /* 48 giant tadpole */
        o->body.flags = (o->body.flags & ~OBJ_LEFT) | OBJ_NO_HOOK; o->body.y -= 64 * PIXEL; o->state = 0x00DA; break;
    case 0xD126: /* 50 giant seahorse */ o->body.y += 32 * PIXEL; o->body.flags ^= OBJ_NO_HOOK; o->timer = 2; break;
    case 0xD13E: /* 51 seahorse */ o->body.flags ^= OBJ_ANCHORED | OBJ_HARMLESS; break;
    case 0xD149: /* 55 giant crab */ o->body.flags ^= OBJ_NO_HOOK; o->state = 0x0F00; o->timer = 120; break;
    case 0xD15E: /* 57 59 invisible spawners */ o->body.flags |= OBJ_HARMLESS | OBJ_NO_HOOK; break;
    }
    return true;
}
