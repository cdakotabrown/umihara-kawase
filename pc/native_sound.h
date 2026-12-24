/* The sound side of the program: the game's driver (c/spcdriver.c) and a mixer of our own, no sound CPU. native_sound.c also
 * defines what snes/snes.h declares for the sound CPU: apu_glue_init, apu_port_read, apu_port_write, apu_take_samples.
 * Everything here belongs to the main thread. With the settings untouched the output is the original's. */
#ifndef NATIVE_SOUND_H
#define NATIVE_SOUND_H
#include <stdint.h>
#include "../c/game.h"

enum { SOUND_RATE = 32040 };                  /* the console's own, frames a second (Mesen2's figure; nominal is 32000) */

/* ---- settings; they survive apu_glue_init and are not part of a save state */
void sound_set_volume(int music, int effects);        /* 0-100 each, 100 = original */
enum { SOUND_INTERPOLATIONS = 3 };
void sound_set_interpolation(int kind);               /* 0 = original (Gaussian) */
extern const char *const sound_interpolation_name[SOUND_INTERPOLATIONS];
/* What apu_take_samples and sound_test_samples deliver. SOUND_RATE = the mixer's samples untouched (default); any other
 * rate goes through a windowed-sinc filter. The phase runs on over a change, so small corrections every frame are fine. */
void sound_set_rate(double hz);

/* ---- sound test: plays by itself while the game stands still. Not in parity mode. */
typedef struct { u8 number; const char *name; } SoundName;
extern const SoundName sound_songs[], sound_effects[];
extern const int sound_song_count, sound_effect_count;
void sound_test_begin(void);                          /* puts the game's sound aside; silence */
void sound_test_song(int number);
void sound_test_effect(int number);                   /* over the song */
void sound_test_stop(void);
bool sound_test_playing(void);                        /* a song or an effect is sounding */
void sound_test_samples(int16_t *stereo, int frames); /* fills all frames; time passes only here */
void sound_test_end(void);                            /* back to exactly where begin was */

/* ---- for tests */
extern void (*sound_trace)(uint64_t sample, u8 reg, u8 value);        /* every DSP register write, as it takes effect */
const uint8_t *apu_debug_ram(void);                   /* sound RAM, 64 KiB */
#endif
