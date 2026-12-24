#ifndef PORT_FONTS_H
#define PORT_FONTS_H
/* port_fonts.c: the player's own TTF / OTF fonts in place of the cart's two Latin
 * fonts (docs/port/external-fonts.md). Pictures only: every width, baseline and
 * kerning value stays the cart's. */
#ifdef __cplusplus
extern "C" {
#endif

/* texture texels per cart texel, and the transparent margin round a glyph's cell in cart texels */
#define PORT_FONT_SCALE 8
#define PORT_FONT_PAD   2
/* or-ed into a character: its outline, the letter grown by one cart texel all round */
#define PORT_FONT_OUTLINE 0x80

enum { PORT_FONT_GOTHIC, PORT_FONT_ZURICH, PORT_FONT_COUNT };

struct fontchar;

/* main thread, after the cart's font is loaded: its glyph set (1..255), 0 = draw the cart's glyphs */
int portFontFit(int which, const struct fontchar *chars);
/* does this set hold a picture for ch (0x21..0x7E, with or without PORT_FONT_OUTLINE)? */
int portFontHas(int set, int ch);
/* render thread: the picture as 8-bit coverage, (cw + 2 PAD) * SCALE by (chgt + 2 PAD) * SCALE;
 * cw, chgt = the cart's cell. A set never changes once handed out. NULL = none */
const unsigned char *portFontGlyph(int set, int ch, int *cw, int *chgt);

#ifdef __cplusplus
}
#endif
#endif
