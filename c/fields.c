/* Where fields come from and where their doors lead. The game's own loader is spread over $80AF87 (map),
 * $81EC81 (enemy/mover classes) and $808552 (field loop); this file gathers the data side of it. */
#include "fields.h"

/* $809071/$809089 without the "current field" part: headers are reached through a table of 64 pointers.
 * Unused ids point at field 0's header. */
const FieldHeader *field_header(u8 id) {
    u16 header = rom16(FIELD_TABLE + id * 2);
    return (const FieldHeader *)&rom[(0x01u << 15) | (header & 0x7FFF)];
}

/* $8085C6: the door you left through ($043B, the door index stored with the player) picks the next field */
u8 field_after_door(u8 id, int door) { return field_header(id)->door[door & 3]; }

/* $8085FB: once the 30 minutes are used up, the next door skips ahead: door 0 is followed (at most 64 times) until
 * the field whose door 0 ends the game */
u8 field_final_from(u8 id) {
    for (int i = 0; i < 64; i++) {
        u8 next = field_header(id)->door[0];
        if (next == FIELD_NONE) break;
        id = next;
    }
    return id;
}

/* The packer's 16-byte window format, as decoded by $808F34. A flag byte covers eight items, high bit first:
 *   0: one literal byte
 *   1: a byte nd; copy n+1 bytes starting d bytes after the window's write position (d = 15 is the last byte)
 *      n = 0: the count is the next byte; if that is 0 too, the 16-bit word after it; if that is 0, the end.
 * Returns the address after the data. The game unpacks through callbacks: $1000 cells to $7E4100, $2000 bytes of tilemap
 * to $7E2000, then $108 bytes to $7E5400 (tile count, and a bitmap of the theme's tiles the field needs). */
u32 field_unpack(u32 src, u8 *out) {
    u8 window[16] = {0};
    u8 *start = out;
    int at = 0;
    for (;;) {
        u8 flags = rom8(src++);
        for (int item = 0; item < 8; item++, flags <<= 1) {
            u8 v = rom8(src++);
            if (!(flags & 0x80)) {
                *out++ = window[at] = v;
                at = (at + 1) & 15;
                continue;
            }
            u32 count = v >> 4;
            if (!count) count = rom8(src++);
            if (!count) { count = rom16(src); src += 2; }
            if (!count || out - start > FIELD_UNPACKED_SIZE) return src;
            int from = (at + v) & 15;
            for (count++; count; count--) {
                *out++ = window[at] = window[from];
                at = (at + 1) & 15;
                from = (from + 1) & 15;
            }
        }
    }
}

/* The markers $80B03A looks for in a freshly unpacked map (64 x 64 cell ids) */
void field_scan_layout(const u8 *map, FieldLayout *out) {
    memset(out, 0, sizeof *out);
    for (int cell = 0; cell < MAP_W * MAP_H - 1; cell++) {
        int kind = map[cell], arg = map[cell + 1];
        if (kind < CELL_DOOR || kind > CELL_ACTOR_RIGHT) continue;
        if (kind == CELL_DOOR && arg) {
            int d = (arg - 1) & 3;
            out->door[d].present = true;
            out->door[d].x = cell % MAP_W;
            out->door[d].y = cell / MAP_W;
        } else if (kind != CELL_DOOR && !arg) {     /* argument 0: the player; otherwise an enemy slot, 7 = none */
            out->start_x = cell % MAP_W;
            out->start_y = cell / MAP_W;
            out->faces_right = kind == CELL_ACTOR_RIGHT;
        }
        cell++;
    }
}

/* func_828004: map cell -> world position in 1/64 pixel. Row 0 is 256 pixels down. */
void cell_to_position(u16 cell, u16 *x, u16 *y) {
    *x = (cell & 0x3F) * 8 * 64;
    *y = (cell >> 6 & 0x3F) * 8 * 64 + 256 * 64;
}
