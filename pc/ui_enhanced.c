/* The Enhanced play style, as far as it is not a matter of drawing (host.c, video.c): retrying a field, saving by itself, shorter waits,
 * clocks and best times. All of it looks at the game's memory and never writes there; what it does to the game is press buttons,
 * choose the pace, and load states. So recordings, demos and the comparison with the original stay what they are. docs/ENHANCED.md */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "settings.h"
#include "state.h"
#include "../c/hud.h"
#include "../c/playermove.h"

enum { SECOND = 60 };                                 /* frames, as the game counts them */

bool enhanced_in_game(void) { return game_flags & GAME_RUNNING && !(game_flags & GAME_REPLAY); }
static bool demonstration(void) { return stage_flags & STAGE_INPUT_LOCKED; }    /* of a technique, before a field */
static bool leaving(void) { return girl.exit_timer | girl.exit_door; }

/* ================================================ the beginning of this field ================================================ */

static struct { u8 *data; size_t size; u8 field, spare; u16 clock; } start;       /* spare: lives */
static int saved_stage = -1;                          /* the field the last autosave was made in */
static bool honest;                                   /* this attempt has been played straight through */

/* Is `start` where the present attempt began? After loading and rewinding it may be another one's. */
bool enhanced_can_retry(void) {
    if (!style_enhanced() || !enhanced_in_game() || demonstration() || !start.data || start.field != (u8)stage_id || start.spare != lives) return false;
    if (stage_flags & STAGE_ENDING) return false;
    int gone = start.clock - time_left, played = stage_frame / SECOND;
    return time_left ? abs(gone - played) <= 1 : gone <= played + 1;      /* the game's clock counted along; it stops for a door */
}
void enhanced_retry(void) {
    char err[256] = "";
    if (!style_enhanced()) { say("Retry belongs to the Enhanced play style (menu, Game)"); return; }
    if (!enhanced_can_retry()) { say(enhanced_in_game() ? "The beginning of this attempt is not known" : "Retry works in a field"); return; }
    if (!state_unpack(start.data, start.size, err, sizeof err)) { say("%s", err); return; }
    window_state_loaded();
    enhanced_went_back(true);
    say("Field %d once more", stage_number());
}
void enhanced_went_back(bool to_a_field) { honest = to_a_field; }

/* ================================================ clocks and best times ================================================ */

/* umihara.times: a line for each field and door, "0C.1 1234": field (hexadecimal, as in the game's tables), door, frames */
static u16 best[256][4];
static int clocks_until;                              /* frames of this attempt */

void enhanced_begin(void) {
    size_t size;
    char *text = player_read(player_path("umihara.times"), 1 << 16, &size);
    for (char *at = text; at && *at; at += strcspn(at, "\n"), at += *at == '\n') {
        unsigned field, door, frames;
        if (sscanf(at, "%x.%u %u", &field, &door, &frames) == 3 && field < 256 && door < 4 && frames && frames < 65536) best[field][door] = frames;
    }
    free(text);
}
static void times_write(void) {
    static char text[256 * 4 * 16];
    size_t n = 0;
    for (int f = 0; f < 256; f++) for (int d = 0; d < 4; d++) if (best[f][d]) n += snprintf(text + n, sizeof text - n, "%02X.%d %u\n", f, d, best[f][d]);
    if (!player_write(player_path("umihara.times"), text, n)) say_next("The best times cannot be saved: umihara.times is not writable");
}
static const char *time_text(char to[24], unsigned frames) {
    snprintf(to, 24, "%u:%02u.%u", frames / SECOND / 60, frames / SECOND % 60, frames % SECOND * 10 / SECOND);
    return to;
}
static void field_done(void) {
    char now[24], was[24];
    int door = girl.exit_door & 3;
    u16 *b = &best[(u8)stage_id][door], old = *b;
    if (!stage_frame) return;
    bool better = honest && (!old || stage_frame < old);
    if (better) { *b = stage_frame; times_write(); }
    if (setting_now(&settings.timer) == TIMER_OFF) return;
    time_text(now, stage_frame); time_text(was, old);
    if (!honest) say("Field %d: %s, but you went back in time, so it does not count", stage_number(), now);
    else if (!old) say("Field %d: %s", stage_number(), now);
    else say("Field %d: %s, %s %s", stage_number(), now, better ? "your best! Before:" : "best:", was);
}
const char *enhanced_clocks(void) {
    static char text[120];
    char now[24], record[24];
    int mode = setting_now(&settings.timer);
    if (mode == TIMER_OFF || !enhanced_in_game() || demonstration() || leaving() || stage_flags & STAGE_ENDING) return "";
    if ((s16)stage_frame < 0) return "";              /* the introduction counts up to 0 */
    if (mode == TIMER_SOMETIMES && stage_frame >= clocks_until && !(stage_flags & STAGE_PAUSED) && time_left > 60) return "";
    unsigned quickest = 0;
    for (int d = 0; d < 4; d++) { unsigned b = best[(u8)stage_id][d]; if (b && (!quickest || b < quickest)) quickest = b; }
    int n = snprintf(text, sizeof text, "Whole game %d:%02d    This field %s", time_left / 60, time_left % 60, time_text(now, stage_frame));
    if (quickest) snprintf(text + n, sizeof text - n, "    Best %s", time_text(record, quickest));
    return text;
}
static void tell_time_left(void) {
    static u16 before;
    u16 now = time_left;
    if (setting_now(&settings.timer) != TIMER_OFF && now < before && before - now <= 30) {       /* not after loading; a lost life costs 20 */
        if (before > 300 && now <= 300) say("The game's hidden clock: 5 minutes left. After that, doors from field 12 on lead to the last field");
        else if (before > 60 && now <= 60) say("The game's hidden clock: 1 minute left");
        else if (!now) say("The game's hidden clock has run out: doors from field 12 on now lead to the last field");
    }
    before = now;
}

/* ================================================ once per frame ================================================ */

static u8 seen[256 / 8];                              /* demonstrations, since the program started */
static bool demonstrated, swallow_start;
static int waiting;                                   /* frames of a death or a door so far */

void enhanced_checkpoint(void) {
    static bool left;
    if (!enhanced_in_game()) {
        if (!(game_flags & GAME_REPLAY)) saved_stage = -1;
        waiting = 0;
        left = false;
        return;
    }
    u8 stage = stage_id;
    if (demonstration()) { demonstrated = true; return; }
    if (state_here() == RESUME_STAGE && stage_frame == 0) {          /* the attempt begins */
        char err[256];
        if (demonstrated) { seen[stage >> 3] |= 1 << (stage & 7); demonstrated = false; }
        free(start.data);
        start.data = state_pack(&start.size, err, sizeof err);
        start.field = stage; start.spare = lives; start.clock = time_left;
        honest = true;
        clocks_until = 4 * SECOND;
        swallow_start = style_enhanced();
        /* nothing to keep at the start of a new game */
        if (settings.autosave && saved_stage != stage && time_left != 30 * 60 && time_left != 5 * 60) state_autosave(SLOT_AUTO);
        saved_stage = stage;
    }
    if (leaving() && !left) field_done();
    left = leaving();
    waiting = left || girl.death ? waiting + 1 : 0;
    tell_time_left();
}

bool enhanced_hurry(void) {
    enum { SEE_IT = 40 };                             /* what happened must be seen, and heard */
    if (!setting_now(&settings.skip_waits) || !enhanced_in_game() || stage_flags & STAGE_PAUSED) return false;
    if (stage_flags & STAGE_ENDING) return input_game_held() & (BTN_B | BTN_X);
    return waiting > SEE_IT;
}

uint16_t enhanced_pad(int player, uint16_t pad) {
    static bool press;
    if (player || !style_enhanced() || !enhanced_in_game()) return pad;
    if (setting_now(&settings.skip_waits) && demonstration() && seen[(u8)stage_id >> 3] >> (stage_id & 7) & 1)
        return (press = !press) ? BTN_B : 0;          /* any of its buttons ends it, but only a new press */
    /* The game remembers Start from the attempt before: held to skip the introduction, it would pause the field at once */
    if (!(pad & BTN_START)) swallow_start = false;
    return swallow_start ? pad & ~BTN_START : pad;
}
