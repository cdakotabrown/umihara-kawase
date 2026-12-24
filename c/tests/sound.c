/* $190A-$191F: the driver's handshake counter and pointer temporaries */
#include "test.h"
#include "../sound.h"
void apu_wait(u8 port, u8 value) {}           /* the harness has no sound CPU to answer */
TEST(0x1D87C9, sound_rom_addr, "", { u32 a = sound_rom_addr(RAM8(0x1917) | RAM16(0x1918) << 8); RAM16(0x1918) = a >> 8; })
TEST(0x1D80DA, sound_command, "190C-191F", { sound_command(); })
