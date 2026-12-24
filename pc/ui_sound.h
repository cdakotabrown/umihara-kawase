/* The sound settings and the sound test. The reference build with the emulated sound CPU (make SPC700=1) has neither. */
#ifndef UI_SOUND_H
#define UI_SOUND_H
#ifndef SPC700_SOUND
#include "native_sound.h"
#else
#include <string.h>
#include "../c/game.h"
#include "snes/snes.h"
static double stub_rate = 32040;
static void sound_set_volume(int m, int e) { (void)m; (void)e; }
static void sound_set_interpolation(int k) { (void)k; }
static void sound_set_rate(double r) { stub_rate = r; }
static void sound_test_begin(void) {} static void sound_test_song(int n) { (void)n; } static void sound_test_effect(int n) { (void)n; }
static void sound_test_stop(void) {} static void sound_test_end(void) {}
static void sound_test_samples(int16_t *s, int n) { memset(s, 0, n * 4); }
typedef struct { u8 number; const char *name; } SoundName;
static const SoundName sound_songs[] = { { 1, "Field A" }, { 3, "Game over" }, { 5, "Title" } }, sound_effects[] = { { 1, "Hook sticks" }, { 4, "Cast" }, { 7, "Catch" } };
static const int sound_song_count = 3, sound_effect_count = 3;
#endif
#endif
