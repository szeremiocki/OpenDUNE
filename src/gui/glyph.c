/** @file src/gui/glyph.c Per-font planar glyph masks and the planar text line renderer (TOS). */

#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "glyph.h"
#include "font.h"
#include "../gfx.h"
#include "../os/math.h"
#include "../video/video.h"

#ifndef ATARI_ST_ONLY
void GUI_Glyph_FontFree(Font *f)
{
	free(f->planar);
	f->planar = NULL;
}

void GUI_Glyph_FontBuild(Font *f)
{
	GlyphFont *gf;
	uint16 used = 0, c, x, y, j, first = 255, last = 0, rows, values = 0;
	uint8 index[16];

	f->planar = NULL;
	if (f->height == 0 || f->height > 16) return;
	for (c = 0; c < f->count; c++) {
		const FontChar *fc = &f->chars[c];

		if (fc->width > 16) return;
		if (fc->data == NULL || fc->usedLines == 0) continue;
		for (y = 0; y < (uint16)fc->usedLines * fc->width; y++) used |= 1 << (fc->data[y] & 15);
		if (fc->unusedLines < first) first = fc->unusedLines;
		if (fc->unusedLines + fc->usedLines > last) last = fc->unusedLines + fc->usedLines;
	}
	used &= ~1;
	for (j = 1; j < 16; j++) if (used & (1 << j)) values++;
	if (values > GLYPH_MAX_VALUES || last > f->height) return;
	rows = last > first ? last - first : 0;

	gf = calloc(1, sizeof(*gf) + (size_t)f->count * values * rows * sizeof(uint16));
	if (gf == NULL) return;
	gf->values = values;
	gf->firstRow = rows != 0 ? first : 0;
	gf->rows = rows;
	for (j = 1, c = 0; j < 16; j++) {
		index[j] = c;
		if (used & (1 << j)) gf->value[c++] = j;
	}
	for (c = 0; c < f->count; c++) {
		const FontChar *fc = &f->chars[c];

		if (fc->data == NULL) continue;
		for (y = 0; y < fc->usedLines; y++) {
			for (x = 0; x < fc->width; x++) {
				uint8 v = fc->data[y * fc->width + x] & 15;

				if (v == 0) continue;
				gf->masks[((size_t)c * values + index[v]) * rows + fc->unusedLines + y - first] |= 0x8000u >> x;
			}
		}
	}
	f->planar = gf;
}
#endif

bool GUI_Glyph_Usable(const Font *font)
{
	return font != NULL && font->planar != NULL;
}

uint16 GUI_Glyph_LineAtY(const Font *font, const uint8 colours[16], const char *string, uint16 phase,
                      uint16 maxGroups, uint16 rows, uint16 *planes, uint16 planeStride,
                      uint16 *masks, uint16 maskStride, uint16 originY)
{
	static VideoAtariGlyph s_glyphs[GLYPH_MAX_CHARS];
	const GlyphFont *gf = font->planar;
	const uint16 values = gf != NULL ? gf->values : 0, spanRows = gf != NULL ? gf->rows : 0;
	VideoAtariGlyphValue paint[GLYPH_MAX_VALUES];
	uint16 count = 0, x = phase, extent = phase, groups, listed = 0, rowStart, rowEnd, j;
	const char *s;

	if (!GUI_Glyph_Usable(font) || maxGroups > GLYPH_MAX_GROUPS || phase > 15 || colours[0] != 0) return GLYPH_LINE_UNSUPPORTED;
	for (s = string; *s != '\0' && *s != '\n' && *s != '\r'; s++) {
#ifdef ATARI_ST_ONLY
		if ((unsigned char)*s >= font->count) continue;
#endif
		const FontChar *fc = &font->chars[(unsigned char)*s];

#ifdef ATARI_ST_ONLY
		if ((int)fc->width + g_fontCharOffset < 0 && !FONT_CHAR_PRESENT(fc)) continue;
#endif
		if ((int)fc->width + g_fontCharOffset < 0) return GLYPH_LINE_UNSUPPORTED;
		/* As GUI_DrawChar(): a glyph that does not fit entirely is skipped. */
		if (FONT_CHAR_PRESENT(fc) && x + fc->width <= maxGroups * 16) {
#ifdef ATARI_ST_ONLY
			if (fc->inks & ~1) {
				const uint16 *bits = gf->masks + fc->maskOffset;
				if (count + (fc->width > 16 ? 2 : 1) > GLYPH_MAX_CHARS) return GLYPH_LINE_UNSUPPORTED;
				s_glyphs[count++] = (VideoAtariGlyph){bits, x};
				if (fc->width > 16)
					s_glyphs[count++] = (VideoAtariGlyph){bits + values * spanRows, x + 16};
			}
#else
			if (count == GLYPH_MAX_CHARS) break;
			s_glyphs[count].masks = gf->masks + (size_t)(unsigned char)*s * values * spanRows;
			s_glyphs[count].x = x;
			count++;
#endif
			if (x + fc->width > extent) extent = x + fc->width;
		}
		x += fc->width + g_fontCharOffset;
	}
	if (count == 0) return 0;
	groups = (extent + 15) >> 4;

	for (j = 0; j < values; j++) {
		const uint8 c = colours[gf->value[j]];

		if (c == 0) continue;
		paint[listed].offset = j * spanRows;
		paint[listed].colour = c;
		listed++;
	}
	rowStart = gf->firstRow;
	rowEnd = gf->firstRow + spanRows < rows ? gf->firstRow + spanRows : rows;
	if (listed == 0 || rowStart >= rowEnd) return groups;

	{
		const VideoAtariGlyphRun run = {s_glyphs, paint, count, listed, rowStart, rowEnd - rowStart, originY};
		Video_Atari_DrawPlanarGlyphs(&run, planes, planeStride, masks, maskStride);
	}
	return groups;
}

#ifdef ATARI_ST_ONLY
void GUI_Glyph_DrawOne(const Font *font, const uint8 colours[16], unsigned char c,
                       uint16 phase, uint16 rows, uint16 *planes, uint16 planeStride,
                       uint16 *masks, uint16 maskStride)
{
	const GlyphFont *gf = font->planar;
	const FontChar *fc = &font->chars[c];
	uint16 width = fc->width, count = width > 16 ? 2 : 1;
	uint16 partWords = gf->values * gf->rows;
	bool hasMasks = (fc->inks & ~1) != 0;
	const uint16 *src = gf->masks + fc->maskOffset;
	VideoAtariGlyph glyphs[2] = {{src, phase}, {count == 2 && hasMasks ? src + partWords : NULL, phase + 16}};
	VideoAtariGlyphValue paint[GLYPH_MAX_VALUES];
	uint16 listed = 0;

	if (colours[0] != 0) {
		uint16 zero[2][32];
		VideoAtariGlyph bg[2] = {{zero[0], phase}, {zero[1], phase + 16}};
		VideoAtariGlyphValue value = {0, colours[0]};
		const VideoAtariGlyphRun run = {bg, &value, count, 1, 0, rows, 0};
		for (uint16 p = 0; p < count; p++) {
			uint16 bits = 0xffffu << (16 - min(16, width - p * 16));
			for (uint16 y = 0; y < rows; y++) {
				uint16 occupied = 0;
				if (hasMasks && y >= gf->firstRow && y - gf->firstRow < gf->rows)
					for (uint16 v = 0; v < gf->values; v++)
						occupied |= src[p * partWords + v * gf->rows + y - gf->firstRow];
				zero[p][y] = bits & ~occupied;
			}
		}
		Video_Atari_DrawPlanarGlyphs(&run, planes, planeStride, masks, maskStride);
	}
	if (!hasMasks) return;
	for (uint16 v = 0; v < gf->values; v++) {
		uint8 ink = colours[gf->value[v]];
		if (ink) paint[listed++] = (VideoAtariGlyphValue){v * gf->rows, ink};
	}
	if (listed && gf->firstRow < rows) {
		const VideoAtariGlyphRun run = {glyphs, paint, count, listed, gf->firstRow,
		    min(gf->rows, rows - gf->firstRow), 0};
		Video_Atari_DrawPlanarGlyphs(&run, planes, planeStride, masks, maskStride);
	}
}
#endif

uint16 GUI_Glyph_Line(const Font *font, const uint8 colours[16], const char *string, uint16 phase,
                      uint16 maxGroups, uint16 rows, uint16 *planes, uint16 planeStride,
                      uint16 *masks, uint16 maskStride)
{
	return GUI_Glyph_LineAtY(font, colours, string, phase, maxGroups, rows, planes, planeStride,
	                        masks, maskStride, 0);
}

#define TEXT_PLANAR_ENTRIES 4
#define TEXT_PLANAR_STRIP_WIDTH 80
#define TEXT_PLANAR_STRIP_WORDS (TEXT_PLANAR_STRIP_WIDTH / 16 * TEXT_PLANAR_HEIGHT * 5)
#define TEXT_PLANAR_HEIGHT 16

typedef struct TextPlanarEntry {
	const char *key;
	uint16 x, top, width, height;
	/* Per strip: native pixels, then one logical opacity word per group. */
	uint16 store[GUI_GLYPH_VIEWPORT_WIDTH / 16 * TEXT_PLANAR_HEIGHT * 5];
} TextPlanarEntry;

static TextPlanarEntry s_textPlanar[TEXT_PLANAR_ENTRIES];
static uint16 s_textPlanarNext;

static void GUI_Glyph_PresentCacheEntry(const TextPlanarEntry *entry)
{
	uint16 i, strips = (entry->width + TEXT_PLANAR_STRIP_WIDTH - 1) / TEXT_PLANAR_STRIP_WIDTH;

	for (i = 0; i < strips; i++) {
		uint16 stripWidth = min(TEXT_PLANAR_STRIP_WIDTH, entry->width - i * TEXT_PLANAR_STRIP_WIDTH);
		const uint16 *pixels = entry->store + i * TEXT_PLANAR_STRIP_WORDS;

		Video_Atari_PresentPlanarText(pixels, pixels + (stripWidth >> 4) * entry->height * 4,
		                              stripWidth, entry->height, entry->x + i * TEXT_PLANAR_STRIP_WIDTH, entry->top);
	}
}

bool GUI_Glyph_PresentViewportMessage(const char *key)
{
	uint16 i;

	for (i = 0; i < TEXT_PLANAR_ENTRIES; i++) {
		if (s_textPlanar[i].key == key) {
			GUI_Glyph_PresentCacheEntry(&s_textPlanar[i]);
			return true;
		}
	}
	return false;
}

bool GUI_Glyph_CacheViewportMessage(const char *key, const Font *font, const uint8 colours[16],
                                    const char *string, int16 left, int16 top)
{
	static struct {
		uint16 pixels[GUI_GLYPH_VIEWPORT_WIDTH / 16 * TEXT_PLANAR_HEIGHT * 4];
		uint16 masks[GUI_GLYPH_VIEWPORT_WIDTH / 16 * TEXT_PLANAR_HEIGHT];
	} canvas;
	const uint16 height = font->height, phase = left & 15;
	TextPlanarEntry *victim;
	const char *s;
	uint16 x = phase, extent = phase, count = 0, width, i, strips;

	if (height == 0 || height > TEXT_PLANAR_HEIGHT || !GUI_Glyph_Usable(font) ||
	    left < 0 || top < 40 || top + height > SCREEN_HEIGHT) return false;

	for (s = string; *s != '\0'; s++) {
#ifdef ATARI_ST_ONLY
		if ((unsigned char)*s >= font->count) continue;
#endif
		const FontChar *fc = &font->chars[(unsigned char)*s];
		int advance = (int)fc->width + g_fontCharOffset;

		if (*s == '\n' || *s == '\r' || advance < 0) return false;
		if (FONT_CHAR_PRESENT(fc)) {
			if (++count > GLYPH_MAX_CHARS) return false;
			if (x + fc->width > extent) extent = x + fc->width;
		}
		x += advance;
		if (x > GUI_GLYPH_VIEWPORT_WIDTH) return false;
	}
	if (extent == phase || (left & ~15) + ((extent + 15) & ~15) > GUI_GLYPH_VIEWPORT_WIDTH) return false;
	memset(canvas.masks, 0, sizeof(canvas.masks));
	width = GUI_Glyph_Line(font, colours, string, phase, GUI_GLYPH_VIEWPORT_WIDTH / 16, height, canvas.pixels,
	                       GUI_GLYPH_VIEWPORT_WIDTH / 4, canvas.masks, GUI_GLYPH_VIEWPORT_WIDTH / 16);
	if (width == 0 || width == GLYPH_LINE_UNSUPPORTED) return false;
	width *= 16;

	victim = &s_textPlanar[s_textPlanarNext];
	if (victim->key != NULL) Video_Atari_DisplayListFlush();
	s_textPlanarNext = (s_textPlanarNext + 1) % TEXT_PLANAR_ENTRIES;

	strips = (width + TEXT_PLANAR_STRIP_WIDTH - 1) / TEXT_PLANAR_STRIP_WIDTH;
	for (i = 0; i < strips; i++) {
		uint16 stripWidth = min(TEXT_PLANAR_STRIP_WIDTH, width - i * TEXT_PLANAR_STRIP_WIDTH);
		uint16 groups = stripWidth >> 4, row;
		uint16 *pixels = victim->store + i * TEXT_PLANAR_STRIP_WORDS;
		uint16 *masks = pixels + groups * height * 4;
		const uint16 firstGroup = i * (TEXT_PLANAR_STRIP_WIDTH >> 4);

		Video_Atari_CopyPlanar(pixels, groups * 4, 0, 0,
		    canvas.pixels, GUI_GLYPH_VIEWPORT_WIDTH / 4, firstGroup * 16, 0, stripWidth, height);
		for (row = 0; row < height; row++) {
			memcpy(masks + row * groups, canvas.masks + row * (GUI_GLYPH_VIEWPORT_WIDTH / 16) + firstGroup,
			       (size_t)groups * sizeof(uint16));
		}
	}
	victim->key = key;
	victim->x = left & ~15;
	victim->top = top;
	victim->width = width;
	victim->height = height;

	GUI_Glyph_PresentCacheEntry(victim);
	return true;
}
