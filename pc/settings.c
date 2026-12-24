/* umihara.ini: lines "name = value". Written so that a hand-edited file survives: comments, order and unknown names stay. */
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "settings.h"
#include "ui.h"
#include "assets_files.h"

struct Settings settings;
char settings_problem[256];

static const char *const off_on[] = { "off", "on" }, *const off_on_label[] = { "Off", "On" };
static const char *const scaling[] = { "sharp", "integer", "smooth", "scanlines", "crt" };
static const char *const scaling_label[] = { "Sharp", "Whole steps", "Smooth", "Scanlines", "CRT" };
static const char *const aspect[] = { "4:3", "square" }, *const aspect_label[] = { "4:3, as on a TV", "Square" };
static const char *const view[] = { "original", "16:10", "16:9", "fit" };
static const char *const view_label[] = { "4:3, as on the console", "Wide 16:10", "Wide 16:9", "Fit window" };
static const char *const wide_hud[] = { "middle", "edges" }, *const wide_hud_label[] = { "In the middle", "At the edges" };
static const char *const interpolation[] = { "original", "cubic", "none" };
static const char *const interpolation_label[] = { "Original", "Clearer (cubic)", "None (raw)" };
static const char *const latency[] = { "low", "normal", "safe" }, *const latency_label[] = { "Low", "Normal", "Safe" };

static const char *const style[] = { "original", "enhanced" }, *const style_label[] = { "Original", "Enhanced" };
static const char *const timer[] = { "off", "sometimes", "always" }, *const timer_label[] = { "Off", "When it matters", "Always" };

#define SWITCH off_on, off_on_label, ""
#define LOCKED(value) ((value) + 1)
const SettingInfo setting_info[] = {
    { "window_width", &settings.window_width, 0, 0, 16384, 1, NULL, NULL, "", "Window width", "Width of the window; 0 = choose by the screen." },
    { "window_height", &settings.window_height, 0, 0, 16384, 1, NULL, NULL, "", "Window height", "Height of the window; 0 = choose by the screen." },
    { "fullscreen", &settings.fullscreen, 0, 0, 1, 1, SWITCH, "Fullscreen", "Fill the whole screen. F11 or Alt+Enter switch at any time." },
    { "play_style", &settings.play_style, STYLE_ENHANCED, 0, 1, 1, style, style_label, "", "Play style",
      "The same game. Enhanced: wider view, retry, rewind. Original: as on the console. Your settings return when you switch back." },
    { "autosave", &settings.autosave, 1, 0, 1, 1, SWITCH, "Save by itself",
      "At each new field, and when you close the game: the next start offers to go on there." },
    { "timer", &settings.timer, TIMER_SOMETIMES, 0, 2, 1, timer, timer_label, "", "Show the clocks",
      "The game's hidden 30 minutes, the time in this field and your best. When it matters: at first, in a pause, and near the end.", LOCKED(TIMER_OFF) },
    { "steady_water", &settings.steady_water, 1, 0, 1, 1, SWITCH, "Steady water",
      "The console draws the water darker in every other picture, which flickers. On: always halfway.", LOCKED(0) },
    { "reel_while_steering", &settings.reel_steer, 0, 0, 1, 1, SWITCH, "Reel while steering",
      "Up and down work the line while you also hold left or right. The original wants them alone. Recordings remember it.", LOCKED(0) },
    { "stopped", &settings.stopped, 0, 0, 1, 1, SWITCH, "", "" },
    { "vsync", &settings.vsync, 1, 0, 1, 1, SWITCH, "Wait for the display (vsync)",
      "On: no tearing. Off: the shortest delay between button and picture." },
    { "scaling", &settings.scaling, SCALE_SHARP, 0, 4, 1, scaling, scaling_label, "", "Scaling",
      "Sharp: crisp pixels at any size. Whole steps: only exact multiples, with a border. Scanlines and CRT imitate a TV." },
    { "pixel_aspect", &settings.square_pixels, 0, 0, 1, 1, aspect, aspect_label, "", "Pixel shape",
      "A TV showed the picture a little wider than its pixels. Square shows them as they were drawn." },
    { "view", &settings.view, VIEW_16_9, 0, 3, 1, view, view_label, "", "View width",
      "See more of the field to the left and right.", LOCKED(VIEW_ORIGINAL) },
    { "wide_hud", &settings.hud_edges, 1, 0, 1, 1, wide_hud, wide_hud_label, "", "Score and time",
      "In a wider view: at the edges of the screen, or together in the middle." },
    { "sprite_limit", &settings.sprite_limit, 0, 0, 1, 1, SWITCH, "Console's sprite limit",
      "On: too many figures side by side flicker, as on the console (only in the 4:3 view).", LOCKED(1) },
    { "volume", &settings.volume, 100, 0, 100, 5, NULL, NULL, "%", "Volume", "Everything together." },
    { "music", &settings.music, 100, 0, 100, 5, NULL, NULL, "%", "Music", "The music alone." },
    { "effects", &settings.effects, 100, 0, 100, 5, NULL, NULL, "%", "Effects", "The sound effects alone." },
    { "interpolation", &settings.interpolation, 0, 0, 2, 1, interpolation, interpolation_label, "", "Sample playback",
      "Original: the console's slightly muffled sound. Cubic is clearer, raw is harsh.", LOCKED(0) },
    { "sound_buffer", &settings.latency, LATENCY_NORMAL, 0, 2, 1, latency, latency_label, "", "Sound delay",
      "Choose Safe if the sound crackles, Low if it seems late." },
    { "rewind", &settings.rewind, 1, 0, 1, 1, SWITCH, "Rewind", "Keep a history, so that holding the rewind key goes back in time.", LOCKED(0) },
    { "fast_speed", &settings.fast_speed, 4, 2, 10, 1, NULL, NULL, " times", "Fast forward speed", "How fast the game runs while the key is held." },
    { "pause_unfocused", &settings.pause_unfocused, 1, 0, 1, 1, SWITCH, "Pause in the background", "Stop the game while another window is in front." },
    { "rumble", &settings.rumble, 0, 0, 1, 1, SWITCH, "Rumble", "The controller shakes for a catch and for a lost life. The original had no such thing." },
    { "stick", &settings.stick, 1, 0, 1, 1, SWITCH, "Left stick moves too", "Use the left stick like the direction pad." },
    { "player_2_plays", &settings.both_play, 1, 0, 1, 1, SWITCH, "Player 2 plays too",
      "The game is for one player. On: player 2's controller and keys do the same as player 1's, for taking turns." },
    { "dead_zone", &settings.dead_zone, 35, 5, 90, 5, NULL, NULL, "%", "Stick dead zone", "How far the stick must be pushed before it counts." },
};
const int setting_count = sizeof setting_info / sizeof *setting_info;

const SettingInfo *setting_find(const int *value) {
    for (int i = 0; i < setting_count; i++) if (setting_info[i].value == value) return &setting_info[i];
    return NULL;
}

bool setting_locked(const int *value) {
    const SettingInfo *s = setting_find(value);
    return s && s->original && !style_enhanced();
}
int setting_now(const int *value) { return setting_locked(value) ? setting_find(value)->original - 1 : *value; }

/* B and X are the same to the game (jump), Y and A too (line): the console's pad has both for either hand position */
const ActionInfo action_info[ACT_COUNT] = {
    [ACT_UP] = { "up", "Up" }, [ACT_DOWN] = { "down", "Down" }, [ACT_LEFT] = { "left", "Left" }, [ACT_RIGHT] = { "right", "Right" },
    [ACT_B] = { "b", "Jump (B)" }, [ACT_Y] = { "y", "Fishing line (Y)" }, [ACT_A] = { "a", "Fishing line (A)" }, [ACT_X] = { "x", "Jump (X)" },
    [ACT_L] = { "l", "Look left (L)" }, [ACT_R] = { "r", "Look right (R)" }, [ACT_START] = { "start", "Start" }, [ACT_SELECT] = { "select", "Select" },
    [ACT_REWIND] = { "rewind", "Rewind (hold)" }, [ACT_FAST] = { "fast", "Fast forward (hold)" },
    [ACT_QUICK_SAVE] = { "quick_save", "Quick save" }, [ACT_QUICK_LOAD] = { "quick_load", "Quick load" },
    [ACT_PAUSE] = { "pause", "Freeze" }, [ACT_ADVANCE] = { "advance", "Next frame, when frozen" },
    [ACT_SCREENSHOT] = { "screenshot", "Screenshot" }, [ACT_FULLSCREEN] = { "fullscreen", "Fullscreen" },
    [ACT_RESET] = { "reset", "Reset" }, [ACT_HELP] = { "help", "Help" }, [ACT_MENU] = { "menu", "Menu" }, [ACT_RETRY] = { "retry", "Retry this field" },
};

/* ---- names of keys and pad inputs ---- */
static const struct { const char *sdl, *file; } key_alias[] = {      /* characters with a meaning in the file */
    { ",", "Comma" }, { ";", "Semicolon" }, { "#", "Hash" }, { "=", "Equals" },
};
const char *key_name(int scancode) {
    const char *name = scancode ? SDL_GetScancodeName(scancode) : "";
    for (int i = 0; i < 4; i++) if (!strcmp(name, key_alias[i].sdl)) return key_alias[i].file;
    return name;
}
static int key_from_name(const char *name) {
    for (int i = 0; i < 4; i++) if (!SDL_strcasecmp(name, key_alias[i].file)) name = key_alias[i].sdl;
    return SDL_GetScancodeFromName(name);
}
const char *pad_input_name(int input) {
    static char text[32];
    if (input >= PAD_AXIS(0, 0)) {
        int axis = (input - 100) / 2, high = (input - 100) & 1;
        const char *name = SDL_GameControllerGetStringForAxis(axis);
        bool trigger = axis >= SDL_CONTROLLER_AXIS_TRIGGERLEFT;
        snprintf(text, sizeof text, "%s%s", trigger ? "" : high ? "+" : "-", name ? name : "?");
        return text;
    }
    const char *name = input ? SDL_GameControllerGetStringForButton(input - 1) : "";
    return name ? name : "";
}
static int pad_input_from_name(const char *name) {
    int sign = *name == '+' || *name == '-';
    SDL_GameControllerAxis axis = SDL_GameControllerGetAxisFromString(name + sign);
    if (axis != SDL_CONTROLLER_AXIS_INVALID) return PAD_AXIS(axis, *name != '-');
    SDL_GameControllerButton button = SDL_GameControllerGetButtonFromString(name);
    return button == SDL_CONTROLLER_BUTTON_INVALID ? 0 : PAD_BUTTON(button);
}

/* ---- defaults ---- */
void bindings_defaults(int player) {
    static const int keys[ACT_COUNT][KEYS] = {
        [ACT_UP] = { SDL_SCANCODE_UP }, [ACT_DOWN] = { SDL_SCANCODE_DOWN }, [ACT_LEFT] = { SDL_SCANCODE_LEFT }, [ACT_RIGHT] = { SDL_SCANCODE_RIGHT },
        [ACT_B] = { SDL_SCANCODE_Z, SDL_SCANCODE_S }, [ACT_Y] = { SDL_SCANCODE_X, SDL_SCANCODE_A }, [ACT_A] = { SDL_SCANCODE_D }, [ACT_X] = { SDL_SCANCODE_W },
        [ACT_L] = { SDL_SCANCODE_Q }, [ACT_R] = { SDL_SCANCODE_E }, [ACT_START] = { SDL_SCANCODE_RETURN },
        [ACT_SELECT] = { SDL_SCANCODE_RSHIFT, SDL_SCANCODE_BACKSPACE },
        [ACT_REWIND] = { SDL_SCANCODE_R }, [ACT_FAST] = { SDL_SCANCODE_TAB }, [ACT_QUICK_SAVE] = { SDL_SCANCODE_F5 }, [ACT_QUICK_LOAD] = { SDL_SCANCODE_F7 },
        [ACT_PAUSE] = { SDL_SCANCODE_P, SDL_SCANCODE_PAUSE }, [ACT_ADVANCE] = { SDL_SCANCODE_N }, [ACT_SCREENSHOT] = { SDL_SCANCODE_F12 },
        [ACT_FULLSCREEN] = { SDL_SCANCODE_F11 }, [ACT_RESET] = { SDL_SCANCODE_F9 }, [ACT_HELP] = { SDL_SCANCODE_F1 }, [ACT_MENU] = { SDL_SCANCODE_ESCAPE },
        [ACT_RETRY] = { SDL_SCANCODE_F2 },
    };
    static const int buttons[ACT_COUNT] = {           /* by position: SDL's A is the lower button, which is B on the console */
        [ACT_UP] = PAD_BUTTON(SDL_CONTROLLER_BUTTON_DPAD_UP), [ACT_DOWN] = PAD_BUTTON(SDL_CONTROLLER_BUTTON_DPAD_DOWN),
        [ACT_LEFT] = PAD_BUTTON(SDL_CONTROLLER_BUTTON_DPAD_LEFT), [ACT_RIGHT] = PAD_BUTTON(SDL_CONTROLLER_BUTTON_DPAD_RIGHT),
        [ACT_B] = PAD_BUTTON(SDL_CONTROLLER_BUTTON_A), [ACT_A] = PAD_BUTTON(SDL_CONTROLLER_BUTTON_B),
        [ACT_Y] = PAD_BUTTON(SDL_CONTROLLER_BUTTON_X), [ACT_X] = PAD_BUTTON(SDL_CONTROLLER_BUTTON_Y),
        [ACT_L] = PAD_BUTTON(SDL_CONTROLLER_BUTTON_LEFTSHOULDER), [ACT_R] = PAD_BUTTON(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER),
        [ACT_START] = PAD_BUTTON(SDL_CONTROLLER_BUTTON_START), [ACT_SELECT] = PAD_BUTTON(SDL_CONTROLLER_BUTTON_BACK),
        [ACT_REWIND] = PAD_AXIS(SDL_CONTROLLER_AXIS_TRIGGERLEFT, 1), [ACT_FAST] = PAD_AXIS(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 1),
        [ACT_MENU] = PAD_BUTTON(SDL_CONTROLLER_BUTTON_GUIDE), [ACT_RETRY] = PAD_BUTTON(SDL_CONTROLLER_BUTTON_RIGHTSTICK),
    };
    memset(settings.key[player], 0, sizeof settings.key[player]);
    memset(settings.pad[player], 0, sizeof settings.pad[player]);
    if (player == 0) memcpy(settings.key[0], keys, sizeof keys);
    for (int a = 0; a < (player ? ACT_GAME_COUNT : ACT_COUNT); a++) settings.pad[player][a][0] = buttons[a];
}
void settings_defaults(void) {
    for (int i = 0; i < setting_count; i++) *setting_info[i].value = setting_info[i].normal;
    for (int p = 0; p < PLAYERS; p++) bindings_defaults(p);
}

/* ---- the file ---- */
static int line_number;
static void problem(const char *what, const char *detail) {
    char text[256];
    snprintf(text, sizeof text, "umihara.ini, line %d: %s \"%.60s\"", line_number, what, detail);
    fprintf(stderr, "%s\n", text);
    if (!*settings_problem) snprintf(settings_problem, sizeof settings_problem, "%s", text);
}
static char *trim(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    char *end = s + strlen(s);
    while (end > s && strchr(" \t\r", end[-1])) *--end = 0;
    return s;
}
/* the binding list a name stands for: key_jump, pad_jump, p2_key_jump... NULL = it is none */
static int *binding(const char *name, bool *is_pad) {
    int player = 0;
    if (!strncmp(name, "p2_", 3)) { player = 1; name += 3; }
    if (strncmp(name, "key_", 4) && strncmp(name, "pad_", 4)) return NULL;
    *is_pad = *name == 'p';
    for (int a = 0; a < (player ? ACT_GAME_COUNT : ACT_COUNT); a++)
        if (!strcmp(name + 4, action_info[a].key)) return *is_pad ? settings.pad[player][a] : settings.key[player][a];
    return NULL;
}
static void read_list(int *list, bool is_pad, char *text) {
    int found[KEYS] = { 0 }, n = 0, max = is_pad ? PAD_INPUTS : KEYS;
    bool wrong = false;
    for (char *next, *word = text; word; word = next) {
        next = strchr(word, ',');
        if (next) *next++ = 0;
        word = trim(word);
        if (!*word || !strcmp(word, "none")) continue;
        int code = is_pad ? pad_input_from_name(word) : key_from_name(word);
        if (!code) { problem(is_pad ? "unknown button" : "unknown key", word); wrong = true; }
        else if (n < max) found[n++] = code;
    }
    if (n || !wrong) memcpy(list, found, max * sizeof *list);        /* nothing usable: what was there stays */
}
static void read_setting(const SettingInfo *s, const char *text) {
    char *end;
    long n = strtol(text, &end, 10);
    if (s->names) {
        for (int i = s->low; i <= s->high; i++) if (!SDL_strcasecmp(text, s->names[i])) { *s->value = i; return; }
        if (s->names == off_on && end != text && !*end && (n == 0 || n == 1)) { *s->value = n; return; }
    } else if (end != text && !*end && n >= s->low && n <= s->high) { *s->value = n; return; }
    char what[64];
    snprintf(what, sizeof what, "%s cannot be", s->key);
    problem(what, text);
}
/* "name = value   # comment" into its parts; false = blank, comment, section or not a setting */
static bool split(char *line, char **name, char **value, char **comment) {
    static char none[] = "";
    *comment = none;
    for (char *c = line; *c; c++)
        if ((*c == '#' || *c == ';') && (c == line || c[-1] == ' ' || c[-1] == '\t')) { *c = 0; *comment = c + 1; break; }
    char *equals = strchr(line, '=');
    if (!equals) return false;
    *equals = 0;
    *name = trim(line); *value = trim(equals + 1);
    return **name;
}
static const char *next_line(const char *at, char *line, size_t n) {
    size_t length = strcspn(at, "\n");
    snprintf(line, n, "%.*s", (int)(length < n ? length : n - 1), at);
    return at[length] ? at + length + 1 : NULL;
}

bool settings_load(const char *path) {
    size_t size;
    *settings_problem = 0;
    char *text = player_read(path, 1 << 20, &size);
    if (!text) {
        if (!file_exists(path)) return true;
        snprintf(settings_problem, sizeof settings_problem, "umihara.ini cannot be read, so the settings are the normal ones.");
        return false;
    }
    if (memchr(text, 0, size)) {                      /* not a text file: put it aside rather than write over it */
        char aside[1200];
        snprintf(aside, sizeof aside, "%s.damaged", path);
        file_rename(path, aside);
        snprintf(settings_problem, sizeof settings_problem, "umihara.ini was damaged. It is now umihara.ini.damaged, and the settings are back to normal.");
        fprintf(stderr, "%s\n", settings_problem);
        free(text);
        return false;
    }
    line_number = 0;
    bool has_style = false;
    for (const char *at = strncmp(text, "\xEF\xBB\xBF", 3) ? text : text + 3; at; ) {
        char line[512], *name, *value, *comment;
        bool is_pad;
        int *list;
        at = next_line(at, line, sizeof line);
        line_number++;
        if (!split(line, &name, &value, &comment)) {
            char *rest = trim(line);
            if (*rest && *rest != '[') problem("this is not \"name = value\":", rest);
            continue;
        }
        const SettingInfo *s = NULL;
        for (int i = 0; i < setting_count; i++) if (!strcmp(name, setting_info[i].key)) s = &setting_info[i];
        if (s) { read_setting(s, value); has_style |= s->value == &settings.play_style; }
        else if ((list = binding(name, &is_pad))) read_list(list, is_pad, value);
        else fprintf(stderr, "umihara.ini, line %d: unknown name \"%s\", left as it is\n", line_number, name);
    }
    free(text);
    /* Before there were play styles, every file said "view = original" unless the player had changed it: that was the default, not a choice */
    if (!has_style && settings.view == VIEW_ORIGINAL) settings.view = VIEW_16_9;
    return !*settings_problem;
}

static void write_value(char *to, size_t n, const SettingInfo *s, const int *list, bool is_pad) {
    if (s) {
        if (s->names) snprintf(to, n, "%s", s->names[*s->value]);
        else snprintf(to, n, "%d", *s->value);
        return;
    }
    *to = 0;
    for (int i = 0; i < (is_pad ? PAD_INPUTS : KEYS); i++) {
        const char *name = !list[i] ? "" : is_pad ? pad_input_name(list[i]) : key_name(list[i]);
        size_t used = strlen(to);
        if (*name) snprintf(to + used, n - used, "%s%s", used ? ", " : "", name);
    }
    if (!*to) snprintf(to, n, "none");
}
typedef struct { char *text; size_t size, room; } Buffer;
static void put(Buffer *b, const char *s) {
    size_t n = strlen(s);
    if (b->size + n + 1 > b->room) b->text = SDL_realloc(b->text, b->room = (b->size + n + 1) * 2);
    memcpy(b->text + b->size, s, n + 1);
    b->size += n;
}
static void put_line(Buffer *b, const char *name, const char *value, const char *comment) {
    char line[1024];
    int n = snprintf(line, sizeof line, "%s = %s", name, value);
    if (*comment) snprintf(line + n, sizeof line - n, "%*s#%s", n < 28 ? 28 - n : 1, "", comment);
    put(b, line); put(b, "\n");
}

bool settings_save(const char *path) {
    enum { NAMES = 512 };
    static char written[NAMES][32];
    int count = 0;
    Buffer out = { 0 };
    char name[40], value[256], comment[256];
    size_t size;
    char *old = player_read(path, 1 << 20, &size);
    if (old && memchr(old, 0, size)) { free(old); old = NULL; }
    size_t length = old ? strlen(old) : 0;
    if (length && old[length - 1] == '\n') old[length - 1] = 0;
    if (!length) put(&out, "# Umihara Kawase: settings. The menu writes this file (Esc); you may also edit it while the game is closed.\n"
                           "# A deleted line goes back to its normal value.\n");
    for (const char *at = length ? old : NULL; at; ) {
        char line[512], copy[512], *key, *was, *note;
        bool is_pad = false;
        size_t full = strcspn(at, "\n");
        const char *start = at;
        at = next_line(at, line, sizeof line);
        strcpy(copy, line);
        const SettingInfo *s = NULL;
        int *list = NULL;
        if (full < sizeof line && split(copy, &key, &was, &note)) {
            for (int i = 0; i < setting_count; i++) if (!strcmp(key, setting_info[i].key)) s = &setting_info[i];
            if (!s) list = binding(key, &is_pad);
        }
        if (s || list) {
            char *end = note + strlen(note);
            if (end > note && end[-1] == '\r') end[-1] = 0;
            write_value(value, sizeof value, s, list, is_pad);
            put_line(&out, key, value, note);
            if (count < NAMES) snprintf(written[count++], sizeof *written, "%s", key);
        } else {                                      /* as it was, however long */
            char *whole = SDL_malloc(full + 2);
            memcpy(whole, start, full); whole[full] = '\n'; whole[full + 1] = 0;
            put(&out, whole);
            SDL_free(whole);
        }
    }
    bool heading = false;
    for (int i = 0; i < setting_count + PLAYERS * 2 * ACT_COUNT; i++) {
        const SettingInfo *s = i < setting_count ? &setting_info[i] : NULL;
        int *list = NULL, b = i - setting_count, player = b / (2 * ACT_COUNT), action = b % ACT_COUNT;
        bool is_pad = b / ACT_COUNT & 1, known = false;
        *comment = 0;
        if (s) {
            snprintf(name, sizeof name, "%s", s->key);
            if (s->names) for (int v = s->low; v <= s->high; v++) { strcat(comment, v == s->low ? " " : ", "); strcat(comment, s->names[v]); }
            else snprintf(comment, sizeof comment, " %d to %d", s->low, s->high);
        } else {
            if (player && action >= ACT_GAME_COUNT) continue;
            snprintf(name, sizeof name, "%s%s%s", player ? "p2_" : "", is_pad ? "pad_" : "key_", action_info[action].key);
            snprintf(comment, sizeof comment, " %s", action_info[action].title);
            list = binding(name, &is_pad);
        }
        for (int k = 0; k < count; k++) known |= !strcmp(written[k], name);
        if (known) continue;
        if (!s && !heading && !length) put(&out, "\n# Keys and controller buttons, separated by commas; none = nothing. p2_ is player 2.\n"
                                                 "# Buttons go by position: a is the lower one, b the right, x the left, y the upper.\n");
        heading |= !s;
        write_value(value, sizeof value, s, list, is_pad);
        put_line(&out, name, value, length ? "" : comment);
    }
    free(old);
    bool ok = player_write(path, out.text, out.size);
    SDL_free(out.text);
    return ok;
}
