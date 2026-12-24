/* The sound driver that runs on the sound CPU, uploaded to $0700. A descendant of Nintendo's own ("N-SPC"), with two
 * layers of 8 channels, effects and song. Formats and track commands: docs/sound.md.
 *
 * Time: timer 0 gives 500 periods a second. Each adds a layer's tempo to its clock, and an overflow is a tick, in
 * which that layer's tracks advance. The DSP registers are brought up to date after every period, tick or not.
 *
 * Left out, as nothing can reach them: a pitch envelope per note ($0480-$0482, $0C76-$0C97), a slide of the echo
 * volume ($36-$3C, $156B), and phase inversion through $50 bits 0-1 ($1162). */
#include "spcdriver.h"

/* ---- Sound RAM ---------------------------------------------------------------------------------------- */

static u8 *aram;
SpcUpload spc_upload;

#define layer_on(l)      aram[0x0D + (l)]     /* effects, song */
#define status           aram[0x14]           /* port 3, see Status */
#define command_token    aram[0x1D]
#define command_param    aram[0x1E]
#define unducked_volume  aram[0x1F]
#define normal_tempo     aram[0x20]
#define mono             aram[0x29]
#define flags_reg        aram[0x2A]           /* shadows of DSP registers */
#define echo_voices      aram[0x2B]
#define pitchmod_voices  aram[0x2C]           /* always 0 */
#define noise_voices     aram[0x43]
#define echo_delay       aram[0x2D]           /* in 16 ms, 2 KiB of echo buffer each */
#define echo_wait        aram[0x2E]           /* echo stays off until this has counted up to echo_delay */
#define echo_feedback    aram[0x2F]
#define key_off_extra    aram[0x31]           /* voices to silence besides those whose note ends */
#define echo_volume_l    aram[0x33]
#define echo_volume_r    aram[0x35]
#define noise_frequency  AT16(0x3D)           /* 8.8 fixed point */
#define noise_steps      aram[0x3F]
#define noise_target     aram[0x40]
#define noise_step       AT16(0x41)
#define next_echo_l      aram[0x6F]           /* set by the echo command, used from the first "echo on" */
#define next_echo_r      aram[0x70]
#define next_echo        aram[0x71]
#define AT16(a)          (*(u16_any *)&aram[a])

enum { TICK_PERIOD = 0x10, IDLE_PERIOD = 0x80, ECHO_PERIOD = 0x80 };        /* 2 ms, 16 ms, 16 ms */
enum { SONG_DATA = 0x2000, EFFECT_DATA = 0x3100, EFFECT_SAMPLES = 0x1E00, SONG_SAMPLES = 0x1E40,
       EFFECT_INSTRUMENTS = 0x1E80, SONG_INSTRUMENTS = 0x1EE0, INSTRUMENTS_SIZE = 0x60 };
enum { PITCH_TABLE = 0x1841, FIR_TABLE = 0x185B, GATE_TABLE = 0x187B, PAN_TABLE = 0x188B, VELOCITY_TABLE = 0x18A0,
       VOLUME_TABLE = 0x18B0, DRUM_KIT = 0x1D20 };                          /* in the uploaded program */
enum Status { STATUS_EFFECT = 1, STATUS_SONG = 2, STATUS_FADING = 4 };
enum { EFFECTS, SONG };

/* DSP registers; the first group is per voice, voice << 4 | register */
enum { VOLUME_L, VOLUME_R, PITCH_L, PITCH_H, SOURCE, ADSR1, ADSR2, GAIN, FIR = 0x0F,
       MAIN_L = 0x0C, MAIN_R = 0x1C, ECHO_L = 0x2C, ECHO_R = 0x3C, KEY_ON = 0x4C, KEY_OFF = 0x5C, FLAGS = 0x6C,
       FEEDBACK = 0x0D, PITCHMOD = 0x2D, NOISE = 0x3D, ECHO = 0x4D, DIRECTORY = 0x5D, ECHO_START = 0x6D, ECHO_DELAY = 0x7D };
enum { FLAGS_NO_ECHO_WRITES = 0x20, FLAGS_KEEP = 0xE0 };

#define PACKED __attribute__((packed))
typedef struct PACKED {                       /* $0200 effects, $0210 song */
    u8 unused, tempo_low, tempo, clock;       /* tempo 8.8: periods * tempo / 256 = ticks */
    u8 tempo_steps, tempo_target;  s16 tempo_step;
    u16 volume;  u8 volume_steps, volume_target;  s16 volume_step;
    u8 moving;                                /* voices whose volume is recomputed every tick. Never cleared */
    u8 transpose;                             /* nothing sets it */
} Layer;
_Static_assert(sizeof(Layer) == 0x10, "layer");
#define layers ((Layer *)&aram[0x0200])

typedef struct PACKED { u16 unused, phrases, directory, instruments, unused2[4]; } LayerData;
#define layer_data ((LayerData *)&aram[0x0220])

/* What each channel does, 0-7 effects and 8-15 song: a pair of bytes a channel for everything */
typedef struct { u8 state, changed; } Channel;                              /* $4F */
#define channels ((Channel *)&aram[0x4F])
enum ChannelState { CH_NOISE = 0x10, CH_IN_PHRASE = 0x20, CH_PHRASES = 0x40, CH_ON = 0x80 };
enum ChannelChange { NEW_ECHO = 4, NEW_PITCH = 8, NEW_VOLUME = 0x10, NEW_SAMPLE = 0x20, NOTE_OFF = 0x40, NOTE_ON = 0x80,
                     NEW_ALL = NEW_PITCH | NEW_VOLUME | NEW_SAMPLE | NOTE_ON };     /* echo is a setting, not an event */

typedef struct PACKED {                       /* $0240 */
    struct { u8 wait, gate; } note[16];       /* ticks to the next command, to key off (0 = already off) */
    struct { u8 unused, counter; } loop[16];
    struct { u8 sample, key; } voice[16];
    struct { u8 detune, transpose; } tuning[16];
    struct { u8 whole, fraction; } multiplier[16];
    struct { u8 count, unused; } repeat[16];
    struct { u8 velocity, volume_steps; } level[16];
    u16 volume[16];                           /* 8.8 */
    s16 volume_step[16];
    struct { u8 volume_target, output; } mix[16];       /* output: all volumes multiplied, before pan */
    struct { u8 steps, unused; } pan_slide[16];
    u16 pan[16];                              /* 8.8: 0 right, 10 middle, 20 left */
    s16 pan_step[16];
    struct { u8 target, setting; } pan_byte[16];        /* setting: bits 7, 6 invert left, right */
    struct { u8 steps, delay; } glide[16];
    u16 pitch[16];                            /* 8.8 semitones */
    s16 pitch_step[16];
    struct { u8 target, length; } glide_to[16];         /* what the pitch slide command asked for */
    u8 unused;                                /* from here on the pairs lie at odd addresses */
    u16 unused1[16];
    struct { u8 phase, waited; } vibrato[16];
    struct { u8 depth, rate; } vibrato_wave[16];
    struct { u8 delay, unused; } vibrato_start[16];
    struct { u8 done, length; } vibrato_fade[16];
    struct { u8 step, full_depth; } vibrato_rise[16];
    struct { u8 phase, waited; } tremolo[16];
    struct { u8 depth, rate; } tremolo_wave[16];
    struct { u8 delay, unused; } tremolo_start[16];
    u16 at[16];                               /* the track's next byte */
    u16 loop_start[16], repeat_start[16], repeat_end[16], call_return[16], phrase_return[16];
    struct { u8 left, right; } out_volume[16];          /* DSP registers to be */
    u16 out_pitch[16];
    struct { u8 source, adsr1; } out_sample[16];
    struct { u8 adsr2, gain; } out_envelope[16];
} Tracks;
_Static_assert(sizeof(Tracks) == 0x06E1 - 0x0240, "tracks");
#define tracks (*(Tracks *)&aram[0x0240])

#define LAYER_OF(c) ((c) >> 3)
#define VOICE_BIT(c) (1 << ((c) & 7))

/* ---- Time --------------------------------------------------------------------------------------------- */

/* The original is slow: a pass of its main loop takes 3 ms with nothing to do and around 10 ms in a tick, so that it often
 * finds more than one period gone, and loses some when there is much to do at once (spc_tick). That is part of how the
 * music sounds, so we count what each piece of work took there, in cycles of the sound CPU (1.024 MHz). The numbers are a
 * least-squares fit over all songs, effects and random sequences: tools/check_spc.py --time. */
enum Work {
    PASS, LAYER_TICK, CHANNEL_TICK, COMMAND, TRACK_BYTE, NOTE, LENGTH, SAMPLE, SAMPLE_SEARCH, CATCH_UP,
    NOTE_TICK, PITCH, PITCH_OCTAVE, VIBRATO, SLIDE_STEP, BETWEEN_TICKS, VOLUME_TICK, VOLUME_SLIDE, PAN_SLIDE,
    TREMOLO, OUTPUT_VOLUME, PAN_VOLUMES, SEND_COMMON, SEND_LOOP, SEND_CHANNEL, SEND_SAMPLE, SEND_VOLUME, SEND_PITCH,
    SEND_REGISTER, ECHO_DELAY_SET, ECHO_CLEAR_PAGE, LAYER_RESET, TRACKS_START, WORK_KINDS
};
static const u16 cycles[WORK_KINDS] = {
    [PASS] = 130, [LAYER_TICK] = 1817, [CHANNEL_TICK] = 37, [COMMAND] = 97, [TRACK_BYTE] = 70, [NOTE] = 59,
    [LENGTH] = 41, [SAMPLE] = 274, [SAMPLE_SEARCH] = 20, [CATCH_UP] = 161, [NOTE_TICK] = 81, [PITCH] = 316,
    [PITCH_OCTAVE] = 14, [VIBRATO] = 86, [SLIDE_STEP] = 136, [BETWEEN_TICKS] = 120, [VOLUME_TICK] = 67,
    [VOLUME_SLIDE] = 80, [PAN_SLIDE] = 60, [TREMOLO] = 90, [OUTPUT_VOLUME] = 30, [PAN_VOLUMES] = 282,
    [SEND_COMMON] = 303, [SEND_LOOP] = 96, [SEND_CHANNEL] = 112, [SEND_SAMPLE] = 117, [SEND_VOLUME] = 148, [SEND_PITCH] = 110,
    [SEND_REGISTER] = 39, [ECHO_DELAY_SET] = 554, [ECHO_CLEAR_PAGE] = 5637, [LAYER_RESET] = 2700, [TRACKS_START]
    = 1890
};
bool spc_exact;
u32 spc_cycles;
u32 *spc_work_log;                            /* for the fit: how often each was done */

static void took(enum Work what, int times) {
    spc_cycles += cycles[what] * times;
    if (spc_work_log) spc_work_log[what] += times;
}

/* ---- Arithmetic --------------------------------------------------------------------------------------- */

/* The SPC700's div: the quotient's low 8 bits, and what it gives when it does not fit in 9 (or divides by 0) */
static u8 divide(u16 n, u8 by, u8 *rest) {
    u8 quotient;
    if (n >> 8 < by * 2) { quotient = n / by; *rest = n % by; }
    else {
        u32 over = n - by * 0x200;
        quotient = 255 - over / (256 - by);
        *rest = by + over % (256 - by);
    }
    return quotient;
}

static u16 with_sign(u16 v, bool negative) { return negative ? -v : v; }

/* func_1798: how far to go each step to get from one byte to another in so many, 8.8 */
static u16 slide_step(u8 from, u8 to, u8 steps) {
    bool down = to < from;
    took(SLIDE_STEP, 1);
    u8 rest, whole = divide(down ? from - to : to - from, steps, &rest);
    u8 fraction = divide(rest << 8, steps, &rest);
    return with_sign(whole << 8 | fraction, down);
}

/* func_17B4: where a slide is between two ticks */
static u16 between_ticks(u16 value, s16 step, u8 clock) {
    u16 size = with_sign(step, step < 0);
    took(BETWEEN_TICKS, 1);
    return value + with_sign((u32)size * clock >> 8, step < 0);
}

/* ---- DSP ---------------------------------------------------------------------------------------------- */

static void voice_write(int c, u8 reg, u8 value) { spc_dsp_write((c & 7) << 4 | reg, value); }

/* func_141D */
static void echo_mute(void) {
    spc_dsp_write(ECHO_L, 0);
    spc_dsp_write(ECHO_R, 0);
    flags_reg |= FLAGS_NO_ECHO_WRITES;
}

/* func_13B0: the echo buffer ends at $FEFF. A change clears it, and keeps the echo off until the DSP, which only
 * takes a new length at the end of the buffer, has surely gone round the old one: echo_wait counts from below 0.
 * Quirk: a delay of 0 would clear all of sound RAM, program included (here it clears nothing). No song has it. */
static void echo_set_delay(u8 delay) {
    u8 page = 0xFF - delay * 8;
    echo_delay = delay;
    u8 old = spc_dsp_read(ECHO_DELAY);
    if (old != delay) {
        u8 wait = ~(old & 15);
        if (echo_wait & 0x80) wait += echo_wait;        /* still waiting for the one before */
        echo_wait = wait;
        spc_timer_read(1);
        static const u8 silence[] = { ECHO, FEEDBACK, ECHO_R, ECHO_L };
        for (int i = 0; i < 4; i++) spc_dsp_write(silence[i], 0);
        flags_reg = spc_dsp_read(FLAGS) | FLAGS_NO_ECHO_WRITES;
        spc_dsp_write(FLAGS, flags_reg);
        took(ECHO_CLEAR_PAGE, 0xFF - page);
        memset(&aram[page << 8], 0, 0xFF00 - (page << 8));
    }
    took(ECHO_DELAY_SET, 1);
    spc_dsp_write(ECHO_START, page);
    next_echo = 0;
    spc_dsp_write(ECHO_DELAY, delay);
}

static void last_write(u8 reg, u8 value) { took(SEND_REGISTER, 1); spc_dsp_write(reg, value); }

/* func_10F2: send what has changed. An effect's channel takes the voice from the song's. */
static void dsp_update(void) {
    u8 key_on = 0, key_off = 0, taken = 0;
    for (int c = 0; c < 16; c++) {
        Channel *ch = &channels[c];
        u8 bit = VOICE_BIT(c), changed = ch->changed;
        took(SEND_LOOP, 1);
        if (taken & bit || !(ch->state & CH_ON)) continue;
        taken |= bit;
        took(SEND_CHANNEL, 1);
        if (changed & NEW_SAMPLE) {
            took(SEND_SAMPLE, 1);
            voice_write(c, SOURCE, tracks.out_sample[c].source);
            voice_write(c, ADSR1, tracks.out_sample[c].adsr1);
            voice_write(c, ADSR2, tracks.out_envelope[c].adsr2);
            voice_write(c, GAIN, tracks.out_envelope[c].gain);
            key_on |= bit;
        }
        if (changed & NEW_VOLUME) {           /* 7 bits: an inverted volume -v comes out as 128 - v (quirk) */
            took(SEND_VOLUME, 1);
            voice_write(c, VOLUME_L, tracks.out_volume[c].left & 0x7F);
            voice_write(c, VOLUME_R, tracks.out_volume[c].right & 0x7F);
        }
        for (int again = 0; again < 2; again++)         /* both on a new note: written twice */
            if (changed & (again ? NOTE_ON : NEW_PITCH)) {
                took(SEND_PITCH, 1);
                voice_write(c, PITCH_L, tracks.out_pitch[c]);
                voice_write(c, PITCH_H, tracks.out_pitch[c] >> 8);
            }
        changed &= ~(NEW_SAMPLE | NEW_VOLUME | NEW_PITCH);
        if (changed & NOTE_ON) { key_on |= bit; changed &= ~NOTE_ON; }
        else if (changed & NOTE_OFF) { key_off |= bit; changed &= ~NOTE_OFF; }
        ch->changed = changed;
        echo_voices = changed & NEW_ECHO ? echo_voices | bit : echo_voices & ~bit;
        noise_voices = ch->state & CH_NOISE ? noise_voices | bit : noise_voices & ~bit;
    }
    flags_reg = (flags_reg & FLAGS_KEEP) | noise_frequency >> 8;
    took(SEND_COMMON, 1);

    last_write(KEY_OFF, key_off | key_off_extra);
    last_write(PITCHMOD, pitchmod_voices);
    last_write(NOISE, noise_voices);
    last_write(KEY_OFF, 0);
    last_write(KEY_ON, key_on);
    bool old_echo_gone = !(echo_wait & 0x80);
    if (old_echo_gone) last_write(FLAGS, flags_reg);
    if (old_echo_gone && echo_wait == echo_delay) {
        last_write(ECHO, echo_voices);
        last_write(FEEDBACK, echo_feedback);
        last_write(ECHO_R, echo_volume_r);
        last_write(ECHO_L, echo_volume_l);
    }
    key_off_extra = 0;
    spc_port_out(3, status);
}

/* ---- Pitch and volume of a channel --------------------------------------------------------------------- */

/* func_0CA6: 8.8 semitones to the DSP's pitch. The ends of the range are stretched: 1/256 semitone up for every key
 * above 40, 1/128 down for every key below 7. */
static void set_pitch(int c, u16 pitch) {
    u8 key = pitch >> 8;
    if (key >= 40) pitch += key - 40;
    else if (key < 7) pitch -= (7 - key) * 2;
    key = pitch >> 8;
    u8 fraction = pitch, twice = key * 2, octave = twice / 24;
    took(PITCH, 1);
    took(PITCH_OCTAVE, (u8)(7 - octave));
    u16 low = AT16(PITCH_TABLE + twice % 24), high = AT16(PITCH_TABLE + twice % 24 + 2);
    u16 p = (low + ((u8)(high - low) * fraction >> 8)) * 2;                 /* of octave 7 */
    for (; octave != 7; octave++) p >>= 1;    /* octaves 8 and up go all the way round, to 0 */
    tracks.out_pitch[c] = (u32)p * (tracks.multiplier[c].whole << 8 | tracks.multiplier[c].fraction) >> 8;
    channels[c].changed |= NEW_PITCH;
}

/* A triangle wave from its phase, 0 up to 255 and back during half a turn */
static u8 triangle(u8 half_phase) { return half_phase & 0x80 ? ~(half_phase << 1) : half_phase << 1; }

/* $152B: depth is in 1/256 semitone, from $F1 on in whole ones (low 4 bits) */
static void set_pitch_vibrato(int c, u16 pitch, u8 phase) {
    u8 depth = tracks.vibrato_wave[c].depth, wave = triangle(phase << 1);
    took(VIBRATO, 1);
    u16 offset = depth >= 0xF1 ? (depth & 15) * wave : depth * wave >> 8;
    set_pitch(c, pitch + with_sign(offset, phase & 0x80));
}

/* func_17F9 */
static void set_output(int c, u8 tremolo) {
    u8 v = tremolo * (layers[LAYER_OF(c)].volume >> 8) >> 8;
    v = v * tracks.level[c].velocity >> 8;
    tracks.mix[c].output = v * (tracks.volume[c] >> 8) >> 8;
    took(OUTPUT_VOLUME, 1);
}
/* func_17EC */
static void set_output_tremolo(int c, u8 depth, u8 phase) { took(TREMOLO, 1); set_output(c, ~(triangle(phase) * depth >> 8)); }

/* func_16F4: left and right volume. The right one is the left one's of the mirrored position. */
static void set_pan_volumes(int c, u16 pan) {
    u8 invert = tracks.pan_byte[c].setting;
    took(PAN_VOLUMES, 1);
    for (int side = 0; side < 2; side++) {
        u8 at = pan >> 8, here = aram[PAN_TABLE + at], next = aram[PAN_TABLE + 1 + at];
        u8 share = here + ((u8)(next - here) * (u8)pan >> 8);
        u8 v = share * tracks.mix[c].output >> 8;
        if (invert & 0x80 >> side) v = -v;
        *(side ? &tracks.out_volume[c].right : &tracks.out_volume[c].left) = v;
        pan = 0x1400 - pan;
    }
    channels[c].changed |= NEW_VOLUME;
}

/* func_09F5 */
static void set_pan(int c, u8 setting) {
    tracks.pan_byte[c].setting = setting;
    tracks.pan[c] = (setting & 0x1F) << 8;
    tracks.pan_slide[c].steps = 0;
}

static bool vibrato_running(int c) {
    return tracks.vibrato_wave[c].depth && tracks.vibrato_start[c].delay == tracks.vibrato[c].waited;
}

/* func_1443: right after a channel's commands. Ticks fall between two periods; whatever is moving is put where it
 * should be by now, from the fraction of a tick left in the clock. */
static void catch_up(int c) {
    took(CATCH_UP, 1);
    u8 clock = layers[LAYER_OF(c)].clock;
    bool moved = false;
    if (tracks.tremolo_wave[c].depth && tracks.tremolo_start[c].delay == tracks.tremolo[c].waited) {
        set_output_tremolo(c, tracks.tremolo_wave[c].depth, (tracks.tremolo_wave[c].rate * clock >> 8) + tracks.tremolo[c].phase);
        moved = true;
    }
    u16 pan = tracks.pan[c];
    if (tracks.pan_slide[c].steps) { pan = between_ticks(pan, tracks.pan_step[c], clock); moved = true; }
    if (moved) set_pan_volumes(c, pan);

    u16 pitch = tracks.pitch[c];
    bool gliding = tracks.glide[c].steps && !tracks.glide[c].delay;
    if (gliding) pitch = between_ticks(pitch, tracks.pitch_step[c], clock);
    if (vibrato_running(c)) set_pitch_vibrato(c, pitch, (tracks.vibrato_wave[c].rate * clock >> 8) + tracks.vibrato[c].phase);
    else if (gliding) set_pitch(c, pitch);
}

/* func_14B0: one tick of a sounding note */
static void note_tick(int c) {
    took(NOTE_TICK, 1);
    bool moved = false;
    if (tracks.glide[c].steps) {
        if (tracks.glide[c].delay) tracks.glide[c].delay--;
        else {
            moved = true;
            if (--tracks.glide[c].steps == 0) tracks.pitch[c] = tracks.glide_to[c].target << 8 | tracks.tuning[c].detune;
            else tracks.pitch[c] += tracks.pitch_step[c];
        }
    }
    if (vibrato_running(c)) {
        u8 *depth = &tracks.vibrato_wave[c].depth;
        if (tracks.vibrato_fade[c].done == tracks.vibrato_fade[c].length) *depth = tracks.vibrato_rise[c].full_depth;
        else *depth = (tracks.vibrato_fade[c].done++ ? *depth : 1) + tracks.vibrato_rise[c].step;
        tracks.vibrato[c].phase += tracks.vibrato_wave[c].rate;
        set_pitch_vibrato(c, tracks.pitch[c], tracks.vibrato[c].phase);
        return;
    }
    if (tracks.vibrato_wave[c].depth) tracks.vibrato[c].waited++;
    if (moved) set_pitch(c, tracks.pitch[c]);
}

/* ---- Track commands ----------------------------------------------------------------------------------- */

/* func_1364 */
static u8 next_byte(int c) { took(TRACK_BYTE, 1); return aram[tracks.at[c]++]; }
static u16 next_word(int c) { u8 low = next_byte(c); return low | next_byte(c) << 8; }

/* func_0BD4. `other` is the other layer's channel for the same voice: an effect's end gives the voice back, and the
 * song has to set it up again. */
static void channel_stop(int c, int other, u8 voice_bit) {
    channels[c].state = channels[c].changed = 0;
    if (LAYER_OF(c) == EFFECTS) {
        status &= ~STATUS_EFFECT;             /* even if other channels of the effect go on */
        if (channels[other].state & CH_ON) channels[other].changed |= NEW_ALL;
    } else status &= ~STATUS_SONG;
    key_off_extra |= voice_bit;
}

/* func_0A1D: instruments are found by sample id, effects' first. An id that is not loaded hangs the original. */
static void use_sample(int c, u8 id) {
    int i = 0;
    tracks.voice[c].sample = id;
    while (aram[EFFECT_INSTRUMENTS + (u8)(i * 6)] != id && i < 128) i++;
    took(SAMPLE, 1);
    took(SAMPLE_SEARCH, i);
    const u8 *instrument = &aram[EFFECT_INSTRUMENTS + (u8)(i * 6)];         /* id, ADSR1, ADSR2, gain, multiplier */
    tracks.out_sample[c].source = i;
    tracks.out_sample[c].adsr1 = instrument[1];
    tracks.out_envelope[c].adsr2 = instrument[2];
    tracks.out_envelope[c].gain = instrument[3];
    tracks.multiplier[c].whole = instrument[4];
    tracks.multiplier[c].fraction = instrument[5];
    channels[c].changed |= NEW_SAMPLE;
}

/* func_0D41: a note's or tie's length; how much of it sounds (in 1/128) and how loud. The velocity counts from the next
 * tick. Length 0 is 256 ticks, but with no gate. */
static void note_length(int c) {
    took(LENGTH, 1);
    if (!tracks.note[c].gate) channels[c].changed |= NOTE_ON;               /* else it is tied to the last one */
    u8 length = next_byte(c), touch = next_byte(c);
    tracks.note[c].wait = length;
    tracks.note[c].gate = (aram[GATE_TABLE + (touch >> 4)] + 1) * length / 128;
    tracks.level[c].velocity = aram[VELOCITY_TABLE + (touch & 15)];
}

/* $0C26 */
static void note(int c, u8 key) {
    took(NOTE, 1);
    Layer *layer = &layers[LAYER_OF(c)];
    key += layer->transpose + tracks.tuning[c].transpose;
    tracks.voice[c].key = key;
    tracks.pitch[c] = key << 8 | tracks.tuning[c].detune;
    if (!tracks.note[c].gate) {               /* not tied: vibrato and tremolo start over */
        tracks.vibrato[c].phase = tracks.vibrato_fade[c].length & 1 ? 0x80 : 0;     /* (probably unintended) */
        tracks.vibrato[c].waited = tracks.vibrato_fade[c].done = 0;
        tracks.tremolo[c].phase = tracks.tremolo[c].waited = 0;
    }
    layer->moving |= VOICE_BIT(c);
    if (tracks.glide_to[c].length) {          /* every note slides to the same key until switched off */
        tracks.glide[c].steps = tracks.glide_to[c].length;
        tracks.glide_to[c].target &= 0x7F;
        tracks.pitch_step[c] = slide_step(key, tracks.glide_to[c].target, tracks.glide[c].steps);
    }
    set_pitch(c, tracks.pitch[c]);
    note_length(c);
}

/* $0BF6: { sample, pan, echo, key } */
static void drum(int c, u8 number) {
    const u8 *kit = &aram[DRUM_KIT + (u8)(number * 4)];
    use_sample(c, kit[0]);
    set_pan(c, kit[1]);
    if (kit[2]) channels[c].changed |= NEW_ECHO; else channels[c].changed &= ~NEW_ECHO;
    note(c, kit[3]);
}

/* $0935 */
static void noise_note(int c, u8 frequency) {
    noise_frequency = frequency << 8;
    if (noise_steps) {
        noise_step = slide_step(frequency, noise_target, noise_steps);
        layers[LAYER_OF(c)].moving |= VOICE_BIT(c);
    }
    note_length(c);
}

/* $0D29. It has a second byte like a note's, unused. */
static void rest(int c) {
    tracks.note[c].wait = next_byte(c);
    tracks.note[c].gate = tracks.level[c].velocity = 0;
    next_byte(c);
    channels[c].changed |= NOTE_OFF;
}

/* $096E: delay, feedback, volume left and right, filter 0-3. The volumes wait for the first "echo on". */
static void echo_setup(int c) {
    echo_set_delay(next_byte(c));
    echo_feedback = next_byte(c);
    next_echo_l = next_byte(c);
    next_echo = 1;
    AT16(0x32) = AT16(0x34) = 0;              /* echo_volume_l, _r and the fractions of their unused slide */
    next_echo_r = next_byte(c);
    u8 filter = next_byte(c) * 8;
    for (int i = 0; i < 8; i++) spc_dsp_write(i << 4 | FIR, aram[FIR_TABLE + (u8)(filter + i)]);
    flags_reg &= ~FLAGS_NO_ECHO_WRITES;
}

static void vibrato_depth(int c, u8 depth) {
    tracks.vibrato_wave[c].depth = tracks.vibrato_rise[c].full_depth = depth;
    tracks.vibrato_fade[c].length = 0;
}

/* Commands $50-$FF, except the ones that take time (track_read). Those not listed do nothing. */
static void command(int c, u8 op) {
    Layer *layer = &layers[LAYER_OF(c)];
    Channel *ch = &channels[c];
    u16_any *at = tracks.at + c;
    u8 *counter = &tracks.loop[c].counter, *repeats = &tracks.repeat[c].count, unused;
    if (op >= 0x90 && op <= 0x9F) { *((u8 *)&tracks.volume[c] + 1) = aram[VOLUME_TABLE + (op & 15)]; return; }
    if (op >= 0xB1 && op <= 0xB7) { voice_write(c, op & 7, next_byte(c)); return; }
    switch (op) {
    /* jumps */
    case 0x50: *at = next_word(c); break;
    case 0x51: { u16 to = next_word(c); if (!*counter) *at = to; break; }
    case 0x52: { u16 to = next_word(c); if (*counter) *at = to; break; }
    case 0x60: *counter = next_byte(c); break;
    case 0x61: ++*counter; break;
    case 0x62: --*counter; break;
    case 0xF0: tracks.loop_start[c] = *at; break;
    case 0xFF:                                /* end: of the phrase, or go to the loop point */
        if (ch->state & CH_PHRASES && ch->state & CH_IN_PHRASE) { *at = tracks.phrase_return[c]; ch->state &= ~CH_IN_PHRASE; }
        else *at = tracks.loop_start[c];
        break;
    case 0xF1: *repeats = 1; tracks.repeat_start[c] = *at; break;           /* played twice, */
    case 0xF2: if (!*repeats) *at = tracks.repeat_end[c]; break;            /* the second time only to here */
    case 0xF3: tracks.repeat_end[c] = *at; --*repeats; *at = tracks.repeat_start[c]; break;
    case 0xF4: { u16 to = next_word(c); tracks.call_return[c] = *at; *at = to; break; }
    case 0xF5: *at = tracks.call_return[c]; break;
    case 0xFE: ch->state |= CH_PHRASES; break;
    case 0xEB: ch->state &= ~CH_PHRASES; break;

    /* sound */
    case 0xE4: use_sample(c, next_byte(c)); break;
    case 0xB0:
        tracks.out_sample[c].adsr1 = next_byte(c) | 0x80;
        tracks.out_envelope[c].adsr2 = next_byte(c);
        ch->changed |= NEW_SAMPLE;
        break;
    case 0xC1: ch->state |= CH_NOISE; break;
    case 0xC2: ch->state &= ~CH_NOISE; break;
    case 0xE5: noise_steps = next_byte(c); noise_target = next_byte(c) & 0x1F; break;   /* from the next noise note */
    case 0xE7: { u8 reg = next_byte(c); spc_dsp_write(reg, next_byte(c)); break; }
    case 0xC4: echo_setup(c); break;
    case 0xC5:
        ch->changed |= NEW_ECHO;
        if (next_echo) { echo_volume_l = next_echo_l; echo_volume_r = next_echo_r; next_echo = 0; }
        break;
    case 0xC6: ch->changed &= ~NEW_ECHO; break;

    /* pitch */
    case 0xE1: tracks.tuning[c].detune = next_byte(c); break;
    case 0xFC: tracks.tuning[c].transpose = next_byte(c); break;
    case 0xC8:
        tracks.glide[c].delay = next_byte(c);
        tracks.glide_to[c].length = next_byte(c);
        tracks.glide_to[c].target = (next_byte(c) + layer->transpose + tracks.tuning[c].transpose) & 0x7F;
        break;
    case 0xCA: tracks.glide_to[c].length = tracks.glide[c].steps = 0; break;
    case 0xE8:
        tracks.vibrato_start[c].delay = next_byte(c);
        tracks.vibrato_wave[c].rate = next_byte(c);
        vibrato_depth(c, next_byte(c));
        break;
    case 0xE9: vibrato_depth(c, 0); break;
    case 0xEA:
        tracks.vibrato_fade[c].length = next_byte(c);
        tracks.vibrato_rise[c].step = divide(tracks.vibrato_wave[c].depth, tracks.vibrato_fade[c].length, &unused);
        break;

    /* volume and pan */
    case 0xE6: tracks.volume[c] = next_byte(c) << 8; break;
    case 0xE3:
        tracks.level[c].volume_steps = next_byte(c);
        tracks.mix[c].volume_target = next_byte(c);
        tracks.volume_step[c] = slide_step(tracks.volume[c] >> 8, tracks.mix[c].volume_target, tracks.level[c].volume_steps);
        break;
    case 0xE0: set_pan(c, next_byte(c)); break;
    case 0xE2:
        tracks.pan_slide[c].steps = next_byte(c);
        tracks.pan_byte[c].target = next_byte(c);
        tracks.pan_step[c] = slide_step(tracks.pan[c] >> 8, tracks.pan_byte[c].target, tracks.pan_slide[c].steps);
        break;
    case 0xEC:
        tracks.tremolo_start[c].delay = next_byte(c);
        tracks.tremolo_wave[c].rate = next_byte(c);
        tracks.tremolo_wave[c].depth = next_byte(c);
        break;
    case 0xED: tracks.tremolo_wave[c].depth = 0; break;

    /* the whole layer */
    case 0xF6: layer->volume = next_byte(c) << 8; break;
    case 0xF7:
        layer->volume_steps = next_byte(c);
        layer->volume_target = next_byte(c);
        layer->volume_step = slide_step(layer->volume >> 8, layer->volume_target, layer->volume_steps);
        break;
    case 0xFA: layer->tempo = next_byte(c); layer->tempo_low = 0; break;
    case 0xF9:
        layer->tempo_steps = next_byte(c);
        layer->tempo_target = next_byte(c);
        layer->tempo_step = slide_step(layer->tempo, layer->tempo_target, layer->tempo_steps);
        break;
    }
}

/* func_084C: up to and including the next thing that takes time. In the original three tables of handlers, for
 * outside phrases, between and inside them. */
static void track_read(int c) {
    enum { ENDLESS = 5000 };                  /* a loop without a note in it: hangs the original, no song of the game has one */
    for (int n = 0; n < ENDLESS; n++) {
        u8 op = next_byte(c), state = channels[c].state;
        took(COMMAND, 1);
        if (op < 0x50) {
            if (!(state & CH_PHRASES)) { note(c, op); return; }
            if (state & CH_IN_PHRASE) { drum(c, op); return; }
            tracks.phrase_return[c] = tracks.at[c];
            tracks.at[c] = AT16(layer_data[LAYER_OF(c)].phrases + op * 2);
            channels[c].state |= CH_IN_PHRASE;
        }
        else if (op >= 0x70 && op <= 0x8F) { noise_note(c, op & 0x1F); return; }
        else if (op == 0xFB) { note_length(c); return; }
        else if (op == 0xFD) { rest(c); return; }
        else if (op == 0xF8) { channel_stop(c, c ^ 8, VOICE_BIT(c)); return; }
        else command(c, op);
    }
    channel_stop(c, c ^ 8, VOICE_BIT(c));
}

/* ---- Ticks -------------------------------------------------------------------------------------------- */

/* func_0801 */
static void tracks_tick(int l) {
    took(LAYER_TICK, 1);
    int playing = 0;
    for (int c = l * 8; c < l * 8 + 8; c++) {
        if (!(channels[c].state & CH_ON)) continue;
        playing++;
        took(CHANNEL_TICK, 1);
        if (--tracks.note[c].wait == 0) { track_read(c); catch_up(c); }
        else if (tracks.note[c].gate) {
            if (--tracks.note[c].gate) note_tick(c);
            else { tracks.glide_to[c].length = 0; channels[c].changed |= NOTE_OFF; }
        }
    }
    if (!playing) {                           /* one tick after the last channel's end */
        layer_on(l) = 0;
        if (l == SONG && !spc_exact) status &= ~STATUS_FADING;
    }
}

/* func_1611: a channel's slides, tremolo and volume */
static void channel_volume_tick(int c) {
    Layer *layer = &layers[LAYER_OF(c)];
    u8 bit = VOICE_BIT(c);
    if (layer->volume >> 8 == 0) { channels[c].state = channels[c].changed = 0; return; }

    took(VOLUME_TICK, 1);
    if (tracks.level[c].volume_steps) {
        took(VOLUME_SLIDE, 1);
        layer->moving |= bit;
        if (--tracks.level[c].volume_steps == 0) tracks.volume[c] = tracks.mix[c].volume_target << 8;
        else {                                /* the fraction's carry is lost, so it lags a little, then jumps */
            u8 low = tracks.volume[c] + tracks.volume_step[c];
            tracks.volume[c] = (tracks.volume[c] & 0xFF00) + (tracks.volume_step[c] & 0xFF00) + low;
        }
    }

    u8 depth = tracks.tremolo_wave[c].depth, *phase = &tracks.tremolo[c].phase;
    if (depth && tracks.tremolo_start[c].delay == tracks.tremolo[c].waited) {
        layer->moving |= bit;
        if (*phase & 0x80 && ++depth == 0) *phase = 0x80;                   /* depth 255: stays down */
        else *phase += tracks.tremolo_wave[c].rate;
        set_output_tremolo(c, tracks.tremolo_wave[c].depth, *phase);
    } else {
        if (depth) tracks.tremolo[c].waited++;
        set_output(c, 0xFF);
    }

    if (tracks.pan_slide[c].steps) {
        took(PAN_SLIDE, 1);
        layer->moving |= bit;
        if (--tracks.pan_slide[c].steps == 0) tracks.pan[c] = tracks.pan_byte[c].target << 8;
        else tracks.pan[c] += tracks.pan_step[c];
    }
    if (layer->moving & bit) set_pan_volumes(c, mono ? 0x0A00 : tracks.pan[c]);
}

/* func_1585: the layer's own slides, then all its channels' */
static void volumes_tick(int l) {
    Layer *layer = &layers[l];
    if (layer->tempo_steps) {
        u16 tempo = (layer->tempo << 8 | layer->tempo_low) + layer->tempo_step;
        if (--layer->tempo_steps == 0) tempo = layer->tempo_target << 8;
        layer->tempo_low = tempo;
        layer->tempo = tempo >> 8;
    }
    if (layer->volume_steps) {
        Layer *to = layer;
        u16 volume = layer->volume + layer->volume_step;
        if (--layer->volume_steps == 0) {
            status = 0;                       /* not just the fade: also "song playing", even after a mere pause */
            volume = layer->volume_target << 8;
            if (!layer->volume_target) {
                /* Bug: meant to end the layer, but all indexes are past the last channel by now. It stops only the
                 * first channel, and the volume 0 goes 16 bytes too far: the song's to where nothing is, an effect's
                 * onto the song. So a faded song plays on at its last step's volume, 1/16 to 1/127 of full. */
                channel_stop(l * 8, 16, 0);
                to = layer + 1;
            }
        }
        to->volume = volume;
        to->moving = 0xFF;
    }
    for (int c = l * 8; c < l * 8 + 8; c++) channel_volume_tick(c);
}

/* func_1555 */
static void noise_slide(void) {
    if (!noise_steps) return;
    noise_frequency = (noise_frequency + noise_step) & 0x1FFF;
    if (--noise_steps == 0) noise_frequency = noise_target << 8;
}

/* $07AD, the main loop after the ports */
void spc_tick(u8 elapsed, bool echo_step) {
    if (spc_busy() || !elapsed) return;
    took(PASS, 1);
    if (echo_step && echo_wait != echo_delay) echo_wait++;
    for (int l = EFFECTS; l <= SONG; l++) {
        if (!layer_on(l)) continue;
        u8 step = layers[l].tempo * elapsed;
        layers[l].clock += step;
        if (layers[l].clock < step) { tracks_tick(l); volumes_tick(l); }    /* one, however late we are */
    }
    noise_slide();
    dsp_update();
}

/* ---- Commands from the main CPU ------------------------------------------------------------------------ */

/* func_12BF, func_1281 (effects), func_12A0 (song) */
static void layer_reset(int l) {
    took(LAYER_RESET, 1);
    for (int c = l * 8; c < l * 8 + 8; c++) {
        *((u8 *)&tracks.volume[c] + 1) = 0xFF;
        *((u8 *)&tracks.out_pitch[c] + 1) = 0x10;
        set_pan(c, 10);
        tracks.voice[c].sample = 0;
        tracks.tuning[c].detune = tracks.tuning[c].transpose = 0;
        tracks.glide[c].steps = tracks.glide_to[c].length = 0;
        tracks.vibrato_wave[c].depth = tracks.tremolo_wave[c].depth = 0;
        tracks.level[c].volume_steps = 0;
        channels[c].state = channels[c].changed = 0;
    }
    layers[l].volume_steps = layers[l].tempo_steps = layers[l].transpose = 0;
    *((u8 *)&layers[l].volume + 1) = 0xFF;
    layers[l].tempo = 0x20;
    noise_steps = 0;
    layer_data[l].directory = l == SONG ? SONG_SAMPLES : EFFECT_SAMPLES;
    layer_data[l].instruments = l == SONG ? SONG_INSTRUMENTS : EFFECT_INSTRUMENTS;
}

/* $0E6A: { u8 tempo, on[8]; u16 track[8]; } */
static void tracks_start(int l, u16 header) {
    took(TRACKS_START, 1);
    layers[l].tempo = aram[header++];
    layers[l].tempo_low = 0;
    for (int c = l * 8; c < l * 8 + 8; c++) {
        if (aram[header++]) { channels[c].state |= CH_ON; key_off_extra |= VOICE_BIT(c); }
        else channels[c].state &= ~CH_ON;
    }
    for (int c = l * 8; c < l * 8 + 8; c++, header += 2) {
        tracks.at[c] = AT16(header);
        tracks.note[c].wait = 1;
    }
}

/* func_0E3D */
static void effect_start(u8 number) {
    for (int c = 0; c < 8; c++) if (channels[c].state & CH_ON) channel_stop(c, c ^ 8, VOICE_BIT(c));
    layer_on(EFFECTS) = 1;
    status |= STATUS_EFFECT;
    layer_reset(EFFECTS);
    tracks_start(EFFECTS, AT16(EFFECT_DATA + (u8)((number - 1) * 2)));
}

/* func_0F74: silence before an upload */
static void all_stop(void) {
    memset(channels, 0, 16 * sizeof(Channel));
    status = 0;
    pitchmod_voices = noise_voices = echo_voices = 0;
    spc_dsp_write(KEY_OFF, 0xFF);
    spc_dsp_write(PITCHMOD, 0);
    spc_dsp_write(NOISE, 0);
    echo_set_delay(1);
    echo_mute();
    key_off_extra = 0;
    spc_dsp_write(KEY_OFF, 0);
    spc_timers_start(TICK_PERIOD, ECHO_PERIOD);
}

/* The song's volume and tempo from outside, while its tracks go on */
static void song_fade(u8 to, u8 steps) {
    Layer *song = &layers[SONG];
    if (!spc_exact && (!layer_on(SONG) || !song->tempo)) return;      /* nothing would count the steps */
    song->volume_steps = steps;
    song->volume_target = to;
    song->volume_step = slide_step(song->volume >> 8, to, steps);
    status |= STATUS_FADING;
}
static void song_tempo(u8 to) {
    Layer *song = &layers[SONG];
    song->tempo_steps = 16;
    song->tempo_target = to;
    song->tempo_step = slide_step(song->tempo, to, 16);
}

/* func_0EDC: parameters as in MusicControl, c/sound.h. Others jump to a random address in the original. */
static void control(u8 what) {
    switch (what) {
    case 1: song_fade(0, 16); break;
    case 2: song_fade(0, 64); break;
    case 3: song_fade(0, 127); break;
    case 4: unducked_volume = layers[SONG].volume >> 8; song_fade(unducked_volume / 2, 5); break;
    case 5: song_fade(unducked_volume, 5); break;
    case 6: normal_tempo = layers[SONG].tempo; song_tempo(normal_tempo * 2); break;
    case 7: normal_tempo = layers[SONG].tempo; song_tempo(normal_tempo / 2); break;
    case 8: song_tempo(normal_tempo); break;
    case 9: mono = false; break;
    case 10: mono = true; break;
    }
}

/* ---- Uploads ------------------------------------------------------------------------------------------
 * A packet is a new value ("token") on port 0 with data on ports 1-3; the answer is the same value back. Token 0 ends
 * a block, and is at once the first packet of the next. The original waits for each packet in place, with the music
 * stopped; here each stage takes one packet and returns. */

static void upload_stage(UploadStage stage) { spc_upload.stage = stage; spc_upload.first = true; }
static void upload_byte(u8 v) { aram[spc_upload.to++] = v; }
static u16 port_word(void) { u8 low = spc_port_in(2); return low | spc_port_in(3) << 8; }

/* func_0FD3: one packet. Returns true after the last. */
static bool upload_packet(void) {
    SpcUpload *up = &spc_upload;
    int l = command_token == 2 ? SONG : EFFECTS;
    for (;;) {
        bool block_ends = up->token == 0 && !up->first;
        bool first = up->first;
        up->first = false;
        switch (up->stage) {
        case UPLOAD_PHRASES_LOW:              /* the sequence, after the address of its phrase table */
            layer_data[l].phrases = (layer_data[l].phrases & 0xFF00) | spc_port_in(2);
            upload_stage(UPLOAD_PHRASES_HIGH);
            return false;
        case UPLOAD_PHRASES_HIGH:
            layer_data[l].phrases = (layer_data[l].phrases & 0x00FF) | spc_port_in(2) << 8;
            upload_stage(UPLOAD_SEQUENCE);
            up->to = l == SONG ? SONG_DATA : EFFECT_DATA;
            return false;
        case UPLOAD_SEQUENCE:
            if (block_ends) { upload_stage(UPLOAD_PLAN); continue; }
            upload_byte(spc_port_in(2));
            return false;

        case UPLOAD_PLAN: {                   /* samples: all there, move one, or here come new ones */
            u8 plan = spc_port_in(1);
            if (plan & 0x80) { upload_stage(UPLOAD_DIRECTORY); return false; }
            if (plan) { up->to = port_word(); upload_stage(UPLOAD_SAMPLES); return false; }
            up->from = port_word();
            upload_stage(UPLOAD_MOVE_TO);
            return false;
        }
        case UPLOAD_MOVE_TO:
            up->to = port_word();
            upload_stage(UPLOAD_MOVE_SIZE);
            return false;
        case UPLOAD_MOVE_SIZE: {              /* always down, to close a gap, so front to back */
            u16 size = port_word();
            do upload_byte(aram[up->from++]); while (--size);
            upload_stage(UPLOAD_PLAN);
            return false;
        }
        case UPLOAD_SAMPLES:
            if (block_ends) { upload_stage(UPLOAD_DIRECTORY); continue; }
            for (int i = 1; i <= 3; i++) upload_byte(spc_port_in(i));
            return false;

        case UPLOAD_DIRECTORY:                /* start and loop addresses */
            if (block_ends) { upload_stage(UPLOAD_INSTRUMENTS); continue; }
            if (first) { up->to = layer_data[l].directory; spc_port_out(1, 0); }
            upload_byte(spc_port_in(2));
            upload_byte(spc_port_in(3));
            return false;

        case UPLOAD_INSTRUMENTS:              /* 6 bytes each */
            if (block_ends) {                 /* the packet before this one held nothing: take it back */
                for (int i = 0; i < 3; i++) aram[--up->to] = 0;
                return true;
            }
            if (first) { up->to = layer_data[l].instruments; memset(&aram[up->to], 0, INSTRUMENTS_SIZE); }
            for (int i = 1; i <= 3; i++) upload_byte(spc_port_in(i));
            return false;

        default: return false;
        }
    }
}

/* The console's boot ROM, which takes the program: blocks of bytes on port 1, with the byte's number as token. A block
 * starts with port 1 nonzero and the address on ports 2-3; with port 1 zero that is where to start. */
static void boot_poll(void) {
    SpcUpload *up = &spc_upload;
    u8 token = spc_port_in(0);
    if (up->stage == BOOT_WAIT && token == 0xCC) up->stage = BOOT_HEADER;
    if (up->stage == BOOT_DATA && (s8)(up->token - token) < 0) up->stage = BOOT_HEADER;     /* number skipped */
    if (up->stage == BOOT_HEADER) {
        bool more = spc_port_in(1);
        up->to = port_word();
        up->token = 0;
        up->stage = BOOT_FIRST_BYTE;
        spc_port_out(0, token);
        if (!more) spc_start();
    } else if (up->stage == BOOT_FIRST_BYTE ? token == 0 : up->stage == BOOT_DATA && token == up->token) {
        up->stage = BOOT_DATA;
        upload_byte(spc_port_in(1));
        spc_port_out(0, up->token++);
    }
}

bool spc_voice_is_effect(int voice) { return channels[voice & 7].state & CH_ON; }
bool spc_busy(void) { return spc_upload.stage != SPC_READY; }

/* func_0DFD. The main CPU takes a command back as soon as it sees the answer; until then it would be carried out again. */
void spc_poll_ports(void) {
    SpcUpload *up = &spc_upload;
    if (up->stage >= BOOT_WAIT && up->stage <= BOOT_DATA) { boot_poll(); return; }
    u8 token = spc_port_in(0);
    if (!spc_busy()) {
        command_token = token;
        if (token) command_param = spc_port_in(1);
        switch (token) {
        case 1: effect_start(command_param); break;
        case 2:
            all_stop();
            layer_on(SONG) = 1;
            status = (status & ~STATUS_FADING) | STATUS_SONG;
            layer_reset(SONG);
            upload_stage(UPLOAD_PHRASES_LOW);
            break;
        case 3:
            all_stop();
            layer_reset(EFFECTS);
            upload_stage(UPLOAD_PHRASES_LOW);
            break;
        case 4: control(command_param); break;
        }
    } else if (token == up->token) return;    /* nothing new */

    if (spc_busy()) {
        up->token = token;
        bool done = upload_packet();
        spc_port_out(0, token);
        if (!done) return;
        up->stage = SPC_READY;
        if (command_token == 2) tracks_start(SONG, SONG_DATA);
        command_token = 0;                    /* the last token is always 0. The original shows the command once more, for an instant */
    }
    spc_port_out(3, status);
    spc_port_out(0, command_token);
}

/* ---- Start and main loop ------------------------------------------------------------------------------ */

void spc_power_on(u8 *sound_ram) {
    aram = sound_ram;
    upload_stage(BOOT_WAIT);
    spc_port_out(0, 0xAA);
    spc_port_out(1, 0xBB);
}

/* $0700. Clearing the variables goes on past them, into the program: the loop at $0712 overwrites its own first
 * instruction, and what is left of it happens to end it. */
void spc_start(void) {
    memset(aram, 0, 0xDF);
    memset(&aram[0x0100], 0, 0x0613);
    memset(&aram[0x8000], 0, 0x7F00);
    for (int i = 1; i < 4; i++) spc_port_out(i, 0);
    spc_dsp_write(ECHO_START, 0xF7);
    spc_dsp_write(ECHO_DELAY, 1);
    echo_set_delay(1);
    echo_mute();
    spc_dsp_write(MAIN_L, 0x50);
    spc_dsp_write(MAIN_R, 0x50);
    spc_dsp_write(DIRECTORY, EFFECT_SAMPLES >> 8);
    spc_dsp_write(PITCHMOD, 0);
    spc_dsp_write(NOISE, 0);
    for (int voice = 0; voice < 8; voice++)
        for (int reg = VOLUME_L; reg <= GAIN; reg++) voice_write(voice, reg, 0);
    spc_timers_start(IDLE_PERIOD, ECHO_PERIOD);
    spc_upload.stage = SPC_READY;
}

/* $07AA */
void spc_run(void) {
    spc_poll_ports();
    if (spc_busy()) return;
    u8 elapsed = spc_timer_read(0);
    if (elapsed) spc_tick(elapsed, spc_timer_read(1) != 0);
}
