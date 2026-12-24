/* What the parts of the window program share: drawing, input, files, menu. The game itself never includes this. */
#ifndef UI_H
#define UI_H
#include <SDL.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- ui_draw.c: text and shapes at the window's own resolution. All measures are output pixels. ---- */
typedef uint32_t Colour;                              /* 0xAARRGGBB */
enum { UI_LEFT, UI_CENTRE, UI_RIGHT };
extern int ui_w, ui_h;                                /* size of the output */
extern float ui_unit;                                 /* 1/540 of a normal window's height; sizes are given in it */
void ui_begin(SDL_Renderer *renderer);                /* before drawing: measures the output */
void ui_draw_reset(void);                             /* the renderer has lost its textures */
void ui_fill(float x, float y, float w, float h, Colour c);
void ui_round(float x, float y, float w, float h, float radius, Colour c);
float ui_text_width(float size, const char *text);
/* one line, y = its top, a line is 1.4 * size high; longer than `width` (0 = any) is cut with an ellipsis */
void ui_text(float x, float y, float size, float width, int align, Colour c, const char *text);
bool ui_text_known(const char *text);                 /* the font has all of it */
float ui_paragraph(float x, float y, float size, float width, Colour c, const char *text);   /* returns its height; colour 0 = only measure */

/* ---- ui_input.c ---- */
typedef struct { bool up, down, left, right, ok, back, del, tab_left, tab_right, help; } Nav;
void input_event(const SDL_Event *e);
void input_open_pads(const char *program_folder, const char *folder);  /* also reads gamecontrollerdb.txt from both */
void input_release_all(void);                         /* what is held now counts for nothing until it is let go */
bool input_held(int action);
bool input_pressed(int action);                       /* since the last time this was asked */
void input_menu_begins(void);
void input_menu_ends(void);                           /* the same, but what was held all along is still held */
uint16_t input_pad(int player);                       /* as in $4218 */
uint16_t input_game_held(void);                       /* the same for now, without using up short presses */
bool input_menu_chord(void);                          /* Select and Start were held long enough */
Nav input_nav(void);
void input_nav_clear(void);
void input_capture(bool from_pad, int player);        /* the next key or button is for the controls page... */
int input_captured(void);                             /* ...0 = still waiting, -1 = given up, -2 = clear it, else its code */
bool input_last_was_pad(void);
const char *input_button_label(int pad_input, int player);    /* as printed on this player's pad */
const char *input_key_label(int scancode);            /* as printed on this keyboard */
const char *input_action_label(int action);           /* the key or button for it, whichever the player used last */
const char *input_pad_name(int player);               /* NULL = none connected */
bool input_pad_lost(void);                            /* once, when the controller somebody was playing with has gone */
bool input_pad_going(void);                           /* the same, without taking note */
void input_rumble(int strength, int ms);
extern bool input_nav_mode;                           /* a menu is open: keys and buttons mean moving about */

/* ---- ui_files.c: names are UTF-8 ---- */
extern char program_folder[1024], player_folder[1024];                 /* both end in a slash, or are empty */
bool files_choose_folder(const char *forced);         /* sets both; false = nowhere to write */
char *player_path(const char *name);                  /* in the player's folder; one of a few static buffers */
char *player_read(const char *path, size_t limit, size_t *size);       /* malloc'ed, a 0 behind it; NULL = cannot be read */
bool player_write(const char *path, const void *data, size_t size);    /* the old file stays until the new one is complete */
bool file_rename(const char *from, const char *to);   /* replaces */
void file_remove(const char *path);
int64_t file_time(const char *path);                  /* seconds since 1970, 0 = no such file */
bool files_find_roms(const char *folder, void (*each)(const char *path));   /* .sfc and .smc files of the right size */
bool files_folders(const char *folder, void (*each)(const char *name));     /* the folders in it, by name; false = there is no such folder */
void dialog_start(void);                              /* the platform's own "open file", without stopping the window */
enum { DIALOG_NONE, DIALOG_OPEN, DIALOG_CHOSEN, DIALOG_CANCELLED, DIALOG_MISSING };
int dialog_result(char *path, size_t n);
bool screenshot_write(const char *path, const uint32_t *xrgb, int w, int h);

/* ---- ui_mods.c ---- */
enum { MODS_MOST = 32 };
typedef struct { char name[120]; bool on, there; } Mod;
extern Mod mods[MODS_MOST];                           /* later ones win */
extern int mod_count;
void mods_look(void);                                 /* what is in mods/ now, and which of them are on */
void mods_write(void);
bool assets_there(void);                              /* is there a folder "assets"? */
bool assets_read(char *err, size_t n);                /* it and the mods into rom[]. A mod with a mistake is switched off, and the player told */
bool assets_unpack(char *err, size_t n);              /* rom[] into the folder "assets" */

/* ---- ui_enhanced.c: around the game, never in its memory ---- */
void enhanced_begin(void);                            /* the best times */
void enhanced_checkpoint(void);                       /* once before each logic frame */
uint16_t enhanced_pad(int player, uint16_t pad);      /* what the game gets for it */
void enhanced_went_back(bool to_a_field);             /* a state was loaded, or time was rewound */
bool enhanced_can_retry(void);
void enhanced_retry(void);
bool enhanced_in_game(void);                          /* a game of the player's own is going on: not the title, a demo or a recording */
const char *enhanced_clocks(void);                    /* the line to show, or "" */

/* ---- ui_editor.c: the stage editor. docs/editor.md ---- */
void editor_open(void);                               /* at the next checkpoint; from the menu */
bool editor_checkpoint(void);                         /* before each logic frame. True: the game is to go on at once, whatever else is waiting */
bool editor_busy(void);                               /* the player's own game waits meanwhile: nothing of it may be saved */
uint16_t editor_pad(uint16_t pad);                    /* while a stage is tried out: writes down what is pressed, or plays that back */
const char *editor_tag(void);                         /* a line over the picture then, or NULL */
void editor_leaving(bool at_checkpoint);              /* the program ends: brings the player's game back, keeps unsaved work */
void editor_draw_reset(void);
bool editor_test(const char *action);                 /* scripted, for tests */

/* ---- menu.c ---- */
enum MenuPage { PAGE_MAIN, PAGE_SAVE, PAGE_LOAD, PAGE_VIDEO, PAGE_SOUND, PAGE_CONTROLS, PAGE_GAME, PAGE_SOUND_TEST, PAGE_EXTRAS, PAGE_HELP,
                PAGE_ABOUT, PAGE_ASK, PAGE_WELCOME, PAGE_MODS, PAGE_COUNT };
void menu_run(int page);                              /* returns when the game goes on; only from frontend_checkpoint. PAGE_ASK: reset? */
bool menu_start_screen(char *path, size_t n, const char *trouble);     /* asks for the ROM; false = the player gave up */
void menu_draw_reset(void);
enum { SLOT_QUICK = 0, SLOT_UNDO = 7, SLOT_STOPPED, SLOT_AUTO, SLOTS = SLOT_AUTO + 3 };     /* 1 to 6 are the player's; the autosaves, newest first */
bool state_save_slot(int slot);                       /* both tell the player how it went */
bool state_load_slot(int slot);
bool state_autosave(int slot);                        /* says nothing. SLOT_AUTO: the older ones move on */
bool state_slot_used(int slot);

/* ---- window.c, for the menu ---- */
extern SDL_Renderer *renderer;
extern SDL_Window *window;
extern double mouse_x, mouse_y, mouse_wheel;          /* output pixels */
extern bool mouse_moved, mouse_clicked, mouse_back, mouse_down;
extern bool (*window_event_hook)(const SDL_Event *);  /* sees every event first; true = nobody else needs it */
extern char dropped_file[1024];                       /* a file dropped on the window; the reader empties it */
void say(const char *format, ...);                    /* a line at the bottom of the picture for a few seconds */
void say_next(const char *text);                      /* after the present one */
void window_events(void);
void window_draw_game(void);
void window_draw_message(void);
const char *window_message(void);                     /* the line `say` left, or "" */
void window_show(bool in_menu);                       /* present, screenshots for tests, wait for the next picture */
void window_setting_changed(const int *setting);
void window_toggle_fullscreen(void);
void window_multiple(int lines_times);                /* window size = 224 * this lines */
int window_current_multiple(void);                    /* 0 = none */
void window_sound_test(void);                         /* once per picture while the sound test is open */
void window_sound_stop(void);
void window_request_reset(void);
void window_state_loaded(void);
void window_quit(void);
const uint32_t *window_picture(int *w);               /* the last complete picture, 224 lines */
void window_test_note(const char *page, const char *item);
#endif
