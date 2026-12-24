/* What caps.c may not invent, because the game cannot get there: with such values the original reads or writes through wild
 * pointers, and the C, which has arrays and structs there, does something else. Included by caps.c only. */

/* tests that cannot be repeated on changed states, and why */
static int skipped(u32 address) {
    if (address >= 0x81CF66 && address <= 0x81D179) return 1;       /* placing objects: check_leftovers.py place */
    if (address == 0x82AE4F) return 1;                              /* box_draw: check_menu.py, check_movers.py menu */
    if (address >= 0x828037 && address != 0x82821F && address <= 0x828593) return 1;    /* movers and their drawing: check_movers.py */
    if (address == 0x8090AF) return 1;                              /* field_unpack: its input is the ROM */
    return 0;
}

/* The registers of most routines are pointers, table indexes, counts or left over. These take plain numbers or positions in them. */
static int fixed_registers(u32 address) {
    static const u32 numbers[] = { 0x808C30, 0x808D00, 0x808F0C, 0x808F18, 0x80E820, 0x818858, 0x818800, 0x8188A6, 0x8188CF, 0x818924, 0x81D2C3, 0x81D397 };
    for (unsigned i = 0; i < sizeof numbers / sizeof *numbers; i++) if (numbers[i] == address) return 0;
    return 1;
}

/* bytes that always keep the value of one of the captures: pointers, table indexes and class numbers */
static int frozen(int a) {
    static const struct { int first, last; } keep[] = {
        { 0x0080, 0x0081 },                         /* parameters of several routines: column, row count, side */
        { 0x0084, 0x0085 }, { 0x008C, 0x0093 },     /* door tile; piece counts and pointers; the object or picture being handled */
        { 0x008A, 0x008B }, { 0x0094, 0x0097 }, { 0x00C0, 0x00C3 },     /* sprite slot, tile and palette pointers */
        { 0x0236, 0x0237 }, { 0x027C, 0x027F },     /* ends of the two lists of sprites */
        { 0x025B, 0x025B },                         /* field number */
        { 0x0262, 0x026A },                         /* recording and demo script */
        { 0x0271, 0x0271 },                         /* title menu line, high byte */
        { 0x043A, 0x043B }, { 0x04C2, 0x04C9 },     /* door she goes through; the doors' tiles */
        { 0x02F2, 0x02F3 },                         /* end of the queue of video memory transfers */
        { 0x0410, 0x0413 }, { 0x0421, 0x0421 },     /* her size; her picture, high byte */
        { 0x0440, 0x0441 }, { 0x0450, 0x0451 }, { 0x0460, 0x0461 }, { 0x0470, 0x0470 },     /* slot 0 is the fixed terrain: all 0 */
        { 0x0480, 0x049F }, { 0x0660, 0x067F },     /* classes of the field's objects and movers, and their records */
        { 0x0600, 0x0601 }, { 0x060C, 0x060D },     /* the line's node count; the object it holds */
        { 0x0615, 0x0615 },                         /* landing timer, high byte */
        { 0x06FC, 0x06FF },                         /* ends of two pools */
        { 0x1900, 0x19FF },                         /* the sound driver's lists */
        { 0x1D00, 0x1FFF },                         /* stacks and tasks */
        { 0x5200, 0x53FF },                         /* past the end of the map */
        { 0x5400, 0x547F }, { 0x8000, 0x9FFF },     /* where the sprites' tiles and pictures are */
    };
    for (unsigned i = 0; i < sizeof keep / sizeof *keep; i++) if (a >= keep[i].first && a <= keep[i].last) return 1;
    if (a >= 0x0800 && a < 0x09F8) {                /* objects: size, picture, class, slot, partner objects */
        int f = (a - 0x0800) % 42; return (f >= 0x10 && f < 0x14) || f == 0x1D || f == 0x1A || f == 0x1B || f == 0x1E || f == 0x1F || (f >= 0x24 && f < 0x28); }
    if (a >= 0x0A00 && a < 0x0B80) { int f = (a - 0x0A00) % 32; return (f >= 0x10 && f < 0x14) || f == 0x16 || f == 0x17 || f == 0x19; }
    return 0;
}

/* A value of the captured state is always possible, so each rule looks at changed values only. */
static const State *base;
#define B(a) (*(const u16 *)&base->wram[a])
static int in(int a, int first, int last) { return W(a) == B(a) || ((s16)W(a) >= first && (s16)W(a) <= last); }
static int position(int a) { return (W(a) == B(a) || W(a) < 0x8000) && (W(a + 2) == B(a + 2) || (W(a + 2) >= 0x3000 && W(a + 2) < 0xC800)); }     /* 1/64 pixel; the map's top is 0x4000 */
static int speed(int a) { return in(a, -0x400, 0x400); }                    /* 16 pixels a frame */
static int near(int a, int b) {                                             /* two points that a piece of line connects */
    if (W(a) == B(a) && W(b) == B(b) && W(a + 2) == B(a + 2) && W(b + 2) == B(b + 2)) return 1;
    return W(a) < 512 && W(b) < 512 && W(a + 2) < 576 && W(b + 2) < 576 && abs(W(a) - W(b)) <= 240 && abs(W(a + 2) - W(b + 2)) <= 240;
}
static int within(int a, int b, int most) {                                 /* two points that are always this close */
    if (W(a) == B(a) && W(b) == B(b) && W(a + 2) == B(a + 2) && W(b + 2) == B(b + 2)) return 1;
    return abs(W(a) - W(b)) <= most && abs(W(a + 2) - W(b + 2)) <= most;
}

static int line_possible(void) {                            /* the line is out: a chain of short pieces */
    enum { HOOK = 0x0500, EYE = 0x0510 };
    int n = W(0x0600) / 16, end = HOOK + 16 * (n + 1);
    if (W(HOOK + 8) != B(HOOK + 8) && W(HOOK + 8) & 0xF803) return 0;       /* the hook is no corner; its angle is a multiple of 4 */
    if (W(end + 8) != B(end + 8) && W(end + 8) & 0x3FFF) return 0;          /* nor is the player */
    if (!near(HOOK, EYE)) return 0;
    for (int i = 0; i <= n + 1; i++) {
        int a = HOOK + 16 * i;
        if (i > 1 && i <= n && W(a + 8) != B(a + 8) && (!(W(a + 8) & 0x8000) || W(a + 8) & 0x080F)) return 0;
        if (i > 0 && i <= n && !near(a, a + 16)) return 0;
        if (!near(a, a + 4) || !within(a, a + 4, 32)) return 0;             /* nothing moves far in a frame */
        if (i > 1 && i <= n && !within(a, a + 12, 2)) return 0;             /* a node is beside its corner */
    }
    if (!in(0x0602, 0, 0x200) || !in(0x0616, 0, 0x3FF)) return 0;           /* length; rod's angle, 1024 = a full turn */
    return W(0x0604) == B(0x0604) || (W(0x0604) >= 0x7F80 && W(0x0604) <= 0x8068);      /* length at rest; reeled in past nothing with a creature on the hook, which may be gone since */
}

static int possible(u32 address, const State *from) {
    base = from;
    if (address == 0x80C21A) now.a = W(0x0608);             /* called with the line's flags in A, */
    if (address == 0x819AC3) now.a = W(now.x);              /* the object's */
    if (address == 0x80E820) for (int k = 0; k < 16; k += 4) if ((now.a >> k & 15) > 9) return 0;       /* decimal */
    if (address == 0x80DDE9 && !near(0x0088, 0x008C)) return 0;
    if (address == 0x80B86E && !(near(0x0088, 0x008C) && in(0x0088, 0, 255) && in(0x008C, 0, 255))) return 0;
    if (!position(0x00A4) || !speed(0x00A8) || !speed(0x00AA)) return 0;                                /* body in motion */
    if (!position(0x0404) || !speed(0x0408) || !speed(0x040A) || !in(0x040C, 0, 511) || !in(0x040E, 0, 575)) return 0;
    if (!in(0x0232, 0, 0x100) || !in(0x0234, 0, 0x100)) return 0;           /* frames up or down has been held */
    for (int k = 2; k < 16; k += 2) if (!in(0x0440 + k, -8, 8) || !in(0x0450 + k, -0x200, 0x200) || !in(0x0460 + k, -0x200, 0x200)) return 0;    /* platforms */
    for (int o = 0x0800; o < 0x09F8; o += 42) {
        if (W(o + 0x1A) == 0xD7DC && !(in(o + 0x22, 0, 12) && !(W(o + 0x22) & 1))) return 0;    /* tadpole: its round, see objects/mut_obj.c */
        if (!(W(o) & 0x8000) && W(o) != B(o)) return 0;                     /* nothing writes to a free slot */
        if (!position(o + 4) || !speed(o + 8) || !speed(o + 10) || !in(o + 0x1C, 0, 0xFFF)) return 0;
    }
    for (int o = 0x0A00; o < 0x0B80; o += 32) {
        if (!(W(o) & 0x8000) && W(o) != B(o)) return 0;
        if (!position(o + 4) || !speed(o + 8) || !in(o + 10, -0x1FFF, 0x1FFF)) return 0;
    }
    if (address >= 0x819A88 && address < 0x81CB6D && W(0x90) < 0x2000 && !(W(W(0x90)) & 0x8000) && W(W(0x90)) != B(W(0x90))) return 0;
    if (W(0x062A) & 0x8000 && !(in(0x0622, 0, 0x23FF) && in(0x0624, -0x200, 0x23FF) && in(0x0626, -0x60, 0x60) && in(0x0628, -0x60, 0x60))) return 0;   /* torn-off hook */
    if (W(0x0518) != B(0x0518) && W(0x0518) & 0xB8FF) return 0;     /* the hook's eye is no corner (but see line.c) */
    if (!within(0x0618, 0x040C, 64)) return 0;              /* tip of the rod */
    return !(W(0x0608) & 0x8000) || line_possible();
}
