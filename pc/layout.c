/* Compile-time checks, no code: the structs that lie over the game's memory or the ROM must have the original's layout on
 * every compiler and system. */
#include <stddef.h>
#include <assert.h>
#include "../c/critters.h"
#include "../c/fields.h"
#include "../c/hud.h"
#include "../c/kernel.h"
#include "../c/line.h"
#include "../c/metasprites.h"
#include "../c/movers.h"
#include "../c/objects.h"
#include "../c/playermove.h"
#include "../c/replaymenu.h"
#include "../c/terrain.h"

#define SIZE(type, n)        static_assert(sizeof(type) == (n), #type " has the wrong size")
#define AT(type, field, n)   static_assert(offsetof(type, field) == (n), #type "." #field " is in the wrong place")

/* work RAM */
SIZE(Body, 0x0C);
SIZE(Girl, 0x40);          AT(Girl, pose, 0x20);        AT(Girl, death, 0x3C);
SIZE(LineNode, 0x10);
SIZE(Line, 0x132);         AT(Line, chain, 0x100);      AT(Line, flags, 0x108);     AT(Line, budget, 0x12E);
SIZE(Lift, 0x20);          SIZE(Wave, 0x20);            SIZE(BridgeSet, 0x20);
SIZE(WaveRow, 6);          SIZE(Plank, 4);              SIZE(LoosePlank, 8);        SIZE(Bridge, 6);
SIZE(Object, 0x2A);        AT(Object, hooked, 0x18);    AT(Object, state, 0x20);
SIZE(Critter, 0x20);       AT(Critter, frame, 0x18);
SIZE(Water, 0x18);
SIZE(VramCopy, 7);
SIZE(Sprite, 4);
SIZE(List, 0x0E);
SIZE(FrameEntry, 4);

/* ROM */
SIZE(ObjectClass, 0x1E);   AT(ObjectClass, weight, 0x0E);   AT(ObjectClass, half_h, 0x18);
SIZE(CritterClass, 6);
SIZE(FieldHeader, 37);     AT(FieldHeader, water_level, 0x1B);  AT(FieldHeader, door, 0x21);
SIZE(SheetHeader, 6);      SIZE(Piece, 6);
SIZE(BoxSize, 2);

/* what the C takes for granted about the machine */
static_assert((char)-1 != 0 && sizeof(int) == 4 && sizeof(short) == 2, "int must have 32 bits");
static_assert((-1 >> 1) == -1, "right shifts must keep the sign");
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "little-endian processors only"
#endif
