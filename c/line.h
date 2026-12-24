/* The elastic fishing line: a chain of nodes from the hook to the player that bends around terrain corners.
 * See docs/line.md. */
#ifndef LINE_H
#define LINE_H
#include "game.h"

typedef struct {            /* 16 bytes; positions are map pixels, 0-511 */
    s16 x, y;               /* where the line passes (a free pixel next to the corner) */
    s16 prev_x, prev_y;     /* the same, last frame */
    u16 flags;              /* NODE_*; in the hook the low byte is its angle, 256 = full turn, multiples of 4 */
    u16 length;             /* pixels to the next node */
    s16 anchor_x, anchor_y; /* the solid pixel it bends around / the hook is stuck in */
} LineNode;

enum {
    NODE_VALID = 0x8000,        /* a line node (never set in the hook) */
    NODE_MOVED = 0x4000,        /* moved this frame: the segments touching it are re-examined */
    NODE_TURN = 0x2000,         /* which way the line turns here (sign of the cross product) */
    NODE_BESIDE = 0x1000,       /* the node is left/right of its corner pixel, not above/below */
    NODE_SLOT = 0x0700,         /* platform slot (0 = fixed terrain) that owns the anchor pixel */
    NODE_KIND = 0x00C0,         /* one of the three below */
    NODE_BENT = 0x0000,         /*   second of a pair, or a corner already turned past 45 degrees */
    NODE_PIVOT = 0x0080,        /*   first side of a corner; becomes a pair once the line swings past 45 degrees */
    NODE_PAIRED = 0x00C0,       /*   the next node sits on the other side of the same corner pixel */
    NODE_HINT = 0x0020,         /* a corner vanished here: the next bend must turn as NODE_HINT_TURN says */
    NODE_HINT_TURN = 0x0010,
};

typedef struct {            /* $0500-$0631 */
    LineNode node[16];      /* 0 = hook, 1 = hook's eye (12 pixels behind it), 2.. = corners, segments + 1 = player */
    u16 chain;              /* 16 * number of segments: byte offset of the last node before the player */
    u16 length;             /* pixels from the eye to the player, along the line */
    u16 rest;               /* $8000 + rest length; length beyond it is stretch and pulls the player */
    u8 reel_key, pad607;    /* low 5 bits: direction pad * 2 + on ground; high 3: frames held (saturates) */
    u16 flags;              /* LINE_* */
    u16 step_frac;          /* diagonal flight: fraction of a pixel step, /256 */
    u16 target;             /* 0, or $0800.. = object the hook is in; $8000 + pointer to x, y in 1/8 pixel */
    u16 target_weight;      /* pull of the hooked object, set by its owner */
    s16 grab_x, grab_y;     /* hook relative to that object */
    u16 catch_timer;        /* the object is being landed (owned by the object code) */
    u16 rod_angle, rod_x, rod_y;    /* owned by the player drawing code */
    u16 cast_anim;          /* frames since the cast, up to 32 */
    u16 reel_anim;          /* frames the rest length has been changing */
    u16 strain;             /* pixel-frames of stretch beyond 60; the line snaps at 64 */
    u16 loose_x, loose_y;   /* the torn-off hook, falling: 1/16 pixel */
    s16 loose_vx, loose_vy; /* 1/16 pixel per frame */
    u16 loose_angle;        /* $8000 = active, low byte = angle */
    s16 loose_spin;         /* angle units per frame, decays by 1 per frame */
    u16 budget;             /* retries left before the line is given up as untraceable */
    u16 cast_pad;           /* pads held when the button was pressed */
} Line;
#define line (*RAM_AT(Line, 0x0500))

enum {
    LINE_OUT = 0x8000, LINE_HOOKED = 0x4000, LINE_FLYING = 0x2000,
    LINE_STATE = 0xE000,        /* OUT alone = coming back, OUT+FLYING = cast, OUT+HOOKED = attached */
    LINE_PRESSED = 0x1000,      /* the button was pressed again and is still held: cast when possible */
    LINE_TORN = 0x0800,         /* the hook has come off: draw the falling one, no more catching */
    LINE_CARRIED = 0x0400,      /* a platform moved the hook this frame */
    LINE_CUT = 0x0200,          /* cut or crushed by terrain this frame */
    LINE_LOST = 0x0100,         /* a conveyor carried the hook off the map */
    LINE_FORBIDDEN = 0x0080,    /* set by the player code (hurt, leaving): let go */
    LINE_DIR = 0x0007,          /* flight direction, then the side the hook is stuck to: 0 = right, 2 = down, 4 = left, 6 = up */
};

/* what a platform slot does to the line ($0470 + slot); the first is never set by the game */
enum { SLOT_CUTS_LINE = 0x01, SLOT_NO_HOOK = 0x20 };

enum { LINE_MOST_TURNS = 4000 };            /* line.c, endless() */
extern unsigned line_turns;                 /* taken by the last line_update; for tests */

typedef struct { s16 x, y; } Point;
typedef struct { Point at; u16 angle, frame; } LoosePose;

void line_init(void);
void line_state(void);                      /* one frame while the line is out */
bool line_update(int bearing);              /* false = the line could not be traced and must vanish */
bool line_clear(Point from, Point to, Point *hit);
bool loose_hook_update(LoosePose *pose);
void loose_hook_tear(void);
void loose_hook_fling(void);
s16 scale_to_length(s16 v, u16 new_length, u16 old_length);
#endif
