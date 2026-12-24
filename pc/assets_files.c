#include "assets_files.h"
#include <stdlib.h>
#include <errno.h>
#include <math.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#include <io.h>
#else
#include <unistd.h>
#endif

/* ================================================ memory ================================================ */

static void *need(void *p) { if (!p) { fprintf(stderr, "out of memory\n"); abort(); } return p; }
void bytes_add(Bytes *b, const void *data, size_t size) {
    if (b->size + size > b->room) {
        b->room = (b->size + size) * 2 + 64;
        b->data = need(realloc(b->data, b->room));
    }
    if (size && data) memcpy(b->data + b->size, data, size);
    else if (size) memset(b->data + b->size, 0, size);
    b->size += size;
}
void bytes_u8(Bytes *b, u8 v) { bytes_add(b, &v, 1); }
void bytes_u16(Bytes *b, u16 v) { bytes_add(b, (u8[]){ v, v >> 8 }, 2); }
void bytes_u32(Bytes *b, u32 v) { bytes_add(b, (u8[]){ v, v >> 8, v >> 16, v >> 24 }, 4); }
void bytes_text(Bytes *b, const char *format, ...) {
    char s[1024];
    va_list a;
    va_start(a, format);
    int n = vsnprintf(s, sizeof s, format, a);
    va_end(a);
    bytes_add(b, s, n < 0 ? 0 : n < (int)sizeof s ? n : (int)sizeof s - 1);
}
void bytes_free(Bytes *b) { free(b->data); *b = (Bytes){ 0 }; }

bool fail(char *err, size_t n, const char *format, ...) {
    va_list a;
    va_start(a, format);
    vsnprintf(err, n, format, a);
    va_end(a);
    return false;
}

/* ================================================ files ================================================ */

#ifdef _WIN32
static bool widen(const char *path, wchar_t out[1024]) { return MultiByteToWideChar(CP_UTF8, 0, path, -1, out, 1024) > 0; }
FILE *assets_fopen(const char *path, const char *mode) {
    wchar_t p[1024], m[1024];
    return widen(path, p) && widen(mode, m) ? _wfopen(p, m) : NULL;
}
bool folder_create(const char *path) {
    wchar_t p[1024];
    return widen(path, p) && (!_wmkdir(p) || errno == EEXIST);
}
static bool replace_file(const char *from, const char *to) {
    wchar_t a[1024], b[1024];
    return widen(from, a) && widen(to, b) && MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}
static void remove_file(const char *path) { wchar_t p[1024]; if (widen(path, p)) _wremove(p); }
static void to_disk(FILE *f) { _commit(_fileno(f)); }
#else
FILE *assets_fopen(const char *path, const char *mode) { return fopen(path, mode); }
bool folder_create(const char *path) { struct stat s; return !mkdir(path, 0777) || (!stat(path, &s) && S_ISDIR(s.st_mode)); }
static bool replace_file(const char *from, const char *to) { return !rename(from, to); }
static void remove_file(const char *path) { remove(path); }
static void to_disk(FILE *f) { fsync(fileno(f)); }
#endif

bool files_in_bulk;
void (*bulk_file_hook)(void);
bool file_exists(const char *path) {
    FILE *f = assets_fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}
bool file_read(const char *path, size_t limit, Bytes *out, char *err, size_t n) {
    *out = (Bytes){ 0 };
    FILE *f = assets_fopen(path, "rb");
    if (!f) return fail(err, n, "The file %s cannot be opened: %s.", path, strerror(errno));
    u8 part[16384];
    size_t got;
    while ((got = fread(part, 1, sizeof part, f)) > 0 && out->size <= limit) bytes_add(out, part, got);
    bool bad = ferror(f);
    fclose(f);
    if (bad || out->size > limit) {
        bytes_free(out);
        return fail(err, n, bad ? "The file %s cannot be read." : "The file %s is too big to be right.", path);
    }
    return true;
}
bool file_write(const char *path, const Bytes *b, char *err, size_t n) {
    char temporary[1100];
    if (snprintf(temporary, sizeof temporary, "%s.new", path) >= (int)sizeof temporary) return fail(err, n, "The name %.60s... is too long.", path);
    FILE *f = assets_fopen(temporary, "wb");
    if (!f) return fail(err, n, "The file %s cannot be written: %s.", path, strerror(errno));
    bool ok = fwrite(b->data, 1, b->size, f) == b->size && !fflush(f);
    if (files_in_bulk && bulk_file_hook) bulk_file_hook();
    if (ok && !files_in_bulk) to_disk(f);
    if (fclose(f)) ok = false;
    if (ok && replace_file(temporary, path)) return true;
    remove_file(temporary);
    return fail(err, n, "The file %s cannot be written. Is the disk full?", path);
}

static char layer[LAYERS][LAYER_NAME];
static int layers;
void file_layers(const char *const *folder, int count) {
    layers = 0;
    for (int i = 0; i < count && i < LAYERS; i++) snprintf(layer[layers++], LAYER_NAME, "%s", folder[i]);
}
void layered_path(char path[LAYER_NAME], const char *folder, const char *format, ...) {
    char name[200], there[LAYER_NAME + 210];
    va_list args;
    va_start(args, format);
    vsnprintf(name, sizeof name, format, args);
    va_end(args);
    for (int i = layers - 1; i >= -1; i--) {
        snprintf(there, sizeof there, "%.1099s/%s", i < 0 ? folder : layer[i], name);
        if (i >= 0 && !file_exists(there)) continue;
        snprintf(path, LAYER_NAME, "%.1099s", there);
        return;
    }
}

/* ================================================ checksums ================================================ */

u32 crc32_of(u32 crc, const u8 *p, size_t n) {
    static u32 table[256];
    if (!table[1])
        for (u32 i = 0; i < 256; i++) {
            u32 c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0xEDB88320 : c >> 1;
            table[i] = c;
        }
    for (crc = ~crc; n--; p++) crc = table[(crc ^ *p) & 0xFF] ^ crc >> 8;
    return ~crc;
}

static u32 rol(u32 v, int n) { return v << n | v >> (32 - n); }
static void sha1_block(u32 h[5], const u8 *p) {
    u32 w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 16; i++) w[i] = (u32)p[4 * i] << 24 | p[4 * i + 1] << 16 | p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (int i = 0; i < 80; i++) {
        u32 f = i < 20 ? (b & c) | (~b & d) : i < 40 ? b ^ c ^ d : i < 60 ? (b & c) | (b & d) | (c & d) : b ^ c ^ d;
        u32 k = i < 20 ? 0x5A827999 : i < 40 ? 0x6ED9EBA1 : i < 60 ? 0x8F1BBCDC : 0xCA62C1D6;
        u32 t = rol(a, 5) + f + e + k + w[i];
        e = d; d = c; c = rol(b, 30); b = a; a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}
void sha1_of(const u8 *p, size_t n, u8 digest[20]) {
    u32 h[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    size_t left = n;
    for (; left >= 64; left -= 64, p += 64) sha1_block(h, p);
    u8 last[128] = { 0 };
    if (left) memcpy(last, p, left);
    last[left] = 0x80;
    size_t end = left < 56 ? 64 : 128;
    for (int i = 0; i < 8; i++) last[end - 1 - i] = (uint64_t)n * 8 >> 8 * i;
    sha1_block(h, last);
    if (end == 128) sha1_block(h, last + 64);
    for (int i = 0; i < 20; i++) digest[i] = h[i / 4] >> (24 - 8 * (i % 4));
}

/* ================================================ deflate ================================================ */

typedef struct { Bytes *out; u32 bits; int count; } BitWriter;
static void put_bits(BitWriter *w, u32 v, int n) {
    w->bits |= v << w->count;
    for (w->count += n; w->count >= 8; w->count -= 8, w->bits >>= 8) bytes_u8(w->out, w->bits);
}
static void put_code(BitWriter *w, u32 v, int n) {       /* Huffman codes go highest bit first */
    u32 r = 0;
    for (int i = 0; i < n; i++) r |= (v >> i & 1) << (n - 1 - i);
    put_bits(w, r, n);
}
static void put_symbol(BitWriter *w, int s) {            /* the fixed code */
    if (s < 144) put_code(w, 0x30 + s, 8);
    else if (s < 256) put_code(w, 0x190 + s - 144, 9);
    else if (s < 280) put_code(w, s - 256, 7);
    else put_code(w, 0xC0 + s - 280, 8);
}
static const u16 length_base[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
static const u8 length_bits[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const u16 distance_base[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const u8 distance_bits[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };

/* a zlib stream: one block with the fixed code, matches found through chains of equal three-byte beginnings */
static void zlib_pack(Bytes *out, const u8 *p, size_t n) {
    enum { WINDOW = 32768, TRIES = 48 };
    s32 *head = need(malloc(65536 * sizeof *head)), *before = need(malloc(WINDOW * sizeof *before));
    memset(head, 0xFF, 65536 * sizeof *head);
    bytes_u8(out, 0x78); bytes_u8(out, 0x9C);
    BitWriter w = { out };
    put_bits(&w, 1, 1); put_bits(&w, 1, 2);
#define HASH(i) ((p[i] | p[(i) + 1] << 8 | p[(i) + 2] << 16) * 2654435761u >> 16)
    for (size_t i = 0; i < n; ) {
        int best = 0, distance = 0;
        if (i + 3 <= n) {
            s32 at = head[HASH(i)];
            for (int t = 0; t < TRIES && at >= 0 && i - at < WINDOW; t++, at = before[at % WINDOW]) {
                int l = 0;
                while (l < 258 && i + l < n && p[at + l] == p[i + l]) l++;
                if (l > best) { best = l; distance = i - at; }
            }
        }
        size_t step = best >= 3 ? best : 1;
        if (best >= 3) {
            int a = 28, b = 29;
            while (length_base[a] > best) a--;
            while (distance_base[b] > distance) b--;
            put_symbol(&w, 257 + a); put_bits(&w, best - length_base[a], length_bits[a]);
            put_code(&w, b, 5); put_bits(&w, distance - distance_base[b], distance_bits[b]);
        } else put_symbol(&w, p[i]);
        for (; step--; i++)
            if (i + 3 <= n) { u32 h = HASH(i); before[i % WINDOW] = head[h]; head[h] = i; }
    }
#undef HASH
    put_symbol(&w, 256);
    if (w.count) put_bits(&w, 0, 8 - w.count);
    free(head); free(before);
    u32 a = 1, b = 0;
    for (size_t i = 0; i < n; i++) { a = (a + p[i]) % 65521; b = (b + a) % 65521; }
    for (int i = 3; i >= 0; i--) bytes_u8(out, (b << 16 | a) >> 8 * i);
}

typedef struct { const u8 *p, *end; u32 bits; int count; bool bad; } BitReader;
static u32 get_bits(BitReader *r, int n) {
    while (r->count < n) {
        if (r->p == r->end) { r->bad = true; return 0; }
        r->bits |= (u32)*r->p++ << r->count; r->count += 8;
    }
    u32 v = r->bits & ((1u << n) - 1);
    r->bits >>= n; r->count -= n;
    return v;
}
typedef struct { u16 count[16], symbol[288]; } Code;
static bool make_code(Code *c, const u8 *length, int n) {
    memset(c->count, 0, sizeof c->count);
    for (int i = 0; i < n; i++) c->count[length[i]]++;
    c->count[0] = 0;
    int left = 1;
    u16 at[16] = { 0 };
    for (int i = 1; i < 16; i++) { left = left * 2 - c->count[i]; if (left < 0) return false; }
    for (int i = 1; i < 15; i++) at[i + 1] = at[i] + c->count[i];
    for (int i = 0; i < n; i++) if (length[i]) c->symbol[at[length[i]]++] = i;
    return true;
}
static int get_symbol(BitReader *r, const Code *c) {
    int code = 0, first = 0, index = 0;
    for (int i = 1; i < 16; i++) {
        code |= get_bits(r, 1);
        int count = c->count[i];
        if (code - count < first) return c->symbol[index + code - first];
        index += count; first = (first + count) << 1; code <<= 1;
    }
    r->bad = true;
    return 0;
}
/* unpacks exactly `want` bytes; anything else is an error */
static bool zlib_unpack(const u8 *p, size_t n, u8 *out, size_t want) {
    if (n < 6 || (p[0] & 15) != 8 || (p[0] << 8 | p[1]) % 31 || p[1] & 0x20) return false;
    BitReader r = { p + 2, p + n };
    size_t at = 0;
    for (bool last = false; !last; ) {
        last = get_bits(&r, 1);
        int kind = get_bits(&r, 2);
        if (r.bad || kind == 3) return false;
        if (kind == 0) {
            r.bits = r.count = 0;
            if (r.end - r.p < 4) return false;
            size_t size = r.p[0] | r.p[1] << 8;
            if ((size ^ 0xFFFF) != (size_t)(r.p[2] | r.p[3] << 8)) return false;
            r.p += 4;
            if (size > (size_t)(r.end - r.p) || size > want - at) return false;
            memcpy(out + at, r.p, size);
            at += size; r.p += size;
            continue;
        }
        u8 length[320] = { 0 };
        Code symbols, distances;
        if (kind == 1) {
            for (int i = 0; i < 288; i++) length[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            make_code(&symbols, length, 288);
            memset(length, 5, 30);
            make_code(&distances, length, 30);
        } else {
            static const u8 order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
            int nl = get_bits(&r, 5) + 257, nd = get_bits(&r, 5) + 1, nc = get_bits(&r, 4) + 4;
            if (r.bad || nl > 286 || nd > 30) return false;
            for (int i = 0; i < nc; i++) length[order[i]] = get_bits(&r, 3);
            if (!make_code(&symbols, length, 19)) return false;
            memset(length, 0, sizeof length);
            for (int i = 0; i < nl + nd; ) {
                int s = get_symbol(&r, &symbols), times = 1, v = s;
                if (r.bad) return false;
                if (s == 16) { if (!i) return false; v = length[i - 1]; times = 3 + get_bits(&r, 2); }
                else if (s == 17) { v = 0; times = 3 + get_bits(&r, 3); }
                else if (s == 18) { v = 0; times = 11 + get_bits(&r, 7); }
                if (r.bad || i + times > nl + nd) return false;
                while (times--) length[i++] = v;
            }
            u8 second[30] = { 0 };
            memcpy(second, length + nl, nd);
            if (!make_code(&symbols, length, nl) || !make_code(&distances, second, nd)) return false;
        }
        for (;;) {
            int s = get_symbol(&r, &symbols);
            if (r.bad) return false;
            if (s == 256) break;
            if (s < 256) { if (at == want) return false; out[at++] = s; continue; }
            if ((s -= 257) >= 29) return false;
            size_t size = length_base[s] + get_bits(&r, length_bits[s]);
            int d = get_symbol(&r, &distances);
            if (r.bad || d >= 30) return false;
            size_t back = distance_base[d] + get_bits(&r, distance_bits[d]);
            if (r.bad || back > at || size > want - at) return false;
            for (; size--; at++) out[at] = out[at - back];
        }
    }
    return at == want;
}

/* ================================================ PNG ================================================ */

Picture picture_new(int width, int height) {
    return (Picture){ .width = width, .height = height, .index = need(calloc(width * height, 1)) };
}
void picture_free(Picture *p) { free(p->index); free(p->rgb); *p = (Picture){ 0 }; }

void tile_draw(Picture *p, int x, int y, const u8 *tile, int bpp, int base, bool flip_x, bool flip_y, bool see_through) {
    for (int row = 0; row < 8; row++)
        for (int column = 0; column < 8; column++) {
            const u8 *t = tile + 2 * (flip_y ? 7 - row : row);
            int bit = flip_x ? column : 7 - column, v = 0;
            for (int plane = 0; plane < bpp; plane++) v |= (t[plane / 2 * 16 + plane % 2] >> bit & 1) << plane;
            if (see_through && !v) continue;
            if (x + column >= 0 && x + column < p->width && y + row >= 0 && y + row < p->height)
                p->index[(y + row) * p->width + x + column] = base + v;
        }
}

static const u8 png_magic[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
static u32 big32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void png_chunk(Bytes *b, const char *type, const u8 *data, u32 size) {
    for (int i = 3; i >= 0; i--) bytes_u8(b, size >> 8 * i);
    size_t from = b->size;
    bytes_add(b, type, 4);
    if (size) bytes_add(b, data, size);
    u32 crc = crc32_of(0, b->data + from, size + 4);
    for (int i = 3; i >= 0; i--) bytes_u8(b, crc >> 8 * i);
}
bool png_write(const char *path, const Picture *p, char *err, size_t n) {
    Bytes file = { 0 }, rows = { 0 }, packed = { 0 };
    bytes_add(&file, png_magic, 8);
    u8 head[13] = { p->width >> 24, p->width >> 16, p->width >> 8, p->width, p->height >> 24, p->height >> 16, p->height >> 8, p->height, 8, p->index ? 3 : 2 };
    png_chunk(&file, "IHDR", head, 13);
    u8 colours[768], alpha[256];
    int opaque_from = 0;
    for (int i = 0; i < p->colours; i++) {
        colours[3 * i] = p->palette[i] >> 16; colours[3 * i + 1] = p->palette[i] >> 8; colours[3 * i + 2] = p->palette[i];
        alpha[i] = p->palette[i] >> 24 ? 0 : 255;
        if (!alpha[i]) opaque_from = i + 1;
    }
    if (p->index) png_chunk(&file, "PLTE", colours, 3 * p->colours);
    if (opaque_from) png_chunk(&file, "tRNS", alpha, opaque_from);
    for (int y = 0; y < p->height; y++) {
        bytes_u8(&rows, 0);
        if (p->index) { bytes_add(&rows, p->index + (size_t)y * p->width, p->width); continue; }
        for (int x = 0; x < p->width; x++) { u32 c = p->rgb[(size_t)y * p->width + x]; bytes_add(&rows, (u8[]){ c >> 16, c >> 8, c }, 3); }
    }
    zlib_pack(&packed, rows.data, rows.size);
    png_chunk(&file, "IDAT", packed.data, packed.size);
    png_chunk(&file, "IEND", NULL, 0);
    bool ok = file_write(path, &file, err, n);
    bytes_free(&file); bytes_free(&rows); bytes_free(&packed);
    return ok;
}

static int paeth(int a, int b, int c) {
    int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}
static bool png_decode(const Bytes *f, Picture *p, const char *path, char *err, size_t n) {
    if (f->size < 8 + 25 || memcmp(f->data, png_magic, 8)) return fail(err, n, "%s is not a PNG picture.", path);
    Bytes packed = { 0 };
    u8 colours[256][4] = { { 0 } };
    int depth = 0, type = 0, count = 0;
    bool done = false;
    for (int i = 0; i < 256; i++) colours[i][3] = 255;
    for (size_t at = 8; f->size - at >= 12 && !done; ) {
        u32 size = big32(f->data + at);
        const u8 *tag = f->data + at + 4, *body = tag + 4;
        if (size > f->size - at - 12 || crc32_of(0, tag, size + 4) != big32(body + size)) break;
        if (at == 8) {
            if (memcmp(tag, "IHDR", 4) || size != 13) break;
            u32 w = big32(body), h = big32(body + 4);
            depth = body[8]; type = body[9];
            bool known = type == 3 ? depth == 1 || depth == 2 || depth == 4 || depth == 8 : type == 0 ? depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16
                       : (type == 2 || type == 4 || type == 6) && (depth == 8 || depth == 16);
            if (!known || body[10] || body[11] || !w || !h || w > 8192 || h > 8192) { bytes_free(&packed); return fail(err, n, "%s: this kind of PNG is not supported.", path); }
            if (body[12]) { bytes_free(&packed); return fail(err, n, "%s: please save the picture without interlacing.", path); }
            p->width = w; p->height = h;
        } else if (!memcmp(tag, "PLTE", 4) && size <= 768 && size % 3 == 0) {
            count = size / 3;
            for (int i = 0; i < count; i++) memcpy(colours[i], body + 3 * i, 3);
        } else if (!memcmp(tag, "tRNS", 4) && type == 3 && size <= 256) {
            for (u32 i = 0; i < size; i++) colours[i][3] = body[i];
        } else if (!memcmp(tag, "IDAT", 4)) bytes_add(&packed, body, size);
        else if (!memcmp(tag, "IEND", 4)) done = true;
        at += size + 12;
    }
    static const u8 channels[7] = { 1, 0, 3, 1, 2, 0, 4 };
    size_t bits = channels[type] * depth, row = (p->width * bits + 7) / 8, step = bits < 8 ? 1 : bits / 8, total = (row + 1) * p->height;
    u8 *raw = done && packed.size ? need(malloc(total)) : NULL;
    bool ok = raw && zlib_unpack(packed.data, packed.size, raw, total);
    bytes_free(&packed);
    if (!ok) { free(raw); return fail(err, n, "The picture %s is damaged.", path); }
    for (int y = 0; y < p->height; y++) {                /* undo the filters */
        u8 *line = raw + y * (row + 1) + 1, *up = y ? line - row - 1 : NULL;
        if (line[-1] > 4) { free(raw); return fail(err, n, "The picture %s is damaged.", path); }
        for (size_t x = 0; x < row; x++) {
            int a = x >= step ? line[x - step] : 0, b = up ? up[x] : 0, c = up && x >= step ? up[x - step] : 0;
            switch (line[-1]) {
            case 1: line[x] += a; break;
            case 2: line[x] += b; break;
            case 3: line[x] += (a + b) / 2; break;
            case 4: line[x] += paeth(a, b, c); break;
            }
        }
    }
    size_t pixels = (size_t)p->width * p->height;
    if (type == 3) { p->index = need(malloc(pixels)); p->colours = count; }
    else p->rgb = need(malloc(pixels * 4));
    for (int i = 0; i < 256; i++) p->palette[i] = (colours[i][3] < 128) << 24 | colours[i][0] << 16 | colours[i][1] << 8 | colours[i][2];
    for (int y = 0; y < p->height; y++)
        for (int x = 0; x < p->width; x++) {
            const u8 *line = raw + y * (row + 1) + 1;
            size_t i = (size_t)y * p->width + x;
            u8 c[4] = { 0, 0, 0, 255 };
            if (depth < 8) c[0] = line[x * depth / 8] >> (8 - depth - x * depth % 8) & ((1 << depth) - 1);
            else for (int k = 0; k < channels[type]; k++) c[k] = line[x * step + k * depth / 8];
            if (type == 3) { p->index[i] = c[0]; continue; }
            if (type == 0 || type == 4) {
                u8 grey = depth < 8 ? c[0] * 255 / ((1 << depth) - 1) : c[0];
                c[3] = type == 4 ? c[1] : 255;
                c[0] = c[1] = c[2] = grey;
            }
            p->rgb[i] = (c[3] < 128) << 24 | c[0] << 16 | c[1] << 8 | c[2];
        }
    free(raw);
    return true;
}
bool png_read(const char *path, Picture *p, char *err, size_t n) {
    Bytes f;
    *p = (Picture){ 0 };
    TRY(file_read(path, 64 << 20, &f, err, n));
    bool ok = png_decode(&f, p, path, err, n);
    bytes_free(&f);
    if (!ok) picture_free(p);
    return ok;
}

/* ================================================ WAV ================================================ */

void wave_free(Wave *w) { free(w->sample); bytes_free(&w->original); *w = (Wave){ 0 }; }

bool wav_write(const char *path, const Wave *w, char *err, size_t n) {
    Bytes f = { 0 };
    u32 data = w->count * 2, loop = w->loop >= 0 ? 8 + 36 + 24 : 0, extra = w->original.size ? 8 + (w->original.size + 1) / 2 * 2 : 0;
    bytes_add(&f, "RIFF", 4); bytes_u32(&f, 4 + 24 + 8 + data + loop + extra); bytes_add(&f, "WAVEfmt ", 8);
    bytes_u32(&f, 16); bytes_u16(&f, 1); bytes_u16(&f, 1); bytes_u32(&f, w->rate); bytes_u32(&f, w->rate * 2); bytes_u16(&f, 2); bytes_u16(&f, 16);
    bytes_add(&f, "data", 4); bytes_u32(&f, data);
    for (int i = 0; i < w->count; i++) bytes_u16(&f, w->sample[i]);
    if (loop) {
        bytes_add(&f, "smpl", 4); bytes_u32(&f, 36 + 24);
        const u32 head[9] = { 0, 0, 1000000000u / w->rate, 60, 0, 0, 0, 1, 0 };
        for (int i = 0; i < 9; i++) bytes_u32(&f, head[i]);
        const u32 points[6] = { 0, 0, w->loop, w->count - 1, 0, 0 };
        for (int i = 0; i < 6; i++) bytes_u32(&f, points[i]);
    }
    if (extra) {                                         /* the sound chip's own form, which cannot be got back from the samples alone */
        bytes_add(&f, "brr ", 4); bytes_u32(&f, w->original.size);
        bytes_add(&f, w->original.data, w->original.size);
        if (w->original.size & 1) bytes_u8(&f, 0);
    }
    bool ok = file_write(path, &f, err, n);
    bytes_free(&f);
    return ok;
}

static u32 little32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
bool wav_read(const char *path, Wave *w, char *err, size_t n) {
    Bytes f;
    *w = (Wave){ .loop = -1 };
    TRY(file_read(path, 16 << 20, &f, err, n));
    int channels = 0, bits = 0;
    const u8 *data = NULL;
    size_t data_size = 0;
    bool ok = f.size >= 12 && !memcmp(f.data, "RIFF", 4) && !memcmp(f.data + 8, "WAVE", 4);
    for (size_t at = 12; ok && f.size - at >= 8; ) {
        const u8 *tag = f.data + at, *body = tag + 8;
        size_t size = little32(tag + 4), left = f.size - at - 8;
        if (size > left) size = left;
        if (!memcmp(tag, "fmt ", 4) && size >= 16) {
            int format = body[0] | body[1] << 8;
            channels = body[2] | body[3] << 8; bits = body[14] | body[15] << 8;
            w->rate = little32(body + 4);
            if ((format != 1 && format != 0xFFFE) || (bits != 8 && bits != 16) || channels < 1 || channels > 2 || w->rate < 1000 || w->rate > 200000) ok = false;
        } else if (!memcmp(tag, "data", 4)) { data = body; data_size = size; }
        else if (!memcmp(tag, "smpl", 4) && size >= 60 && little32(body + 28)) w->loop = little32(body + 44) <= INT32_MAX ? little32(body + 44) : -1;
        else if (!memcmp(tag, "brr ", 4)) { bytes_free(&w->original); bytes_add(&w->original, body, size); }
        if (left - size < (size & 1)) break;
        at += 8 + size + (size & 1);
    }
    if (ok && data && channels) {
        int frame = channels * bits / 8;
        w->count = data_size / frame;
        w->sample = need(calloc(w->count + 1, 2));
        for (int i = 0; i < w->count; i++) {
            int sum = 0;
            for (int c = 0; c < channels; c++) {
                const u8 *p = data + i * frame + c * bits / 8;
                sum += bits == 8 ? (p[0] - 128) * 256 : (s16)(p[0] | p[1] << 8);
            }
            w->sample[i] = sum / channels;
        }
        if (w->loop >= w->count) w->loop = -1;
    } else ok = false;
    bytes_free(&f);
    if (ok) return true;
    wave_free(w);
    return fail(err, n, "%s must be a WAV file with 8 or 16 bits per sample, not compressed.", path);
}

/* ================================================ JSON ================================================ */

typedef struct { JsonFile *f; char *p, *start; const char *problem; } Parser;
static void skip_space(Parser *s) { while (*s->p == ' ' || *s->p == '\t' || *s->p == '\n' || *s->p == '\r') s->p++; }

static char *parse_text(Parser *s) {                     /* in place: the result is never longer */
    char *out = ++s->p, *start = out;
    for (;;) {
        u8 c = *s->p++;
        if (c == '"') break;
        if (c < 0x20) { s->p--; s->problem = "a text without an end"; return start; }
        if (c != '\\') { *out++ = c; continue; }
        c = *s->p++;
        switch (c) {
        case 'n': *out++ = '\n'; break;
        case 't': *out++ = '\t'; break;
        case 'r': *out++ = '\r'; break;
        case 'b': case 'f': *out++ = ' '; break;
        case '"': case '\\': case '/': *out++ = c; break;
        case 'u': {
            u32 v = 0;
            for (int i = 0; i < 4; i++, s->p++) {
                char h = *s->p;
                int d = h >= '0' && h <= '9' ? h - '0' : (h | 32) >= 'a' && (h | 32) <= 'f' ? (h | 32) - 'a' + 10 : -1;
                if (d < 0) { s->problem = "a bad \\u"; return start; }
                v = v << 4 | d;
            }
            if (!v || (v >= 0xD800 && v < 0xE000)) { s->problem = "a character that is not supported"; return start; }
            if (v < 0x80) *out++ = v;
            else if (v < 0x800) { *out++ = 0xC0 | v >> 6; *out++ = 0x80 | (v & 63); }
            else { *out++ = 0xE0 | v >> 12; *out++ = 0x80 | (v >> 6 & 63); *out++ = 0x80 | (v & 63); }
            break; }
        default: s->p--; s->problem = "a bad \\ in a text"; return start;
        }
    }
    *out = 0;
    return start;
}
static size_t parse_value(Parser *s, int depth);         /* index into the pool, which moves while it grows */
static size_t new_value(JsonFile *f) {
    if (f->used == f->room) f->pool = need(realloc(f->pool, (f->room = f->room * 2 + 256) * sizeof *f->pool));
    f->pool[f->used] = (Json){ 0 };
    return f->used++;
}
#define LINK(i) ((Json *)(uintptr_t)(i))                 /* links are indices until parsing is over; 0 = none */
static size_t parse_members(Parser *s, int depth, bool object) {
    JsonFile *f = s->f;
    size_t me = new_value(f), last = 0;
    f->pool[me].type = object ? J_OBJECT : J_LIST;
    s->p++;
    skip_space(s);
    if (*s->p == (object ? '}' : ']')) { s->p++; return me; }
    for (;;) {
        char *key = NULL;
        skip_space(s);
        if (object) {
            if (*s->p != '"') { s->problem = "a name in quotes is missing"; return me; }
            key = parse_text(s);
            if (s->problem) return me;
            skip_space(s);
            if (*s->p != ':') { s->problem = "a colon is missing"; return me; }
            s->p++;
        }
        size_t value = parse_value(s, depth + 1);
        if (s->problem) return me;
        f->pool[value].key = key;
        if (last) f->pool[last].next = LINK(value); else f->pool[me].first = LINK(value);
        last = value;
        f->pool[me].count++;
        skip_space(s);
        if (*s->p == ',') { s->p++; continue; }
        if (*s->p == (object ? '}' : ']')) { s->p++; return me; }
        s->problem = "a comma or a closing bracket is missing";
        return me;
    }
}
static size_t parse_value(Parser *s, int depth) {
    skip_space(s);
    if (depth > 32) { s->problem = "too many brackets"; return 0; }
    if (*s->p == '{' || *s->p == '[') return parse_members(s, depth, *s->p == '{');
    size_t me = new_value(s->f);
    if (*s->p == '"') { char *t = parse_text(s); s->f->pool[me].type = J_TEXT; s->f->pool[me].text = t; return me; }
    static const char *const word[3] = { "null", "true", "false" };
    for (int i = 0; i < 3; i++)
        if (!strncmp(s->p, word[i], strlen(word[i]))) {
            s->p += strlen(word[i]);
            s->f->pool[me].type = i ? J_BOOL : J_NULL; s->f->pool[me].number = i == 1;
            return me;
        }
    double v = 0, scale = 1;                             /* not strtod: that goes by the system's language */
    char *p = s->p;
    bool negative = *p == '-', digits = false;
    if (negative) p++;
    for (; *p >= '0' && *p <= '9'; p++, digits = true) v = v * 10 + (*p - '0');
    if (*p == '.') for (p++; *p >= '0' && *p <= '9'; p++) v += (*p - '0') * (scale /= 10);
    if (digits && (*p | 32) == 'e') {
        bool minus = *++p == '-';
        int e = 0;
        if (*p == '-' || *p == '+') p++;
        for (; *p >= '0' && *p <= '9'; p++) if (e < 1000) e = e * 10 + (*p - '0');
        v *= pow(10, minus ? -e : e);
    }
    if (!digits) { s->problem = "a value is missing"; return me; }
    s->p = p;
    s->f->pool[me].type = J_NUMBER; s->f->pool[me].number = negative ? -v : v;
    return me;
}
bool json_read(const char *path, JsonFile *f, char *err, size_t n) {
    *f = (JsonFile){ .path = path };
    TRY(file_read(path, 16 << 20, &f->text, err, n));
    bytes_u8(&f->text, 0);
    new_value(f);                                        /* 0 is "none" */
    Parser s = { f, (char *)f->text.data, (char *)f->text.data };
    if (f->text.size > 3 && !memcmp(s.p, "\xEF\xBB\xBF", 3)) s.p += 3;
    size_t root = parse_value(&s, 0);
    if (!s.problem) { skip_space(&s); if (*s.p) s.problem = "something after the end"; }
    if (s.problem) {
        int line = 1;
        for (char *p = s.start; p < s.p; p++) line += *p == '\n';
        json_free(f);
        return fail(err, n, "%s, line %d or so: %s.", path, line, s.problem);
    }
    for (size_t i = 0; i < f->used; i++) {
        Json *j = &f->pool[i];
        j->first = j->first ? &f->pool[(uintptr_t)j->first] : NULL;
        j->next = j->next ? &f->pool[(uintptr_t)j->next] : NULL;
    }
    f->root = &f->pool[root];
    return true;
}
void json_free(JsonFile *f) { bytes_free(&f->text); free(f->pool); f->pool = NULL; f->root = NULL; }

const Json *json_get(const Json *object, const char *key) {
    if (!object || object->type != J_OBJECT) return NULL;
    for (const Json *j = object->first; j; j = j->next) if (!strcmp(j->key, key)) return j;
    return NULL;
}
bool json_int(const Json *j, long low, long high, long *out) {
    double v;
    if (!j) return false;
    if (j->type == J_TEXT && j->text[0] == '$' && j->text[1]) {
        char *end;
        v = strtoul(j->text + 1, &end, 16);
        if (*end || strlen(j->text) > 8) return false;
    } else if (j->type == J_NUMBER) v = j->number;
    else return false;
    if (!(v >= low && v <= high) || v != floor(v)) return false;
    *out = v;
    return true;
}
void json_quote(Bytes *b, const char *text) {
    bytes_u8(b, '"');
    for (; *text; text++) {
        if (*text == '"' || *text == '\\') bytes_u8(b, '\\');
        if ((u8)*text < 0x20) bytes_text(b, "\\u%04x", *text); else bytes_u8(b, *text);
    }
    bytes_u8(b, '"');
}
