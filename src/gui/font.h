/** @file src/gui/font.h Font definitions. */

#ifndef GUI_FONT_H
#define GUI_FONT_H

typedef struct FontChar {
	uint8 width;
#ifdef ATARI_ST_ONLY
	uint8 reserved;
	uint16 inks; /* Bit 0 denotes a present glyph; other bits denote used inks. */
	uint16 maskOffset; /* Word offset into the aligned mask data. */
#else
	uint8 unusedLines;
	uint8 usedLines;
	uint8 *data;
#endif
} FontChar;

#ifdef ATARI_ST_ONLY
#define FONT_CHAR_PRESENT(fc) ((fc)->inks & 1)
extern bool Font_Install(void);
#else
#define FONT_CHAR_PRESENT(fc) ((fc)->data != NULL)
#endif

typedef struct Font {
	uint8 height;
	uint8 maxWidth;
	uint8 count;
	FontChar *chars;
	void *planar; /*!< TOS: planar glyph masks (glyph.c), NULL if unsupported. */
} Font;

extern Font *g_fontIntro;
extern Font *g_fontNew6p;
extern Font *g_fontNew8p;

extern int8 g_fontCharOffset;

extern Font *g_fontCurrent;

extern bool Font_Init(void);
extern void Font_Uninit(void);
extern uint16 Font_GetCharWidth(unsigned char c);
extern uint16 Font_GetStringWidth(const char *string);
extern void Font_Select(Font *f);

#endif /* GUI_FONT_H */
