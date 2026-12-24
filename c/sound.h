/* Main-CPU side of the sound driver, bank $9D. See docs/sound.md. What the game itself calls (music_start_song,
 * sound_effect, the effects' names) is in c/kernel.h. */
#ifndef SOUND_H
#define SOUND_H
#include "game.h"

typedef enum {                                /* first port byte; the second is the parameter */
    SOUND_NOTHING, SOUND_EFFECT, SOUND_LOAD_SONG, SOUND_LOAD_EFFECTS, SOUND_CONTROL
} SoundCommand;

typedef enum {
    MUSIC_FADE_FAST = 1, MUSIC_FADE, MUSIC_FADE_SLOW,   /* to silence, then stop: 16, 64, 127 ticks */
    MUSIC_DUCK, MUSIC_UNDUCK,                           /* half volume while paused, and back */
    MUSIC_DOUBLE_TEMPO, MUSIC_HALF_TEMPO, MUSIC_NORMAL_TEMPO,
    SOUND_STEREO, SOUND_MONO
} MusicControl;

typedef enum {
    SONG_FIELD_A = 1, SONG_FIELD_B, SONG_GAME_OVER, SONG_FIELD_C, SONG_TITLE, SONG_FIELD_D, SONG_FIELD_E, SONG_FIELD_F,
    SONG_COUNT = 10                                     /* 9 and 10 have no tracks */
} Song;

u32 sound_rom_addr(u32 offset);
void sound_init(void);
void sound_command(void);
void music_control(MusicControl what);

void apu_wait(u8 port, u8 value);             /* until the sound CPU shows this value on the port */
#endif
