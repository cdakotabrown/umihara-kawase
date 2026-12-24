#include "test.h"
#include "../placements.h"
#include "../critters.h"
#include "../kernel.h"
/* needs --deps objects,critters,kernel,terrain */
#define PLACE(addr) TEST(0x##addr, place_##addr, "0080-00AF", { \
    u16 slot = RAM16(0x0084); object_place(RAM16(0x0480 + slot * 2), RAM16(0x0080) & 1, RAM16(0x0082), slot); })
PLACE(81CF66) PLACE(81CF81) PLACE(81CFB2) PLACE(81CFC3) PLACE(81CFDB) PLACE(81D004) PLACE(81D03B) PLACE(81D068)
PLACE(81D073) PLACE(81D07C) PLACE(81D09D) PLACE(81D0B8) PLACE(81D0CE) PLACE(81D0D8) PLACE(81D0FA) PLACE(81D10B)
PLACE(81D126) PLACE(81D13E) PLACE(81D149) PLACE(81D15E) PLACE(81D169) PLACE(81D179)
