/* What the parts of the asset code share: assets.c (pak, checks), assets_folder.c (export, build), assets_sound.c. */
#ifndef ASSETS_INSIDE_H
#define ASSETS_INSIDE_H
#include "assets_files.h"

typedef enum { A_BACKDROPS, A_BLANK, A_CELLS, A_FIELD, A_FIELDLIST, A_GFX, A_MAP, A_MENUTEXT, A_PALETTE, A_RECORD, A_REPLAY, A_REPLAYLIST,
               A_SHEET, A_SOUND, A_STAFFROLL, A_TABLE, A_THEMES, A_TILESET, A_TUTORIAL, A_WAVEINFO } AssetKind;
typedef struct { u32 at, size; AssetKind kind; const char *name, *params; uint64_t check; } Asset;
extern const Asset *const assets;
extern const int asset_count;
const Asset *asset_find(AssetKind kind, const char *name);       /* NULL if there is none */
int  asset_number(const Asset *a, const char *key, int otherwise);
bool asset_text(const Asset *a, const char *key, char out[400]);

enum { ROM_SIZE = 0x100000, MAP_BYTES = 0x3108, THEME_A_BYTES = 480 + 0x8000, THEME_B_BYTES = 0x8000, THEMES = 7, THEME_TILES = 2048 };
enum { THEME_LIST = 0x2E80, OBJECT_LIST = 0xD3E9, MOVER_LIST = 0x1275B, STAGE_LIST = 0xF218, SOUND_AT = 0xEA000, SOUND_ROOM = ROM_SIZE - SOUND_AT };

/* Tables that the game reads past their end, into its program. What can be reached is kept byte by byte (docs/assets.md): the angles of
 * long vectors by index, and these lists of `count` bytes, each `step` after the last. */
enum { LOOSE_MAX = 1024 };
typedef struct { u32 at; int count, step; const char *name; } Loose;
extern const Loose *const loose;
extern const int loose_count;

/* rom[] in the making, and which bytes there are */
typedef struct { u8 rom[ROM_SIZE], have[ROM_SIZE]; u8 angle[65536], angle_known[65536], loose[LOOSE_MAX]; } Image;
void image_put(Image *m, u32 at, const u8 *data, size_t size);
bool image_check(const Image *m, char *err, size_t n);           /* everything the game relies on; the sentence says what is wrong */
bool image_save(const Image *m, const char *pak, char *err, size_t n);
void image_use(const Image *m);                                  /* into rom[]; it has been checked */
bool image_loaded(Image *m);                                     /* what image_use was given last; false: nothing */
void image_keep(const Image *m);                                 /* let image_loaded give this one */
extern unsigned images_used;                                     /* how many so far */
int  far_indices(u16 out[65536]);

static inline u32 rom_offset(u32 address) { return (address >> 16 & 0x1F) << 15 | (address & 0x7FFF); }
static inline u32 rom_address(u32 at) { return (at >> 15 | 0x80) << 16 | 0x8000 | (at & 0x7FFF); }
static inline u16 get16(const u8 *p) { return p[0] | p[1] << 8; }
static inline u32 get24(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16; }
static inline void put16(u8 *p, u16 v) { p[0] = v; p[1] = v >> 8; }
static inline void put24(u8 *p, u32 v) { put16(p, v); p[2] = v >> 16; }

/* a field of a record or an element of a table: next one from "name:type*times,..." */
typedef struct { char name[24]; char type; int bits, times; } Field;     /* type: u, s, h (shown in hexadecimal), x (fixed) */
bool field_next(const char **list, Field *f);

/* the maps' and tile sets' compression */
bool lz_unpack(const u8 *rom_, const u8 *have, u32 at, u8 *out, size_t want, u32 *packed);
void lz_pack(const u8 *data, size_t size, Bytes *out);

typedef struct { u32 at, size, palette, big, small, frames; int frame_count; } Sheet;      /* offsets in rom[] of its parts; big and small are counts, palette in rows */
bool sheet_open(const u8 *rom_, const u8 *have, u32 at, Sheet *s);

/* assets_sound.c */
bool sound_check(const Image *m, char *err, size_t n);
bool sound_export(const char *folder, char *err, size_t n);
bool sound_build(const char *folder, Image *m, char *err, size_t n);     /* writes the block at SOUND_AT */
#endif
