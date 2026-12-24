/* Save states and rewind; the design is explained in docs/state.md. In short: the machine's memory is an "image". The C stack of the
 * game's task is never saved. Instead the program knows the last moment at which the task had nothing on its stack (a resume point,
 * c/kernel.h), the memory of that moment and what the task was told from outside since; loading runs the task again from
 * there, which takes milliseconds, checks that it arrives at the very same memory, and goes on. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "state.h"
#include "snes/snes.h"
#include "assets_files.h"
#include "lakesnes/statehandler.h"

void apu_glue_state(StateHandler *sh);

enum {
    STATE_VERSION = 1,                        /* of the file: change it with any field here or in machine_stream */
    MOST_FRAMES = 400000,                     /* logic frames since the last resume point (nearly two hours in one menu): more would load too slowly */
    RAM_SIZE = 0x20000 + 0x800,
};
static const char MAGIC[8] = "UMISTATE";
bool state_replaced_sram, state_rewind_sram;
unsigned state_unsettled;

static void *need(void *p) { if (!p) host_fail("out of memory"); return p; }
static bool refuse(char *err, size_t n, const char *why) { snprintf(err, n, "%s", why); return false; }

void stream(Stream *s, void *what, size_t size) {
    if (!size) return;                                /* `what` may be NULL then */
    if (size > s->size - s->at) {
        if (!s->saving) { s->bad = true; memset(what, 0, size); return; }
        size_t more = s->size * 2 + size;
        s->data = need(realloc(s->data, more));
        s->size = more;
    }
    if (s->saving) memcpy(s->data + s->at, what, size);
    else memcpy(what, s->data + s->at, size);
    s->at += size;
}
#define FIELD(s, f) stream(s, &(f), sizeof(f))

/* ================================================ the past: what the task was told ================================================ */

typedef struct { ResumePoint here; Past *past; Position at; } Moment;       /* here: if not RESUME_NONE, the rest does not matter */
static Moment now;                                    /* now.past always begins at the last resume point */
static bool stale;                                    /* the task's stack does not belong to the present memory */

static size_t pasts_bytes;                            /* of those that belong to the history */

static Past *past_new(void) { Past *p = need(calloc(1, sizeof *p)); p->refs = 1; return p; }
static void past_drop(Past *p) {
    if (!p || --p->refs) return;
    pasts_bytes -= p->counted;
    free(p->pads); free(p->answers); free(p->waits);
    free(p);
}
static size_t past_bytes(const Past *p) {
    return sizeof *p + p->pad_room * sizeof *p->pads + p->answer_room * sizeof *p->answers + p->wait_room * sizeof *p->waits;
}

/* room for one more element */
#define GROW(array, used, room) \
    if ((used) == (room)) { (room) = (room) ? (room) * 2 : 16; (array) = need(realloc((array), (room) * sizeof *(array))); }

void past_pass(bool extra) {
    Past *p = now.past;
    if (!p) return;                                   /* still starting up */
    PadRun *last = p->pad_runs ? &p->pads[p->pad_runs - 1] : NULL;
    if (last && last->pad[0] == snes.joy[0] && last->pad[1] == snes.joy[1] && last->pad2_there == host_pad2_there()) last->count++;
    else {
        GROW(p->pads, p->pad_runs, p->pad_room);
        p->pads[p->pad_runs++] = (PadRun){ { snes.joy[0], snes.joy[1] }, host_pad2_there(), 1 };
    }
    now.at.passes++;
    if (!extra) { now.at.frames++; return; }
    GROW(p->waits, now.at.waits, p->wait_room);
    p->waits[now.at.waits++] = now.at.accesses;
}
void past_answer(u8 value) {
    Past *p = now.past;
    if (!p) return;
    if (p->answer_runs && p->answers[p->answer_runs - 1].value == value) p->answers[p->answer_runs - 1].count++;
    else {
        GROW(p->answers, p->answer_runs, p->answer_room);
        p->answers[p->answer_runs++] = (AnswerRun){ value, 1 };
    }
    now.at.answers++;
}
void past_access(void) { now.at.accesses++; }

/* forget what came after `at` */
static void past_cut(Past *p, Position at) {
    u32 sum = 0, i;
    for (i = 0; i < p->pad_runs && sum < at.passes; i++) {
        if (p->pads[i].count > at.passes - sum) p->pads[i].count = at.passes - sum;
        sum += p->pads[i].count;
    }
    p->pad_runs = i;
    for (sum = 0, i = 0; i < p->answer_runs && sum < at.answers; i++) {
        if (p->answers[i].count > at.answers - sum) p->answers[i].count = at.answers - sum;
        sum += p->answers[i].count;
    }
    p->answer_runs = i;
}

/* one of its own in place of this one */
static Past *past_copy(Past *from) {
    Past *p = past_new(), own = *p;
    *p = *from;
    p->refs = own.refs; p->counted = own.counted;
    p->pads = need(malloc((p->pad_room + 1) * sizeof *p->pads)); p->answers = need(malloc((p->answer_room + 1) * sizeof *p->answers));
    p->waits = need(malloc((p->wait_room + 1) * sizeof *p->waits));
    if (p->pad_room) memcpy(p->pads, from->pads, p->pad_room * sizeof *p->pads);
    if (p->answer_room) memcpy(p->answers, from->answers, p->answer_room * sizeof *p->answers);
    if (p->wait_room) memcpy(p->waits, from->waits, p->wait_room * sizeof *p->waits);
    past_drop(from);
    return p;
}

/* the present memory is that of a resume point: a new past begins */
static void past_begin(ResumePoint point) {
    if (!now.past || now.past->refs > 1) { past_drop(now.past); now.past = past_new(); }
    Past *p = now.past;
    p->point = point;
    memcpy(p->wram, wram, sizeof wram); memcpy(p->sram, sram, sizeof sram);
    p->nmitimen = snes.nmitimen; p->pad2_there = host_pad2_there();
    p->pad[0] = snes.joy[0]; p->pad[1] = snes.joy[1];
    p->pad_runs = p->answer_runs = 0;
    now.here = point;
    now.at = (Position){ 0 };
}

/* Make a stack for the task that fits the present memory, which is that of m. False: it cannot be done, nothing has changed. */
static bool rebuild_task(const Moment *m) {
    static u8 keep[RAM_SIZE];
    const Past *p = m->past;
    memcpy(keep, wram, sizeof wram); memcpy(keep + sizeof wram, sram, sizeof sram);
    if (m->here == RESUME_NONE) { memcpy(wram, p->wram, sizeof wram); memcpy(sram, p->sram, sizeof sram); }
    bool same = host_replay(p, m->at, m->here) && !memcmp(keep, wram, sizeof wram) && !memcmp(keep + sizeof wram, sram, sizeof sram);
    memcpy(wram, keep, sizeof wram); memcpy(sram, keep + sizeof wram, sizeof sram);
    if (same) host_replay_keep();
    return same;
}

/* ================================================ images ================================================ */

/* The whole machine as bytes: machine_stream, then the sound. */
static size_t machine_size;
static void image_take(Stream *s) {
    static StateHandler sound;                        /* used again and again, so that it does not have to grow each time */
    s->at = 0; s->saving = true; s->bad = false;
    machine_stream(s);
    machine_size = s->at;
    if (!sound.data) { sound.allocSize = 1 << 17; sound.data = need(malloc(sound.allocSize)); }
    sound.saving = true; sound.offset = 0;
    apu_glue_state(&sound);
    stream(s, sound.data, sound.offset);
}
/* False: it was not one. Then the machine is in a muddle and must be given another image. */
static bool image_put(const u8 *image, size_t size) {
    Stream s = { (u8 *)image, 0, size, false, false };
    machine_stream(&s);
    if (s.bad) return false;
    StateHandler *sound = sh_init(false, image + s.at, size - s.at);
    apu_glue_state(sound);
    bool whole = (size_t)sound->offset == size - s.at;
    sh_free(sound);
    return whole;
}

/* ---- the difference of two images of the same size: { bytes that are equal, bytes that are not, those XORed }..., numbers as LEB128 ---- */
static void put_number(u8 **p, size_t v) {
    while (v >= 0x80) { *(*p)++ = v | 0x80; v >>= 7; }
    *(*p)++ = v;
}
static bool get_number(const u8 **p, const u8 *end, size_t *v) {
    *v = 0;
    for (int shift = 0; shift < 35 && *p < end; shift += 7) {
        u8 c = *(*p)++;
        *v |= (size_t)(c & 0x7F) << shift;
        if (!(c & 0x80)) return true;
    }
    return false;
}
static size_t equal_bytes(const u8 *a, const u8 *b, size_t i, size_t n) {
    size_t from = i;
    uint64_t x, y;
    while (i + 8 <= n) {
        memcpy(&x, a + i, 8); memcpy(&y, b + i, 8);
        if (x != y) break;
        i += 8;
    }
    while (i < n && a[i] == b[i]) i++;
    return i - from;
}
/* b == NULL: zeros. Returns a malloced block of *out bytes. */
static u8 *diff(const u8 *a, const u8 *b, size_t n, size_t *out) {
    static u8 *room, *zeros;
    static size_t size;
    if (size < n) {
        size = n;
        free(zeros); zeros = need(calloc(1, n));
        free(room); room = need(malloc(2 * n + 16));  /* at worst: 1 byte that differs, 3 that do not, and two numbers for them */
    }
    if (!b) b = zeros;
    u8 *p = room;
    for (size_t i = 0; i < n; ) {
        size_t equal = equal_bytes(a, b, i, n), from = i + equal, to = from;
        while (to < n) {                              /* up to three equal bytes do not end a run */
            if (a[to] != b[to]) { to++; continue; }
            size_t gap = to;
            while (gap < n && gap < to + 4 && a[gap] == b[gap]) gap++;
            if (gap == n || gap == to + 4) break;
            to = gap;
        }
        put_number(&p, equal);
        put_number(&p, to - from);
        for (size_t k = from; k < to; k++) *p++ = a[k] ^ b[k];
        i = to;
    }
    *out = p - room;
    return memcpy(need(malloc(*out ? *out : 1)), room, *out);
}
/* a becomes b, or b a */
static bool diff_apply(u8 *a, size_t n, const u8 *d, size_t size) {
    const u8 *end = d + size;
    size_t i = 0;
    while (d < end) {
        size_t equal, other;
        if (!get_number(&d, end, &equal) || !get_number(&d, end, &other)) return false;
        if (equal > n - i || other > n - i - equal || other > (size_t)(end - d)) return false;
        i += equal;
        for (size_t k = 0; k < other; k++) a[i + k] ^= d[k];
        d += other; i += other;
    }
    return i == n;
}

/* ================================================ rewind ================================================ */

/* `newest` is the last image taken; every step holds what turns the image after it into its own, oldest first in a ring. */
typedef struct { u8 *diff; size_t size; Moment m; } Step;
static struct {
    bool on, shown;                                   /* shown: the machine is as in `newest` */
    Stream newest, next;
    size_t size;                                      /* of newest, 0 = none */
    Moment m;                                         /* newest's */
    Step *steps;
    size_t first, count, bytes;
} history;

static Step *step(size_t i) { return &history.steps[(history.first + i) % STATE_REWIND_FRAMES]; }

/* a copy of `now` for the history */
static Moment moment_keep(void) {
    Moment m = now;
    if (m.here != RESUME_NONE) { m.past = NULL; return m; }     /* its own memory is all it takes */
    m.past->refs++;
    pasts_bytes -= m.past->counted;
    pasts_bytes += m.past->counted = past_bytes(m.past);
    return m;
}
/* the memory is m's already */
static void moment_restore(const Moment *m) {
    stale = true;
    if (m->here != RESUME_NONE) { past_begin(m->here); return; }
    m->past->refs++;
    past_drop(now.past);
    now = *m;
    past_cut(now.past, now.at);
}

static void forget_oldest(void) {
    Step *s = step(0);
    history.bytes -= s->size;
    free(s->diff);
    past_drop(s->m.past);
    history.first = (history.first + 1) % STATE_REWIND_FRAMES;
    history.count--;
}
static void history_clear(void) {
    while (history.count) forget_oldest();
    past_drop(history.m.past);
    history.m = (Moment){ 0 };
    history.size = 0;
    history.shown = false;
}
static void history_add(void) {
    image_take(&history.next);
    size_t size = history.next.at;
    if (history.size && size != history.size) history_clear();
    if (history.size) {
        if (history.count == STATE_REWIND_FRAMES) forget_oldest();
        Step *s = step(history.count++);
        s->diff = diff(history.newest.data, history.next.data, size, &s->size);
        s->m = history.m;
        history.bytes += s->size;
    }
    Stream t = history.newest; history.newest = history.next; history.next = t;
    history.size = size;
    history.m = moment_keep();
    history.shown = true;
    while (history.count && state_rewind_bytes() > STATE_REWIND_BYTES) forget_oldest();
}

void state_rewind_enable(bool on) {
    if (on && !history.steps) history.steps = need(calloc(STATE_REWIND_FRAMES, sizeof *history.steps));
    if (!on) history_clear();
    history.on = on;
}
size_t state_rewind_frames(void) { return history.count; }
size_t state_rewind_bytes(void) { return history.bytes + history.count * sizeof(Step) + pasts_bytes; }

static u8 present_sram[0x800];                        /* while going back: what the player had before */
static bool going_back;

bool state_rewind_step(void) {
    if (!history.on || !history.size) return false;
    if (history.shown && !history.count) return false;
    if (!going_back) memcpy(present_sram, sram, sizeof sram);
    going_back = true;
    if (history.shown) {
        Step *s = step(--history.count);
        if (!diff_apply(history.newest.data, history.size, s->diff, s->size)) host_fail("the rewind history is damaged");
        history.bytes -= s->size;
        free(s->diff);
        past_drop(history.m.past);
        history.m = s->m;
    }
    if (!image_put(history.newest.data, history.size)) host_fail("the rewind history is damaged");
    history.shown = true;
    moment_restore(&history.m);
    return true;
}

void state_wait(ResumePoint at) {
    if (at != RESUME_NONE) past_begin(at);
    else now.here = RESUME_NONE;
    if (history.on) history_add();
}

bool state_rescue(size_t frames) {
    if (!history.on || !history.size) return false;
    memcpy(sram, history.newest.data + sizeof wram, sizeof sram);     /* as at the end of the last whole frame */
    if (!history.count) return false;
    for (history.shown = false; frames + 1 && state_rewind_step(); frames--) {}
    return true;
}

static bool settle_sram(Moment *m, const u8 present[0x800]);

/* After rewinding, the task gets its stack only when the game goes on. This has not been seen to fail; if it does, an earlier moment does. */
void state_settle(void) {
    if (!stale) return;
    bool replaced = state_replaced_sram;
    if (state_rewind_sram) memcpy(present_sram, sram, sizeof sram);
    while (!settle_sram(&now, present_sram)) {
        state_unsettled++;
        if (!state_rewind_step()) host_fail("cannot go on from this moment");
        if (state_rewind_sram) memcpy(present_sram, sram, sizeof sram);
    }
    state_replaced_sram |= replaced;
    stale = going_back = false;
}

ResumePoint state_here(void) { return now.here; }

const char *state_moment(void) {
    static const char *const name[RESUME_POINTS] = { "?", "power on", "title", "stage", "pause", "ending" };
    static char text[64];
    if (now.here != RESUME_NONE) return name[now.here];
    snprintf(text, sizeof text, "%lu frames after %s", (unsigned long)now.at.frames, now.past ? name[now.past->point] : "?");
    return text;
}

/* ================================================ files ================================================ */

/* { char magic[8]; u32 version, crc, size; } and `size` bytes: the image, then the moment (put_moment) */
enum { HEAD = 20 };

static u32 crc32(const u8 *p, size_t n) {
    static u32 table[256];
    if (!table[1])
        for (u32 i = 0; i < 256; i++) {
            u32 c = i;
            for (int k = 0; k < 8; k++) c = c >> 1 ^ (c & 1 ? 0xEDB88320 : 0);
            table[i] = c;
        }
    u32 c = 0xFFFFFFFF;
    while (n--) c = c >> 8 ^ table[(c ^ *p++) & 0xFF];
    return ~c;
}

/* { u32 size, packed; u8 diff[packed]; } */
static void put_packed(Stream *s, const u8 *what, const u8 *against, size_t size) {
    size_t packed;
    u8 *d = diff(what, against, size, &packed);
    u32 head[2] = { size, packed };
    FIELD(s, head);
    stream(s, d, packed);
    free(d);
}
/* what: malloced, or NULL if it is damaged. With `against`, the size must be the one given. */
static u8 *get_packed(Stream *s, const u8 *against, size_t *size) {
    enum { MOST = 8 << 20 };
    u32 head[2] = { 0 };
    FIELD(s, head);
    if (s->bad || head[0] > MOST || head[1] > s->size - s->at || (against && head[0] != *size)) return NULL;
    u8 *what = need(malloc(head[0] + 1));
    if (against) memcpy(what, against, head[0]); else memset(what, 0, head[0]);
    bool good = diff_apply(what, head[0], s->data + s->at, head[1]);
    s->at += head[1];
    if (!good) { free(what); return NULL; }
    *size = head[0];
    return what;
}

/* image: begins with the memory of the moment itself */
static void put_moment(Stream *s, const Moment *m, const u8 *image) {
    u8 here = m->here;
    FIELD(s, here);
    if (m->here != RESUME_NONE) return;
    Past *p = m->past;
    u8 *ram = need(malloc(RAM_SIZE)), point = p->point;
    memcpy(ram, p->wram, sizeof p->wram); memcpy(ram + sizeof p->wram, p->sram, sizeof p->sram);
    FIELD(s, point); FIELD(s, p->nmitimen); FIELD(s, p->pad); FIELD(s, p->pad2_there);
    put_packed(s, ram, image, RAM_SIZE);
    free(ram);
    Position at = m->at;
    FIELD(s, at); FIELD(s, p->pad_runs); FIELD(s, p->answer_runs);
    for (u32 i = 0; i < p->pad_runs; i++) { FIELD(s, p->pads[i].pad); FIELD(s, p->pads[i].pad2_there); FIELD(s, p->pads[i].count); }
    for (u32 i = 0; i < p->answer_runs; i++) { FIELD(s, p->answers[i].value); FIELD(s, p->answers[i].count); }
    stream(s, p->waits, at.waits * sizeof *p->waits);
}
/* m->past is a new one in any case */
static bool get_moment(Stream *s, Moment *m, const u8 *image) {
    u8 here = 0, point = 0;
    Past *p = past_new();
    *m = (Moment){ RESUME_NONE, p, { 0 } };
    FIELD(s, here);
    if (s->bad || here >= RESUME_POINTS) return false;
    m->here = here;
    if (here != RESUME_NONE) return true;             /* state_unpack fills in the rest */
    FIELD(s, point); FIELD(s, p->nmitimen); FIELD(s, p->pad); FIELD(s, p->pad2_there);
    if (s->bad || point == RESUME_NONE || point >= RESUME_POINTS) return false;
    p->point = point;
    size_t size = RAM_SIZE;
    u8 *ram = get_packed(s, image, &size);
    if (!ram) return false;
    memcpy(p->wram, ram, sizeof p->wram); memcpy(p->sram, ram + sizeof p->wram, sizeof p->sram);
    free(ram);

    enum { PAD_RUN = 9, ANSWER_RUN = 5 };
    FIELD(s, m->at); FIELD(s, p->pad_runs); FIELD(s, p->answer_runs);
    size_t left = s->size - s->at;
    if (s->bad || p->pad_runs > left / PAD_RUN || p->answer_runs > left / ANSWER_RUN || m->at.waits > left / 4 ||
        m->at.frames > MOST_FRAMES || (uint64_t)m->at.frames + m->at.waits != m->at.passes) return false;
    p->pads = need(malloc((p->pad_room = p->pad_runs + 1) * sizeof *p->pads));
    p->answers = need(malloc((p->answer_room = p->answer_runs + 1) * sizeof *p->answers));
    p->waits = need(malloc((p->wait_room = m->at.waits + 1) * sizeof *p->waits));
    uint64_t passes = 0, answers = 0;
    for (u32 i = 0; i < p->pad_runs; i++) {
        PadRun *r = &p->pads[i];
        FIELD(s, r->pad); FIELD(s, r->pad2_there); FIELD(s, r->count);
        passes += r->count;
    }
    for (u32 i = 0; i < p->answer_runs; i++) {
        AnswerRun *r = &p->answers[i];
        FIELD(s, r->value); FIELD(s, r->count);
        answers += r->count;
    }
    stream(s, p->waits, m->at.waits * sizeof *p->waits);
    return !s->bad && passes == m->at.passes && answers == m->at.answers;
}

u8 *state_pack(size_t *size, char *err, size_t n) {
    if (host_parity || !now.past) { refuse(err, n, "Saving is not possible in this mode."); return NULL; }
    if (now.here == RESUME_NONE && now.at.frames > MOST_FRAMES) {
        refuse(err, n, "This menu has been open for too long to save here. Close it first.");
        return NULL;
    }
    static Stream image;
    Stream s = { need(malloc(1 << 16)), HEAD, 1 << 16, true, false };
    image_take(&image);
    put_packed(&s, image.data, NULL, image.at);
    put_moment(&s, &now, image.data);
    u32 head[3] = { STATE_VERSION, crc32(s.data + HEAD, s.at - HEAD), s.at - HEAD };
    memcpy(s.data, MAGIC, sizeof MAGIC);
    memcpy(s.data + sizeof MAGIC, head, sizeof head);
    *size = s.at;
    return s.data;
}

/* The game reads a recording in battery RAM: it must not be exchanged */
static bool plays_from_sram(void) { return game_flags & GAME_REPLAY && replay_ptr >> 16 == 0x70; }

/* The memory is that of m, from a state or the history. The player's recordings are newer than it, so keep `present` ones if the game does not notice: its
 * memory comes out the same with them (a menu that lists them would differ), and it did not write to them. */
static bool settle_sram(Moment *m, const u8 present[0x800]) {
    u8 brought[0x800];
    memcpy(brought, sram, sizeof sram);
    state_replaced_sram = false;
    if (!memcmp(brought, present, sizeof brought)) return rebuild_task(m);
    if (!plays_from_sram() && !memcmp(m->past->sram, brought, sizeof brought)) {
        if (m->past->refs > 1) m->past = past_copy(m->past);           /* the history needs it as it was */
        memcpy(sram, present, sizeof sram); memcpy(m->past->sram, present, sizeof sram);
        if (rebuild_task(m)) return true;
        memcpy(sram, brought, sizeof sram); memcpy(m->past->sram, brought, sizeof sram);
    }
    state_replaced_sram = true;
    return rebuild_task(m);
}

bool state_unpack(const u8 *data, size_t size, char *err, size_t n) {
    static const char damaged[] = "This saved state is damaged.", other[] = "This saved state was made by a different version of the game.";
    u32 head[3];
    if (host_parity || !now.past) return refuse(err, n, "Loading is not possible in this mode.");
    if (size < HEAD || memcmp(data, MAGIC, sizeof MAGIC)) return refuse(err, n, "This file is not a saved state.");
    memcpy(head, data + sizeof MAGIC, sizeof head);
    if (head[0] != STATE_VERSION)
        return refuse(err, n, !head[0] || head[0] > 1000 ? damaged : head[0] < STATE_VERSION
            ? "This saved state was made by an older version of this program, which kept them differently. It cannot be loaded any more."
            : "This saved state was made by a newer version of this program. It can only be loaded there.");
    if (head[2] != size - HEAD || head[1] != crc32(data + HEAD, size - HEAD)) return refuse(err, n, damaged);

    static Stream before;
    Stream s = { (u8 *)data, HEAD, size, false, false };
    size_t image_size = 0;
    u8 *image = get_packed(&s, NULL, &image_size);
    Moment m = { 0 };
    u8 present[0x800];
    memcpy(present, going_back ? present_sram : sram, sizeof present);
    if (!image || image_size < RAM_SIZE || !get_moment(&s, &m, image) || s.at != s.size) {
        free(image); past_drop(m.past);
        return refuse(err, n, damaged);
    }
    image_take(&before);
    bool replaced = state_replaced_sram, good = image_put(image, image_size);
    free(image);
    if (good) {
        Past *p = m.past;
        if (m.here != RESUME_NONE) {                  /* a beginning: its memory is the present one */
            Moment was = now;
            now.past = p;
            past_begin(m.here);
            m = now;
            now = was;
        }
        good = settle_sram(&m, present);
    }
    if (!good) {
        state_replaced_sram = replaced;
        if (!image_put(before.data, before.at)) host_fail("cannot go back after a failed load");
        past_drop(m.past);
        return refuse(err, n, other);
    }
    past_drop(now.past);
    now = m;
    stale = going_back = history.shown = false;
    return true;
}

bool state_save(const char *path, char *err, size_t n) {
    size_t size;
    u8 *data = state_pack(&size, err, n);
    if (!data) return false;
    char why[400];
    bool written = file_write(path, &(Bytes){ .data = data, .size = size }, why, sizeof why);      /* whole or not at all */
    free(data);
    return written || refuse(err, n, "The state could not be written. Is the disk full or the folder read-only?");
}

bool state_load(const char *path, char *err, size_t n) {
    enum { MOST = 32 << 20 };
    FILE *f = assets_fopen(path, "rb");
    if (!f) return refuse(err, n, "There is no saved state here.");
    Stream s = { need(malloc(1 << 19)), 0, 1 << 19, true, false };
    for (size_t got; s.at < MOST && (got = fread(s.data + s.at, 1, s.size - s.at, f)) > 0; ) {
        s.at += got;
        if (s.at == s.size) s.data = need(realloc(s.data, s.size *= 2));
    }
    bool failed = ferror(f);
    fclose(f);
    bool good = failed ? refuse(err, n, "The saved state could not be read.") : state_unpack(s.data, s.at, err, n);
    free(s.data);
    return good;
}
