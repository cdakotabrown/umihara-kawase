/* The replay menu: windows and text first, then the pages and commands made of them. Everything is drawn into a copy of the 16 x 8 tile screen at $7E5400 which is
 * uploaded each frame; $7E5500 holds the screen that is to appear, from which boxes and scrolling uncover it. */
#include "replaymenu.h"
#include "hud.h"
#include "replay.h"
#include "view.h"

#define cell(at)      RAM16(MENU_SCREEN + (u16)(at))
#define next_cell(at) RAM16(MENU_NEXT + (u16)(at))
enum { MENU_VRAM = 0x0308, TILE_DIGIT = 0x90, TILE_BASE = 0x3000 /* priority, palettes 4-7 */ };

/* func_82ADDF: the BG3 map is 32 tiles wide, so the 8 rows are 8 transfers */
void menu_upload(void) {
    for (int row = 0; row < 8; row++) vram_queue_add(0x7E0000 | (MENU_SCREEN + row * MENU_ROW), MENU_VRAM + row * 32, MENU_ROW);
}

/* func_82AD8F: show the screen, wait a frame, and let the direction keys repeat */
void menu_frame(void) {
    enum { FIRST = 30, NEXT = 3 };
    menu_keys_before = pad1_held;
    menu_upload();
    yield_frame();                              /* the original also saves $80-$8F, which other tasks use */
    if (!(pad1_held & BTN_DPAD)) { menu_repeat = FIRST; return; }
    if (--menu_repeat) return;
    menu_keys_before &= ~(pad1_held & BTN_DPAD);
    menu_repeat = NEXT;
}

/* func_82ADD3 */
u16 menu_new_keys(void) { return ~menu_keys_before & pad1_held; }

/* func_82AEF6 */
void menu_clear_next(void) { memset(&next_cell(0), 0, MENU_BYTES); }

/* func_82AE4F: tiles $88-$8F are the corners and edges; the inside is left alone */
void box_draw(u16 at, BoxSize size, u16 attr) {
    attr |= TILE_BASE;
    u16 right = (size.columns - 1) * 2, bottom = (size.rows - 1) * MENU_ROW;
    for (int i = 2; i < right; i += 2) { cell(at + i) = 0x89 | attr; cell(at + bottom + i) = 0x8C | attr; }
    for (int i = MENU_ROW; i < bottom; i += MENU_ROW) { cell(at + i) = 0x8E | attr; cell(at + right + i) = 0x8F | attr; }
    cell(at) = 0x88 | attr;          cell(at + right) = 0x8A | attr;
    cell(at + bottom) = 0x8B | attr; cell(at + bottom + right) = 0x8D | attr;
}

/* func_82AF07: a box grows from its middle by one tile per side and frame, uncovering the next screen. X = size */
void box_open(u16 at, BoxSize size, u16 attr) {
    u16 last = at + (size.rows - 1) * MENU_ROW + (size.columns - 1) * 2;
    u16 b = at + (size.columns & ~1) + (size.rows & ~1) * 16;       /* bottom right and top left tile of the first box */
    u16 a = b - (MENU_ROW + 2);
    if (size.rows & 1) b += MENU_ROW;
    if (size.columns & 1) b += 2;
    for (;;) {
        BoxSize now = { ((b - a) >> 5 & 7) + 1, ((b - a) >> 1 & 15) + 1 };
        box_draw(a, now, attr);
        for (int r = 1; r < now.rows - 1; r++)
            for (int c = 1; c < now.columns - 1; c++) cell(a + r * MENU_ROW + c * 2) = next_cell(a + r * MENU_ROW + c * 2);
        menu_frame();
        bool grown = false;
        if ((a ^ at) & 0x1E)   { a -= 2;        grown = true; }
        if ((a ^ at) & 0xE0)   { a -= MENU_ROW; grown = true; }
        if ((b ^ last) & 0x1E) { b += 2;        grown = true; }
        if ((b ^ last) & 0xE0) { b += MENU_ROW; grown = true; }
        if (!grown) return;
    }
}

/* func_82B00A, func_82B022: one tile less on both sides */
static void narrow(u16 *at, BoxSize *s) {
    if (s->columns) { *at += 2; s->columns -= s->columns == 1 ? 1 : 2; }
}
static void flatten(u16 *at, BoxSize *s) {
    if (s->rows) { *at += MENU_ROW; s->rows -= s->rows == 1 ? 1 : 2; }
}
/* func_82AFFB: >= 0 = at least as wide as high */
static int width_over_height(BoxSize s) { return (s.columns & 0xFE) - (s.rows & 0xFE); }

/* func_82B03E: the box shrinks, the longer side first, uncovering the next screen around it */
void box_close(u16 at, BoxSize size, u16 attr) {
    do {
        if (width_over_height(size) >= 0) {
            narrow(&at, &size);
            if (width_over_height(size) < 0) flatten(&at, &size);
        } else {
            flatten(&at, &size);
            if (width_over_height(size) > 0) narrow(&at, &size);
        }
        if (size.rows >= 2 && size.columns >= 2) box_draw(at, size, attr);
        u16 end = at + ((size.rows * 16 | size.columns) & 0xFF) * 2;
        u16 top = at & 0xE0, left = at & 0x1E, below = end & 0xE0, right = end & 0x1E;
        /* only the strips just outside are copied: the rest was uncovered in earlier frames */
        if (top)   memcpy(&cell(top - MENU_ROW), &next_cell(top - MENU_ROW), MENU_ROW);
        if (left)  for (int r = 0; r < 8; r++) cell(left - 2 + r * MENU_ROW) = next_cell(left - 2 + r * MENU_ROW);
        if (below) memcpy(&cell(below), &next_cell(below), MENU_ROW);
        if (right) for (int r = 0; r < 8; r++) cell(right + r * MENU_ROW) = next_cell(right + r * MENU_ROW);
        menu_frame();
    } while (size.rows && size.columns);
}

/* func_82B113: the next screen slides in from below, a row per frame. (The original goes through $C0-$DF.) */
void menu_scroll_in(void) {
    for (int covered = 7; covered >= 0; covered--) {
        memcpy(&cell(covered * MENU_ROW), &next_cell(0), (8 - covered) * MENU_ROW);
        menu_frame();
    }
}

/* $82B167: the old screen is pushed out at the bottom while the next one appears behind it, top row first */
void menu_scroll_out(void) {
    for (int rows = 1; rows <= 8; rows++) {
        memmove(&cell(rows * MENU_ROW), &cell((rows - 1) * MENU_ROW), (8 - rows) * MENU_ROW);
        memcpy(&cell((rows - 1) * MENU_ROW), &next_cell((rows - 1) * MENU_ROW), MENU_ROW);
        menu_frame();
    }
}

static void put(u16 *at, u16 tile) { cell(*at) = tile; *at += 2; }

/* func_82B275: four places, leading zeros suppressed (skipped positions keep what they showed, since tile 0 is drawn) */
u16 text_number4(u16 at, u16 value) {
    static const u16 unit[3] = { 1000, 100, 10 };                   /* $82B26F */
    bool started = false;
    for (int i = 0; i < 3; i++, value %= unit[i - 1]) {
        int digit = value / unit[i];
        started |= digit != 0;
        put(&at, (started ? TILE_DIGIT | digit : 0) | text_attr);
    }
    put(&at, TILE_DIGIT | value | text_attr);
    return at;
}

/* func_82B2C0: two places, left-justified */
u16 text_number2(u16 at, u8 value) {
    if (value >= 10) put(&at, TILE_DIGIT | value / 10 | text_attr);
    put(&at, TILE_DIGIT | value % 10 | text_attr);
    if (value < 10) put(&at, 0);
    return at;
}

/* func_82B1A2: prints a string from bank $82 (or RAM, for names) at a screen offset; returns the offset after it */
u16 text_print(u16 at, u16 text) {
    enum { TILE_DOT = 0x9A };
    for (;;) {
        u8 c = mem8(0x820000 | text++);
        if (c < 0x80) {
            if (c != 0x01) {
                u16 tile = (c >= 0x60 ? c + 0x30 : c) | text_attr;
                if ((tile & 0xFF) == TILE_DOT) tile |= 0x3C00;      /* always in palette 7 */
                cell(at) = tile;
            }
            at += 2;
        } else if (c < TXT_NUMBER2)    at = text_number4(at, text_args[c & 7]);
        else if (c < TXT_STRING_AT)    at = text_number2(at, text_args[c & 7]);
        else if (c < TXT_STRING_PTR)   at = text_print(at, 0xE0 + (c & 7) * 2);
        else if (c < TXT_COLOUR)       at = text_print(at, text_args[c & 7]);
        else if (c == TXT_END)         return at;
        else if (c == TXT_GOTO)        at = mem8(0x820000 | text++) * 2;
        else if (c == TXT_NEW_LINE)    at = (at & 0xFF00) | ((at + MENU_ROW) & 0xE0);
        else text_attr = TILE_BASE | (c & 3) << 10 | (c & 4) << 12;     /* palette, and mirrored for bit 2 */
    }
}

/* func_82B303 (keys $A080: B, Select or A), func_82B30B ($A081), func_82B2FB ($B001: B, Select or Start): a message in a
 * box, until one of `keys` is pressed. Bit 0 of keys: a question, so A or Start beeps "confirm" and B stays silent. A message is: screen offset, size, attribute (words), then text.
 * Afterwards the page it covered is drawn again and the box closes over it. Returns the key. */
u16 message_box(u16 message, u16 keys, void (*page_below)(void)) {
    enum { CURSOR = 0x8C };
    u32 m = 0x820000 | message;
    u16 at = mem16(m), packed = mem16(m + 2), attr = mem16(m + 4);
    BoxSize size = { packed & 0xFF, packed >> 8 };
    menu_clear_next();
    text_print(MENU_BYTES, message + 6);                            /* offsets from $100 = the next screen */
    box_open(at, size, attr);
    u16 arrow = at + ((size.rows * 16 + size.columns) & 0xFF) * 2 - 0x24, pressed;
    int frame = 0;
    do {                                                            /* blinks in the frame's bottom edge */
        cell(arrow) = (++frame & 8 ? CURSOR : CURSOR ^ 0x11) | attr;
        menu_frame();
        pressed = menu_new_keys();
    } while (!(pressed & keys & ~1));
    if (!(keys & 1))                                sound_effect(SFX_CURSOR);
    else if (!(pressed & (BTN_B | BTN_SELECT)))     sound_effect(SFX_CONFIRM);
    menu_clear_next();
    page_below();
    box_close(at, size, attr);
    return pressed;
}

/* func_82B4B8: the visible part of a list, and "more" marks in the frame above and below it */
void list_draw(ListRow row, bool next_screen) {
    u16 at = list.origin + (next_screen ? MENU_BYTES : 0);
    if (!list.no_arrows) {
        cell(at - MENU_ROW) = list.top ? 0x309C : 0;
        cell(at + list.rows * MENU_ROW) = list.count - list.top > list.rows ? 0x309D : 0x308C;
    }
    for (int i = 0; i < list.rows; i++) {
        u16 line_at = ((next_screen ? MENU_BYTES : 0) | list.origin) + 2 + i * MENU_ROW;
        if ((u8)list.top + i < list.count) row((u8)list.top + i, line_at);
        else text_print(line_at, 0xBDCE);                           /* blanks */
    }
}

/* func_82B3F8 (func_82B3EA first sets the usual place: origin $42, 5 rows): move the cursor until A or B/Select.
 * Returns the chosen index or -1. The caller keeps cursor and top for next time.
 * Quirk: the blink counter is also the first number of the texts, so after scrolling it goes on from the field number in
 * the last row drawn. */
int list_choose(ListRow row) {
    enum { CURSOR = 0x3040 };
    u16 *frame = &text_args[0];
    *frame = 0;
    list_draw(row, false);
    for (;;) {
        ++*frame;
        u16 at = list.origin + (list.cursor - list.top) * MENU_ROW;
        cell(at) = *frame & 8 ? 0 : CURSOR;
        menu_frame();
        cell(at) = 0;
        u16 keys = menu_new_keys();
        int to = list.cursor + (keys & BTN_DOWN ? 1 : keys & BTN_UP ? -1 : 0);
        if (to >= list.count) to = list.count - 1;
        if (to < 0) to = 0;
        if (to != list.cursor) {
            list.cursor = to;
            *frame = 0;
            sound_effect(SFX_CURSOR);
        }
        if (list.cursor < list.top)                       { list.top--; list_draw(row, false); }
        else if (list.cursor - list.top >= list.rows)     { list.top++; list_draw(row, false); }
        if (keys & (BTN_B | BTN_SELECT)) return -1;
        if (keys & BTN_A) { sound_effect(SFX_CONFIRM); return list.cursor; }
    }
}

/* ---- lists as the pages use them ---------------------------------------------------------------------------- */

/* Kept while other pages are shown: a list's cursor, with its first visible row in the high byte */
#define main_cursor    RAM16(0x5600)
#define recent_cursor  RAM16(0x5602)
#define saved_cursor   RAM16(0x5604)
#define name_cursor    RAM16(0x5606)    /* see NameCursor */
#define menu_mode      RAM16(0x5608)
enum { MODE_SAVED_PAGE = 0x4000, MODE_FIELD_NUMBERS = 0x8000 };    /* the second only counts with the first */
#define page_kind      RAM16(0x560A)    /* bit 15 = from the title: has the REPLAY line; low bits = lines */
/* counted by take_count and sram_count */
#define takes_in_ring  RAM16(0x0274)
#define saved_end      RAM16(0x0270)    /* first free byte of battery RAM */
#define saved_count    RAM16(0x0272)

enum { TEXT_BACK = 0xBDDD, PAGE_ATTR = 0x1000 };
static const BoxSize WHOLE_SCREEN = { 8, 16 };

/* func_82B52B */
static void list_restore(u16 saved, u16 count) {
    list.cursor = saved & 0xFF;
    list.top = saved >> 8;
    list.count = count;
}
static u16 list_position(void) { return list.top << 8 | list.cursor; }

/* first part of func_82B3EA and $82B4AA */
static void list_usual_place(void) {
    list.origin = 0x42;
    list.rows = 5;
    list.no_arrows = 0;
}

/* The page is on the next screen; the one shown now leaves at the bottom. How every page is left. */
static void go_back_to(void (*page_draw)(void)) {
    menu_clear_next();
    page_draw();
    menu_scroll_out();
}
static bool said_no(u16 key) { return key & (BTN_B | BTN_SELECT); }

enum { KEYS_MESSAGE = BTN_B | BTN_SELECT | BTN_A, KEYS_QUESTION = KEYS_MESSAGE | 1,
       KEYS_DELETE = BTN_B | BTN_SELECT | BTN_START | 1 };         /* A will not do for deleting */

/* ---- the first page -------------------------------------------------------------------------------------- */

/* $82B566: strings at $82B578 (without REPLAY) and $82B580 */
static void main_page_row(u16 index, u16 at) {
    text_print(at, rom16((page_kind & 0x8000 ? 0x82B580 : 0x82B578) + index * 2));
}

/* func_82B58A */
static void main_page_list(void) {
    list.origin = 0x42;
    list.rows = page_kind & 0x7FFF;
    list.no_arrows = 0xFFFF;
    list_restore(main_cursor, list.rows);
}

/* func_82B53D: draw it as the next screen */
void main_page_draw(void) {
    main_page_list();
    box_draw(MENU_BYTES + MENU_ROW, (BoxSize){ page_kind & 0x8000 ? 7 : 6, 16 }, PAGE_ATTR);
    text_print(MENU_ROW, 0xBD90);       /* the title. The text starts with its own position */
    list_draw(main_page_row, true);
}

/* $82B5A7: line 0 is EXIT; a chosen recording ends the menu */
void main_page_run(void) {
    main_page_draw();
    menu_scroll_in();
    for (;;) {
        main_page_list();
        int chosen = list_choose(main_page_row);
        main_cursor = list_position();
        if (chosen <= 0) break;
        if (page_kind & 0x8000) {
            static void (*const command[])(void) = { 0, command_replay, command_save, command_rename, command_delete };   /* $82B5E4 */
            command[chosen]();
            if (menu_result & 0x8000) return;
        } else {
            static void (*const command[])(void) = { 0, command_save, command_rename, command_delete };                   /* $82B5DE */
            command[chosen]();
        }
    }
    menu_clear_next();
    menu_scroll_out();
}

/* ---- in a replay: stop it? ------------------------------------------------------------------------------- */

/* $82B60E */
static void stop_page_row(u16 index, u16 at) { text_print(at, rom16(0x82B615 + index * 2)); }

/* func_82B619 */
static void stop_page_list(void) {
    list.origin = 0x62;
    list.rows = 2;
    list.no_arrows = 0xFFFF;
    list_restore(main_cursor, 2);
}

/* func_82B5EE */
static void stop_page_draw(void) {
    stop_page_list();
    box_draw(MENU_BYTES + 2 * MENU_ROW, (BoxSize){ 4, 16 }, PAGE_ATTR);
    text_print(MENU_BYTES, 0xBDB9);
    list_draw(stop_page_row, true);
}

/* $82B635: go on, or stop watching */
static void stop_page_run(void) {
    enum { STOP = 1, ASK_STOP = 0xC130 };
    stop_page_draw();
    menu_scroll_in();
    stop_page_list();
    for (;;) {
        int chosen = list_choose(stop_page_row);
        main_cursor = list_position();
        menu_result = 0;
        if (chosen != STOP) break;
        if (!said_no(message_box(ASK_STOP, KEYS_QUESTION, stop_page_draw))) { menu_result = 0xFFFF; break; }
    }
    menu_clear_next();
    menu_scroll_out();
}

/* ---- the recordings as text ------------------------------------------------------------------------------ */

/* What the strings of a recording refer to. Set before printing one; several messages rely on what an earlier routine left. */
#define arg_field   text_args[0]                /* number shown for the field */
#define arg_size    text_args[1]                /* bytes in battery RAM; in the saved list perhaps the field instead */
#define arg_name    RAM_AT(u8, 0x00E4)          /* 8 characters and an end mark */
#define arg_line    text_args[7]                /* a whole line of the list, quoted in a message */
enum { NAME_LENGTH = 8, FILE_HEAD = 12, FILE_NAME = 4, TAKE_HEAD = 4 };

/* what is being saved or renamed */
#define typed_name  RAM_AT(u8, 0x5700)
#define file_size   RAM16(0x5708)
#define file_what   RAM16(0x570A)
#define file_index  RAM16(0x570C)               /* of the attempt to save, 0 = latest */

static void name_as_text(u8 *text, const u8 *name) {
    memcpy(text, name, NAME_LENGTH);
    text[NAME_LENGTH] = text[NAME_LENGTH + 1] = TXT_END;
}

/* func_82B6C0: one of the 8 strings in a table, which differ in the icon at the end: its colour tells how the attempt ended
 * (missed, cleared, unfinished), its shape whether the field's theme is one of 4-7. Also sets the field's number. */
static u16 recording_text(u32 table, u16 what) {
    arg_field = stage_number_of(what & TAKE_FIELD);
    bool other_theme = stage_word_of(what & TAKE_FIELD, STAGE_THEME) & 4;
    int variant = other_theme << 2 | (what & TAKE_CLEARED ? 2 : 0) | (what & TAKE_UNFINISHED ? 1 : 0);
    return rom16(table + 2 * variant);
}

/* func_82B793: "NAME  size icon", or the field in place of the size if the saved page is switched to that */
static u16 file_text(u16 size, u16 what) {
    enum { FIELDS = MODE_SAVED_PAGE | MODE_FIELD_NUMBERS };
    arg_size = (menu_mode & FIELDS) == FIELDS ? stage_number_of(what & TAKE_FIELD) : size;
    return recording_text(0x82B7B4, what);
}

/* func_82B3A5, func_82B3DB: "FREE  n" in the page's frame */
static void print_free(u16 at, u16 bytes) {
    text_args[0] = bytes;
    text_print(at, 0xBDC3);
}
static u16 ring_free(void) {
    enum { OLDEST = 0xAFFC, NEWEST = 0xAFFE, RING = 0xB000, EMPTY_TAKE = 6 };
    u16 end = RAM16(RING + ((RAM16(NEWEST) + 2) & 0x7FE));          /* of the newest take, if there is anything in it */
    if (end == NOWHERE) end = RAM16(NEWEST) + EMPTY_TAKE;
    return (RAM16(OLDEST) - end) & 0x7FF;
}

/* ---- page: the latest attempts --------------------------------------------------------------------------- */

/* func_82B6A5: the text for an attempt, 0 = latest. t->what is negative for the lines between games. */
static u16 recent_text(u16 how_far_back, Take *t) {
    take_find(how_far_back, t);
    if (t->what & TAKE_NEW_GAME) return 0xBE37;                     /* a dividing line */
    arg_size = t->length - TAKE_HEAD + FILE_HEAD;                   /* what it would take in battery RAM */
    return recording_text(0x82B6E7, t->what);
}

/* $82B6A2 */
static void recent_row(u16 index, u16 at) {
    Take t;
    text_print(at, index == 0 ? TEXT_BACK : recent_text(index - 1, &t));
}

/* func_82B6F7 */
static void recent_page_list(void) { list_restore(recent_cursor, takes_in_ring + 1); }

/* func_82B675 */
void recent_page_draw(void) {
    menu_clear_next();
    recent_page_list();
    box_draw(MENU_BYTES, WHOLE_SCREEN, PAGE_ATTR);
    text_print(MENU_BYTES, 0xBD9A);
    print_free(MENU_BYTES + 0x24, ring_free());
    list_usual_place();
    list_draw(recent_row, true);
}

/* func_82B704 */
static void recent_page_show(void) {
    recent_cursor = 0;
    menu_mode &= ~MODE_SAVED_PAGE;
    recent_page_draw();
    menu_scroll_in();
}

/* func_82B71E: how far back the chosen attempt is, or negative to leave */
static int recent_page_choose(void) {
    recent_page_list();
    list_usual_place();
    int chosen = list_choose(recent_row);
    recent_cursor = list_position();
    return chosen - 1;
}

/* ---- page: the files in battery RAM ---------------------------------------------------------------------- */

/* The text for a file, 0 = saved last. What $82B76B, $82BA8E and $82BD2A all do. */
static u16 saved_text(u16 how_far_back) {
    Take t = { 0 };
    sram_find(how_far_back, &t);
    name_as_text(arg_name, &sram[t.at + FILE_NAME]);
    return file_text(t.length, t.what);
}

/* $82B76B */
static void saved_row(u16 index, u16 at) {
    enum { SHOWS_SIZES = 0xBE92, SHOWS_FIELDS = 0xBEA2 };
    text_print(at, index == 0 ? TEXT_BACK :
                   index == 1 ? menu_mode & MODE_FIELD_NUMBERS ? SHOWS_FIELDS : SHOWS_SIZES : saved_text(index - 2));
}

/* func_82B7C4 */
static void saved_page_list(void) { list_restore(saved_cursor, saved_count + 2); }

/* func_82B730 */
void saved_page_draw(void) {
    menu_clear_next();
    saved_page_list();
    box_draw(MENU_BYTES, WHOLE_SCREEN, PAGE_ATTR);
    text_print(MENU_BYTES, 0xBDA4);
    print_free(MENU_BYTES + 0x24, sizeof sram - saved_end);
    list_usual_place();
    list_draw(saved_row, true);
}

/* func_82B7D2 */
static void saved_page_show(void) {
    saved_cursor = 0;
    menu_mode |= MODE_SAVED_PAGE;
    saved_page_draw();
    menu_scroll_in();
}

/* func_82B7EC: which file, 0 = saved last, or negative to leave. The second line switches between sizes and fields. */
static int saved_page_choose(void) {
    for (;;) {
        saved_page_list();
        list_usual_place();
        int chosen = list_choose(saved_row);
        saved_cursor = list_position();
        if (chosen != 1) return chosen - 2;
        menu_mode ^= MODE_FIELD_NUMBERS;                            /* list_choose draws it again */
    }
}

/* ---- page: typing a name --------------------------------------------------------------------------------- */

/* The keyboard is 8 rows of 14 characters, 5 rows visible. A row is an ordinary string that begins with a colour code, so
 * the key in column c is its byte c + 1. In the first row the colour codes at the end are keys at the same time:
 * back, forward and END, with the characters after them being the pictures. */
enum { KEY_ROWS = 8, KEY_COLUMNS = 14, KEY_ROWS_SHOWN = 5, KEYS_AT = 0x42, NAME_AT = 0x24, END_COLUMN = 13,
       KEY_IS_COMMAND = 0x80, KEY_BACK = 0, KEY_END = 1, KEY_FORWARD = 2 };
#define KEY_STRINGS 0x82B8AA

typedef struct { u8 column, row, top, letter; } NameCursor;        /* key; first visible row; position in the name */
/* func_82B8BA; the packing is at $82BA0D */
static NameCursor name_cursor_unpack(void) {
    u16 c = name_cursor;
    return (NameCursor){ c & 15, c >> 4 & 15, c >> 12, c >> 8 & 15 };
}
static void name_cursor_pack(NameCursor c) { name_cursor = c.top << 12 | c.letter << 8 | c.row << 4 | c.column; }

/* func_82B817: the name so far, with size and icon */
static void name_line_draw(u16 at) {
    name_as_text(arg_name, typed_name);
    text_print(at, file_text(file_size, file_what));
}

/* func_82B86D: the visible rows of keys, and "more" marks */
static void keys_draw(u16 at, u8 top) {
    for (int i = 0; i < KEY_ROWS_SHOWN; i++) text_print(at + i * MENU_ROW, rom16(KEY_STRINGS + 2 * (top + i)));
    cell(at - MENU_ROW) = top ? 0x309C : 0;
    cell(at + KEY_ROWS_SHOWN * MENU_ROW) = top < KEY_ROWS - KEY_ROWS_SHOWN ? 0x309D : 0x308C;
}

/* func_82B84A */
void name_page_draw(void) {
    menu_clear_next();
    box_draw(MENU_BYTES, WHOLE_SCREEN, PAGE_ATTR);
    text_print(MENU_BYTES, 0xBDAC);
    name_line_draw(MENU_BYTES + NAME_AT);
    keys_draw(MENU_BYTES + KEYS_AT, name_cursor_unpack().top);
}

/* func_82B8E4 */
static void name_page_show(void) {
    name_cursor_pack((NameCursor){ .column = END_COLUMN });
    name_page_draw();
    menu_scroll_in();
}

/* func_82BA2A, in three parts: the key under the cursor, where it is on screen, and drawing it alone */
static u8 key_code(NameCursor c) { return rom8(0x820000 | (u16)(rom16(KEY_STRINGS + 2 * c.row) + 1 + c.column)); }
static u16 key_position(NameCursor c) { return KEYS_AT + (c.row - c.top) * MENU_ROW + c.column * 2; }
static void key_draw(NameCursor c) {
    enum { STRING = 0x00F0, PICTURES = 0x82BA6D };                  /* colour and character */
    u8 key = key_code(c);
    RAM16(STRING) = key & KEY_IS_COMMAND ? rom16(PICTURES + 2 * (key & 3)) : TXT_END << 8 | key;
    RAM8(STRING + 2) = TXT_END;
    text_attr = TILE_BASE;
    text_print(key_position(c), STRING);
}

/* Up and down stop at the edges, left and right go round. True if a direction key did something. */
static bool name_cursor_move(NameCursor *c, u16 keys) {
    bool moved = keys & (BTN_LEFT | BTN_RIGHT);
    if (keys & BTN_UP && c->row > 0) { c->row--; moved = true; }
    if (keys & BTN_DOWN && c->row < KEY_ROWS - 1) { c->row++; moved = true; }
    if (keys & BTN_LEFT) c->column = c->column ? c->column - 1 : KEY_COLUMNS - 1;
    if (keys & BTN_RIGHT) c->column = c->column < KEY_COLUMNS - 1 ? c->column + 1 : 0;
    return moved;
}

/* A on a key: true if it was END */
static bool key_press(NameCursor *c) {
    u8 key = key_code(*c);
    if (!(key & KEY_IS_COMMAND)) typed_name[c->letter] = key;
    else if ((key & 3) == KEY_END) return true;
    if (key & KEY_IS_COMMAND && (key & 3) == KEY_BACK) {
        if (c->letter > 0) c->letter--;
    } else if (c->letter < NAME_LENGTH - 1) c->letter++;
    return false;
}

/* func_82B8F3: edit typed_name. True with END, false with B or Select. */
static bool name_entry(void) {
    enum { BLOCK = 0x389E };
    NameCursor c = name_cursor_unpack();
    u8 key_blink = 0, letter_blink = 0;
    for (;;) {
        key_blink++;
        letter_blink++;
        if (!(key_blink & 8)) cell(key_position(c)) = BLOCK;
        if (!(letter_blink & 8)) {
            if (c.column == END_COLUMN && c.row == 0) memset(&cell(NAME_AT), 0, NAME_LENGTH * 2);   /* the whole name blinks */
            else cell(NAME_AT + c.letter * 2) = BLOCK;
        }
        menu_frame();
        key_draw(c);
        name_line_draw(NAME_AT);

        u16 keys = menu_new_keys();
        if (name_cursor_move(&c, keys)) {
            key_blink = 0;
            sound_effect(SFX_CURSOR);
        }
        if (c.row < c.top)                        { c.top--; keys_draw(KEYS_AT, c.top); }
        else if (c.row - c.top >= KEY_ROWS_SHOWN) { c.top++; keys_draw(KEYS_AT, c.top); }

        if (said_no(keys)) { name_cursor_pack(c); return false; }
        if (!(keys & BTN_A)) continue;
        if (key_press(&c)) { sound_effect(SFX_CONFIRM); name_cursor_pack(c); return true; }
        key_blink = letter_blink = 0;
        sound_effect(SFX_CURSOR);
    }
}

/* ---- the commands ---------------------------------------------------------------------------------------- */
/* Weak, so that tools/check_movers.py can put stubs in their place. */
#define COMMAND WEAK void

/* $82BC1E */
static void say_no_files(void) { message_box(0xC060, KEYS_MESSAGE, main_page_draw); }

/* $82BA76: choose a file and leave the menu with playback set up */
COMMAND command_replay(void) {
    enum { ASK_REPLAY = 0xC108 };
    if (!saved_count) { say_no_files(); return; }
    saved_page_show();
    int file;
    do {
        file = saved_page_choose();
        if (file < 0) { go_back_to(main_page_draw); return; }
        arg_line = saved_text(file);
    } while (said_no(message_box(ASK_REPLAY, KEYS_QUESTION, saved_page_draw)));
    Take t = { 0 };
    sram_find(file, &t);
    RAM8(0x0264) = 0x70;                                            /* replay_ptr: the first run, after `what` */
    log_write = t.at + FILE_HEAD + 2;
    replay_count = 1;
    menu_result = 0x8000 | (t.what & 0x1FFF);
    menu_clear_next();
    menu_scroll_out();
}

/* bytes of `what` and the runs, rounded up to words */
static u16 take_data_length(const Take *t) { return (t->length - TAKE_HEAD + 1) & ~1; }

/* $82BB60: the proposed name is the attempt's text in the list, "FIELD n", printed right into the name buffer as if that were
 * on screen, and then squeezed from tiles to characters. The digits' tiles $90-$99 are the characters $60-$69. */
static void propose_name(u16 text) {
    text_print(0x5700 - MENU_SCREEN, text);
    for (int i = 0; i < NAME_LENGTH; i++) {
        u8 tile = typed_name[2 * i];
        typed_name[i] = tile < 0x90 ? tile : tile ^ 0xF0;
    }
}

/* $82BB9F: type the name and save, or give up */
static void name_and_save(void) {
    enum { ASK_SAVE = 0xC022, SAVED = 0xC04E };
    Take t;
    do {
        if (!name_entry()) return;
        take_find(file_index, &t);
        name_as_text(arg_name, typed_name);
        arg_size = t.length - TAKE_HEAD + FILE_HEAD;
        arg_line = recording_text(0x82B7B4, t.what);
    } while (said_no(message_box(ASK_SAVE, KEYS_QUESTION, name_page_draw)));
    sram_save((t.at + TAKE_HEAD) & (RING_BYTES - 1), take_data_length(&t));
    message_box(SAVED, KEYS_MESSAGE, name_page_draw);
    sram_count();
}

/* $82BB1D: copy one of the latest attempts to battery RAM.
 * Quirk: the question about cutting it short draws the list again, which leaves the field number and size of the last visible
 * row behind. So the proposed name and the size shown while typing are that row's. What is saved is right. */
COMMAND command_save(void) {
    enum { SRAM_FULL = 0xBFB1, WILL_BE_CUT = 0xBFEC, ONLY_ASK = 0xFFFF };
    recent_page_show();
    for (;;) {
        int attempt = recent_page_choose();
        if (attempt < 0) break;
        Take t;
        u16 text = recent_text(attempt, &t);
        if (t.what & TAKE_NEW_GAME) continue;
        SaveResult fits = sram_save(ONLY_ASK, take_data_length(&t));
        if (fits == SAVE_NO_ROOM) { message_box(SRAM_FULL, KEYS_MESSAGE, recent_page_draw); continue; }
        if (fits == SAVE_CUT_SHORT) message_box(WILL_BE_CUT, KEYS_MESSAGE, recent_page_draw);
        propose_name(text);
        file_what = t.what;
        file_size = arg_size;
        file_index = attempt;
        name_page_show();
        name_and_save();
        go_back_to(recent_page_draw);
    }
    go_back_to(main_page_draw);
}

/* $82BC81: type the new name and store it, unless it is the old one */
static void rename_file(u8 *name) {
    enum { ASK_RENAME = 0xC076, RENAMED = 0xC0AC, OLD_NAME = 0x00E0, NEW_NAME = 0x00EA };   /* strings for the question */
    do {
        if (!name_entry()) return;
        name_as_text(RAM_AT(u8, OLD_NAME), name);
        name_as_text(RAM_AT(u8, NEW_NAME), typed_name);
        if (!memcmp(name, typed_name, NAME_LENGTH)) return;
    } while (said_no(message_box(ASK_RENAME, KEYS_QUESTION, name_page_draw)));
    sram_unlock();
    memcpy(name, typed_name, NAME_LENGTH);
    sram_seal();
    message_box(RENAMED, KEYS_MESSAGE, name_page_draw);
}

/* $82BC35 */
COMMAND command_rename(void) {
    if (!saved_count) { say_no_files(); return; }
    saved_page_show();
    for (;;) {
        int file = saved_page_choose();
        if (file < 0) break;
        Take t = { 0 };
        sram_find(file, &t);
        u8 *name = &sram[t.at + FILE_NAME];
        memcpy(typed_name, name, NAME_LENGTH);
        file_size = t.length;
        file_what = t.what;
        name_page_show();
        rename_file(name);
        go_back_to(saved_page_draw);
    }
    go_back_to(main_page_draw);
}

/* $82BD12 */
COMMAND command_delete(void) {
    enum { ASK_DELETE = 0xC0BD, DELETED = 0xC0F9 };
    if (!saved_count) { say_no_files(); return; }
    saved_page_show();
    for (;;) {
        int file = saved_page_choose();
        if (file < 0) break;
        arg_line = saved_text(file);
        if (said_no(message_box(ASK_DELETE, KEYS_DELETE, saved_page_draw))) continue;
        sram_delete(file);
        sram_count();
        saved_page_draw();
        memcpy(&cell(0), &next_cell(0), MENU_BYTES);                /* at once, without a transition */
        message_box(DELETED, KEYS_MESSAGE, saved_page_draw);
    }
    go_back_to(main_page_draw);
}

/* ---- entering and leaving ---------------------------------------------------------------------------------- */

enum { BG3SC = 0x2109, BG3HOFS = 0x2111, BG3VOFS = 0x2112, HDMA6_TABLE = 0x4362, HDMA6_BANK = 0x4364 };
enum { HDMA_BACKDROP = 0x20, HDMA_LAYERS = 0x40, HDMA_TEXT = 0x80 };                        /* channels 5-7, see hdma_init in c/hud.c */
#define FONT 0x9BC203

static void menu_clear_screens(void) { memset(&cell(0), 0, 2 * MENU_BYTES); }

/* $82AB42-$82AB66: sprites 0-11 and 16-22, which lie in front of the menu (probably the line and the girl) */
static void hide_front_sprites(void) {
    for (int i = 0; i < 23; i++) if (i < 12 || i >= 16) { oam_shadow[i].x = 0; oam_shadow[i].y = 0xE0; view_slot(i, 0, 0xE0); }
}

/* $82AB6A-$82ABAC: upload all colours at half brightness, except the second row, which is the text's. The shadow palette
 * itself is only changed for that one frame. */
static void darken_screen(void) {
    enum { TEXT_ROW = 1 };
    for (int i = 0; i < 256; i++) {
        u16 *colour = &RAM16(PALETTE + 2 * i);
        cell(2 * i) = *colour;                                      /* the menu's screens serve as a buffer */
        if (i / 16 != TEXT_ROW) *colour = *colour >> 1 & 0x3DEF;
    }
    palette_start = 0;
    palette_count = 256;
    yield_frame();
    memcpy(&RAM16(PALETTE), &cell(0), 512);
}

/* $82ABAE-$82AC3B: the font takes the place of BG3's tilemap, and the map moves to $0300, with the menu 24 rows down */
static void menu_screen_open(void) {
    enum { WINDOW_IN_GAME = 0x80E595, WINDOW_ON_TITLE = 0x80E59C };  /* scanline tables that show BG3 on 64 lines only */
    vram_queue_add(FONT + 0x20, 0x0010, 0x5E0);
    vram_queue_add(FONT + 0x700, 0x0440, 0x80);
    vram_queue_add(FONT + 0x780, 0x04E0, 0x40);
    menu_clear_screens();
    vram_queue_add(0x7E0000 | MENU_SCREEN, 0x0300, 2 * MENU_BYTES);
    hdma_enable = HDMA_BACKDROP | HDMA_LAYERS;
    yield_frame();
    bool in_game = game_flags & GAME_RUNNING;
    hw_write16(HDMA6_TABLE, (u16)(in_game ? WINDOW_IN_GAME : WINDOW_ON_TITLE));
    hw_write16(HDMA6_BANK, 0x80);
    hw_write8(BG3SC, 0);
    hw_write8(BG3VOFS, in_game ? 0x6F : 0x57);  hw_write8(BG3VOFS, 0);
    hw_write8(BG3HOFS, 0);                      hw_write8(BG3HOFS, 0);
    RAM16(0x0BC0) = 0x0F;                                           /* irq_brightness, and the byte after it */
    menu_clear_screens();
}

/* $82AC85-$82AD39: blank BG3's map, fetch the status text's glyphs back, and show it again */
static void menu_screen_close(void) {
    enum { GLYPHS = 0x80E4F5, GLYPH_COUNT = 12 };                    /* font numbers for the tiles $88-$8F and $9C-$9F, 0 = none */
    yield_frame();
    menu_clear_screens();
    for (int part = 0; part < 4; part++) vram_queue_add(0x7E0000 | MENU_SCREEN, part * 0x100, 2 * MENU_BYTES);
    yield_frame();
    for (int i = 0; i < GLYPH_COUNT; i++) {
        u8 glyph = rom8(GLYPHS + i);
        int tile = i < 8 ? 0x88 + i : 0x9C + i - 8;
        if (glyph) vram_queue_add(FONT + 16 * glyph, tile * 8, 16);
    }
    hdma_enable = HDMA_BACKDROP | HDMA_LAYERS | HDMA_TEXT;
    yield_frame();
    hw_write16(HDMA6_TABLE, 0x0B80);
    hw_write8(HDMA6_BANK, 0);
    hw_write8(BG3SC, 0x04);
}

/* $82AB2A: the frame around all three menus. If battery RAM does not work, all there is to see is a message. */
static void menu_run(void (*first_page)(void)) {
    enum { SRAM_BROKEN = 0xBF93, UPLOADED = 0x8000 };
    nmi_flags |= NMI_FRAME_READY;
    yield_frame();
    menu_result = 0;
    hide_front_sprites();
    yield_frame();
    darken_screen();
    menu_screen_open();
    if (!sram_open()) message_box(SRAM_BROKEN, KEYS_MESSAGE, menu_clear_next);
    else {
        sram_count();
        take_count();
        main_cursor = recent_cursor = saved_cursor = name_cursor = menu_mode = 0;
        first_page();
    }
    menu_screen_close();
    body_tiles &= ~UPLOADED;                                        /* have the girl's and the hook's tiles sent again */
    arm_tiles &= ~UPLOADED;
    hook_tiles &= ~UPLOADED;
    hook_tiles2 &= ~UPLOADED;
    nmi_flags &= ~NMI_FRAME_READY;
    palette_start = 0;                                              /* the real colours */
    palette_count = 256;
}

/* $82AD77 */
static void page_on_title(void) {
    screen_on();
    page_kind = 0x8005;
    main_page_run();
}
/* $82AD5B */
static void page_in_game(void) {
    enum { RING_OVERFLOWED = 0xBF5F };                               /* this attempt is too long to be recorded */
    page_kind = 4;
    if (log_write & 0x8000) message_box(RING_OVERFLOWED, KEYS_MESSAGE, menu_clear_next);
    main_page_run();
}

/* $82AB1E: from the title screen */
void replay_menu_screen(void) { menu_run(page_on_title); }
/* $82AB25: from the pause screen */
void replay_save_menu(void) { menu_run(page_in_game); }
/* $82AB17: when a replay is paused. $82AD8A only jumps to the page. */
void replay_menu_in_replay(void) { menu_run(stop_page_run); }
