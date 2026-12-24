/* The sound without a sound CPU. Three parts: the S-DSP's synthesis (8 voices of BRR samples, envelopes, noise, echo),
 * the clock that runs the game's driver (c/spcdriver.c) and hands its register writes to the mixer, and the way out:
 * resampling, settings, sound test.
 *
 * The mixer follows LakeSnes's dsp.c (MIT, see lakesnes) step by step and gives the same samples for the same
 * writes (tools/check_mixer.py). Time is counted in output samples from power-on, taken from the master clock.
 *
 * The driver does its work at once, but keeps count of how long the sound CPU would have needed (3-10 ms a pass). Its writes
 * reach the mixer at the times they would have had, and it is not called again before it would have been done. */
#include <math.h>
#include "native_sound.h"
#include "../c/sound.h"
#include "../c/spcdriver.h"
#include "snes/snes.h"
#include "snes/cpu.h"
#include "lakesnes/statehandler.h"

void (*sound_trace)(uint64_t sample, u8 reg, u8 value);

/* ================================================ state ================================================ */

enum { VOICES = 8, DECODED = 12, QUEUE = 256 };
enum Envelope { ATTACK, DECAY, SUSTAIN, RELEASE };

typedef struct {
    s16 decoded[DECODED];                     /* the last three groups of 4 samples, a ring */
    s16 out;                                  /* after the envelope */
    u16 position;                             /* in the ring, from `group` on; 4.12 */
    u16 block;                                /* address of the BRR block (9 bytes) being decoded */
    u16 level, level_unclamped;               /* envelope, 0-$7FF */
    u8 group;                                 /* oldest group in the ring: 0, 4, 8 */
    u8 byte;                                  /* next one in the block: 1, 3, 5, 7 */
    u8 envelope;                              /* enum Envelope */
    u8 start_delay;                           /* samples until a new note sounds */
    u8 key_on, key_off;
    u8 effect;                                /* the voice plays an effect, not the song: for the separate volumes */
    u8 unused;
} Voice;

typedef struct { uint64_t cycle; u8 reg, value, effect, unused[5]; } Write;

typedef struct {
    uint64_t sample;                          /* made since power-on */
    uint64_t skipped;                         /* what the master clock is ahead by, when it jumped */
    uint64_t driver_busy;                     /* cycle until which the driver is at work */
    uint64_t timer_from;                      /* both timers: started at this step */
    Write queue[QUEUE];
    Voice voice[VOICES];
    u16 rate_counter, echo_at, echo_length;
    s16 noise, fir_l[8], fir_r[8];
    u8 fir_at, odd;
    u8 reg[128];                              /* the mixer's registers */
    u8 written[128];                          /* what the driver wrote last; some of it may still be in the queue */
    u8 queue_first, queue_count;              /* at most QUEUE - 1 wait, so any value is in bounds */
    u8 port_in[4], port_out[4];
    u8 timer_period[2], unused[10];
    uint64_t timer_seen[2];                   /* periods that the driver knows of */
    u8 ram[0x10000 + 0x100];                  /* a little more, for damaged data that runs over the end */
} Sound;
static Sound s;
_Static_assert(sizeof(Voice) == 42 && sizeof(Write) == 16, "no hidden padding: save states are copies");
_Static_assert(sizeof(Sound) == 4 * 8 + QUEUE * 16 + VOICES * 42 + 40 + 2 + 256 + 2 + 8 + 12 + 16 + 0x10100, "nor here");

/* ================================================ mixer ================================================ */

enum { VOL_L, VOL_R, PITCH_L, PITCH_H, SOURCE, ADSR1, ADSR2, GAIN, FIR = 0x0F,
       MAIN_L = 0x0C, MAIN_R = 0x1C, ECHO_L = 0x2C, ECHO_R = 0x3C, KEY_ON = 0x4C, KEY_OFF = 0x5C, FLAGS = 0x6C,
       FEEDBACK = 0x0D, PITCHMOD = 0x2D, NOISE = 0x3D, ECHO = 0x4D, DIRECTORY = 0x5D, ECHO_START = 0x6D, ECHO_DELAY = 0x7D };
enum { FLAG_RESET = 0x80, FLAG_MUTE = 0x40, FLAG_NO_ECHO_WRITES = 0x20 };

static int gain_music = 256, gain_effects = 256, interpolation;

static inline int clamp16(int v) { return v < -0x8000 ? -0x8000 : v > 0x7FFF ? 0x7FFF : v; }
static inline u16 ram16(u16 a) { return s.ram[a] | s.ram[(u16)(a + 1)] << 8; }
static inline void ram16_put(u16 a, u16 v) { s.ram[a] = v; s.ram[(u16)(a + 1)] = v >> 8; }

/* A quarter of the DSP's bell curve, as in its ROM: how much of each of four neighbouring samples is in the output */
static const u16 gauss[512] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 5, 5, 5, 5,
    6, 6, 6, 6, 7, 7, 7, 8, 8, 8, 9, 9, 9, 10, 10, 10, 11, 11, 11, 12, 12, 13, 13, 14,
    14, 15, 15, 15, 16, 16, 17, 17, 18, 19, 19, 20, 20, 21, 21, 22, 23, 23, 24, 24, 25, 26, 27, 27,
    28, 29, 29, 30, 31, 32, 32, 33, 34, 35, 36, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48,
    49, 50, 51, 52, 53, 54, 55, 56, 58, 59, 60, 61, 62, 64, 65, 66, 67, 69, 70, 71, 73, 74, 76, 77,
    78, 80, 81, 83, 84, 86, 87, 89, 90, 92, 94, 95, 97, 99, 100, 102, 104, 106, 107, 109, 111, 113, 115, 117,
    118, 120, 122, 124, 126, 128, 130, 132, 134, 137, 139, 141, 143, 145, 147, 150, 152, 154, 156, 159, 161, 163, 166, 168,
    171, 173, 175, 178, 180, 183, 186, 188, 191, 193, 196, 199, 201, 204, 207, 210, 212, 215, 218, 221, 224, 227, 230, 233,
    236, 239, 242, 245, 248, 251, 254, 257, 260, 263, 267, 270, 273, 276, 280, 283, 286, 290, 293, 297, 300, 304, 307, 311,
    314, 318, 321, 325, 328, 332, 336, 339, 343, 347, 351, 354, 358, 362, 366, 370, 374, 378, 381, 385, 389, 393, 397, 401,
    405, 410, 414, 418, 422, 426, 430, 434, 439, 443, 447, 451, 456, 460, 464, 469, 473, 477, 482, 486, 491, 495, 499, 504,
    508, 513, 517, 522, 527, 531, 536, 540, 545, 550, 554, 559, 563, 568, 573, 577, 582, 587, 592, 596, 601, 606, 611, 615,
    620, 625, 630, 635, 640, 644, 649, 654, 659, 664, 669, 674, 678, 683, 688, 693, 698, 703, 708, 713, 718, 723, 728, 732,
    737, 742, 747, 752, 757, 762, 767, 772, 777, 782, 787, 792, 797, 802, 806, 811, 816, 821, 826, 831, 836, 841, 846, 851,
    855, 860, 865, 870, 875, 880, 884, 889, 894, 899, 904, 908, 913, 918, 923, 927, 932, 937, 941, 946, 951, 955, 960, 965,
    969, 974, 978, 983, 988, 992, 997, 1001, 1005, 1010, 1014, 1019, 1023, 1027, 1032, 1036, 1040, 1045, 1049, 1053, 1057, 1061, 1066, 1070,
    1074, 1078, 1082, 1086, 1090, 1094, 1098, 1102, 1106, 1109, 1113, 1117, 1121, 1125, 1128, 1132, 1136, 1139, 1143, 1146, 1150, 1153, 1157, 1160,
    1164, 1167, 1170, 1174, 1177, 1180, 1183, 1186, 1190, 1193, 1196, 1199, 1202, 1205, 1207, 1210, 1213, 1216, 1219, 1221, 1224, 1227, 1229, 1232,
    1234, 1237, 1239, 1241, 1244, 1246, 1248, 1251, 1253, 1255, 1257, 1259, 1261, 1263, 1265, 1267, 1269, 1270, 1272, 1274, 1275, 1277, 1279, 1280,
    1282, 1283, 1284, 1286, 1287, 1288, 1290, 1291, 1292, 1293, 1294, 1295, 1296, 1297, 1297, 1298, 1299, 1300, 1300, 1301, 1302, 1302, 1303, 1303,
    1303, 1304, 1304, 1304, 1304, 1304, 1305, 1305
};

/* Envelopes and noise move every so many samples, all by one counter */
static bool rate_due(int rate) {
    static const u16 period[32] = { 0, 2048, 1536, 1280, 1024, 768, 640, 512, 384, 320, 256, 192, 160, 128, 96, 80,
                                    64, 48, 40, 32, 24, 20, 16, 12, 10, 8, 6, 5, 4, 3, 2, 1 };
    static const u16 offset[3] = { 536, 0, 1040 };
    if (!rate) return false;
    return (s.rate_counter + (rate == 31 || rate == 1 ? 0 : offset[rate % 3])) % period[rate] == 0;
}

static void register_write(const Write *w) {
    if (sound_trace) sound_trace(s.sample, w->reg, w->value);
    s.reg[w->reg & 127] = w->value;
    if ((w->reg & 0x8F) <= VOL_R) s.voice[w->reg >> 4].effect = w->effect;
    if (w->reg == KEY_ON) for (int i = 0; i < VOICES; i++) s.voice[i].key_on = w->value >> i & 1;
    if (w->reg == KEY_OFF) for (int i = 0; i < VOICES; i++) s.voice[i].key_off = w->value >> i & 1;
}

/* Four more samples: 4 bits each, scaled, plus a prediction from the two before */
static void decode_group(Voice *v, u8 header) {
    int shift = header >> 4, filter = header >> 2 & 3;
    int old = v->decoded[(v->group + 11) % DECODED] >> 1, older = v->decoded[(v->group + 10) % DECODED] >> 1;
    for (int i = 0; i < 4; i++) {
        u8 byte = s.ram[(u16)(v->block + v->byte + i / 2)];
        int d = (s8)(i & 1 ? byte << 4 : byte) >> 4;
        d = shift <= 12 ? d * (1 << shift) >> 1 : d < 0 ? -0x1000 : 0;
        switch (filter) {
        case 1: d += old + (-old >> 4); break;
        case 2: d += 2 * old + (3 * -old >> 5) - older + (older >> 4); break;
        case 3: d += 2 * old + (13 * -old >> 6) - older + (3 * older >> 4); break;
        }
        v->decoded[v->group + i] = (s16)(clamp16(d) * 2);     /* the top bit is lost, as in the DSP */
        older = old;
        old = v->decoded[v->group + i] >> 1;
    }
    v->group = (v->group + 4) % DECODED;
}

static int interpolate(const Voice *v) {
    int at = (v->position >> 12) + v->group, part = v->position >> 4 & 0xFF;
    int a = v->decoded[at % DECODED], b = v->decoded[(at + 1) % DECODED], c = v->decoded[(at + 2) % DECODED], d = v->decoded[(at + 3) % DECODED];
    int out;
    switch (interpolation) {
    default:
        out = (gauss[255 - part] * a >> 11) + (gauss[511 - part] * b >> 11) + (gauss[256 + part] * c >> 11);
        return clamp16((s16)out + (gauss[part] * d >> 11)) & ~1;
    case 1: {                                 /* Catmull-Rom: clearer, and passes through the samples */
        float t = (v->position & 0xFFF) / 4096.0f;
        float y = b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d + t * (3.0f * (b - c) + d - a)));
        return clamp16((int)y) & ~1;
    }
    case 2: return b & ~1;
    }
}

static void envelope_step(Voice *v, const u8 *reg) {
    int level = v->level, rate, gain = reg[GAIN];
    bool adsr = reg[ADSR1] & 0x80;
    if (v->envelope == RELEASE) { rate = 31; level -= 8; }
    else if (adsr) switch (v->envelope) {
        case ATTACK: rate = (reg[ADSR1] & 15) * 2 + 1; level += rate == 31 ? 1024 : 32; break;
        case DECAY: rate = (reg[ADSR1] >> 4 & 7) * 2 + 16; level -= ((level - 1) >> 8) + 1; break;
        default: rate = reg[ADSR2] & 31; level -= ((level - 1) >> 8) + 1; break;
    }
    else if (!(gain & 0x80)) { rate = 31; level = (gain & 0x7F) * 16; }
    else {
        rate = gain & 31;
        switch (gain >> 5 & 3) {
        case 0: level -= 32; break;
        case 1: level -= ((level - 1) >> 8) + 1; break;
        case 2: level += 32; break;
        case 3: level += v->level_unclamped < 0x600 ? 32 : 8; break;
        }
    }
    if (v->envelope == DECAY && level >> 8 == (adsr ? reg[ADSR2] : gain) >> 5) v->envelope = SUSTAIN;
    v->level_unclamped = level;
    if (level < 0 || level > 0x7FF) {
        level = level < 0 ? 0 : 0x7FF;
        if (v->envelope == ATTACK) v->envelope = DECAY;
    }
    if (rate_due(rate)) v->level = level;
}

typedef struct { int left, right; } Stereo;

static void voice_step(int n, Stereo *mix, Stereo *echo) {
    Voice *v = &s.voice[n];
    const u8 *reg = &s.reg[n << 4];
    int pitch = (reg[PITCH_L] | reg[PITCH_H] << 8) & 0x3FFF;
    if (n && s.reg[PITCHMOD] >> n & 1) pitch += (s.voice[n - 1].out >> 5) * pitch >> 10;

    u8 header = s.ram[v->block];              /* shift, filter, loop, end */
    u16 entry = (s.reg[DIRECTORY] << 8) + reg[SOURCE] * 4;     /* address of the start, and of the loop */
    if (v->start_delay) {
        if (v->start_delay == 5) { v->block = ram16(entry); v->byte = 1; v->group = 0; header = 0; }
        v->level = 0;
        v->start_delay--;
        v->position = v->start_delay > 0 && v->start_delay < 4 ? 0x4000 : 0;    /* fills the ring */
        pitch = 0;
    } else entry += 2;

    int raw = s.reg[NOISE] >> n & 1 ? (s16)(s.noise * 2) : interpolate(v);
    int sample = (raw * v->level >> 11) & ~1;

    if (s.reg[FLAGS] & FLAG_RESET || (header & 3) == 1) { v->envelope = RELEASE; v->level = 0; }
    if (!s.odd) {
        if (v->key_off) v->envelope = RELEASE;
        if (v->key_on) { v->start_delay = 5; v->envelope = ATTACK; v->key_on = 0; }
    }
    if (!v->start_delay) envelope_step(v, reg);

    if (v->position >= 0x4000) {
        decode_group(v, header);
        if (v->byte < 7) v->byte += 2;
        else { v->byte = 1; v->block = header & 1 ? ram16(entry) : v->block + 9; }
    }
    int position = (v->position & 0x3FFF) + pitch;
    v->position = position > 0x7FFF ? 0x7FFF : position;
    v->out = sample;

    int left = sample * (s8)reg[VOL_L] >> 7, right = sample * (s8)reg[VOL_R] >> 7;
    int gain = v->effect ? gain_effects : gain_music;
    if (gain != 256) { left = left * gain >> 8; right = right * gain >> 8; }
    mix->left = clamp16(mix->left + left);
    mix->right = clamp16(mix->right + right);
    if (s.reg[ECHO] >> n & 1) { echo->left = clamp16(echo->left + left); echo->right = clamp16(echo->right + right); }
}

static int fir_sum(const s16 *history) {
    int sum = 0;
    for (int i = 0; i < 8; i++) {
        sum += history[(s.fir_at + i + 1) & 7] * (s8)s.reg[i << 4 | FIR] >> 6;
        if (i == 6) sum = (s16)sum;
    }
    return clamp16(sum) & ~1;
}

static void mixer_step(s16 out[2]) {
    Stereo mix = { 0, 0 }, echo = { 0, 0 };
    for (int n = 0; n < VOICES; n++) voice_step(n, &mix, &echo);

    /* echo: a ring in sound RAM, read through an 8-tap filter and written back with what is new */
    u16 at = (s.reg[ECHO_START] << 8) + s.echo_at;
    s.fir_at = (s.fir_at + 1) & 7;
    s.fir_l[s.fir_at] = (s16)ram16(at) >> 1;
    s.fir_r[s.fir_at] = (s16)ram16(at + 2) >> 1;
    int left = fir_sum(s.fir_l), right = fir_sum(s.fir_r);
    out[0] = clamp16((mix.left * (s8)s.reg[MAIN_L] >> 7) + (left * (s8)s.reg[ECHO_L] >> 7));
    out[1] = clamp16((mix.right * (s8)s.reg[MAIN_R] >> 7) + (right * (s8)s.reg[ECHO_R] >> 7));
    if (!(s.reg[FLAGS] & FLAG_NO_ECHO_WRITES)) {
        s8 feedback = s.reg[FEEDBACK];
        ram16_put(at, clamp16(echo.left + (s16)(left * feedback >> 7)) & ~1);
        ram16_put(at + 2, clamp16(echo.right + (s16)(right * feedback >> 7)) & ~1);
    }
    if (s.echo_at == 0) s.echo_length = (s.reg[ECHO_DELAY] & 15) * 2048;
    s.echo_at += 4;
    if (s.echo_at >= s.echo_length) s.echo_at = 0;

    s.rate_counter = s.rate_counter ? s.rate_counter - 1 : 30720;
    if (rate_due(s.reg[FLAGS] & 31)) s.noise = (s.noise >> 1 & 0x3FFF) | ((s.noise ^ s.noise >> 1) & 1) << 14;
    s.odd = !s.odd;
    if (s.reg[FLAGS] & FLAG_MUTE) out[0] = out[1] = 0;
}

/* ================================================ clock and driver ================================================ */

enum { CYCLES = 32 };                         /* of the sound CPU, in a sample */
enum { STEP = 4 };                            /* samples in 1/8000 s, what the driver's timers count */
enum { DRIVER_LEAD = 20 };                    /* half a turn of the loop in which the sound CPU waited for its timer */

enum { RING = 8192 };                         /* finished samples that nobody has taken yet; a power of 2 */
static s16 ring[RING][2];
static u32 ring_made, ring_taken;

static void queue_pop(void) {
    register_write(&s.queue[s.queue_first]);
    s.queue_first = (s.queue_first + 1) % QUEUE;
    s.queue_count--;
}

static uint64_t work_start;                   /* cycle at which the driver's present work began */
static u32 work_from;                         /* spc_cycles then */
static uint64_t work_now(void) { return work_start + (u32)(spc_cycles - work_from); }
static void driver_do(void (*work)(void)) {
    uint64_t now = s.sample * CYCLES + DRIVER_LEAD;
    work_start = s.driver_busy > now ? s.driver_busy : now;
    work_from = spc_cycles;
    work();
    s.driver_busy = work_now();
}

void spc_dsp_write(u8 reg, u8 value) {
    if (reg >= 128) return;
    s.written[reg] = value;
    if (s.queue_count == QUEUE - 1) queue_pop();
    s.queue[(s.queue_first + s.queue_count++) % QUEUE] =
        (Write){ work_now(), reg, value, (reg & 15) <= GAIN && spc_voice_is_effect(reg >> 4) };
}
u8 spc_dsp_read(u8 reg) { return s.written[reg & 127]; }
u8 spc_port_in(int port) { return s.port_in[port & 3]; }
void spc_port_out(int port, u8 value) { s.port_out[port & 3] = value; }

static uint64_t timer_periods(int timer) {
    return s.timer_period[timer] ? (s.sample / STEP - s.timer_from) / s.timer_period[timer] : 0;
}
void spc_timers_start(u8 period0, u8 period1) {
    s.timer_period[0] = period0;
    s.timer_period[1] = period1;
    s.timer_from = s.sample / STEP;
    s.timer_seen[0] = s.timer_seen[1] = 0;
}
u8 spc_timer_read(int timer) {
    uint64_t now = timer_periods(timer), passed = now - s.timer_seen[timer];
    s.timer_seen[timer] = now;
    return passed & 15;
}

static void driver_step(void) {               /* what is due before the next sample */
    if (s.sample * CYCLES >= s.driver_busy && timer_periods(0) != s.timer_seen[0]) driver_do(spc_run);
    while (s.queue_count && s.queue[s.queue_first].cycle < s.sample * CYCLES) queue_pop();
}
static void make_sample(void) {
    driver_step();
    mixer_step(ring[ring_made++ % RING]);
    s.sample++;
}

/* up to the present of the master clock */
static bool testing;
static void catch_up(void) {
    if (testing) return;
    enum { JUMP = 4 * SOUND_RATE };           /* a save state from another time, or a damaged one */
    uint64_t now = mclk / 715909 * 1068 + mclk % 715909 * 1068 / 715909;       /* 32040 / 21477270 */
    int64_t behind = now - s.skipped - s.sample;
    if (behind < 0 || behind > JUMP) { s.skipped = now - s.sample; return; }
    while (behind-- > 0) make_sample();
}

static void power_on(void) {
    memset(&s, 0, sizeof s);
    s.noise = 0x4000;
    s.reg[FLAGS] = FLAG_RESET | FLAG_MUTE | FLAG_NO_ECHO_WRITES;
    spc_power_on(s.ram);
}

void apu_glue_init(void) {
    testing = false;
    power_on();
    ring_taken = ring_made;
}
uint8_t apu_port_read(int port) { catch_up(); return s.port_out[port & 3]; }
void apu_port_write(int port, uint8_t v) {
    catch_up();
    s.port_in[port & 3] = v;
    if ((port & 3) == 0) driver_do(spc_poll_ports);    /* so the answer is there at once, and a song loads in no time */
}

/* ================================================ the way out ================================================ */

void sound_set_volume(int music, int effects) {
    gain_music = (music < 0 ? 0 : music > 100 ? 100 : music) * 256 / 100;
    gain_effects = (effects < 0 ? 0 : effects > 100 ? 100 : effects) * 256 / 100;
}
const char *const sound_interpolation_name[SOUND_INTERPOLATIONS] = { "original", "cubic", "none" };
void sound_set_interpolation(int kind) { interpolation = kind < 0 || kind >= SOUND_INTERPOLATIONS ? 0 : kind; }

/* Band-limited resampling: a sinc under a Kaiser window, tabulated at PHASES places between two samples */
enum { TAPS = 32, PHASES = 256 };
static double out_rate = SOUND_RATE, ring_part;       /* ring_part: 0-1, between ring_taken and the next */
static float filter[PHASES + 1][TAPS];

static double bessel_i0(double x) {
    double sum = 1, term = 1;
    for (int k = 1; k < 30; k++) { term *= x / (2 * k) * (x / (2 * k)); sum += term; }
    return sum;
}
static void filter_make(double width) {               /* 1 = the whole band of the input */
    static double made;
    if (width == made) return;
    made = width;
    const double cutoff = 0.95 * width, beta = 8, pi = 3.14159265358979323846;
    for (int p = 0; p <= PHASES; p++) {
        double sum = 0;
        for (int i = 0; i < TAPS; i++) {
            double x = i - (TAPS / 2 - 1) - (double)p / PHASES, r = x / (TAPS / 2);
            double window = r * r < 1 ? bessel_i0(beta * sqrt(1 - r * r)) / bessel_i0(beta) : 0;
            sum += filter[p][i] = window * (x == 0 ? cutoff : sin(pi * cutoff * x) / (pi * x));
        }
        for (int i = 0; i < TAPS; i++) filter[p][i] /= sum;
    }
}
void sound_set_rate(double hz) {
    if (!(hz >= 8000 && hz <= 384000)) hz = SOUND_RATE;
    out_rate = hz;
    if (hz != SOUND_RATE) filter_make(hz < SOUND_RATE ? floor(hz / SOUND_RATE * 64) / 64 : 1);
    else ring_part = 0;
}

static s16 to16(float v) { return v < -32768 ? -32768 : v > 32767 ? 32767 : (s16)lrintf(v); }

static int ring_take(int16_t *out, int max) {
    if (ring_made - ring_taken > RING - TAPS) ring_taken = ring_made - RING / 4;       /* nobody listened for a while */
    int n = 0;
    if (out_rate == SOUND_RATE) {
        for (; n < max && ring_taken != ring_made; n++, ring_taken++) memcpy(&out[2 * n], ring[ring_taken % RING], 4);
        return n;
    }
    for (double step = SOUND_RATE / out_rate; n < max && (s32)(ring_made - ring_taken) > TAPS / 2; n++) {
        double phase = ring_part * PHASES;
        int p = (int)phase;
        float between = (float)(phase - p), left = 0, right = 0;
        for (int i = 0; i < TAPS; i++) {
            const s16 *frame = ring[(ring_taken + i - (TAPS / 2 - 1)) % RING];
            float weight = filter[p][i] + between * (filter[p + 1][i] - filter[p][i]);
            left += frame[0] * weight;
            right += frame[1] * weight;
        }
        out[2 * n] = to16(left);
        out[2 * n + 1] = to16(right);
        ring_part += step;
        u32 whole = (u32)ring_part;
        ring_taken += whole;
        ring_part -= whole;
    }
    return n;
}
int apu_take_samples(int16_t *out, int max) {
    if (testing) return 0;
    catch_up();
    return ring_take(out, max);
}

/* ================================================ save states ================================================ */

/* A copy of `s` and of the driver's upload state. What a damaged file could make go out of bounds is put right. */
void apu_glue_state(StateHandler *sh) {
    enum { FORMAT = 0x31444E53 };             /* "SND1": change with the structs */
    uint32_t format = FORMAT;
    uint8_t stage = spc_upload.stage, token = spc_upload.token, first = spc_upload.first;
    sh_handleInts(sh, &format, NULL);
    if (format != FORMAT) return;
    sh_handleByteArray(sh, (uint8_t *)&s, sizeof s);  /* little-endian, like the sound RAM in it */
    sh_handleBytes(sh, &stage, &token, &first, NULL);
    sh_handleWords(sh, &spc_upload.to, &spc_upload.from, NULL);
    if (sh->saving) return;
    spc_upload.stage = stage <= UPLOAD_INSTRUMENTS ? stage : SPC_READY;
    spc_upload.token = token;
    spc_upload.first = first != 0;
    for (int i = 0; i < VOICES; i++) {
        Voice *v = &s.voice[i];
        if (v->group > 8 || v->group % 4) v->group = 0;
        if (v->byte > 7 || !(v->byte & 1)) v->byte = 1;
        v->position &= 0x7FFF;
        v->level &= 0x7FF;
        if (v->envelope > RELEASE) v->envelope = RELEASE;
        if (v->start_delay > 5) v->start_delay = 0;
    }
    s.fir_at &= 7;
    if (s.sample > (uint64_t)1 << 50) s.sample = 0;
    if (s.driver_busy > (s.sample + SOUND_RATE) * CYCLES) s.driver_busy = s.sample * CYCLES;
    if (s.timer_from > s.sample / STEP) spc_timers_start(s.timer_period[0], s.timer_period[1]);
    for (int i = 0; i < 2; i++) if (s.timer_seen[i] > timer_periods(i)) s.timer_seen[i] = timer_periods(i);
    ring_taken = ring_made;                   /* sound from before */
    ring_part = 0;
}

const uint8_t *apu_debug_ram(void) { return s.ram; }

/* ================================================ sound test ================================================ */

const SoundName sound_songs[] = {
    { SONG_TITLE, "TITLE" }, { SONG_FIELD_A, "FIELD 1" }, { SONG_FIELD_B, "FIELD 2" }, { SONG_FIELD_C, "FIELD 3" },
    { SONG_FIELD_D, "FIELD 4" }, { SONG_FIELD_E, "FIELD 5" }, { SONG_FIELD_F, "FIELD 6" }, { SONG_GAME_OVER, "GAME OVER" },
};
const int sound_song_count = sizeof sound_songs / sizeof *sound_songs;
const SoundName sound_effects[] = {                   /* names only where the code that asks for them tells */
    { 0x01, "HOOK STICKS" }, { 0x02, "HOOK BOUNCES" }, { 0x03, "LINE IS BACK" }, { 0x04, "CAST" }, { 0x05, "GIRL IS LOST" },
    { 0x06, "GIRL IS SQUASHED" }, { 0x07, "CREATURE CAUGHT" }, { 0x08, "CREATURE DIZZY" }, { 0x09, "DOOR OPENS" },
    { 0x0A, "DOOR CLOSES" }, { 0x0B, "SPLASH" }, { 0x0C, "CREATURES 1" }, { 0x0D, "CREATURE APPEARS" }, { 0x0E, "CREATURES 2" },
    { 0x0F, "CREATURES 3" }, { 0x10, "CREATURES 4" }, { 0x11, "CREATURES 5" }, { 0x12, "CREATURES 6" }, { 0x13, "CREATURES 7" },
    { 0x14, "UNUSED" }, { 0x15, "CREATURES 8" }, { 0x16, "CLOCK TICKS" }, { 0x17, "TIME IS SHORT" }, { 0x18, "CURSOR, PAUSE" },
    { 0x19, "CONFIRM, 1-UP" },
};
const int sound_effect_count = sizeof sound_effects / sizeof *sound_effects;

enum { VARS = 0x1840, VARS_SIZE = 0x1C0, VAR_COMMAND = 0x1900, VAR_PARAM = 0x1902, VAR_MONO = 0x1908 };     /* c/sound.c's */
static struct { Sound s; SpcUpload upload; u8 vars[VARS_SIZE]; } aside;

static void ask(SoundCommand command, int param) {
    RAM8(VAR_COMMAND) = command;
    RAM8(VAR_PARAM) = param;
    sound_command();
}
static void test_restart(void) {
    power_on();
    ring_taken = ring_made;
    sound_init();
    ask(SOUND_LOAD_EFFECTS, 1);
    if (aside.vars[VAR_MONO - VARS]) ask(SOUND_CONTROL, SOUND_MONO);
}
void sound_test_begin(void) {
    if (testing) return;
    catch_up();
    aside.s = s;
    aside.upload = spc_upload;
    memcpy(aside.vars, &wram[VARS], VARS_SIZE);
    testing = true;
    test_restart();
}
void sound_test_stop(void) { if (testing) test_restart(); }
void sound_test_song(int number) {
    if (!testing || number < 1 || number > SONG_COUNT) return;
    test_restart();
    ask(SOUND_LOAD_SONG, number);
}
void sound_test_effect(int number) { if (testing && number >= 1 && number <= 0x1A) ask(SOUND_EFFECT, number); }
bool sound_test_playing(void) { return testing && s.port_out[3] & 3; }
void sound_test_samples(int16_t *stereo, int frames) {
    while (frames > 0 && testing) {
        int n = ring_take(stereo, frames);
        stereo += 2 * n;
        frames -= n;
        if (frames > 0) for (int i = 0; i < 64; i++) make_sample();
    }
}
void sound_test_end(void) {
    if (!testing) return;
    s = aside.s;
    spc_upload = aside.upload;
    memcpy(&wram[VARS], aside.vars, VARS_SIZE);
    ring_taken = ring_made;
    testing = false;
}
