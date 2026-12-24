#include "test.h"
#include "../playermove.h"
/* scratch: $0080-$009F and $00C0-$00CF belong to the terrain and maths routines; $A0-$AB and $F8-$FF are the working
 * copies of the player's state and pad, dead once the routine returns */
#define SCRATCH "0080-00CF,00F8-00FF"
TEST(0x8090AF, player_init, SCRATCH, { player_init(); })
TEST(0x80972F, player_update, SCRATCH, { player_update(); })
TEST(0x809E43, player_store_pixels, "", { player_store_pixels(); })
TEST(0x80914E, player_touch_deadly, "", { player_touch_deadly(); })
TEST(0x8091D4, player_knock_down, "", { player_knock_down(r->a, r->y); })
TEST(0x809241, player_stun, "", { player_stun(r->a); })
