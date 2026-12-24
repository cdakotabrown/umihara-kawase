/* The replay menu: windows, text and lists on BG3, and the save/rename/delete/replay commands built from them.
 * See docs/replaymenu.md. The recordings themselves are c/replay.c. */
#ifndef REPLAYMENU_H
#define REPLAYMENU_H
#include "game.h"

/* The menu occupies 16 x 8 tiles. Screen offsets below are byte offsets into that: $20 per row, 2 per column. */
enum { MENU_SCREEN = 0x5400, MENU_NEXT = 0x5500, MENU_BYTES = 0x100, MENU_ROW = 0x20 };
typedef struct { u8 rows, columns; } BoxSize;

/* text codes; everything below $80 is a character (01 = skip one position) */
enum { TXT_NUMBER4 = 0x80, TXT_NUMBER2 = 0x88, TXT_STRING_AT = 0x90, TXT_STRING_PTR = 0x98, TXT_COLOUR = 0xA0,
       TXT_NEW_LINE = 0xFD, TXT_GOTO = 0xFE, TXT_END = 0xFF };
#define text_args (&RAM16(0x00E0))              /* the numbers and strings codes $80-$9F refer to */
#define text_attr RAM16(0x0080)                 /* BG3 attribute bits for new characters */

#define menu_keys_before RAM16(0x0276)          /* pad in the previous frame; the d-pad is dropped to make it repeat */
#define menu_repeat      RAM16(0x0278)          /* frames until then: 30, later 3 */
#define menu_result      RAM16(0x560C)          /* 0 = back, $FFFF = stop the replay, else $8000 | recording */

/* $D0-$DD, the list being shown */
typedef struct {
    u16 cursor, top, count, unused;
    u16 origin;             /* screen offset of the cursor in the first row */
    u16 rows;               /* that fit */
    u16 no_arrows;          /* don't show that there is more above/below */
} List;
#define list (*RAM_AT(List, 0x00D0))
typedef void (*ListRow)(u16 index, u16 at);

void menu_upload(void);
void menu_frame(void);
u16  menu_new_keys(void);
void menu_clear_next(void);
void box_draw(u16 at, BoxSize size, u16 attr);
void box_open(u16 cursor, BoxSize size, u16 attr);
void box_close(u16 at, BoxSize size, u16 attr);
void menu_scroll_in(void);
void menu_scroll_out(void);
u16  text_print(u16 at, u16 text);              /* text: address in bank $82 */
u16  text_number4(u16 at, u16 value);
u16  text_number2(u16 at, u8 value);
u16  message_box(u16 message, u16 keys, void (*page_below)(void));
void list_draw(ListRow row, bool next_screen);
int  list_choose(ListRow row);
void main_page_draw(void);
void main_page_run(void);
void recent_page_draw(void);
void saved_page_draw(void);
void name_page_draw(void);
void command_replay(void);
void command_save(void);
void command_rename(void);
void command_delete(void);
#endif
