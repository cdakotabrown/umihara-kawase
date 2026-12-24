/* Shared by all of the readable C: the game's memory as the 65816 sees it. */
#ifndef GAME_H
#define GAME_H
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

typedef uint8_t u8;   typedef int8_t s8;
typedef uint16_t u16; typedef int16_t s16;
typedef uint32_t u32; typedef int32_t s32;
/* 16 bits at any address: the game keeps some at odd ones */
#ifdef __GNUC__
typedef u16 u16_any __attribute__((aligned(1))); typedef s16 s16_any __attribute__((aligned(1)));
#else
typedef u16 u16_any; typedef s16 s16_any;
#endif

extern u8 wram[0x20000];          /* $7E0000-$7FFFFF; $0000-$1FFF is also visible in every bank */
extern u8 rom[0x100000];          /* LoROM image: bank n at n * $8000 */

/* fixed WRAM locations (little-endian host assumed): RAM16(0x0240), RAM8(0x12345) for $7F2345 */
#define RAM8(a)   (wram[a])
#define RAMS8(a)  (*(s8 *)&wram[a])
#define RAM16(a)  (*(u16_any *)&wram[a])
#define RAMS16(a) (*(s16_any *)&wram[a])
#define RAM_AT(type, a) ((type *)&wram[a])

/* ROM by CPU address: rom8(0x808000), rom16(0x9D8000). The 1 MiB repeats every 32 banks. */
static inline u8 rom8(u32 a) { return rom[(a >> 16 & 0x1F) << 15 | (a & 0x7FFF)]; }
static inline u16 rom16(u32 a) { return rom8(a) | rom8(a + 1) << 8; }
static inline s16 roms16(u32 a) { return (s16)rom16(a); }
static inline u32 rom24(u32 a) { return rom16(a) | (u32)rom8(a + 2) << 16; }

/* What test programs may leave out, or replace by their own. In the program itself (UMIHARA_PROGRAM, from the Makefile and
 * CMakeLists.txt) everything exists exactly once: Windows and macOS have no weak symbols of the ELF kind. */
#ifdef UMIHARA_PROGRAM
#define WEAK
#else
#define WEAK __attribute__((weak))
#endif

extern WEAK u8 sram[0x800];       /* battery RAM, $700000 (pc/host.c, or for tests replay.c, defines it) */

/* any CPU address, for data pointers that may be ROM, WRAM or battery RAM (no hardware registers).
 * OPEN_BUS: nothing answers, so the last byte on the bus stays there. The game does this when it uploads the arm's and hook's tiles
 * again after the replay menu while there are none ($FFFF): those DMAs find the high byte of `sta $420B` (in Mesen; a console
 * may differ). Nobody sees these tiles. */
enum { OPEN_BUS = 0x42 };
static inline u8 mem8(u32 a) {
    u8 b = a >> 16; u16 o = a;
    if (b == 0x7E || b == 0x7F) return wram[a - 0x7E0000];
    if (b == 0x70) return sram[o & 0x7FF];
    if (o < 0x2000) return wram[o];
    return o >= 0x8000 ? rom8(a) : OPEN_BUS;
}
static inline u16 mem16(u32 a) { return mem8(a) | mem8(a + 1) << 8; }

/* Arctangent of small / big (small <= big) for an eighth of a turn: 0-128. From func_808D00, for c/kernel.c and c/line.c.
 * Quirk: only right for big < 256. The divider takes 8 bits, so longer vectors give a wild index, and what the game takes
 * for an angle is a byte of its own program, or, past the bank's end, of low RAM. Play depends on it: enemies aim at a girl
 * more than 255 pixels away this way. */
#ifdef UMIHARA_PROGRAM
bool far_angle_known(u16 index);                      /* pc/assets.c: false = a pak does not have this one */
#else
static inline bool far_angle_known(u16 index) { (void)index; return true; }
#endif
static inline u8 arctangent(u16 small, u16 big) {
    u16 index = (u8)big ? (u16)(small << 8 | small >> 8) / (u8)big : 0xFFFF;
    if (index > 256 && !far_angle_known(index)) {     /* no vector in the game should get here: the angle as it should be */
        while (big > 255) { big >>= 1; small >>= 1; }
        index = (small << 8) / big;
    }
    u32 at = 0x808E05 + index;
    if (at >= 0x812000 && at < 0x818000) return 0x80; /* registers and open bus: probably the last byte on the bus */
    return mem8(at);
}

/* The original works so long here, in its code from..to, that a vblank can fall in the middle of a frame whose screen is
 * already declared ready. Only the comparison with it cares (pc/parity.c repeats that upload at the same place). */
#ifdef UMIHARA_PROGRAM
void host_long_work(u32 from, u32 to);
#else
static inline void host_long_work(u32 from, u32 to) { (void)from; (void)to; }
#endif

/* Loops whose end depends on the data call this once per turn. If a frame of the game's logic never ends, the program gives it
 * up and goes back a second (docs/state.md); the original freezes there, and so does this in a comparison with it. */
#ifdef UMIHARA_PROGRAM
void host_busy(void);
#else
static inline void host_busy(void) {}
#endif

/* Not in the original: instead of the title, play this field and nothing else, again and again, without its introduction (the stage editor,
 * umihara_headless --field). -1 = the whole game. host_field_over is told after each attempt. */
#ifdef UMIHARA_PROGRAM
extern int host_field_alone;
void host_field_over(bool cleared);
#else
enum { host_field_alone = -1 };
static inline void host_field_over(bool cleared) { (void)cleared; }
#endif

/* Not in the original: the program may mark a pad with this, one of the four low bits that are always 0 on a console's pad. Then up or down
 * let the line out and in although left or right is held too (reel in line.c). Recordings keep it in the bit that X would have. */
#ifdef UMIHARA_PROGRAM
enum { PAD_REEL = 0x0002 };
#else
enum { PAD_REEL = 0 };
#endif

/* writes to PPU/APU/DMA registers go through these (c/tests/harness.c just logs them) */
void hw_write8(u16 reg, u8 v);
void hw_write16(u16 reg, u16 v);
u8 hw_read8(u16 reg);
#endif
