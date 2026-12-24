/* Keyboard and controllers: the game's pads, hotkeys, moving about in the menu, and catching a key for a new binding. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "settings.h"
#include "ui.h"
#include "assets_files.h"

enum { INPUTS = PAD_AXIS(SDL_CONTROLLER_AXIS_MAX, 0) };
static SDL_GameController *pads[PLAYERS];
static bool blocked[PLAYERS][INPUTS];                 /* counts for nothing until it is let go */
static bool pad_tapped[PLAYERS][INPUTS];              /* like `tapped`: pressed since the game last looked, perhaps let go already */
static bool kept[PLAYERS][INPUTS];                    /* held since before the menu opened: still held when it closes */
static bool down[SDL_NUM_SCANCODES], tapped[SDL_NUM_SCANCODES];       /* tapped: also a press shorter than a frame counts */
static bool pressed[ACT_COUNT], was_held[ACT_COUNT];
static int chord_frames;
static bool chord;                                    /* Select and Start are down together: not for the game */
static bool last_was_pad, lost;
bool input_nav_mode;

/* ---- controllers ---- */
static void open_pad(int index) {
    if (!SDL_IsGameController(index)) return;
    SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(index);
    for (int p = 0; p < PLAYERS; p++) if (pads[p] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pads[p])) == id) return;
    for (int p = 0; p < PLAYERS; p++) {
        if (pads[p]) continue;
        if (!(pads[p] = SDL_GameControllerOpen(index))) return;
        SDL_GameControllerSetPlayerIndex(pads[p], p);
        memset(blocked[p], 0, sizeof blocked[p]);
        say("Player %d: %s", p + 1, input_pad_name(p));
        return;
    }
}
void input_open_pads(const char *program, const char *folder) {
    char path[1200];
    for (int i = 0; i < 2; i++) {
        snprintf(path, sizeof path, "%sgamecontrollerdb.txt", i ? folder : program);
        if (file_exists(path)) SDL_GameControllerAddMappingsFromFile(path);
    }
    for (int i = 0; i < SDL_NumJoysticks(); i++) open_pad(i);
}
const char *input_pad_name(int p) {
    if (!pads[p]) return NULL;
    const char *name = SDL_GameControllerName(pads[p]);
    return name ? name : "Controller";
}
void input_rumble(int strength, int ms) {
    for (int p = 0; p < PLAYERS; p++)
        if (pads[p] && settings.rumble && (p == 0 || settings.both_play)) SDL_GameControllerRumble(pads[p], strength * 655, strength * 655, ms);
}
static bool pad_raw(int p, int input) {
    if (!pads[p] || !input) return false;
    if (input < PAD_AXIS(0, 0)) return SDL_GameControllerGetButton(pads[p], input - 1) || pad_tapped[p][input];
    int v = SDL_GameControllerGetAxis(pads[p], (input - 100) / 2);
    return (input & 1 ? v : -v) > 16000;
}
static bool pad_down(int p, int input) {
    bool now = pad_raw(p, input);
    if (!now) blocked[p][input] = false;
    return now && !blocked[p][input];
}
/* Eight equal directions. The one it has holds on a little beyond its edges, and into the dead zone: every change of direction makes the
 * game stop reeling for five frames, so a thumb resting near an edge must not flicker between two of them. */
static uint16_t stick_bits(int p) {
    enum { EDGE = 8, LEAVE = 5 };                     /* degrees; percent */
    static int last[PLAYERS] = { -1, -1 };
    if (!pads[p] || !settings.stick) { last[p] = -1; return 0; }
    double x = SDL_GameControllerGetAxis(pads[p], SDL_CONTROLLER_AXIS_LEFTX) / 32767.0;
    double y = SDL_GameControllerGetAxis(pads[p], SDL_CONTROLLER_AXIS_LEFTY) / 32767.0;
    if (hypot(x, y) * 100 < settings.dead_zone - (last[p] < 0 ? 0 : LEAVE)) { last[p] = -1; return 0; }
    double eighths = atan2(y, x) / (3.14159265358979 / 4);
    double off = fabs(eighths - last[p]);             /* the way round the circle of 8, whichever is shorter */
    if (off > 8) off -= 8;
    if (off > 4) off = 8 - off;
    if (last[p] < 0 || off > 0.5 + EDGE / 45.0) last[p] = (int)lround(eighths + 8) & 7;
    static const uint16_t direction[8] = { 0x0100, 0x0500, 0x0400, 0x0600, 0x0200, 0x0A00, 0x0800, 0x0900 };   /* from the right, clockwise */
    return direction[last[p]];
}

/* ---- keys ---- */
static bool action_key(int player, int action, int key) {
    for (int i = 0; i < KEYS; i++) if (key && settings.key[player][action][i] == key) return true;
    return action == ACT_MENU && key == SDL_SCANCODE_ESCAPE;          /* whatever the file says, there is a way to the menu */
}
static bool action_on_keys(int player, int action) {
    for (int i = 0; i < KEYS; i++) { int k = settings.key[player][action][i]; if (k && (down[k] || tapped[k])) return true; }
    return false;
}
static bool action_on_pad(int player, int action) {
    for (int i = 0; i < PAD_INPUTS; i++) if (pad_down(player, settings.pad[player][action][i])) return true;
    return action == ACT_MENU && pad_down(player, PAD_BUTTON(SDL_CONTROLLER_BUTTON_GUIDE));
}
bool input_held(int action) {
    if (input_nav_mode) return false;
    for (int i = 0; i < KEYS; i++) { int k = settings.key[0][action][i]; if (k && down[k]) return true; }
    return action_on_pad(0, action);
}

static void find_presses(void) {                      /* on the pads; keys report theirs in input_event */
    for (int a = ACT_GAME_COUNT; a < ACT_COUNT; a++) {
        bool now = action_on_pad(0, a);
        if (now && !was_held[a] && !input_nav_mode) pressed[a] = true;
        was_held[a] = now;
    }
}
bool input_pressed(int action) {
    find_presses();
    bool p = pressed[action];
    pressed[action] = false;
    return p;
}

static uint16_t pad_bits(int player) {
    static const uint16_t bit[ACT_GAME_COUNT] = {
        [ACT_UP] = 0x0800, [ACT_DOWN] = 0x0400, [ACT_LEFT] = 0x0200, [ACT_RIGHT] = 0x0100, [ACT_B] = 0x8000, [ACT_Y] = 0x4000,
        [ACT_A] = 0x0080, [ACT_X] = 0x0040, [ACT_L] = 0x0020, [ACT_R] = 0x0010, [ACT_START] = 0x1000, [ACT_SELECT] = 0x2000,
    };
    uint16_t pad = stick_bits(player);
    for (int a = 0; a < ACT_GAME_COUNT; a++) if (action_on_keys(player, a) || action_on_pad(player, a)) pad |= bit[a];
    return pad;
}
uint16_t input_pad(int player) {
    enum { BOTH = 0x3000 };
    find_presses();
    uint16_t pad = pad_bits(player);
    if (player == 0) {
        if (settings.both_play) pad |= pad_bits(1);
        /* the menu's combination: once both are down the game sees neither until both are up again */
        if ((pad & BOTH) == BOTH) { chord = true; chord_frames++; }
        else if (!(pad & BOTH)) { chord = false; chord_frames = 0; }
        if (chord) pad &= ~BOTH;
    } else {                                          /* player 2 is always asked after player 1 */
        memset(tapped, 0, sizeof tapped);
        memset(pad_tapped, 0, sizeof pad_tapped);
    }
    if ((pad & 0x0300) == 0x0300) pad &= ~0x0300;     /* a real direction pad cannot do these */
    if ((pad & 0x0C00) == 0x0C00) pad &= ~0x0C00;
    return pad;
}
bool input_menu_chord(void) { return chord_frames == 30; }
uint16_t input_game_held(void) { return pad_bits(0) | (settings.both_play ? pad_bits(1) : 0); }
void input_release_all(void) {
    memset(down, 0, sizeof down);
    memset(tapped, 0, sizeof tapped);
    memset(pad_tapped, 0, sizeof pad_tapped);
    memset(pressed, 0, sizeof pressed);
    for (int p = 0; p < PLAYERS; p++) for (int i = 1; i < INPUTS; i++) blocked[p][i] = pad_raw(p, i);
    chord_frames = 0; chord = false;
}

/* Around the menu. A game button that stays down all the while still counts afterwards, or the fishing line would be let go. One that was
 * pressed in the menu does not count: closing it with B must not make her jump. Keys need nothing more: those pressed in the menu never
 * get into `down`, those let go there leave it. */
void input_menu_begins(void) {
    memset(kept, 0, sizeof kept);
    for (int p = 0; p < PLAYERS; p++)
        for (int a = 0; a < ACT_START; a++)
            for (int i = 0; i < PAD_INPUTS; i++) { int input = settings.pad[p][a][i]; kept[p][input] = input && pad_down(p, input); }
    memset(tapped, 0, sizeof tapped);
    memset(pressed, 0, sizeof pressed);
    chord_frames = 0; chord = false;
}
void input_menu_ends(void) {
    bool still[SDL_NUM_SCANCODES];
    memcpy(still, down, sizeof still);
    input_release_all();
    memcpy(down, still, sizeof down);
    for (int p = 0; p < PLAYERS; p++) for (int i = 1; i < INPUTS; i++) if (kept[p][i]) blocked[p][i] = false;
}

/* ---- the menu ---- */
static Nav nav;
static int nav_direction;                             /* held on a pad: 1 up, 2 down, 3 left, 4 right */
static uint32_t nav_repeat;
static void nav_step(int direction) {
    if (direction == 1) nav.up = true;
    if (direction == 2) nav.down = true;
    if (direction == 3) nav.left = true;
    if (direction == 4) nav.right = true;
}
static void nav_key(const SDL_KeyboardEvent *k) {
    switch (k->keysym.scancode) {
    case SDL_SCANCODE_UP: nav.up = true; return;
    case SDL_SCANCODE_DOWN: nav.down = true; return;
    case SDL_SCANCODE_LEFT: nav.left = true; return;
    case SDL_SCANCODE_RIGHT: nav.right = true; return;
    default: break;
    }
    if (k->repeat) return;
    switch (k->keysym.scancode) {
    case SDL_SCANCODE_RETURN: if (k->keysym.mod & KMOD_ALT) break;    /* fallthrough */
    case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE: case SDL_SCANCODE_Z: nav.ok = true; break;
    case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_BACKSPACE: case SDL_SCANCODE_X: nav.back = true; break;
    case SDL_SCANCODE_DELETE: nav.del = true; break;
    case SDL_SCANCODE_PAGEUP: nav.tab_left = true; break;
    case SDL_SCANCODE_PAGEDOWN: nav.tab_right = true; break;
    case SDL_SCANCODE_F1: nav.help = true; break;
    default: break;
    }
}
static void nav_button(int button) {
    switch (button) {
    case SDL_CONTROLLER_BUTTON_A: nav.ok = true; break;
    case SDL_CONTROLLER_BUTTON_B: case SDL_CONTROLLER_BUTTON_START: case SDL_CONTROLLER_BUTTON_GUIDE: nav.back = true; break;
    case SDL_CONTROLLER_BUTTON_Y: nav.del = true; break;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: nav.tab_left = true; break;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: nav.tab_right = true; break;
    }
}
static void nav_pads(void) {
    int direction = 0;
    for (int p = 0; p < PLAYERS; p++) {
        if (!pads[p]) continue;
        for (int i = 1; i < INPUTS; i++) if (kept[p][i] && !pad_raw(p, i)) kept[p][i] = false;
        int x = SDL_GameControllerGetAxis(pads[p], SDL_CONTROLLER_AXIS_LEFTX), y = SDL_GameControllerGetAxis(pads[p], SDL_CONTROLLER_AXIS_LEFTY);
        #define BUTTON(b) SDL_GameControllerGetButton(pads[p], SDL_CONTROLLER_BUTTON_DPAD_##b)
        if (BUTTON(UP) || (y < -18000 && abs(y) > abs(x))) direction = 1;
        else if (BUTTON(DOWN) || (y > 18000 && abs(y) > abs(x))) direction = 2;
        else if (BUTTON(LEFT) || x < -18000) direction = 3;
        else if (BUTTON(RIGHT) || x > 18000) direction = 4;
    }
    uint32_t now = SDL_GetTicks();
    if (direction != nav_direction) { nav_step(direction); nav_repeat = now + 400; }
    else if (direction && (int32_t)(now - nav_repeat) >= 0) { nav_step(direction); nav_repeat = now + 90; }
    nav_direction = direction;
}
Nav input_nav(void) {
    nav_pads();
    Nav n = nav;
    memset(&nav, 0, sizeof nav);
    return n;
}
void input_nav_clear(void) { input_nav(); memset(&nav, 0, sizeof nav); }

/* ---- a new binding ---- */
static bool capturing, capture_pad;
static int capture_player, capture_result;
static uint32_t capture_end;
void input_capture(bool from_pad, int player) {
    capturing = true; capture_pad = from_pad; capture_player = player; capture_result = 0;
    capture_end = SDL_GetTicks() + 8000;
    memset(pad_tapped, 0, sizeof pad_tapped);
    for (int i = 1; i < INPUTS; i++) blocked[player][i] = pad_raw(player, i);
}
int input_captured(void) {
    if (capturing && !capture_result && capture_pad)
        for (int i = 1; i < INPUTS && !capture_result; i++)
            if (pad_down(capture_player, i) && i != PAD_BUTTON(SDL_CONTROLLER_BUTTON_GUIDE)) capture_result = i;
    if (capturing && !capture_result && (int32_t)(SDL_GetTicks() - capture_end) >= 0) capture_result = -1;
    if (!capture_result) return 0;
    capturing = false;
    int result = capture_result;
    capture_result = 0;
    input_release_all();
    input_nav_clear();
    return result;
}

/* ---- events ---- */
static void button_down(const SDL_ControllerButtonEvent *e) {
    for (int p = 0; p < PLAYERS; p++) {
        if (!pads[p] || SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pads[p])) != e->which) continue;
        int input = PAD_BUTTON(e->button);
        kept[p][input] = false;                       /* a new press, so it was let go in between */
        if (input_nav_mode && !capturing) continue;
        blocked[p][input] = false;
        pad_tapped[p][input] = true;
    }
}
void input_event(const SDL_Event *e) {
    switch (e->type) {
    case SDL_KEYDOWN: {
        int k = e->key.keysym.scancode;
        last_was_pad = false;
        if (capturing) {
            if (e->key.repeat || capture_result) break;
            if (k == SDL_SCANCODE_ESCAPE) capture_result = -1;
            else if (k == SDL_SCANCODE_DELETE) capture_result = -2;
            else if (!capture_pad) capture_result = k;
        } else if (input_nav_mode) nav_key(&e->key);
        else if (!e->key.repeat && !(k == SDL_SCANCODE_RETURN && e->key.keysym.mod & KMOD_ALT)) {
            down[k] = tapped[k] = true;
            for (int a = ACT_GAME_COUNT; a < ACT_COUNT; a++) if (action_key(0, a, k)) pressed[a] = true;
        }
        break;
    }
    case SDL_KEYUP: down[e->key.keysym.scancode] = false; break;
    case SDL_CONTROLLERBUTTONDOWN:
        last_was_pad = true;
        button_down(&e->cbutton);
        if (input_nav_mode && !capturing) nav_button(e->cbutton.button);
        break;
    case SDL_CONTROLLERAXISMOTION: if (abs(e->caxis.value) > 16000) last_was_pad = true; break;
    case SDL_CONTROLLERDEVICEADDED: open_pad(e->cdevice.which); break;
    case SDL_JOYDEVICEADDED:
        if (!SDL_IsGameController(e->jdevice.which)) {
            const char *name = SDL_JoystickNameForIndex(e->jdevice.which);
            say("%s is not a known controller, see docs/playing.md", name ? name : "This device");
        }
        break;
    case SDL_CONTROLLERDEVICEREMOVED:
        for (int p = 0; p < PLAYERS; p++) {
            if (!pads[p] || SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pads[p])) != e->cdevice.which) continue;
            SDL_GameControllerClose(pads[p]);
            pads[p] = NULL;
            say("Player %d's controller is gone", p + 1);
            lost |= last_was_pad && !input_nav_mode && (p == 0 || settings.both_play);
        }
        for (int i = 0; i < SDL_NumJoysticks(); i++) open_pad(i);     /* a third one may take the place */
        break;
    case SDL_WINDOWEVENT:
        if (e->window.event != SDL_WINDOWEVENT_FOCUS_LOST) break;
        memset(down, 0, sizeof down);                 /* controllers do not belong to a window: what is held there stays held */
        memset(tapped, 0, sizeof tapped);
        memset(pressed, 0, sizeof pressed);
        break;
    }
}
bool input_last_was_pad(void) { return last_was_pad; }
bool input_pad_going(void) { return lost; }
bool input_pad_lost(void) { bool l = lost; lost = false; return l; }

const char *input_key_label(int scancode) {           /* bindings are places on the keyboard; what is printed there depends on the country */
    const char *name = SDL_GetKeyName(SDL_GetKeyFromScancode(scancode));
    if (scancode == SDL_SCANCODE_RETURN) return "Enter";
    if (scancode == SDL_SCANCODE_ESCAPE) return "Esc";
    if (scancode == SDL_SCANCODE_SPACE) return "Space";
    return *name && ui_text_known(name) ? name : key_name(scancode);
}

const char *input_action_label(int action) {
    int key = settings.key[0][action][0], button = settings.pad[0][action][0];
    return button && pads[0] && (last_was_pad || !key) ? input_button_label(button, 0) : key ? input_key_label(key) : action_info[action].title;
}
const char *input_button_label(int input, int player) {
    SDL_GameControllerType type = pads[player] ? SDL_GameControllerGetType(pads[player]) : SDL_CONTROLLER_TYPE_UNKNOWN;
    bool sony = type == SDL_CONTROLLER_TYPE_PS3 || type == SDL_CONTROLLER_TYPE_PS4 || type == SDL_CONTROLLER_TYPE_PS5;
    bool nintendo = type == SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO;
#if SDL_VERSION_ATLEAST(2, 24, 0)
    nintendo |= type == SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR;
#endif
    static const char *const name[][3] = {            /* Xbox and others, PlayStation, Nintendo */
        [SDL_CONTROLLER_BUTTON_A] = { "A", "Cross", "B" }, [SDL_CONTROLLER_BUTTON_B] = { "B", "Circle", "A" },
        [SDL_CONTROLLER_BUTTON_X] = { "X", "Square", "Y" }, [SDL_CONTROLLER_BUTTON_Y] = { "Y", "Triangle", "X" },
        [SDL_CONTROLLER_BUTTON_BACK] = { "Back", "Select", "Minus" }, [SDL_CONTROLLER_BUTTON_GUIDE] = { "Guide", "PS", "Home" },
        [SDL_CONTROLLER_BUTTON_START] = { "Start", "Start", "Plus" },
        [SDL_CONTROLLER_BUTTON_LEFTSTICK] = { "Left stick click", "L3", "Left stick click" },
        [SDL_CONTROLLER_BUTTON_RIGHTSTICK] = { "Right stick click", "R3", "Right stick click" },
        [SDL_CONTROLLER_BUTTON_LEFTSHOULDER] = { "LB", "L1", "L" }, [SDL_CONTROLLER_BUTTON_RIGHTSHOULDER] = { "RB", "R1", "R" },
        [SDL_CONTROLLER_BUTTON_DPAD_UP] = { "D-pad ↑", "D-pad ↑", "D-pad ↑" }, [SDL_CONTROLLER_BUTTON_DPAD_DOWN] = { "D-pad ↓", "D-pad ↓", "D-pad ↓" },
        [SDL_CONTROLLER_BUTTON_DPAD_LEFT] = { "D-pad ←", "D-pad ←", "D-pad ←" }, [SDL_CONTROLLER_BUTTON_DPAD_RIGHT] = { "D-pad →", "D-pad →", "D-pad →" },
    };
    static const char *const axis[][2] = { { "Left stick ←", "Left stick →" }, { "Left stick ↑", "Left stick ↓" }, { "Right stick ←", "Right stick →" },
                                           { "Right stick ↑", "Right stick ↓" }, { "LT", "LT" }, { "RT", "RT" } };
    if (!input) return "";
    if (input >= PAD_AXIS(0, 0)) {
        int a = (input - 100) / 2;
        if (a == SDL_CONTROLLER_AXIS_TRIGGERLEFT && (sony || nintendo)) return sony ? "L2" : "ZL";
        if (a == SDL_CONTROLLER_AXIS_TRIGGERRIGHT && (sony || nintendo)) return sony ? "R2" : "ZR";
        return a < 6 ? axis[a][input & 1] : "?";
    }
    if (input - 1 < (int)(sizeof name / sizeof *name) && name[input - 1][0]) return name[input - 1][sony ? 1 : nintendo ? 2 : 0];
    return pad_input_name(input);
}
