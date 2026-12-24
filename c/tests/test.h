/* c/tests/<area>.c: one TEST per ported routine, run by tools/functest.py.
 *   TEST(0x80E29E, vec_add, "0010-0013", { r->a = vec_add(r->a, r->x); })
 * The body adapts registers to the C call: r holds the registers at entry; what it leaves in r->a/x/y is only
 * compared if named in CHECK (r->check |= CHECK_A ...). WRAM is always compared, all 128 KiB, except the
 * task stacks and the ranges in the third argument (hex, inclusive, comma separated; "" for none). Only
 * exclude true scratch, and say why in a comment. */
#ifndef TEST_H
#define TEST_H
#include "../game.h"
typedef struct { u16 a, x, y, s, d; u8 dbr, p; int check; } Regs;
enum { CHECK_A = 1, CHECK_X = 2, CHECK_Y = 4, CHECK_C = 8, CHECK_Z = 16, CHECK_N = 32, CHECK_A8 = 64 };
typedef struct Test { u32 addr; const char *name, *ignore; void (*fn)(Regs *); struct Test *next; } Test;
void test_register(Test *t);
#define TEST(address, ident, ign, body) \
    static void t_##ident(Regs *r) body \
    __attribute__((constructor)) static void reg_##ident(void) { \
        static Test t = { address, #ident, ign, t_##ident }; test_register(&t); }
#endif
