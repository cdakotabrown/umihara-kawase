/* The menu over the standing game, and the screen that asks for the ROM. Each page is a function that lists its rows; it runs
 * once per picture, draws them, and gets told when one of them is used. Works with keys, controller and mouse alike. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "ui.h"
#include "settings.h"
#include "ui_sound.h"
#include "assets_files.h"
#include "state.h"

enum { INK = 0xFFF4F1E8, SOFT = 0xFFA8B6C4, FAINT = 0xFF8799AA, ACCENT = 0xFFFF8A5C, PANEL = 0xF2131F2C, ROW = 0xFF29435A, WELL = 0xFF0C151F, WARN = 0xFFFFD166 };
#define U(n) ((n) * ui_unit)

static int page, focus[PAGE_COUNT];
static bool open;
static Nav nav;
static int rows, row_total;                           /* rows that can be chosen: so far, and on this page last time */
static float left_x, width, cursor_y, page_begin, view_top, view_bottom, scroll[PAGE_COUNT], focus_top, focus_bottom;
static const char *help;
static char focus_name[96];
static bool keep_focus_visible;

static void go(int to) { page = to; keep_focus_visible = true; memset(&nav, 0, sizeof nav); }

/* ================================================ rows ================================================ */

typedef struct { float x, y, w, h; bool hot, used, seen; } Row;       /* used: Enter, button or click */

static bool inside(float x, float y, float w, float h) { return mouse_x >= x && mouse_x < x + w && mouse_y >= y && mouse_y < y + h; }

static Row area(float x, float y, float w, float h) {
    Row r = { x, y, w, h, false, false, y + h > view_top && y < view_bottom };
    int n = rows++;
    bool over = inside(x, y, w, h) && mouse_y >= view_top && mouse_y < view_bottom;
    if (over && mouse_moved) focus[page] = n;
    r.hot = focus[page] == n;
    r.used = r.hot && (nav.ok || (over && mouse_clicked));
    if (r.hot) { focus_top = y; focus_bottom = y + h; }
    return r;
}
static Row row(const char *label, const char *about) {
    Row r = area(left_x, cursor_y, width, U(32));
    cursor_y += U(34);
    if (r.hot) { help = about; snprintf(focus_name, sizeof focus_name, "%s", label); }
    if (r.hot && r.seen) {
        ui_round(r.x, r.y, r.w, r.h, U(8), ROW);
        ui_round(r.x + U(5), r.y + U(8), U(4), r.h - U(16), U(2), ACCENT);
    }
    return r;
}
static void label(const Row *r, const char *text, float share) {
    if (r->seen) ui_text(r->x + U(18), r->y + U(4), U(17), r->w * share - U(18), UI_LEFT, r->hot ? 0xFFFFFFFF : INK, text);
}
static bool item(const char *text, const char *about) {
    Row r = row(text, about);
    label(&r, text, 1);
    return r.used;
}
static void heading(const char *text) {
    if (cursor_y > page_begin + U(2)) cursor_y += U(10);
    if (cursor_y + U(24) > view_top) ui_text(left_x + U(18), cursor_y, U(13), width, UI_LEFT, ACCENT, text);
    cursor_y += U(24);
}
static void note(const char *text, Colour c) { cursor_y += ui_paragraph(left_x + U(18), cursor_y, U(15), width - U(36), c, text) + U(6); }

/* returns -1, 0 or +1: the way the player turned the value; Enter and a click on the right half count as +1 */
static int choice(const char *name, const char *value, bool less, bool more, const char *about) {
    Row r = row(name, about);
    float field = r.w * 0.46f, x = r.x + r.w - field;
    label(&r, name, 0.54f);
    if (r.seen) {
        ui_text(x + U(22), r.y + U(4), U(17), field - U(44), UI_CENTRE, r.hot ? 0xFFFFFFFF : SOFT, value);
        if (r.hot) {
            ui_text(x + U(4), r.y + U(6), U(14), 0, UI_LEFT, less ? ACCENT : FAINT, "◀");
            ui_text(x + field - U(20), r.y + U(6), U(14), 0, UI_LEFT, more ? ACCENT : FAINT, "▶");
        }
    }
    if (!r.hot) return 0;
    if (mouse_clicked && r.used) return mouse_x < x + field / 2 && mouse_x >= x ? -1 : 1;
    return nav.right || nav.ok ? 1 : nav.left ? -1 : 0;
}
static void slider(const SettingInfo *s) {
    Row r = row(s->title, s->help);
    char text[32];
    float field = r.w * 0.46f, x = r.x + r.w - field, bar = field - U(74), y = r.y + r.h / 2;
    int was = *s->value;
    static const SettingInfo *dragged;
    if (r.used && mouse_clicked && mouse_x >= x) dragged = s;
    if (dragged == s) {                               /* also for a click that is over already */
        int v = s->low + lround((s->high - s->low) * (mouse_x - x - U(8)) / bar / s->step) * s->step;
        *s->value = v < s->low ? s->low : v > s->high ? s->high : v;
        if (!mouse_down) dragged = NULL;
    }
    if (r.hot && nav.left) *s->value -= s->step;
    if (r.hot && nav.right) *s->value += s->step;
    if (*s->value < s->low) *s->value = s->low;
    if (*s->value > s->high) *s->value = s->high;
    if (*s->value != was) window_setting_changed(s->value);
    label(&r, s->title, 0.54f);
    if (!r.seen) return;
    float part = (float)(*s->value - s->low) / (s->high - s->low);
    ui_round(x + U(8), y - U(3), bar, U(6), U(3), r.hot ? 0xFF16283A : 0xFF22323F);
    ui_round(x + U(8), y - U(3), bar * part, U(6), U(3), r.hot ? ACCENT : SOFT);
    ui_round(x + U(8) + bar * part - U(7), y - U(7), U(14), U(14), U(7), r.hot ? 0xFFFFFFFF : SOFT);
    snprintf(text, sizeof text, "%d%s", *s->value, s->unit);
    ui_text(x + field - U(60), r.y + U(4), U(16), U(52), UI_RIGHT, r.hot ? 0xFFFFFFFF : SOFT, text);
}
static void setting(int *value) {
    const SettingInfo *s = setting_find(value);
    char text[64];
    if (setting_locked(value)) {                      /* shown, so that nobody looks for it, but it cannot be turned */
        Row r = row(s->title, "The Original play style decides this (Game, Play style). Your own choice comes back with Enhanced.");
        int is = setting_now(value);
        if (!r.seen) return;
        ui_text(r.x + U(18), r.y + U(4), U(17), r.w * 0.54f - U(18), UI_LEFT, FAINT, s->title);
        ui_text(r.x + r.w * 0.54f + U(22), r.y + U(4), U(17), r.w * 0.46f - U(44), UI_CENTRE, FAINT, s->labels[is]);
        return;
    }
    if (!s->names && s->high - s->low > 20) { slider(s); return; }
    if (s->names) snprintf(text, sizeof text, "%s", s->labels[*value]); else snprintf(text, sizeof text, "%d%s", *value, s->unit);
    int turn = choice(s->title, text, true, true, s->help), n = s->high - s->low + 1;
    if (!turn) return;
    *value = s->low + (*value - s->low + turn + n) % n;
    window_setting_changed(value);
}

/* ================================================ states ================================================ */

enum { THUMB_W = 128, THUMB_H = 112 };
typedef struct { bool there; int64_t when; SDL_Texture *picture; } Slot;
static Slot slots[SLOTS];
static bool slots_read;

static const char *slot_name(int n) {
    static char text[24];
    if (n == 0) return "Quick save";
    if (n == SLOT_UNDO) return "Before loading";
    if (n == SLOT_STOPPED) return "When you quit";
    if (n >= SLOT_AUTO) { snprintf(text, sizeof text, n == SLOT_AUTO ? "Latest field" : "Field before (%d)", n - SLOT_AUTO); return text; }
    snprintf(text, sizeof text, "Slot %d", n);
    return text;
}
static char *slot_path(int n, const char *ending) {
    char name[64];
    if (n == 0) snprintf(name, sizeof name, "states/quick.%s", ending);
    else if (n == SLOT_UNDO) snprintf(name, sizeof name, "states/before-load.%s", ending);
    else if (n == SLOT_STOPPED) snprintf(name, sizeof name, "states/stopped.%s", ending);
    else if (n >= SLOT_AUTO) snprintf(name, sizeof name, "states/auto-%d.%s", n - SLOT_AUTO + 1, ending);
    else snprintf(name, sizeof name, "states/slot-%d.%s", n, ending);
    return player_path(name);
}
/* A small picture beside each state: "UMIT", then THUMB_W x THUMB_H times red, green, blue. Only for show: a missing one does not matter. */
static void thumb_write(int n) {
    static uint8_t out[4 + THUMB_W * THUMB_H * 3];
    int w;
    const uint32_t *p = window_picture(&w);
    memcpy(out, "UMIT", 4);
    int high = 224 * THUMB_W / w, above = (THUMB_H - high) / 2;       /* a wide view becomes a wide strip */
    memset(out + 4, 0, sizeof out - 4);
    for (int y = above; y < above + high; y++)
        for (int x = 0; x < THUMB_W; x++) {
            const uint32_t *q = p + (y - above) * w / THUMB_W * w + x * w / THUMB_W;
            for (int c = 0; c < 3; c++) {
                int s = 16 - 8 * c;
                out[4 + (y * THUMB_W + x) * 3 + c] = ((q[0] >> s & 255) + (q[1] >> s & 255) + (q[w] >> s & 255) + (q[w + 1] >> s & 255)) / 4;
            }
        }
    player_write(slot_path(n, "thumb"), out, sizeof out);
}
static void slots_forget(void) {
    for (int i = 0; i < SLOTS; i++) if (slots[i].picture) SDL_DestroyTexture(slots[i].picture);
    memset(slots, 0, sizeof slots);
    slots_read = false;
}
static void slots_look(void) {
    if (slots_read) return;
    slots_forget();
    slots_read = true;
    for (int i = 0; i < SLOTS; i++) {
        slots[i].there = file_exists(slot_path(i, "state"));
        if (!slots[i].there) continue;
        slots[i].when = file_time(slot_path(i, "state"));
        size_t size;
        char *data = file_time(slot_path(i, "thumb")) + 2 < slots[i].when ? NULL : player_read(slot_path(i, "thumb"), 1 << 20, &size);
        if (data && size == 4 + THUMB_W * THUMB_H * 3 && !memcmp(data, "UMIT", 4)) {
            slots[i].picture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STATIC, THUMB_W, THUMB_H);
            if (slots[i].picture) {
                SDL_UpdateTexture(slots[i].picture, NULL, data + 4, THUMB_W * 3);
                SDL_SetTextureScaleMode(slots[i].picture, SDL_ScaleModeLinear);
            }
        }
        free(data);
    }
}
void menu_draw_reset(void) { slots_forget(); }

static bool save_to(int n, char *err, size_t size) {
    folder_create(player_path("states"));
    if (!state_save(slot_path(n, "state"), err, size)) return false;
    thumb_write(n);
    slots_read = false;
    return true;
}
bool state_save_slot(int n) {
    char err[256] = "";
    bool ok = save_to(n, err, sizeof err);
    if (ok) say("Saved: %s", slot_name(n)); else say("Not saved. %s", err);
    return ok;
}
bool state_slot_used(int n) { return file_exists(slot_path(n, "state")); }
bool state_autosave(int n) {
    char err[256] = "", from[1200];
    if (n == SLOT_AUTO)
        for (int i = SLOTS - 1; i > SLOT_AUTO; i--)
            for (int thumb = 0; thumb < 2; thumb++) {
                const char *ending = thumb ? "thumb" : "state";
                snprintf(from, sizeof from, "%s", slot_path(i - 1, ending));
                if (file_exists(from)) file_rename(from, slot_path(i, ending));
            }
    return save_to(n, err, sizeof err);
}
static bool welcome;                                  /* the first moment after the start: there is no game yet that loading could cost */
bool state_load_slot(int n) {
    char err[256] = "", path[1200];
    snprintf(path, sizeof path, "%s", slot_path(n, "state"));
    if (!file_exists(path)) { say("%s: nothing saved yet", slot_name(n)); return false; }
    /* F7 instead of F5 must not cost anybody their game: keep it, but only once the other one is there */
    char ignored[256];
    size_t size;
    u8 *present = n == SLOT_UNDO || welcome ? NULL : state_pack(&size, ignored, sizeof ignored);
    bool ok = state_load(path, err, sizeof err);
    if (ok && present) {
        folder_create(player_path("states"));
        if (player_write(slot_path(SLOT_UNDO, "state"), present, size)) thumb_write(SLOT_UNDO);       /* the picture is still that of before */
        slots_read = false;
    }
    free(present);
    if (ok) window_state_loaded();
    if (ok) say("Loaded: %s", slot_name(n)); else say("Not loaded. %s", err);
    return ok;
}

/* ================================================ a question ================================================ */

enum { ASK_RESET, ASK_QUIT, ASK_REPLACE, ASK_DELETE, ASK_KEYS };
static int question, question_slot, asked_from;       /* asked_from: a page, -1 = the game */
static void ask(int what, int slot) { question = what; question_slot = slot; asked_from = page; focus[PAGE_ASK] = 0; go(PAGE_ASK); }

static void answered(void) { if (asked_from == -1) open = false; else go(asked_from); }

/* ================================================ pages ================================================ */

static int sound_test_from;
static int controls_player, controls_pad;             /* which list is shown */
static void page_main(void) {
    if (item("Resume", "Back to the game.")) open = false;
    if (item("Save state", "Keep this very moment, to come back to it at any time.")) go(PAGE_SAVE);
    if (item("Load state", "Go back to a moment you kept.")) go(PAGE_LOAD);
    if (enhanced_can_retry() && item("Retry this field", "Back to where this attempt began. It costs no life and no time.")) { enhanced_retry(); open = false; }
    if (item("Video", "Window, scaling, view width.")) go(PAGE_VIDEO);
    if (item("Sound", "Volumes and sound quality.")) go(PAGE_SOUND);
    if (item("Controls", "Keys and controller buttons for two players.")) { controls_pad = input_last_was_pad(); go(PAGE_CONTROLS); }
    if (item("Game", "Play style, saving, clocks, rewind.")) go(PAGE_GAME);
    if (item("Extras", "Stage editor, mods, sound test, your files.")) go(PAGE_EXTRAS);
    if (item("Help", "How to play, and the most useful keys.")) go(PAGE_HELP);
    if (item("Reset", "Start over from the title, like the console's Reset button.")) ask(ASK_RESET, 0);
    if (item("Quit", "Close the program. Recordings the game has saved are kept.")) ask(ASK_QUIT, 0);
}

static void page_slots(bool saving) {
    int columns = width < U(400) ? 2 : width < U(520) ? 3 : 4;
    float gap = U(10), w = (width - gap * (columns - 1)) / columns, picture = w * 3 / 4, h = picture + U(44), top = cursor_y;
    slots_look();
    int shown = saving ? SLOT_UNDO : SLOTS;           /* those that come by themselves cannot be written to */
    int *f = &focus[page];
    bool moved = nav.left || nav.right || nav.up || nav.down;
    if (nav.left) *f = (*f + shown - 1) % shown;
    if (nav.right) *f = (*f + 1) % shown;
    if (nav.up && *f >= columns) *f -= columns;       /* the general up and down are switched off for this page */
    if (nav.down && *f + columns < shown) *f += columns;
    if (moved) keep_focus_visible = true;
    for (int i = 0; i < shown; i++) {
        float x = left_x + i % columns * (w + gap), y = top + i / columns * (h + gap);
        Row r = area(x, y, w, h);
        Slot *s = &slots[i];
        if (r.seen) {
            ui_round(x, y, w, h, U(8), r.hot ? ACCENT : 0xFF22323F);
            ui_fill(x + U(3), y + U(3), w - U(6), picture - U(6), WELL);
            if (s->picture) SDL_RenderCopy(renderer, s->picture, NULL, &(SDL_Rect){ lround(x + U(3)), lround(y + U(3)), lround(w - U(6)), lround(picture - U(6)) });
            else ui_text(x, y + picture / 2 - U(12), U(15), w, UI_CENTRE, FAINT, s->there ? "No picture" : "Empty");
            char when[48] = "";
            time_t t = s->when;
            if (s->there) strftime(when, sizeof when, "%Y-%m-%d  %H:%M", localtime(&t));
            ui_text(x + U(8), y + picture - U(1), U(15), w - U(16), UI_LEFT, r.hot ? 0xFF101A26 : INK, slot_name(i));
            ui_text(x + U(8), y + picture + U(19), U(13), w - U(16), UI_LEFT, r.hot ? 0xFF3A2418 : SOFT, when);
        }
        if (r.hot) {
            help = s->there ? saving ? "Enter saves here and replaces what is there. Delete removes it." : "Enter goes back to this moment. Delete removes it."
                            : saving ? "Enter saves here." : "Nothing is saved here yet.";
            snprintf(focus_name, sizeof focus_name, "%s, %s", slot_name(i), s->there ? "used" : "empty");
        }
        if (r.hot && nav.del && s->there) { ask(ASK_DELETE, i); return; }
        if (!r.used) continue;
        if (!saving) { if (s->there && state_load_slot(i)) open = false; }
        else if (s->there && i) { ask(ASK_REPLACE, i); return; }
        else state_save_slot(i);
    }
    cursor_y = top + (shown + columns - 1) / columns * (h + gap);
}

static void page_video(void) {
    int times = window_current_multiple(), turn;
    char text[48];
    setting(&settings.fullscreen);
    if (times) snprintf(text, sizeof text, "%d times", times);
    else if (settings.fullscreen) snprintf(text, sizeof text, "Fullscreen");
    else { int w, h; SDL_GetWindowSize(window, &w, &h); snprintf(text, sizeof text, "%d × %d", w, h); }
    if ((turn = choice("Window size", text, times != 1, true, "Multiples of the console's picture. Any other size: drag the edge of the window."))) {
        int w, h;
        SDL_GetWindowSize(window, &w, &h);
        int to = times ? times + turn : turn > 0 ? h / 224 + 1 : (h - 1) / 224;
        window_multiple(to < 1 ? 1 : to > 12 ? 12 : to);
    }
    setting(&settings.scaling);
    setting(&settings.square_pixels);
    setting(&settings.view);
    if (setting_now(&settings.view) != VIEW_ORIGINAL) setting(&settings.hud_edges);
    setting(&settings.steady_water);
    setting(&settings.sprite_limit);
    setting(&settings.vsync);
}
static void page_sound(void) {
    setting(&settings.volume);
    setting(&settings.music);
    setting(&settings.effects);
    setting(&settings.interpolation);
    setting(&settings.latency);
    if (item("Sound test", "Listen to the music and the effects.")) { sound_test_from = PAGE_SOUND; go(PAGE_SOUND_TEST); }
}
static void page_game(void) {
    setting(&settings.play_style);
    setting(&settings.autosave);
    setting(&settings.timer);
    setting(&settings.rewind);
    if (style_enhanced()) setting(&settings.fast_speed);
    setting(&settings.pause_unfocused);
    setting(&settings.rumble);
    setting(&settings.reel_steer);
    heading("LANGUAGE");
    note("The game is in Japanese and English as it was on the console; there is nothing to choose.", SOFT);
}

/* ---- controls ---- */
static int waiting_action = -1;                       /* a key is being caught for this action */
static char *binding_text(int player, bool pad, int action) {
    static char text[160];
    *text = 0;
    const int *list = pad ? settings.pad[player][action] : settings.key[player][action];
    for (int i = 0; i < (pad ? PAD_INPUTS : KEYS); i++) {
        if (!list[i]) continue;
        size_t n = strlen(text);
        snprintf(text + n, sizeof text - n, "%s%s", n ? ", " : "", pad ? input_button_label(list[i], player) : input_key_label(list[i]));
    }
    return *text ? text : "–";
}
static void bind(int player, bool pad, int action, int code) {
    int max = pad ? PAD_INPUTS : KEYS;
    if (code > 0)                                     /* one key, one meaning: take it away from the others (both players share the keyboard) */
        for (int p = 0; p < PLAYERS; p++) {
            if (pad && p != player) continue;
            for (int a = 0; a < ACT_COUNT; a++) {
                int *list = pad ? settings.pad[p][a] : settings.key[p][a], n = 0;
                if (p == player && a == action) continue;
                for (int i = 0; i < max; i++) if (list[i] != code) list[n++] = list[i];
                if (n < max) say("%s\"%s\" no longer has this %s", p != player ? "The other player's " : "", action_info[a].title, pad ? "button" : "key");
                while (n < max) list[n++] = 0;
            }
        }
    int *list = pad ? settings.pad[player][action] : settings.key[player][action];
    memset(list, 0, max * sizeof *list);
    if (code > 0) list[0] = code;
    window_setting_changed(list);
}
static void page_controls(void) {
    char text[160];
    if (waiting_action >= 0) {
        int code = input_captured();
        if (code) {
            if (code != -1) bind(controls_player, controls_pad, waiting_action, code == -2 ? 0 : code);
            waiting_action = -1;
        }
        memset(&nav, 0, sizeof nav);
        mouse_clicked = mouse_moved = false;
    }
    if (choice("Player", controls_player ? "2" : "1", true, true, "Whose keys and buttons the list below shows. The controller connected first is player 1's.")) controls_player ^= 1;
    const char *pad = input_pad_name(controls_player);
    snprintf(text, sizeof text, "%s", !controls_pad ? "Keyboard" : pad ? pad : "Controller (none connected)");
    if (choice("Device", text, true, true, "Keys or controller buttons in the list below.")) controls_pad ^= 1;
    setting(&settings.both_play);
    for (int a = 0; a < (controls_player ? ACT_GAME_COUNT : ACT_COUNT); a++) {
        if (a == 0) heading("THE GAME");
        if (a == ACT_GAME_COUNT) heading("THE PROGRAM");
        bool waits = waiting_action == a;
        Row r = row(action_info[a].title, "Enter, then the new key or button. Delete takes it away.");
        label(&r, action_info[a].title, 0.5f);
        if (r.seen) ui_text(r.x + r.w * 0.5f, r.y + U(4), U(17), r.w * 0.5f - U(12), UI_RIGHT, waits ? WARN : r.hot ? 0xFFFFFFFF : SOFT,
                            waits ? controls_pad ? "Press a button..." : "Press a key..." : binding_text(controls_player, controls_pad, a));
        if (waits) help = controls_pad ? "Press the button for it on the controller. Wait 8 seconds, or press Esc: it stays as it is." : "Press the key for it. Esc: leave it as it is. Delete: none.";
        if (waiting_action >= 0) continue;
        if (r.hot && nav.del) bind(controls_player, controls_pad, a, 0);
        if (r.used) { waiting_action = a; input_capture(controls_pad, controls_player); }
    }
    heading("CONTROLLER");
    setting(&settings.stick);
    setting(&settings.dead_zone);
    heading("");
    if (item("Back to normal", "Set all keys and buttons of this player as they were at first.")) ask(ASK_KEYS, 0);
}

static int test_song, test_effect;
static bool test_open;
static void sound_label(char *to, size_t n, const SoundName *s) {     /* "HOOK STICKS" -> "Hook sticks" */
    snprintf(to, n, "%d  %s", s->number, s->name);
    char *c = strstr(to, "  ") + 2;
    if (*c) while (*++c) *c = SDL_tolower(*c);
}
static void page_sound_test(void) {
    int turn;
    char text[80];
    bool was_ok = nav.ok || mouse_clicked;
    if (!test_open) { sound_test_begin(); test_open = true; }
    const SoundName *s = &sound_songs[test_song], *e = &sound_effects[test_effect];
    sound_label(text, sizeof text, s);
    #define TEST_ROW(title, index, count, play) \
        turn = choice(title, text, true, true, "Left and right choose, Enter plays."); \
        if (turn && !was_ok) index = (index + turn + count) % count; \
        else if (turn && mouse_clicked && !nav.ok && mouse_x > left_x + width * 0.54f) index = (index + turn + count) % count; \
        else if (turn) play;
    TEST_ROW("Music", test_song, sound_song_count, sound_test_song(s->number))
    sound_label(text, sizeof text, e);
    TEST_ROW("Effect", test_effect, sound_effect_count, sound_test_effect(e->number))
    if (item("Stop", "Silence.")) sound_test_stop();
    if (page == PAGE_SOUND_TEST) window_sound_test();
}
static void sound_test_leave(void) { if (test_open) { window_sound_stop(); sound_test_end(); test_open = false; } }

static void folder_open(const char *path) {
    char url[1300];
    snprintf(url, sizeof url, "file://%s%s", *path == '/' ? "" : "/", path);
    if (SDL_OpenURL(url)) say("It is %s", path);
}
static bool mods_changed;                             /* read the files when the page is left */
static void files_again(void) {
    char err[1200] = "";
    mods_changed = false;
    if (assets_read(err, sizeof err)) { window_request_reset(); if (!*window_message() || !strcmp(window_message(), "Reset")) say("The files have been read again"); }
    else say("Nothing has changed. %s", err);
}
static void page_mods(void) {
    static uint32_t looked;
    if (!looked || SDL_GetTicks() - looked > 1000) { mods_look(); looked = SDL_GetTicks(); }
    for (int i = 0; i < mod_count; i++) {
        int turned = choice(mods[i].name, mods[i].on ? "On" : "Off", true, true, "Mods further down win over those above them. The game starts again when you leave this page.");
        if (turned) { mods[i].on = !mods[i].on; mods_changed = true; mods_write(); }
    }
    if (!mod_count) note("No mods yet.", SOFT);
    if (item("Read the files again", "After changing a picture, a sound or a stage. The game starts again.")) { mods_changed = true; open = false; }
    if (item("Open the folder for mods", "Each folder in it is a mod.")) { folder_create(player_path("mods")); folder_open(player_path("mods")); }
    if (item("Open the game's files", "Pictures (PNG), sounds (WAV), stages (Tiled) and numbers (JSON).")) folder_open(player_path("assets"));
    heading("HOW TO MAKE ONE");
    note("Make a folder in \"mods\" and give it a name. Copy what you want to change from \"assets\" into it, with the same folders and names, and edit the copy. "
         "For example mods/My colours/graphics/girl.png. The originals stay as they are.", SOFT);
}
static void page_extras(void) {
    if (item("Sound test", "Listen to the music and the effects.")) { sound_test_from = PAGE_EXTRAS; go(PAGE_SOUND_TEST); }
    if (item("Stage editor", "Build stages with the mouse, or change those of the game, and try them at once.")) { editor_open(); open = false; }
    if (item("Mods", "Change the game's pictures, sounds and stages.")) go(PAGE_MODS);
    if (item("Open the folder with your files", "States, screenshots, recordings and settings are in there.")) {
        folder_open(player_folder);
    }
    if (item("About", "Where this comes from.")) go(PAGE_ABOUT);
    heading("YOUR FILES");
    note(player_folder, SOFT);
}

static void help_line(const char *what, const char *keys) {
    ui_text(left_x + U(18), cursor_y, U(15), width * 0.42f - U(26), UI_LEFT, INK, what);
    ui_text(left_x + width * 0.42f, cursor_y, U(15), width * 0.58f - U(12), UI_LEFT, SOFT, keys);
    cursor_y += U(23);
}
static void help_action(const char *what, int action) {
    char text[330];
    snprintf(text, sizeof text, "%s", binding_text(0, false, action));
    if (input_pad_name(0) && settings.pad[0][action][0]) { strcat(text, "  /  "); strcat(text, binding_text(0, true, action)); }
    help_line(what, text);
}
static void page_help(void) {
    if (item("Back", "")) { if (asked_from == -1) open = false; else go(PAGE_MAIN); return; }
    heading("PLAYING");
    note("Reach the door of each field. Cast the line with a direction held; the hook sticks in walls and creatures. "
         "While you hang: up lets the line out, down pulls it in. Reel in a dizzy creature to put it in the rucksack.", INK);
    char walk[400] = "";
    static const int ways[] = { ACT_UP, ACT_DOWN, ACT_LEFT, ACT_RIGHT };
    for (int i = 0; i < 4; i++) { size_t n = strlen(walk); snprintf(walk + n, sizeof walk - n, "%s%.90s", i ? " " : "", binding_text(0, false, ways[i])); }
    if (!strcmp(walk, "Up Down Left Right")) strcpy(walk, "↑ ↓ ← →");
    if (input_pad_name(0)) strcat(walk, settings.stick ? "  /  D-pad, left stick" : "  /  D-pad");
    help_line("Walk, aim", walk);
    help_action("Jump", ACT_B);
    help_action("Cast, let go of the line", ACT_Y);
    help_action("Look to the left", ACT_L);
    help_action("Look to the right", ACT_R);
    help_action("Pause", ACT_START);
    help_action("Keep a recording (paused)", ACT_SELECT);
    heading("THE PROGRAM");
    help_action("This menu", ACT_MENU);
    if (input_pad_name(0)) help_line("", "or hold Select and Start");
    help_action("Quick save", ACT_QUICK_SAVE);
    help_action("Quick load", ACT_QUICK_LOAD);
    if (style_enhanced()) {
        help_action("Retry this field", ACT_RETRY);
        help_action("Rewind", ACT_REWIND);
        help_action("Fast forward", ACT_FAST);
    }
    help_action("Freeze", ACT_PAUSE);
    help_action("Next frame, when frozen", ACT_ADVANCE);
    help_action("Screenshot", ACT_SCREENSHOT);
    help_action("Fullscreen", ACT_FULLSCREEN);
    help_action("Reset", ACT_RESET);
}
static void page_welcome(void) {
    float high = U(150), wide = high * THUMB_W / THUMB_H;
    slots_look();
    Slot *s = &slots[SLOT_STOPPED];
    char text[120], when[48] = "";
    time_t t = s->when;
    strftime(when, sizeof when, "%Y-%m-%d  %H:%M", localtime(&t));
    snprintf(text, sizeof text, "You stopped in the middle of a game (%s). Go on from there?", when);
    note(text, INK);
    cursor_y += U(4);
    if (s->picture) {
        SDL_RenderCopy(renderer, s->picture, NULL, &(SDL_Rect){ lround(left_x + (width - wide) / 2), lround(cursor_y), lround(wide), lround(high) });
        cursor_y += high + U(10);
    }
    if (item("Go on", "Right where you were.")) { state_load_slot(SLOT_STOPPED); open = false; }
    if (item("Start from the title", "The other game stays under Load state, until you stop in the middle of a game again.")) open = false;
}
static void page_about(void) {
    if (item("Back", "")) { go(PAGE_EXTRAS); return; }
    cursor_y += U(8);
    ui_text(left_x, cursor_y, U(44), width, UI_CENTRE, ACCENT, "海腹川背");
    cursor_y += U(68);
    note("Umihara Kawase came out for the Super Famicom in 1994, by TNN and NHK Software. All its pictures, music and fields belong to their owners "
         "and come from your own cartridge; this program contains none of them.", INK);
    note("The program is the game's logic written anew in C from a study of the original. It is not made or approved by the game's owners.", INK);
    note("Uses SDL2 (zlib licence). Lettering: M PLUS Rounded 1c, copyright 2016 The Rounded M+ Project Authors, SIL Open Font License 1.1.", SOFT);
}

static void page_ask(void) {
    static const char *const text[] = { "Start over from the title? What is not saved will be gone.", "Quit? What is not saved will be gone.",
                                        "Replace what is saved here?", "Remove this saved state?", "Set all keys and buttons of this player back to normal?" };
    static const char *const yes[] = { "Reset", "Quit", "Replace", "Remove", "Back to normal" };
    note(text[question], INK);
    cursor_y += U(10);
    if (item("No, go back", "")) { answered(); return; }
    if (!item(yes[question], "")) return;
    int slot = question_slot;
    switch (question) {
    case ASK_RESET: window_request_reset(); open = false; break;
    case ASK_QUIT: window_quit(); break;
    case ASK_REPLACE: state_save_slot(slot); break;
    case ASK_DELETE: file_remove(slot_path(slot, "state")); file_remove(slot_path(slot, "thumb")); slots_read = false; break;
    case ASK_KEYS: bindings_defaults(controls_player); window_setting_changed(NULL); break;
    }
    answered();
}

/* ================================================ the frame around a page ================================================ */

static const struct { const char *title; int back; } page_info[PAGE_COUNT] = {
    [PAGE_MAIN] = { "Umihara Kawase", -1 }, [PAGE_SAVE] = { "Save state", PAGE_MAIN }, [PAGE_LOAD] = { "Load state", PAGE_MAIN },
    [PAGE_VIDEO] = { "Video", PAGE_MAIN }, [PAGE_SOUND] = { "Sound", PAGE_MAIN }, [PAGE_CONTROLS] = { "Controls", PAGE_MAIN },
    [PAGE_GAME] = { "Game", PAGE_MAIN }, [PAGE_SOUND_TEST] = { "Sound test", PAGE_EXTRAS }, [PAGE_EXTRAS] = { "Extras", PAGE_MAIN },
    [PAGE_HELP] = { "Help", PAGE_MAIN }, [PAGE_ABOUT] = { "About", PAGE_EXTRAS }, [PAGE_ASK] = { "One moment", -2 }, [PAGE_WELCOME] = { "Welcome back", -1 }, [PAGE_MODS] = { "Mods", PAGE_EXTRAS },
};
static void hints(float x, float y, float w) {
    char text[200];
    if (*window_message()) { ui_text(x, y - U(1), U(14), w, UI_LEFT, WARN, window_message()); return; }
    bool slots_page = page == PAGE_SAVE || page == PAGE_LOAD;
    if (input_last_was_pad())
        snprintf(text, sizeof text, "%s choose    %s back%s%s", input_button_label(PAD_BUTTON(SDL_CONTROLLER_BUTTON_A), 0),
                 input_button_label(PAD_BUTTON(SDL_CONTROLLER_BUTTON_B), 0), slots_page || page == PAGE_CONTROLS ? "    remove: " : "",
                 slots_page || page == PAGE_CONTROLS ? input_button_label(PAD_BUTTON(SDL_CONTROLLER_BUTTON_Y), 0) : "");
    else snprintf(text, sizeof text, "↑ ↓ ← → move    Enter choose    Esc back%s", slots_page || page == PAGE_CONTROLS ? "    Delete remove" : "");
    ui_text(x, y, U(13), w, UI_LEFT, FAINT, text);
}
/* the help lines speak of keys; with a controller in hand they name its buttons */
static void for_device(char *to, size_t n, const char *from) {
    static const struct { const char *key; int button; } word[] = { { "Enter", SDL_CONTROLLER_BUTTON_A }, { "Delete", SDL_CONTROLLER_BUTTON_Y } };
    size_t at = 0;
    while (*from && at + 1 < n) {
        const char *put = NULL;
        for (int i = 0; i < 2 && input_last_was_pad(); i++)
            if (!strncmp(from, word[i].key, strlen(word[i].key))) { put = input_button_label(PAD_BUTTON(word[i].button), 0); from += strlen(word[i].key); }
        if (put) at += snprintf(to + at, n - at, "%s", put); else to[at++] = *from++;
        if (at >= n) at = n - 1;
    }
    to[at] = 0;
}
static void one_picture(void) {
    static void (*const draw[PAGE_COUNT])(void) = {
        [PAGE_MAIN] = page_main, [PAGE_VIDEO] = page_video, [PAGE_SOUND] = page_sound, [PAGE_CONTROLS] = page_controls, [PAGE_GAME] = page_game,
        [PAGE_SOUND_TEST] = page_sound_test, [PAGE_EXTRAS] = page_extras, [PAGE_HELP] = page_help, [PAGE_ABOUT] = page_about, [PAGE_ASK] = page_ask, [PAGE_WELCOME] = page_welcome, [PAGE_MODS] = page_mods,
    };
    int now = page;
    bool slots_page = page == PAGE_SAVE || page == PAGE_LOAD;
    window_draw_game();
    ui_fill(0, 0, ui_w, ui_h, 0x90060C12);
    float w = fminf(U(620), ui_w - U(16)), h = fminf(U(520), ui_h - U(12)), x = (ui_w - w) / 2, y = (ui_h - h) / 2;
    ui_round(x, y, w, h, U(14), PANEL);
    ui_text(x + U(28), y + U(14), U(25), w - U(56), UI_LEFT, 0xFFFFFFFF, page_info[page].title);
    ui_fill(x + U(28), y + U(54), w - U(56), fmaxf(1, U(1)), 0xFF2B4052);
    left_x = x + U(12); width = w - U(24);
    view_top = y + U(62); view_bottom = y + h - U(68);

    /* moving about; the page itself uses what is left of `nav` */
    bool text_page = page == PAGE_HELP || page == PAGE_ABOUT;
    if (waiting_action < 0 && !slots_page && !text_page && row_total) {
        if (nav.down) { focus[page] = (focus[page] + 1) % row_total; keep_focus_visible = true; }
        if (nav.up) { focus[page] = (focus[page] + row_total - 1) % row_total; keep_focus_visible = true; }
        if (nav.tab_right) { focus[page] = focus[page] + 8 < row_total ? focus[page] + 8 : row_total - 1; keep_focus_visible = true; }
        if (nav.tab_left) { focus[page] = focus[page] > 8 ? focus[page] - 8 : 0; keep_focus_visible = true; }
    }
    if (mouse_wheel) scroll[page] -= mouse_wheel * U(60);
    mouse_wheel = 0;
    if (waiting_action < 0 && (nav.back || mouse_back)) {
        int to = page_info[page].back;
        if (page == PAGE_HELP && asked_from == -1) to = -1;
        if (page == PAGE_SOUND_TEST) to = sound_test_from;
        if (to == -2) to = asked_from;
        mouse_back = false;
        if (to == -1) { open = false; return; }
        go(to);
        now = page;
        slots_page = page == PAGE_SAVE || page == PAGE_LOAD;
        return;                                       /* drawn anew next time; this picture shows the empty frame for no longer than that */
    }

    if (nav.help && waiting_action < 0 && page != PAGE_ASK && page != PAGE_WELCOME) {
        if (page == PAGE_HELP) open = false; else go(PAGE_HELP);
        return;
    }

    help = ""; *focus_name = 0;
    rows = 0;
    cursor_y = view_top - scroll[page];
    SDL_Rect clip = { lround(x), lround(view_top), lround(w), lround(view_bottom - view_top) };
    SDL_RenderSetClipRect(renderer, &clip);
    float start = page_begin = cursor_y;
    if (slots_page) page_slots(page == PAGE_SAVE); else draw[page]();
    SDL_RenderSetClipRect(renderer, NULL);

    float content = cursor_y - start, room = view_bottom - view_top, most = fmaxf(0, content - room);
    if (now == page) {
        row_total = rows;
        if (focus[page] >= rows) focus[page] = rows ? rows - 1 : 0;
        if (keep_focus_visible) {
            if (focus[page] == 0) scroll[page] = 0;
            else if (focus_top < view_top) scroll[page] -= view_top - focus_top + U(26);
            else if (focus_bottom > view_bottom) scroll[page] += focus_bottom - view_bottom + U(6);
            keep_focus_visible = false;
        }
        /* pages of text have nothing to choose further down: up and down scroll */
        if (text_page) scroll[page] += (nav.down - nav.up) * U(60) + (nav.tab_right - nav.tab_left) * room * 0.8f;
        scroll[page] = fmaxf(0, fminf(scroll[page], most));
        if (most > 0) {
            float bar = room * room / content;
            ui_round(x + w - U(9), view_top + (room - bar) * scroll[page] / most, U(4), bar, U(2), 0xFF3B566E);
        }
        window_test_note(page_info[page].title, focus_name);
    }
    const char *told = window_message();
    if (*told && ui_text_width(U(14), told) > w - U(56)) {       /* too long for the last line: it gets the room of the help too */
        ui_paragraph(x + U(28), view_bottom + U(5), U(13), w - U(56), WARN, told);
        return;
    }
    char about[300];
    for_device(about, sizeof about, help);
    help = about;
    if (ui_paragraph(0, 0, U(14), w - U(56), 0, help) > U(30)) ui_paragraph(x + U(28), view_bottom + U(4), U(12.5f), w - U(56), SOFT, help);
    else ui_paragraph(x + U(28), view_bottom + U(6), U(14), w - U(56), SOFT, help);
    hints(x + U(28), y + h - U(25), w - U(56));
}

void menu_run(int first) {
    open = true;
    page = first;
    asked_from = first == PAGE_HELP || first == PAGE_ASK ? -1 : PAGE_MAIN;
    welcome = first == PAGE_WELCOME;
    question = ASK_RESET;
    focus[PAGE_ASK] = 0;
    focus[PAGE_MAIN] = 0;
    memset(scroll, 0, sizeof scroll);
    slots_read = false;
    keep_focus_visible = true;
    row_total = 0;
    input_nav_mode = true;
    input_menu_begins();
    input_nav_clear();
    memset(&nav, 0, sizeof nav);
    mouse_clicked = mouse_back = mouse_moved = mouse_down = false;
    mouse_wheel = 0;
    window_test_note("open", "");
    while (open) {
        int before = page;
        one_picture();
        if (test_open && page != PAGE_SOUND_TEST) sound_test_leave();
        if (page != before) row_total = 0;
        if (mods_changed && page != PAGE_MODS) files_again();
        mouse_clicked = mouse_back = mouse_moved = false;
        if (!open) break;
        window_show(true);
        window_events();
        nav = input_nav();
    }
    if (mods_changed) files_again();
    sound_test_leave();
    if (waiting_action >= 0) waiting_action = -1;
    slots_forget();
    welcome = false;
    input_nav_mode = false;
    input_menu_ends();
    window_test_note("closed", "");
}

/* ================================================ the first start ================================================ */

bool menu_start_screen(char *path, size_t n, const char *trouble) {
    bool dialog = true, chosen = false, gone = false;
    const char *remark = "";
    int at = 0;
    input_nav_mode = true;
    input_nav_clear();
    *dropped_file = 0;
    mouse_clicked = mouse_back = false;
    while (!chosen && !gone) {
        window_draw_game();
        ui_fill(0, 0, ui_w, ui_h, 0xFF132433);
        float w = fminf(U(560), ui_w - U(32)), x = (ui_w - w) / 2, y = fmaxf(U(10), ui_h / 2 - U(225));
        const char *text = *remark ? remark : trouble;
        if (*text && y + U(124 + 134 + 50) + ui_paragraph(0, 0, U(15), w - U(16), 0, text) > ui_h) y = U(6);     /* a small window: rather the buttons than the title */
        else {
            ui_text(x, y, U(52), w, UI_CENTRE, ACCENT, "海腹川背");
            ui_text(x, y + U(74), U(24), w, UI_CENTRE, 0xFFFFFFFF, "Umihara Kawase");
            y += U(124);
        }
        ui_round(x, y, w, U(118), U(14), 0xFF3B566E);
        ui_round(x + U(2), y + U(2), w - U(4), U(114), U(12), 0xFF1A3144);
        ui_text(x, y + U(18), U(20), w, UI_CENTRE, INK, "Drop your Umihara Kawase (Japan)");
        ui_text(x, y + U(46), U(20), w, UI_CENTRE, INK, "ROM on this window");
        ui_text(x, y + U(82), U(14), w, UI_CENTRE, SOFT, "a .sfc or .smc file of 1 MiB, needed only this once");
        y += U(134);
        if (*text) y += ui_paragraph(x + U(8), y, U(15), w - U(16), WARN, text) + U(10);

        Nav k = input_nav();
        static const char *const button[] = { "Choose a file...", "Quit" };
        if (k.up || k.down || k.left || k.right) at ^= 1;
        bool use = k.ok;
        for (int i = 0; i < 2; i++) {
            float bw = i ? U(110) : U(200), bx = ui_w / 2.0f - U(160) + (i ? U(210) : 0);
            if (inside(bx, y, bw, U(38))) { if (mouse_moved) at = i; if (mouse_clicked) { at = i; use = true; } }
            ui_round(bx, y, bw, U(38), U(10), at == i ? ACCENT : 0xFF29435A);
            ui_text(bx, y + U(7), U(17), bw, UI_CENTRE, at == i ? 0xFF101A26 : INK, button[i]);
        }
        y += U(50);
        ui_paragraph(x + U(8), y, U(13), w - U(16), FAINT, "What the game needs is taken from it and kept beside your saves. Nothing is sent anywhere.");
        mouse_clicked = mouse_moved = false;
        window_draw_message();
        window_test_note("start screen", dialog ? button[at] : "");
        window_show(true);
        window_events();

        if (k.back || (use && at == 1)) gone = true;
        else if (use) { dialog_start(); remark = ""; }
        switch (dialog_result(path, n)) {
        case DIALOG_CHOSEN: chosen = true; break;
        case DIALOG_MISSING: remark = "This system has no file dialog I know of. Drop the file on this window, or start the program with its path."; break;
        }
        if (*dropped_file) { snprintf(path, n, "%s", dropped_file); *dropped_file = 0; chosen = true; }
    }
    input_nav_mode = false;
    input_release_all();
    return chosen;
}
