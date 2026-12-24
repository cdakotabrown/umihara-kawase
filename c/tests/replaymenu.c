#include "test.h"
#include "../replaymenu.h"
#define SCRATCH "0080-008F"
TEST(0x82AE4F, box_draw, SCRATCH, { box_draw(r->a, (BoxSize){ r->x & 0xFF, r->x >> 8 }, r->y); })
TEST(0x82AEF6, menu_clear_next, SCRATCH, { menu_clear_next(); })
TEST(0x82ADD3, menu_new_keys, SCRATCH, { r->a = menu_new_keys(); r->check = CHECK_A; })
TEST(0x82ADDF, menu_upload, SCRATCH, { menu_upload(); })
TEST(0x82B1A2, text_print, SCRATCH, { r->x = text_print(r->x, r->y); r->check = CHECK_X; })
TEST(0x82B275, text_number4, SCRATCH, { r->x = text_number4(r->x, r->a); r->check = CHECK_X; })
