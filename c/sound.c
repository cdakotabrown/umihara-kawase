/* Main-CPU side of the sound driver. Everything is pushed through the four ports to the sound CPU, byte by byte,
 * while the game stands still. Formats and the sound CPU's own program: docs/sound.md. */
#include "sound.h"

enum { APUIO0 = 0x2140, APUIO1, APUIO2, APUIO3 };

/* The driver's variables, $1900. The two sample lists (effects, song) have separate bookkeeping: the one in use
 * sits at $1940, the other at $1840. */
typedef struct {
    u16 id[16];                               /* samples in sound RAM, 0 = end */
    u16 address[16];                          /* where; address[n] of the first free entry is where the next goes */
    u16 size[16];
    u16 keep[16];                             /* id where a loaded sample is wanted again */
    u16 wanted[16];
    u16 missing[16];                          /* wanted and not loaded */
} SampleSet;
_Static_assert(sizeof(SampleSet) == 0xC0, "sample set");

#define snd_command     RAM8(0x1900)
#define snd_param       RAM8(0x1902)
#define snd_song        RAM8(0x1906)
#define snd_mono        RAM8(0x1908)
#define snd_token       RAM8(0x190A)          /* handshake: counts up with each packet */
#define snd_song_set    RAM16(0x1921)         /* 1 = `used` is the song's list */
#define snd_full        RAM16(0x1923)         /* end address if all 16 entries are taken; follows the set in use */
#define snd_full_other  RAM16(0x1925)
#define used            RAM_AT(SampleSet, 0x1940)
#define other           RAM_AT(SampleSet, 0x1840)

/* ROM data: a table of offsets, all counted from $1DA000 as if the 32 KiB banks were joined */
enum { DATA = 0x1DA000, D_EFFECTS = 0, D_SONGS = 3, D_EFFECT_SAMPLES = 6, D_SONG_SAMPLES = 9,
       D_SAMPLES = 12, D_SAMPLE_POINTS = 15, D_SAMPLE_VOICES = 18 };
enum { SAMPLE_RAM = 0x4800 };

/* func_9D87C9 (the original converts just the bank and page) */
u32 sound_rom_addr(u32 offset) {
    u32 linear = (DATA & 0x7FFF) + offset;
    return (DATA & 0xFF0000) + (linear >> 15 << 16) + (0x8000 | (linear & 0x7FFF));
}
static u8 data8(u32 offset) { return rom8(sound_rom_addr(offset)); }
static u16 data16(u32 offset) { return data8(offset) | data8(offset + 1) << 8; }
static u32 data24(u32 offset) { return data16(offset) | data8(offset + 2) << 16; }

#ifndef UMIHARA_PROGRAM                       /* pc/host.c has its own; the tests replace this one, having no sound CPU */
WEAK void apu_wait(u8 port, u8 value) { while (hw_read8(APUIO0 + port) != value) {} }
#endif

static void send(void) {                      /* the other ports are set: hand them over */
    hw_write8(APUIO0, snd_token);
    apu_wait(0, snd_token);
}
static void send_next(void) { send(); snd_token++; }
static void send_next_nonzero(void) { send(); if (++snd_token == 0) snd_token = 1; }  /* 0 would end the block */
static void send_word(u16 w) {                /* a packet on ports 2-3, with port 1 = 0 */
    hw_write16(APUIO2, w);
    hw_write16(APUIO0, snd_token);
    apu_wait(0, snd_token);
    snd_token++;
}
static void ports_clear(void) { for (int i = 0; i < 4; i++) hw_write8(APUIO0 + i, 0); }

static void use_set(bool songs) {
    if (snd_song_set == songs) return;
    snd_song_set = songs;
    SampleSet t = *used;  *used = *other;  *other = t;
    u16 full = snd_full;  snd_full = snd_full_other;  snd_full_other = full;
}

/* Loaded samples that are wanted again stay; the rest are dropped, closing the gaps. Returns the number kept.
 * The sound CPU is told how to move them, then where new ones will go. */
static int keep_samples(void) {
    int n = 0;
    snd_token = 0;
    while (n < 16 && used->keep[n]) n++;
    if (n == 16) return n;
    for (int i = n + 1; i < 16; i++) {
        if (!used->keep[i]) continue;
        used->id[n] = used->keep[i];
        send_word(used->address[i]);
        used->size[n] = used->size[i];
        used->address[n + 1] = used->address[n] + used->size[n];
        send_word(used->address[n]);
        send_word(used->size[i]);
        used->keep[i] = 0;
        n++;
    }
    hw_write16(APUIO2, used->address[n]);
    hw_write8(APUIO1, 0x22);
    send_next();
    return n;
}

static void send_missing_samples(int n) {
    for (int i = 0; i < 16; i++) {
        u8 id = used->missing[i];
        if (!used->missing[i]) continue;
        u32 at = data24(data24(D_SAMPLES) + id * 3);
        u16 size = data16(at);
        used->size[n] = size;
        *(n == 15 ? &snd_full : &used->address[n + 1]) = used->address[n] + size;
        used->id[n++] = id;
        for (at += 4; size; size -= 3) {      /* whole 9-byte sample blocks, so this comes out even */
            for (int b = 0; b < 3; b++) hw_write8(APUIO1 + b, data8(at++));
            send_next_nonzero();
        }
    }
    for (; n < 16; n++) used->id[n] = 0;
    snd_token = 0;
}

/* func_9D8236: send a song's (or the effects') sequence, then bring the samples up to date */
static void load(u8 number, bool effects) {
    int row = (u8)(number - 1);
    u32 at = data24(data24(effects ? D_EFFECTS : D_SONGS) + row * 3);
    u16 n = data16(at);
    for (at += 4; n; n--) {
        hw_write8(APUIO2, data8(at++));
        send_next_nonzero();
    }

    u32 list = data24(effects ? D_EFFECT_SAMPLES : D_SONG_SAMPLES) + row * 16;
    for (int i = 0; i < 16; i++) {
        RAM8(0x19C0 + 2 * i) = RAM8(0x19E0 + 2 * i) = data8(list + i);
        used->keep[i] = 0;
    }
    int loaded = 0;
    for (; loaded < 16 && used->id[loaded]; loaded++)
        for (int i = 0; i < 16; i++)
            if (used->missing[i] == used->id[loaded]) { used->keep[loaded] = used->id[loaded]; used->missing[i] = 0; break; }
    u16 missing = 0;
    for (int i = 0; i < 16; i++) missing += used->missing[i];

    hw_write16(APUIO1, 0);
    if (loaded && !missing) {                 /* nothing to send (dropped samples just stay) */
        hw_write8(APUIO1, 0xFF);
        snd_token = 0;
        send_next();
    } else {
        int kept = 0;
        if (loaded) kept = keep_samples();
        else {
            hw_write8(APUIO2, used->address[0]);
            hw_write8(APUIO3, used->address[0] >> 8);
            hw_write8(APUIO1, 0x11);
            snd_token = 0;
            send_next();
        }
        send_missing_samples(kept);
    }

    /* the DSP's directory: start and loop address of each. In ROM they are relative to a base of $0010, which the
     * original picks up from the last sample it sent */
    enum { LINK_BASE = 0x0010 };
    for (int i = 0; i < 16 && used->id[i]; i++) {
        int first = 0;
        while (used->id[first] != used->id[i]) first++;
        u32 points = data24(data24(D_SAMPLE_POINTS) + (u8)used->id[i] * 3);
        send_word(data16(points) - LINK_BASE + used->address[first]);
        send_word(data16(points + 2) - LINK_BASE + used->address[first]);
    }

    snd_token = 0;
    for (int i = 0; i < 16 && (u8)used->id[i]; i++) {   /* envelope and tuning */
        u32 voice = data24(D_SAMPLE_VOICES) + (u8)used->id[i] * 6 + 1;
        hw_write8(APUIO1, used->id[i]);
        hw_write8(APUIO2, data8(voice));
        hw_write8(APUIO3, data8(voice + 1));
        send_next();
        for (int b = 0; b < 3; b++) hw_write8(APUIO1 + b, data8(voice + 2 + b));
        send_next();
    }
    send();
    ports_clear();
}

/* func_9D80DA (far entry $9D8004): carry out the command at $1900, with its parameter at $1902 */
void sound_command(void) {
    u8 command = snd_command, param = snd_param;
    if (command) snd_token = command;
    switch (command) {
    case SOUND_NOTHING: break;
    case SOUND_LOAD_SONG:                     /* and start it; the one already playing just goes on */
        if (param != snd_song) { snd_song = param; use_set(true); load(param, false); }
        ports_clear();
        break;
    case SOUND_LOAD_EFFECTS:                  /* forgets the song's samples, which go after the effects' */
        use_set(false);
        load(param, true);
        memset(other, 0, sizeof *other);
        int n = 0;
        while (n < 16 && used->id[n]) n++;
        other->address[0] = n < 16 ? used->address[n] : used->address[15] + used->size[15];
        break;
    default:
        hw_write8(APUIO1, param);
        send();
        if (command >= SOUND_CONTROL) {       /* the original jumps through a table of 10 without checking */
            if (param <= MUSIC_FADE_SLOW) snd_song = 0;
            if (param == SOUND_STEREO) snd_mono = 0;
            if (param == SOUND_MONO) snd_mono = 1;
        }
        ports_clear();
    }
    snd_command = snd_param = 0;
}

/* func_9D8008 (far entry $9D8000): start the sound CPU's program through its boot ROM's transfer protocol.
 * Blocks: { u16 length, address; u8 bytes[]; } ... and a last one with length 0 and the start address. */
void sound_init(void) {
    enum { PROGRAM = 0x1D8808 };
    memset(&wram[0x1840], 0, 0x1C0);
    apu_wait(0, 0xAA);
    apu_wait(1, 0xBB);
    u32 at = PROGRAM;
    snd_token = 0xCC;
    for (;;) {
        u16 length = rom16(at);
        hw_write8(APUIO2, rom8(at + 2));
        hw_write8(APUIO3, rom8(at + 3));
        hw_write8(APUIO1, length != 0);
        send();
        if (!length) break;
        at += 4;
        for (snd_token = 0; length; length--) {
            hw_write8(APUIO1, rom8(at++));
            send_next();
        }
        snd_token += 3;                       /* anything but the next in sequence ends the block */
    }
    hw_write8(APUIO0, 0);
    used->address[0] = other->address[0] = SAMPLE_RAM;
    /* the original then waits about 2 ms for the program to clear its memory */
}

/* Not a routine of its own in the original, where every caller sets the two bytes itself */
void music_control(MusicControl what) {
    snd_command = SOUND_CONTROL;
    snd_param = what;
    sound_command();
}
