/* The menu font's outlines, see pc/font/make_font.py */
#ifndef UI_FONT_H
#define UI_FONT_H
typedef struct { unsigned short code, advance, first, points; } UiGlyph;
extern const UiGlyph ui_glyphs[];
extern const int ui_glyph_count;
extern const short ui_points[][2];
#endif
