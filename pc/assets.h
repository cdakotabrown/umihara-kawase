/* The game's assets without the game's ROM. The player gives the program their ROM once (assets_import); all it needs is
 * copied to a file of its own, umihara.pak, which fills rom[] from then on (assets_load). Formats: docs/assets.md.
 * err: a sentence for the player. Paths are UTF-8 on every system. */
#ifndef ASSETS_H
#define ASSETS_H
#include <stdio.h>
#include "../c/game.h"

bool assets_import(const u8 *image, size_t size, const char *pak, char *err, size_t n);  /* checks the ROM (also with a 512-byte copier header), writes the pak */
bool assets_load(const char *pak, char *err, size_t n);          /* fills rom[]; on failure rom[] is unchanged */
bool assets_export(const char *folder, char *err, size_t n);     /* PNG, WAV, JSON... from the loaded pak */
bool assets_build(const char *folder, const char *pak, char *err, size_t n);             /* an edited folder -> pak */

bool assets_is_pak(const u8 *head, size_t size);                 /* the first 8 bytes of a file are enough */
void assets_catalogue_map(u8 *map);                              /* 1 for each of the 1 MiB that the C may read (cfg/assets.txt) */
FILE *assets_fopen(const char *path, const char *mode);          /* fopen for UTF-8 paths, also on Windows */
extern void (*assets_outside)(u16 far_index);                    /* for tests: an angle was asked for that the pak does not have */
/* bool far_angle_known(u16 index) is declared where it is used, in c/game.h */
#endif
