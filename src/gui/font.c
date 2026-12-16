/** @file src/gui/font.c Font routines. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "types.h"

#include "font.h"
#ifdef TOS
#include "glyph.h"
#endif
#include "../os/endian.h"

#include "../config.h"
#include "../file.h"
#include "../string.h"
#ifdef ATARI_ST_ONLY
#include "../atari_pack.h"
#include "../os/error.h"

enum { FONT_CODES = 256, FONT_HEADER = 16, FONT_METRIC_BYTES = 6 };
_Static_assert(sizeof(FontChar) == FONT_METRIC_BYTES, "FNB2 glyph metric layout");
static void Font_BankName(char name[13], const char *source)
{
	snprintf(name, 13, "%.*s.FNB", (int)(strchr(source, '.') - source), source);
}
#endif

#if defined(ATARI_ST_ONLY) && defined(ATARI_WSA_INSTALLER)
static bool Font_InstallFile(const char *source)
{
	uint8 file = File_Open(source, FILE_MODE_READ), *data = NULL;
	const uint8 *glyphs[FONT_CODES] = {0};
	uint8 metrics[FONT_CODES][FONT_METRIC_BYTES] = {{0}};
	uint8 header[FONT_HEADER] = {'F', 'N', 'B', '2'};
	uint16 masks[2][GLYPH_MAX_VALUES][32];
	uint16 inks = 0, first = 32, last = 0;
	uint8 index[16] = {0};
	char name[13];
	FILE *out = NULL;
	bool ok = false;

	if (file == FILE_INVALID) goto done;
	uint32 length = File_GetSize(file);
	if (length < 14 || length > UINT16_MAX) goto done;
	data = malloc(length);
	if (data == NULL || File_Read(file, data, length) != length || data[2] != 0 || data[3] != 5) goto done;
	uint16 info = READ_LE_UINT16(data + 4), offsets = READ_LE_UINT16(data + 6);
	uint16 widths = READ_LE_UINT16(data + 8), end = READ_LE_UINT16(data + 10), lines = READ_LE_UINT16(data + 12);
	if ((uint32)info + 6 > length || end <= widths || end > length || end - widths > 255) goto done;
	uint16 count = end - widths, height = data[info + 4], maxWidth = data[info + 5];
	if (height == 0 || height > 32 || maxWidth == 0 || maxWidth > 32 ||
	    (uint32)offsets + count * 2 > length || (uint32)lines + count * 2 > length) goto done;
	for (uint16 c = 0; c < count; c++) {
		uint16 width = data[widths + c], top = data[lines + 2 * c], rows = data[lines + 2 * c + 1];
		uint16 pos = READ_LE_UINT16(data + offsets + 2 * c), used = 1, pitch = (width + 1) / 2;
		metrics[c][0] = width;
		if (width > maxWidth || top + rows > height) goto done;
		if (pos == 0) continue;
		if ((uint32)pos + pitch * rows > length) goto done;
		glyphs[c] = data + pos;
		for (uint16 y = 0; y < rows; y++)
			for (uint16 x = 0; x < width; x++)
				used |= 1u << ((glyphs[c][y * pitch + x / 2] >> ((x & 1) * 4)) & 15);
		metrics[c][2] = used >> 8;
		metrics[c][3] = used;
		inks |= used & ~1;
		if (rows != 0) {
			if (top < first) first = top;
			if (top + rows > last) last = top + rows;
		}
	}
	uint16 values = 0;
	for (uint16 ink = 1; ink < 16; ink++) {
		if (!(inks & (1u << ink))) continue;
		if (values == GLYPH_MAX_VALUES) goto done;
		index[ink] = values;
		header[8 + values++] = ink;
	}
	if (values == 0 || last <= first) goto done;
	uint16 span = last - first, words = 0;
	for (uint16 c = 0; c < count; c++) {
		metrics[c][4] = words >> 8;
		metrics[c][5] = words;
		if (metrics[c][2] || (metrics[c][3] & ~1))
			words += ((metrics[c][0] + 15) / 16) * values * span;
	}
	header[4] = height; header[5] = maxWidth; header[6] = count; header[7] = values;
	/* Row span follows the ink table. */
	uint8 bounds[2] = {first, span};
	Font_BankName(name, source);
	out = AtariPack_InstallOpen(name);
	if (out == NULL || fwrite(header, 1, sizeof(header), out) != sizeof(header) ||
	    fwrite(bounds, 1, 2, out) != 2 || fwrite(metrics, sizeof(metrics[0]), count, out) != count) goto done;
	for (uint16 c = 0; c < count; c++) {
		if (!metrics[c][2] && !(metrics[c][3] & ~1)) continue;
		uint16 parts = (metrics[c][0] + 15) / 16;
		memset(masks, 0, sizeof(masks));
		if (glyphs[c] != NULL) {
			uint16 width = metrics[c][0], pitch = (width + 1) / 2;
			uint16 top = data[lines + 2 * c], rows = data[lines + 2 * c + 1];
			for (uint16 y = 0; y < rows; y++)
				for (uint16 x = 0; x < width; x++) {
					uint8 ink = (glyphs[c][y * pitch + x / 2] >> ((x & 1) * 4)) & 15;
					if (ink) masks[x / 16][index[ink]][top + y - first] |= 0x8000u >> (x & 15);
				}
		}
		for (uint16 p = 0; p < parts; p++)
			for (uint16 v = 0; v < values; v++) {
				for (uint16 y = 0; y < span; y++) masks[p][v][y] = HTOBE16(masks[p][v][y]);
				if (fwrite(masks[p][v], 2, span, out) != span) goto done;
			}
	}
	ok = true;
done:
	if (file != FILE_INVALID) File_Close(file);
	free(data);
	if (out != NULL) ok = AtariPack_InstallClose(name, out, ok);
	if (!ok) Warning("Cannot prepare font %s\n", source);
	return ok;
}

bool Font_Install(void)
{
	return Font_InstallFile("INTRO.FNT") && Font_InstallFile("NEW6P.FNT") &&
	    Font_InstallFile("NEW8P.FNT") && (!File_Exists("NEW6PG.FNT") || Font_InstallFile("NEW6PG.FNT"));
}
#else

Font *g_fontIntro = NULL;
Font *g_fontNew6p = NULL;
Font *g_fontNew8p = NULL;

int8 g_fontCharOffset = -1;

Font *g_fontCurrent = NULL;

/**
 * Get the width of a char in pixels.
 *
 * @param c The char to get the width of.
 * @return The width of the char in pixels.
 */
uint16 Font_GetCharWidth(unsigned char c)
{
#ifdef ATARI_ST_ONLY
	if (c >= g_fontCurrent->count) return 0;
	int advance = g_fontCurrent->chars[c].width + g_fontCharOffset;
	return advance > 0 ? advance : 0;
#else
	return g_fontCurrent->chars[c].width + g_fontCharOffset;
#endif
}

/**
 * Get the width of the string in pixels.
 *
 * @param string The string to get the width of.
 * @return The width of the string in pixels.
 */
uint16 Font_GetStringWidth(const char *string)
{
	uint16 width = 0;

	if (string == NULL) return 0;

	while (*string != '\0') {
		width += Font_GetCharWidth(*string++);
	}

	return width;
}

/**
 * Load a font file.
 *
 * @param filename The name of the font file.
 * @return The pointer of the allocated memory where the file has been read.
 */
#ifdef ATARI_ST_ONLY
static Font *Font_LoadFile(const char *filename)
{
	char name[13];
	uint8 h[FONT_HEADER + 2];
	Font *f = NULL;
	GlyphFont *gf = NULL;
	Font_BankName(name, filename);
	AtariAsset file = AtariAsset_Open(name, false);
	if (file == ATARI_ASSET_INVALID) goto fail;
	if (AtariAsset_Read(h, 1, sizeof(h), file) != sizeof(h) || memcmp(h, "FNB2", 4) != 0 ||
	    h[4] == 0 || h[4] > 32 || h[5] == 0 || h[5] > 32 || h[6] == 0 ||
	    h[7] == 0 || h[7] > GLYPH_MAX_VALUES || h[17] == 0 || h[16] + h[17] > h[4]) goto fail;
	uint16 allowed = 1;
	for (uint16 i = 0; i < h[7]; i++) {
		if (h[8 + i] == 0 || h[8 + i] >= 16 || (allowed & (1u << h[8 + i]))) goto fail;
		allowed |= 1u << h[8 + i];
	}
	long bytes = AtariAsset_Size(file) - (long)(sizeof(h) + h[6] * FONT_METRIC_BYTES);
	if (bytes <= 0 || (bytes & 1) || bytes > UINT16_MAX * 2L) goto fail;
	uint32 words = bytes / 2, offset = 0;
	f = malloc(sizeof(*f) + (size_t)h[6] * sizeof(FontChar));
	gf = malloc(sizeof(*gf) + words * 2);
	if (f == NULL || gf == NULL) goto fail;
	*f = (Font){h[4], h[5], h[6], (FontChar *)(f + 1), gf};
	gf->values = h[7]; gf->firstRow = h[16]; gf->rows = h[17];
	memcpy(gf->value, h + 8, sizeof(gf->value));
	if (AtariAsset_Read(f->chars, FONT_METRIC_BYTES, f->count, file) != f->count) goto fail;
	for (uint16 c = 0; c < f->count; c++) {
		FontChar *fc = &f->chars[c];
		fc->inks = BETOH16(fc->inks);
		fc->maskOffset = BETOH16(fc->maskOffset);
		if (fc->width > f->maxWidth || (fc->inks & ~allowed) || fc->maskOffset != offset) goto fail;
		if (fc->inks & ~1) {
			if (!FONT_CHAR_PRESENT(fc) || !fc->width) goto fail;
			offset += ((fc->width + 15) / 16) * gf->values * gf->rows;
		}
	}
	if (offset != words) goto fail;
	if (AtariAsset_Read(gf->masks, 2, words, file) != words) goto fail;
#if __BYTE_ORDER != __BIG_ENDIAN
	for (uint32 i = 0; i < words; i++) gf->masks[i] = BETOH16(gf->masks[i]);
#endif
	AtariAsset_Close(file);
	return f;
fail:
	if (file != ATARI_ASSET_INVALID) AtariAsset_Close(file);
	free(gf);
	free(f);
	Warning("Missing or unusable font %s; rerun INSTALL.TOS\n", name);
	return NULL;
}
#else
static Font *Font_LoadFile(const char *filename)
{
	uint8 *buf;
	Font *f;
	uint8 i;
	uint16 start;
	uint16 dataStart;
	uint16 widthList;
	uint16 lineList;

	if (!File_Exists(filename)) return NULL;

	buf = (uint8 *)File_ReadWholeFile(filename);

	if (buf[2] != 0x00 || buf[3] != 0x05) {
		free(buf);
		return NULL;
	}

	f = (Font *)calloc(1, sizeof(Font));
	start = READ_LE_UINT16(buf + 4);
	dataStart = READ_LE_UINT16(buf + 6);
	widthList = READ_LE_UINT16(buf + 8);
	lineList = READ_LE_UINT16(buf + 12);
	f->height = buf[start + 4];
	f->maxWidth = buf[start + 5];
	f->count = READ_LE_UINT16(buf + 10) - widthList;
	f->chars = (FontChar *)calloc(f->count, sizeof(FontChar));

	for (i = 0; i < f->count; i++) {
		FontChar *fc = &f->chars[i];
		uint16 dataOffset;
		uint8 x;
		uint8 y;

		fc->width = buf[widthList + i];
		fc->unusedLines = buf[lineList + i * 2];
		fc->usedLines = buf[lineList + i * 2 + 1];

		dataOffset = READ_LE_UINT16(buf + dataStart + i * 2);
		if (dataOffset == 0) continue;

		fc->data = (uint8 *)malloc(fc->usedLines * fc->width);

		for (y = 0; y < fc->usedLines; y++) {
			for (x = 0; x < fc->width; x++) {
				uint8 data = buf[dataOffset + y * ((fc->width + 1) / 2) + x / 2];
				if (x % 2 != 0) data >>= 4;
				fc->data[y * fc->width + x] = data & 0xF;
			}
		}
	}

	free(buf);

#ifdef TOS
	GUI_Glyph_FontBuild(f);
#endif
	return f;
}
#endif

/**
 * Select a font.
 *
 * @param font The pointer of the font to use.
 */
void Font_Select(Font *f)
{
	if (f == NULL) return;

	g_fontCurrent = f;
}

bool Font_Init(void)
{
	g_fontIntro = Font_LoadFile("INTRO.FNT");
	if ((g_config.language == LANGUAGE_GERMAN) && File_Exists("new6pg.fnt")) {
		g_fontNew6p = Font_LoadFile("new6pg.fnt");
	} else {
		g_fontNew6p = Font_LoadFile("new6p.fnt");
	}
	g_fontNew8p = Font_LoadFile("new8p.fnt");

#ifdef ATARI_ST_ONLY
	return g_fontIntro != NULL && g_fontNew6p != NULL && g_fontNew8p != NULL;
#else
	return g_fontNew8p != NULL;
#endif
}

static void Font_Unload(Font *f) {
	if (f == NULL) return;
#ifdef ATARI_ST_ONLY
	free(f->planar);
#else
	uint8 i;

#ifdef TOS
	GUI_Glyph_FontFree(f);
#endif
	for (i = 0; i < f->count; i++) free(f->chars[i].data);
	free(f->chars);
#endif
	free(f);
}

void Font_Uninit(void)
{
	Font_Unload(g_fontIntro); g_fontIntro = NULL;
	Font_Unload(g_fontNew6p); g_fontNew6p = NULL;
	Font_Unload(g_fontNew8p); g_fontNew8p = NULL;
}
#endif
