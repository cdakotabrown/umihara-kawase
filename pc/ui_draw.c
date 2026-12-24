/* Text and shapes for the menu. Glyphs are filled from their outlines at exactly the size needed and kept in one texture. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "ui_font.h"

int ui_w = 1, ui_h = 1;
float ui_unit = 1;
static SDL_Renderer *to;

enum { ATLAS = 1024, CACHE = 1024, DISC = 0xFFFF };   /* DISC: a filled circle instead of a character */
typedef struct { uint16_t code, size, x, y, w, h; int16_t left, top; } Cached;
static SDL_Texture *atlas;
static Cached cache[CACHE];
static int cached, shelf_x, shelf_y, shelf_h;

void ui_draw_reset(void) {
    if (atlas) SDL_DestroyTexture(atlas);
    atlas = NULL;
    memset(cache, 0, sizeof cache);
    cached = shelf_x = shelf_y = shelf_h = 0;
}
void ui_begin(SDL_Renderer *r) {
    to = r;
    SDL_GetRendererOutputSize(to, &ui_w, &ui_h);
    if (ui_w < 1) ui_w = 1;
    if (ui_h < 1) ui_h = 1;
    ui_unit = fminf(ui_w / 640.0f, ui_h / 540.0f);
    if (ui_unit < 0.72f) ui_unit = 0.72f;             /* below this, scroll rather than shrink */
}

/* ---- filling outlines: each edge adds its signed area to the pixels it crosses, a running sum gives the coverage ---- */
static float *area;
static int area_w, area_h;
static void edge(float x0, float y0, float x1, float y1) {
    if (y0 == y1) return;
    float sign = 1;
    if (y0 > y1) { float t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; sign = -1; }
    float slope = (x1 - x0) / (y1 - y0), x = x0;
    for (int y = (int)y0; y < area_h && y < y1; y++) {
        float *row = area + y * area_w;
        float part = fminf(y + 1, y1) - fmaxf(y, y0), next = x + slope * part, d = part * sign;
        float a = fminf(x, next), b = fmaxf(x, next), whole = floorf(a);
        int first = whole, last = ceilf(b);
        if (last <= first + 1) {
            float middle = 0.5f * (x + next) - whole;
            row[first] += d - d * middle;
            row[first + 1] += d * middle;
        } else {
            float s = 1 / (b - a), in = a - whole, out = b - last + 1;
            float start = 0.5f * s * (1 - in) * (1 - in), end = 0.5f * s * out * out;
            row[first] += d * start;
            if (last == first + 2) row[first + 1] += d * (1 - start - end);
            else {
                float second = s * (1.5f - in), before_last = second + (last - first - 3) * s;
                row[first + 1] += d * (second - start);
                for (int i = first + 2; i < last - 1; i++) row[i] += d * s;
                row[last - 1] += d * (1 - before_last - end);
            }
            row[last] += d * end;
        }
        x = next;
    }
}
static void curve(float x0, float y0, float cx, float cy, float x1, float y1) {
    int steps = 2 + (int)(sqrtf(fabsf(x0 - 2 * cx + x1) + fabsf(y0 - 2 * cy + y1)) * 1.5f);
    float px = x0, py = y0;
    for (int i = 1; i <= steps; i++) {
        float t = (float)i / steps, u = 1 - t, x = u * u * x0 + 2 * u * t * cx + t * t * x1, y = u * u * y0 + 2 * u * t * cy + t * t * y1;
        edge(px, py, x, y);
        px = x; py = y;
    }
}
static const UiGlyph *glyph_find(unsigned code) {
    int low = 0, high = ui_glyph_count - 1;
    while (low <= high) {
        int middle = (low + high) / 2;
        if (ui_glyphs[middle].code == code) return &ui_glyphs[middle];
        if (ui_glyphs[middle].code < code) low = middle + 1; else high = middle - 1;
    }
    return code == '?' ? NULL : glyph_find('?');
}
static void outline(const UiGlyph *g, float scale, float left, float top) {
    const short (*p)[2] = ui_points + g->first;
    for (int begin = 0, i = 0; i < g->points; i++) {
        if (!(p[i][0] & 2)) continue;                 /* i = last point of the contour that starts at `begin` */
        int n = i - begin + 1;
        #define X(k) ((p[begin + (k) % n][0] >> 2) * scale - left)
        #define Y(k) (top - p[begin + (k) % n][1] * scale)
        #define ON(k) (p[begin + (k) % n][0] & 1)
        int first = 0;
        while (first < n && !ON(first)) first++;
        if (first == n) {                             /* control points only, as in a round o */
            for (int k = 0; k < n; k++)
                curve((X(k + n - 1) + X(k)) / 2, (Y(k + n - 1) + Y(k)) / 2, X(k), Y(k), (X(k) + X(k + 1)) / 2, (Y(k) + Y(k + 1)) / 2);
        } else {
            float x = X(first), y = Y(first);
            for (int k = first + 1; k <= first + n; k++) {
                if (ON(k)) { edge(x, y, X(k), Y(k)); x = X(k); y = Y(k); continue; }
                bool ends = ON(k + 1);                /* two control points in a row: the curve passes halfway between them */
                float ex = ends ? X(k + 1) : (X(k) + X(k + 1)) / 2, ey = ends ? Y(k + 1) : (Y(k) + Y(k + 1)) / 2;
                curve(x, y, X(k), Y(k), ex, ey);
                x = ex; y = ey;
                if (ends) k++;
            }
        }
        begin = i + 1;
    }
}

static bool glyph_known(unsigned code) { const UiGlyph *g = glyph_find(code); return g && g->code == code; }
static const Cached *glyph(unsigned code, int size) {
    unsigned slot = (code * 31 + size * 1009) % CACHE;
    while (cache[slot].size && (cache[slot].code != code || cache[slot].size != size)) slot = (slot + 1) % CACHE;
    if (cache[slot].size) return &cache[slot];
    if (cached > CACHE * 3 / 4) { ui_draw_reset(); return glyph(code, size); }

    const UiGlyph *g = code == DISC ? NULL : glyph_find(code);
    float scale = size / 1000.0f, x0 = 0, y0 = 0, x1 = size, y1 = size;
    if (code != DISC) {
        x0 = y0 = 1e9f; x1 = y1 = -1e9f;
        for (int i = 0; g && i < g->points; i++) {
            float x = (ui_points[g->first + i][0] >> 2) * scale, y = ui_points[g->first + i][1] * scale;
            x0 = fminf(x0, x); x1 = fmaxf(x1, x); y0 = fminf(y0, y); y1 = fmaxf(y1, y);
        }
        if (!g || !g->points) x0 = y0 = x1 = y1 = 0;
    }
    int left = floorf(x0) - 1, top = ceilf(y1) + 1, w = (int)ceilf(x1) + 1 - left, h = top - (int)floorf(y0) + 1;
    if (w > ATLAS - 1 || h > ATLAS - 1) w = h = 1;
    if (shelf_x + w + 1 > ATLAS) { shelf_x = 0; shelf_y += shelf_h; shelf_h = 0; }
    if (shelf_y + h + 1 > ATLAS) { ui_draw_reset(); return glyph(code, size); }
    if (!atlas) {
        atlas = SDL_CreateTexture(to, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, ATLAS, ATLAS);
        SDL_SetTextureBlendMode(atlas, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(atlas, SDL_ScaleModeNearest);
    }
    area_w = w + 2; area_h = h;
    area = calloc(area_w * area_h, sizeof *area);
    uint32_t *pixels = malloc(w * h * 4);
    if (code == DISC) {
        float r = size / 2.0f, k = r * 0.41421356f;   /* eight arcs */
        const float at[9][2] = { {1,0},{.70710678f,.70710678f},{0,1},{-.70710678f,.70710678f},{-1,0},{-.70710678f,-.70710678f},{0,-1},{.70710678f,-.70710678f},{1,0} };
        float cx = r - left, cy = top - r;
        for (int i = 0; i < 8; i++) {
            const float *p = at[i], *q = at[i + 1];
            curve(cx + r * p[0], cy + r * p[1], cx + r * p[0] - k * p[1], cy + r * p[1] + k * p[0], cx + r * q[0], cy + r * q[1]);
        }
    } else if (w > 1 && g) outline(g, scale, left, top);
    for (int y = 0; y < h; y++) {
        float sum = 0;
        for (int x = 0; x < w; x++) {
            sum += area[y * area_w + x];
            float a = fminf(fabsf(sum), 1);
            pixels[y * w + x] = (uint32_t)(a * 255 + 0.5f) << 24 | 0xFFFFFF;
        }
    }
    SDL_UpdateTexture(atlas, &(SDL_Rect){ shelf_x, shelf_y, w, h }, pixels, w * 4);
    free(area); free(pixels);
    cache[slot] = (Cached){ code, size, shelf_x, shelf_y, w, h, left, top };
    cached++;
    shelf_x += w + 1;
    if (h + 1 > shelf_h) shelf_h = h + 1;
    return &cache[slot];
}
static void tint(Colour c) { SDL_SetTextureColorMod(atlas, c >> 16, c >> 8, c); SDL_SetTextureAlphaMod(atlas, c >> 24); }

/* ---- shapes ---- */
void ui_fill(float x, float y, float w, float h, Colour c) {
    int x0 = lroundf(x), y0 = lroundf(y), x1 = lroundf(x + w), y1 = lroundf(y + h);
    if (x1 <= x0 || y1 <= y0) return;
    SDL_SetRenderDrawBlendMode(to, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(to, c >> 16, c >> 8, c, c >> 24);
    SDL_RenderFillRect(to, &(SDL_Rect){ x0, y0, x1 - x0, y1 - y0 });
}
void ui_round(float fx, float fy, float fw, float fh, float radius, Colour c) {
    int x = lroundf(fx), y = lroundf(fy), w = lroundf(fx + fw) - x, h = lroundf(fy + fh) - y, r = lroundf(radius);
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r < 1) { ui_fill(x, y, w, h, c); return; }
    const Cached *d = glyph(DISC, 2 * r);
    tint(c);
    for (int i = 0; i < 4; i++) {
        int right = i & 1, low = i >> 1;
        SDL_Rect from = { d->x - d->left + right * r, d->y + d->top - 2 * r + low * r, r, r };
        SDL_RenderCopy(to, atlas, &from, &(SDL_Rect){ right ? x + w - r : x, low ? y + h - r : y, r, r });
    }
    ui_fill(x + r, y, w - 2 * r, r, c);
    ui_fill(x, y + r, w, h - 2 * r, c);
    ui_fill(x + r, y + h - r, w - 2 * r, r, c);
}

/* ---- text ---- */
static unsigned next_code(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    unsigned code = *p++;
    int more = code >= 0xF0 ? 3 : code >= 0xE0 ? 2 : code >= 0xC0 ? 1 : 0;
    if (more) code &= 0x3F >> more;
    while (more-- && (*p & 0xC0) == 0x80) code = code << 6 | (*p++ & 0x3F);
    *s = (const char *)p;
    return code > 0xFFFE ? '?' : code;
}
bool ui_text_known(const char *s) { while (*s) if (!glyph_known(next_code(&s))) return false; return true; }
static float advance(unsigned code, float size) { const UiGlyph *g = glyph_find(code); return g ? g->advance * size / 1000 : 0; }
static float width_of(const char *s, const char *end, float size) {
    float w = 0;
    while (*s && s < end) w += advance(next_code(&s), size);
    return w;
}
float ui_text_width(float size, const char *s) { return width_of(s, s + strlen(s), size); }

static void run(float x, float y, float size, Colour c, const char *s, const char *end) {
    int pixels = lroundf(size), base = lroundf(y + size * 1.08f);
    while (*s && s < end) {
        unsigned code = next_code(&s);
        const Cached *g = glyph(code, pixels);
        tint(c);
        if (g->w > 2) SDL_RenderCopy(to, atlas, &(SDL_Rect){ g->x, g->y, g->w, g->h }, &(SDL_Rect){ lroundf(x) + g->left, base - g->top, g->w, g->h });
        x += advance(code, size);
    }
}
void ui_text(float x, float y, float size, float width, int align, Colour c, const char *s) {
    float w = ui_text_width(size, s);
    const char *end = s + strlen(s);
    bool cut = width > 0 && w > width + 0.5f;
    if (cut) {
        float room = width - 3 * advance('.', size);
        const char *p = s;
        for (w = 0; *p; ) {
            const char *before = p;
            float a = advance(next_code(&p), size);
            if (w + a > room) { end = before; break; }
            w += a;
        }
        w += 3 * advance('.', size);
    }
    if (align == UI_CENTRE) x += (width - w) / 2;
    if (align == UI_RIGHT) x += width - w;
    run(x, y, size, c, s, end);
    static const char dots[] = "...";
    if (cut) run(x + w - 3 * advance('.', size), y, size, c, dots, dots + 3);
}
float ui_paragraph(float x, float y, float size, float width, Colour c, const char *s) {
    float top = y;
    while (*s) {
        const char *p = s, *fits = s;                 /* the last place where the line may end */
        while (*p && *p != '\n') {
            while (*p && *p != '\n' && *p != ' ') p++;
            if (width_of(s, p, size) <= width) fits = p;
            else break;
            while (*p == ' ') p++;
        }
        if (fits == s && *s != '\n') {                /* one word wider than the line, a path perhaps: after a slash, else anywhere */
            const char *slash = NULL;
            p = s;
            while (*p && *p != '\n' && *p != ' ') {
                const char *q = p;
                unsigned code = next_code(&q);
                if (p > s && width_of(s, q, size) > width) break;
                p = q;
                if ((code == '/' || code == '\\') && p - s > 8) slash = p;
            }
            fits = slash ? slash : p;
        }
        if (c) run(x, y, size, c, s, fits);
        y += size * 1.4f;
        s = fits;
        while (*s == ' ') s++;
        if (*s == '\n') s++;
    }
    return y - top;
}
