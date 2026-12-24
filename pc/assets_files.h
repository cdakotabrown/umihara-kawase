/* The ordinary file formats that assets are exported to and read back from: PNG, WAV, JSON. Everything read here may come
 * from anywhere, so every length is checked; a failed read says why in a sentence for the player. */
#ifndef ASSETS_FILES_H
#define ASSETS_FILES_H
#include <stdarg.h>
#include "assets.h"
#ifdef __MINGW32__                                    /* there "printf" is msvcrt.dll's, without %zu; the builds ask for the other */
#define PRINTF_LIKE(format_at, first) __attribute__((format(gnu_printf, format_at, first)))
#else
#define PRINTF_LIKE(format_at, first) __attribute__((format(printf, format_at, first)))
#endif

/* a growing block of memory; free with bytes_free */
typedef struct { u8 *data; size_t size, room; } Bytes;
void bytes_add(Bytes *b, const void *data, size_t size);
void bytes_u8(Bytes *b, u8 v);
void bytes_u16(Bytes *b, u16 v);                         /* little-endian */
void bytes_u32(Bytes *b, u32 v);
void bytes_text(Bytes *b, const char *format, ...) PRINTF_LIKE(2, 3);
void bytes_free(Bytes *b);

bool fail(char *err, size_t n, const char *format, ...) PRINTF_LIKE(3, 4);   /* always false */
#define TRY(x) do { if (!(x)) return false; } while (0)

bool file_exists(const char *path);
extern void (*bulk_file_hook)(void);                   /* after each of these, to show that it goes on */
extern bool files_in_bulk;                              /* many files that can be made again: do not wait for the disk after each */
bool file_read(const char *path, size_t limit, Bytes *out, char *err, size_t n);
bool file_write(const char *path, const Bytes *b, char *err, size_t n);          /* to a temporary name, then renamed */
bool folder_create(const char *path);                    /* true if it exists afterwards */

/* Mods: folders that hold some of the files of an assets folder. layered_path gives `folder`/name, or the same name in the last of them
 * that has it. */
enum { LAYERS = 32, LAYER_NAME = 1100 };
void file_layers(const char *const *folder, int count);
void layered_path(char path[LAYER_NAME], const char *folder, const char *format, ...) PRINTF_LIKE(3, 4);

u32 crc32_of(u32 crc, const u8 *p, size_t n);            /* start with 0 */
void sha1_of(const u8 *p, size_t n, u8 digest[20]);

/* A picture with up to 256 colours. Files with real colours have colours = 0 and rgb instead of index. */
typedef struct { int width, height, colours; u8 *index; u32 *rgb; u32 palette[256]; } Picture;   /* 0xRRGGBB, bit 24 = transparent */
Picture picture_new(int width, int height);              /* index = 0 */
void picture_free(Picture *p);
bool png_write(const char *path, const Picture *p, char *err, size_t n);          /* index NULL: rgb in 24 bits, nothing transparent */
bool png_read(const char *path, Picture *p, char *err, size_t n);
/* 8x8 tile of 2 or 4 bits per pixel, at (x, y); `base` is added to each pixel */
void tile_draw(Picture *p, int x, int y, const u8 *tile, int bpp, int base, bool flip_x, bool flip_y, bool see_through);

typedef struct { int rate, count, loop; s16 *sample; Bytes original; } Wave;     /* loop: first sample of it, -1 = none */
void wave_free(Wave *w);
bool wav_write(const char *path, const Wave *w, char *err, size_t n);
bool wav_read(const char *path, Wave *w, char *err, size_t n);

typedef struct Json {
    enum { J_NULL, J_BOOL, J_NUMBER, J_TEXT, J_LIST, J_OBJECT } type;
    double number;
    const char *text, *key;
    struct Json *first, *next;                           /* members */
    int count;
} Json;
typedef struct { Bytes text; Json *pool; size_t used, room; Json *root; const char *path; } JsonFile;
bool json_read(const char *path, JsonFile *f, char *err, size_t n);
void json_free(JsonFile *f);
const Json *json_get(const Json *object, const char *key);         /* NULL if it is not there */
bool json_int(const Json *j, long low, long high, long *out);      /* a whole number, or text in hexadecimal: "$1F" */
void json_quote(Bytes *b, const char *text);
#endif
