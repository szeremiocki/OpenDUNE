#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "atari_shapes.h"

#ifdef ATARI_ST_ONLY
#include "../atari_pack.h"
#include "../os/endian.h"
#include "../os/error.h"
#include "atari_tiles.h"
#include "video.h"
#include "../house.h"

enum { SHAPES_FIRST = 24, SHAPES_LAST = 105, SHAPES_HEADER = 16 };
enum { BATTLE_COUNT = ATARI_BATTLE_SPRITE_END - ATARI_BATTLE_SPRITE_FIRST };
enum { BATTLE_RECORD_HEADER = 8, BATTLE_MAX_VARIANTS = 12 };

static uint16 AtariBattleSprites_Variants(bool local, bool mono)
{
	return (local ? 6 : 1) * (mono ? 2 : 1);
}

/* Keep native words intact while dropping transparent outer columns and rows. */
static uint16 AtariBattleSprites_CropColumns(const uint8 *record)
{
	return record[6] ? ((record[6] + 15) >> 4) - (record[4] >> 4) : 1;
}

static uint16 AtariBattleSprites_CropRows(const uint8 *record)
{
	return record[6] ? record[7] - record[5] : 1;
}

static const char *AtariShapes_Name(bool mono) { return mono ? "SHAPES.PMS" : "SHAPES.PCS"; }
static const char *AtariBattleSprites_Name(bool mono) { return mono ? "UNITS.PMS" : "UNITS.PCS"; }

const uint8 g_atariMentatPositions[6][8] = {
	{32,88,32,104,0,0,128,104},
	{40,80,40,96,72,152,128,128},
	{16,80,16,96,88,144,128,128},
	{0}, {0},
	{64,80,56,96,0,0,0,0}
};
static const char *const s_mentatPortraits[] = {
	"MENSHPH.SHP", "MENSHPA.SHP", "MENSHPO.SHP",
	"MENSHPM.SHP", "MENSHPM.SHP", "MENSHPM.SHP"
};

static void AtariMentatSprites_Name(char name[13], const char *source, bool bene, bool mono)
{
	/* The original extension distinguishes localized controls. */
	snprintf(name, 13, "%.6s%c%c.P%c%c", source, source[6] == '.' ? source[7] : source[6],
	    source[6] == '.' ? source[8] : 'P', mono ? 'M' : 'C', bene ? 'B' : 'G');
}

#ifndef ATARI_WSA_INSTALLER
static uint8 *s_mentatControls, *s_mentatPortrait;
static uint16 s_mentatPortraitFirst;

static uint8 *AtariMentatSprites_Read(const char *source, bool bene, uint16 count)
{
	bool mono = Video_Atari_Mono();
	char name[13];
	VideoAtariPlanarCacheInfo mode;
	AtariMentatSprites_Name(name, source, bene, mono);
	AtariAsset file = AtariAsset_Open(name, mono);
	if (file == ATARI_ASSET_INVALID) {
		Warning("Missing %s; rerun INSTALL\n", name);
		return NULL;
	}
	long length = AtariAsset_Size(file);
	uint32 next = 8 + 4 * count;
	uint8 *bank = NULL;
	if (length < (long)next || length > 160000) {
		AtariAsset_Close(file);
		goto invalid;
	}
	bank = malloc(length);
	if (bank == NULL) {
		AtariAsset_Close(file);
		Warning("Mentat sprites: out of ST RAM for %s (%ld bytes)\n", name, length);
		return NULL;
	}
	bool ok = AtariAsset_Read(bank, 1, length, file) == (size_t)length;
	AtariAsset_Close(file);
	if (!ok) {
		free(bank);
		Warning("Mentat sprites: cannot read %s (%ld bytes)\n", name, length);
		return NULL;
	}
	Video_Atari_GetPlanarCacheInfo(&mode);
	if (memcmp(bank, "MSB1", 4) != 0 || READ_BE_UINT32(bank + 4) != mode.format) goto invalid;
	for (uint16 i = 0; i < count; i++) {
		uint32 offset = READ_BE_UINT32(bank + 8 + 4 * i);
		if (offset == 0) continue;
		if (offset != next || offset > (uint32)length - 4) goto invalid;
		uint8 *r = bank + offset;
		if (!r[0] || !r[1] || r[1] > 200 || r[3] > 15 ||
		    r[2] != (r[0] + r[3] + 15) / 16) goto invalid;
		uint16 words = (uint16)r[1] * r[2] * 5;
		next = offset + 4 + (uint32)words * 2;
		if (next > (uint32)length) goto invalid;
#if __BYTE_ORDER != __BIG_ENDIAN
		uint16 *pixels = (uint16 *)(r + 4);
		for (uint16 j = 0; j < words; j++) pixels[j] = BETOH16(pixels[j]);
#endif
	}
	if (next == (uint32)length) return bank;
invalid:
	free(bank);
	Warning("Invalid %s; rerun INSTALL\n", name);
	return NULL;
}

void AtariMentatSprites_Free(void)
{
	free(s_mentatControls);
	free(s_mentatPortrait);
	s_mentatControls = s_mentatPortrait = NULL;
}

bool AtariMentatSprites_Load(const char *controls, uint8 house)
{
	assert(house < HOUSE_MAX && s_mentatControls == NULL);
	const bool bene = house == HOUSE_MERCENARY;
	ATARI_PACK_ADD(ATARI_PACK_BIT(ATARI_PACK_MENTAT));
	s_mentatControls = AtariMentatSprites_Read(controls, bene, ATARI_MENTAT_CONTROL_COUNT);
	if (s_mentatControls != NULL)
		s_mentatPortrait = AtariMentatSprites_Read(s_mentatPortraits[house], bene, ATARI_MENTAT_PORTRAIT_COUNT);
	ATARI_PACK_END();
	s_mentatPortraitFirst = ATARI_MENTAT_PORTRAIT_FIRST + house * ATARI_MENTAT_PORTRAIT_COUNT;
	if (s_mentatPortrait != NULL) return true;
	AtariMentatSprites_Free();
	return false;
}

bool AtariMentatSprites_Get(uint16 id, AtariShape *shape)
{
	const uint8 *bank;
	if (id >= ATARI_MENTAT_CONTROL_FIRST && id < ATARI_MENTAT_PORTRAIT_FIRST) {
		bank = s_mentatControls;
		id -= ATARI_MENTAT_CONTROL_FIRST;
	} else if (id >= s_mentatPortraitFirst && id < s_mentatPortraitFirst + ATARI_MENTAT_PORTRAIT_COUNT) {
		bank = s_mentatPortrait;
		id -= s_mentatPortraitFirst;
	} else return false;
	if (bank == NULL) return false;
	uint32 offset = READ_BE_UINT32(bank + 8 + 4 * id);
	if (offset == 0) return false;
	const uint8 *r = bank + offset;
	const uint16 *pixels = (const uint16 *)(r + 4);
	*shape = (AtariShape){pixels, pixels + (uint16)r[1] * r[2] * 4,
	    r[2] * 16, r[1], r[0], false};
	return true;
}
#endif

#ifdef ATARI_WSA_INSTALLER
#include "../codec/format80.h"
#include "../sprites.h"

static bool AtariShapes_Decode(const uint8 *src, uint32 length, uint16 w, uint16 h,
	uint8 *chunky, uint16 *masks, uint8 *decoded)
{
	uint16 flags = READ_LE_UINT16(src), count = READ_LE_UINT16(src + 8);
	uint16 header = flags & 1 ? 26 : 10, stride = masks != NULL ? (w + 15) & ~15 : w;
	const uint8 *data = src + header, *end;

	if (header >= length || count > SPRITE_DECODE_BUFFER_SIZE) return false;
	if (!(flags & 2)) {
		count = Format80_Decode(decoded, data, count);
		data = decoded;
	} else if (count > length - header) return false;
	end = data + count;
	for (uint16 y = 0; y < h; y++) {
		for (uint16 x = 0; x < w;) {
			uint8 colour;
			if (data == end) return false;
			colour = *data++;
			if (colour == 0) {
				if (data == end || *data == 0 || *data > w - x) return false;
				x += *data++;
			} else {
				if ((flags & 1) && colour >= 16) return false;
				chunky[y * stride + x] = (flags & 1) ? src[10 + colour] : colour;
				if (masks != NULL) masks[y * (stride / 16) + x / 16] |= 0x8000u >> (x & 15);
				x++;
			}
		}
	}
	return true;
}

static const uint8 *AtariUI_ShpRecord(const uint8 *shp, uint32 length, uint16 count, uint16 slot)
{
	bool wide;
	uint32 end, pos;
	uint16 size;

	if (shp == NULL || length < 6 || READ_LE_UINT16(shp) != count || slot >= count)
		return NULL;
	wide = READ_LE_UINT32(shp + 2) == 4 + 4u * count;
	end = 2 + count * (wide ? 4u : 2u);
	if (length < end) return NULL;
	pos = wide ? READ_LE_UINT32(shp + 2 + 4 * slot) : (uint32)READ_LE_UINT16(shp + 2 + 2 * slot);
	if (pos < end || pos > length || length - pos < (wide ? 12u : 10u)) return NULL;
	if (wide) pos += 2;
	size = READ_LE_UINT16(shp + pos + 6);
	if (size <= ((shp[pos] & 1) ? 26 : 10) || size > length - pos) return NULL;
	return shp + pos;
}

static bool AtariUI_WriteRecord(FILE *out, const uint8 *src, uint8 *index, uint8 *decoded)
{
	uint8 header[26], padding[3] = {0};
	uint16 head, payload, packed, bytes;
	long pos = ftell(out);

	if (src == NULL || pos < 0 || pos > 65535) return false;
	head = (src[0] & 1) ? 26 : 10;
	packed = READ_LE_UINT16(src + 6);
	payload = READ_LE_UINT16(src + 8);
	if (payload == 0 || payload > SPRITE_DECODE_BUFFER_SIZE) return false;
	if (src[0] & 2) {
		if (payload > packed - head) return false;
	} else if (Format80_Decode(decoded, src + head, payload) != payload) return false;
	bytes = head + payload;
	memcpy(header, src, head);
	header[0] |= 2;
	WRITE_LE_UINT16(header + 6, bytes);
	WRITE_LE_UINT16(index, pos);
	uint16 pad = (4 - (bytes & 3)) & 3;
	return fwrite(header, 1, head, out) == head &&
	    fwrite((src[0] & 2) ? src + head : decoded, 1, payload, out) == payload &&
	    fwrite(padding, 1, pad, out) == pad;
}

static uint8 *AtariUI_ReadShp(const char *name, uint32 *length)
{
	uint8 file = File_Open(name, FILE_MODE_READ), *shp = NULL;
	if (file == FILE_INVALID) return NULL;
	*length = File_GetSize(file);
	shp = malloc(*length);
	if (shp != NULL && File_Read(file, shp, *length) != *length) {
		free(shp);
		shp = NULL;
	}
	File_Close(file);
	return shp;
}

bool AtariUI_InstallButtons(const char *source)
{
	uint8 table[4 + 2 * ATARI_UI_BUTTON_COUNT + 2] = {'S', 'R', 'B', '1'};
	char name[13];
	uint32 length;
	uint8 *shp = AtariUI_ReadShp(source, &length);
	uint8 *decoded = malloc(SPRITE_DECODE_BUFFER_SIZE);
	FILE *out = NULL;
	bool ok = false;

	AtariUI_ButtonBankName(source, name);
	if (shp == NULL || decoded == NULL) goto done;
	out = AtariPack_InstallOpen(name);
	if (out == NULL || fwrite(table, 1, sizeof(table), out) != sizeof(table)) goto done;
	for (uint16 i = 0; i < ATARI_UI_BUTTON_COUNT; i++)
		if (!AtariUI_WriteRecord(out, AtariUI_ShpRecord(shp, length, ATARI_UI_BUTTON_COUNT, i),
		    table + 4 + i * 2, decoded)) goto done;
	ok = fseek(out, 0, SEEK_SET) == 0 && fwrite(table, 1, sizeof(table), out) == sizeof(table);
done:
	if (out != NULL) ok = AtariPack_InstallClose(name, out, ok);
	free(decoded);
	free(shp);
	return ok;
}

bool AtariUI_Install(void)
{
	uint8 table[ATARI_UI_TABLE] = {'S', 'R', 'B', '1'};
	uint32 length, arrowLength;
	uint8 *shp = AtariUI_ReadShp("SHAPES.SHP", &length);
	uint8 *arrows = AtariUI_ReadShp("ARROWS.SHP", &arrowLength);
	uint8 *decoded = malloc(SPRITE_DECODE_BUFFER_SIZE);
	FILE *out = NULL;
	bool ok = false;
	uint16 count;

	if (shp == NULL || arrows == NULL || decoded == NULL || length < 6) goto done;
	count = READ_LE_UINT16(shp);
	if (count != 99 && count != 103) goto done;
	out = AtariPack_InstallOpen(ATARI_UI_BANK_NAME);
	if (out == NULL || fwrite(table, 1, sizeof(table), out) != sizeof(table)) goto done;
	for (uint16 i = 0; i <= ATARI_CREDITS_GLYPHS; i++) {
		uint8 pixels[256 * ATARI_CREDITS_HEIGHT] = {0};
		uint16 width = i == 0 ? ATARI_CREDITS_WIDTH : ATARI_CREDITS_GLYPH;
		uint16 height = i == 0 ? ATARI_CREDITS_HEIGHT : ATARI_CREDITS_GLYPH;
		const uint8 *src = AtariUI_ShpRecord(shp, length, count, i);
		uint16 w, h;

		if (src == NULL) goto done;
		w = READ_LE_UINT16(src + 3);
		h = src[2];
		if (w < width || w > 256 || h != height || (i != 0 && w != width) ||
		    !AtariShapes_Decode(src, READ_LE_UINT16(src + 6), w, h, pixels, NULL, decoded))
			goto done;
		for (uint16 y = 0; y < height; y++) {
			const uint8 *row = pixels + y * w;
			if (memchr(row, 0, width) != NULL || fwrite(row, 1, width, out) != width) goto done;
		}
	}
	for (uint16 i = 0; i < ATARI_UI_COUNT; i++) {
		const uint8 *src;
		if (i < ATARI_UI_SCROLL_COUNT) {
			src = AtariUI_ShpRecord(shp, length, count, 59 - 12 + i);
		} else if (i < ATARI_UI_SCROLL_COUNT + ATARI_UI_ARROW_COUNT) {
			src = AtariUI_ShpRecord(arrows, arrowLength, ATARI_UI_ARROW_COUNT, i - ATARI_UI_SCROLL_COUNT);
		} else {
			if (count != 103) break;
			src = AtariUI_ShpRecord(shp, length, count, 94 + i - ATARI_UI_SCROLL_COUNT - ATARI_UI_ARROW_COUNT);
		}
		if (!AtariUI_WriteRecord(out, src, table + 4 + i * 2, decoded)) goto done;
	}
	ok = fseek(out, 0, SEEK_SET) == 0 && fwrite(table, 1, sizeof(table), out) == sizeof(table);
done:
	if (out != NULL) ok = AtariPack_InstallClose(ATARI_UI_BANK_NAME, out, ok);
	free(decoded);
	free(arrows);
	free(shp);
	return ok;
}

bool AtariPieces_Install(void)
{
	uint8 index[ATARI_PIECES_HEADER] = {'P', 'R', 'B', '1'};
	uint8 *shp = NULL, *decoded = NULL, *record = NULL;
	FILE *out = NULL;
	uint32 length, tableEnd, offset = sizeof(index);
	bool wide, ok = false;
	uint8 file = File_Open("PIECES.SHP", FILE_MODE_READ);

	if (file == FILE_INVALID) return false;
	length = File_GetSize(file);
	shp = malloc(length);
	decoded = malloc(SPRITE_DECODE_BUFFER_SIZE);
	if (shp == NULL || decoded == NULL || length < 6 ||
	    File_Read(file, shp, length) != length || READ_LE_UINT16(shp) != ATARI_PIECES_COUNT) goto done;
	wide = READ_LE_UINT32(shp + 2) == 4 + 4 * ATARI_PIECES_COUNT;
	tableEnd = 2 + ATARI_PIECES_COUNT * (wide ? 4 : 2);
	if (length < tableEnd) goto done;

	out = AtariPack_InstallOpen(ATARI_PIECES_BANK_NAME);
	if (out == NULL || fwrite(index, 1, sizeof(index), out) != sizeof(index)) goto done;
	for (uint16 i = 0; i < ATARI_PIECES_COUNT; i++) {
		uint32 pos = wide ? READ_LE_UINT32(shp + 2 + 4 * i) : (uint32)READ_LE_UINT16(shp + 2 + 2 * i);
		uint16 w, h, size;
		uint32 bytes;
		if (!pos) continue;
		if (pos < tableEnd || pos > length || length - pos < (wide ? 12u : 10u)) goto done;
		if (wide) pos += 2;
		w = READ_LE_UINT16(shp + pos + 3);
		h = shp[pos + 2];
		size = READ_LE_UINT16(shp + pos + 6);
		if (!w || w > 255 || !h || h > SCREEN_HEIGHT || size < 10 || size > length - pos) goto done;

		bytes = (4 + (uint32)w * h + 3) & ~3UL;
		record = calloc(1, bytes);
		if (record == NULL ||
		    !AtariShapes_Decode(shp + pos, size, w, h, record + 4, NULL, decoded)) goto done;
		record[0] = w;
		record[1] = h;
		uint32 diskOffset = HTOLE32(offset);
		memcpy(index + 4 + i * 4, &diskOffset, sizeof(diskOffset));
		if (fwrite(record, 1, bytes, out) != bytes) goto done;
		offset += bytes;
		free(record);
		record = NULL;
	}
	ok = fseek(out, 0, SEEK_SET) == 0 && fwrite(index, 1, sizeof(index), out) == sizeof(index);
done:
	if (out != NULL) ok = AtariPack_InstallClose(ATARI_PIECES_BANK_NAME, out, ok);
	free(record);
	free(decoded);
	free(shp);
	File_Close(file);
	return ok;
}

bool AtariCursor_Install(void)
{
	uint8 bank[ATARI_CURSOR_BANK_MAX] = {'M', 'C', 'B', '1'};
	uint8 file, *shp = NULL, *decoded = NULL;
	uint16 used = ATARI_CURSOR_BANK_HEADER;
	uint32 length;
	bool wide, ok = false;
	FILE *out;

	if (!File_Exists("MOUSE.SHP")) return false;
	file = File_Open("MOUSE.SHP", FILE_MODE_READ);
	if (file == FILE_INVALID) return false;
	length = File_GetSize(file);
	shp = malloc(length);
	decoded = malloc(SPRITE_DECODE_BUFFER_SIZE);
	if (shp == NULL || decoded == NULL || length < 6 ||
	    File_Read(file, shp, length) != length || READ_LE_UINT16(shp) != ATARI_CURSOR_COUNT) goto done;
	wide = READ_LE_UINT32(shp + 2) == 4 + 4 * ATARI_CURSOR_COUNT;
	if (length < 2u + ATARI_CURSOR_COUNT * (wide ? 4u : 2u)) goto done;

	for (uint16 i = 0; i < ATARI_CURSOR_COUNT; i++) {
		uint8 pixels[ATARI_CURSOR_EDGE * ATARI_CURSOR_EDGE] = {0};
		uint16 masks[ATARI_CURSOR_EDGE] = {0};
		uint32 pos = wide ? READ_LE_UINT32(shp + 2 + i * 4) : (uint32)READ_LE_UINT16(shp + 2 + i * 2);
		uint16 w, h, size, x0, y0, x1 = 0, y1 = 0;
		uint8 *record = bank + used;

		if (pos < 2u + ATARI_CURSOR_COUNT * (wide ? 4u : 2u) ||
		    pos > length || length - pos < (wide ? 12u : 10u)) goto done;
		if (wide) pos += 2;
		w = READ_LE_UINT16(shp + pos + 3);
		h = shp[pos + 2];
		size = READ_LE_UINT16(shp + pos + 6);
		if (w == 0 || w > ATARI_CURSOR_EDGE || h == 0 || h > ATARI_CURSOR_EDGE ||
		    size < 10 || size > length - pos ||
		    !AtariShapes_Decode(shp + pos, size, w, h, pixels, masks, decoded)) goto done;
		x0 = w;
		y0 = h;
		for (uint16 y = 0; y < h; y++) {
			for (uint16 x = 0; x < w; x++) {
				if (pixels[y * ATARI_CURSOR_EDGE + x] == 0) continue;
				if (x < x0) x0 = x;
				if (y < y0) y0 = y;
				if (x >= x1) x1 = x + 1;
				if (y >= y1) y1 = y + 1;
			}
		}
		if (x0 == w) goto done;
		WRITE_LE_UINT16(bank + 4 + 2 * i, used);
		record[0] = x1 - x0;
		record[1] = y1 - y0;
		record[2] = x0;
		record[3] = y0;
		for (uint16 y = y0; y < y1; y++)
			memcpy(record + 4 + (y - y0) * record[0], pixels + y * ATARI_CURSOR_EDGE + x0, record[0]);
		used += (4 + record[0] * record[1] + 3) & ~3;
	}

	out = AtariPack_InstallOpen(ATARI_CURSOR_BANK_NAME);
	if (out != NULL)
		ok = AtariPack_InstallClose(ATARI_CURSOR_BANK_NAME, out, fwrite(bank, 1, used, out) == used);
done:
	free(decoded);
	free(shp);
	File_Close(file);
	return ok;
}

static bool AtariMentatSprites_Write(const char *source, uint8 house, bool controls,
    const uint8 *palette, bool mono, bool whiteIsOne, uint8 *decoded)
{
	char name[13];
	uint8 file = FILE_INVALID, *shp = NULL, *chunky = NULL;
	uint16 *pixels = NULL;
	uint16 count = controls ? ATARI_MENTAT_CONTROL_COUNT : ATARI_MENTAT_PORTRAIT_COUNT;
	uint8 header[8] = {'M','S','B','1'};
	uint32 offsets[ATARI_MENTAT_PORTRAIT_COUNT] = {0};
	VideoAtariPlanarCacheInfo mode;
	FILE *out = NULL;
	bool ok = false;
	uint32 length;

	if (palette == NULL) return false;
	AtariMentatSprites_Name(name, source, house == HOUSE_MERCENARY, mono);
	Video_Atari_SetOfflinePlanarPalette(palette, mono, whiteIsOne);
	Video_Atari_GetPlanarCacheInfo(&mode);
	uint32 format = HTOBE32(mode.format);
	memcpy(header + 4, &format, 4);
	file = File_Open(source, FILE_MODE_READ);
	if (file == FILE_INVALID) goto done;
	length = File_GetSize(file);
	shp = malloc(length);
	if (shp == NULL || length < 6 || File_Read(file, shp, length) != length ||
	    READ_LE_UINT16(shp) != count) goto done;
	bool wide = READ_LE_UINT32(shp + 2) == 4 + (uint32)count * 4;
	uint32 tableEnd = 2 + (uint32)count * (wide ? 4 : 2);
	if (length < tableEnd) goto done;
	out = AtariPack_InstallOpen(name);
	if (out == NULL || fwrite(header, 1, sizeof(header), out) != sizeof(header) ||
	    fwrite(offsets, 4, count, out) != count) goto done;
	for (uint16 i = 0; i < count; i++) {
		uint32 pos = wide ? READ_LE_UINT32(shp + 2 + 4 * i) : READ_LE_UINT16(shp + 2 + 2 * i);
		if (pos == 0) continue;
		if (pos > length || length - pos < (wide ? 12 : 10)) goto done;
		if (wide) pos += 2;
		if (pos < tableEnd) goto done;
		uint16 w = READ_LE_UINT16(shp + pos + 3), h = shp[pos + 2], size = READ_LE_UINT16(shp + pos + 6);
		const uint8 *xy = g_atariMentatPositions[house];
		uint16 phase = controls ? AtariMentatSprites_ControlPhase(i) :
		    xy[i < 5 ? 0 : i < 10 ? 2 : i == 10 ? 6 : 4] & 15;
		uint16 stride = (w + phase + 15) & ~15, cells = (stride / 16) * h;
		if (!w || w > 255 || !h || h > 200 || size < 10 || size > length - pos) goto done;
		chunky = calloc((size_t)stride, h);
		pixels = malloc((size_t)cells * 5 * sizeof(*pixels));
		if (chunky == NULL || pixels == NULL) goto done;
		/* Decode at the sprite's own origin, then place it at its screen phase. */
		uint16 srcStride = (w + 15) & ~15;
		uint16 *opacity = pixels + cells * 4;
		memset(opacity, 0, cells * sizeof(*opacity));
		if (!AtariShapes_Decode(shp + pos, size, w, h, chunky, opacity, decoded)) goto done;
		memset(opacity, 0, cells * sizeof(*opacity));
		for (uint16 y = h; y-- != 0;) {
			uint8 *row = chunky + (size_t)y * stride;
			memmove(row + phase, chunky + (size_t)y * srcStride, w);
			memset(row, 0, phase);
			memset(row + phase + w, 0, stride - phase - w);
			for (uint16 x = 0; x < w; x++) {
				uint8 colour = row[phase + x];
				if (controls && colour >= 0x90 && colour <= 0x96) goto done;
				if (colour != 0) opacity[y * (stride / 16) + (x + phase) / 16] |= 0x8000u >> ((x + phase) & 15);
			}
		}
		const AtariDitherSource image = {chunky, stride, h, stride, -(int16)phase, 0, 1, 1};
		Video_Atari_PreparePlanar(&image, NULL, pixels);
		for (uint16 j = 0; j < cells * 5; j++) pixels[j] = HTOBE16(pixels[j]);
		long start = ftell(out);
		uint8 record[4] = {w, h, stride / 16, phase};
		if (start < 0 || fwrite(record, 1, sizeof(record), out) != sizeof(record) ||
		    fwrite(pixels, 2, cells * 5, out) != cells * 5) goto done;
		offsets[i] = HTOBE32((uint32)start);
		free(chunky);
		free(pixels);
		chunky = NULL;
		pixels = NULL;
	}
	ok = fseek(out, sizeof(header), SEEK_SET) == 0 && fwrite(offsets, 4, count, out) == count;
done:
	if (file != FILE_INVALID) File_Close(file);
	free(shp);
	free(chunky);
	free(pixels);
	if (out != NULL) ok = AtariPack_InstallClose(name, out, ok);
	if (!ok) Warning("Cannot prepare Mentat sprites from %s\n", source);
	return ok;
}

bool AtariMentatSprites_Install(const uint8 *game, const uint8 *bene, bool mono, bool whiteIsOne)
{
	static const char *const controls[] = {
		"MENTAT.ENG", "MENTAT.FRE", "MENTAT.GER", "MENTAT.ITA", "MENTAT.SPA", "MENTAT.SHP"
	};
	uint8 *decoded = malloc(SPRITE_DECODE_BUFFER_SIZE);
	bool found = false, ok = decoded != NULL;

	for (uint16 i = 0; ok && i < sizeof(controls) / sizeof(*controls); i++) {
		if (!File_Exists(controls[i])) continue;
		found = true;
		ok = AtariMentatSprites_Write(controls[i], HOUSE_HARKONNEN, true, game, mono, whiteIsOne, decoded) &&
		    AtariMentatSprites_Write(controls[i], HOUSE_MERCENARY, true, bene, mono, whiteIsOne, decoded);
	}
	for (uint16 house = HOUSE_HARKONNEN; ok && house <= HOUSE_MERCENARY; house++) {
		if (house > HOUSE_ORDOS && house != HOUSE_MERCENARY) continue;
		ok = AtariMentatSprites_Write(s_mentatPortraits[house], house, false,
		    house == HOUSE_MERCENARY ? bene : game, mono, whiteIsOne, decoded);
	}
	free(decoded);
	return ok && found;
}

bool AtariShapes_Install(const uint8 *palette, bool mono, bool whiteIsOne)
{
	const char *name = AtariShapes_Name(mono);
	VideoAtariPlanarCacheInfo mode;
	uint8 header[SHAPES_HEADER] = {'S', 'H', 'B', '2'};
	uint8 *shp = NULL, *decoded = NULL;
	FILE *out = NULL;
	bool ok = false, wide;
	uint32 length, bytes = SHAPES_HEADER;
	uint16 count;
	uint8 f = FILE_INVALID;

	if (!File_Exists("SHAPES.SHP")) goto done;
	f = File_Open("SHAPES.SHP", FILE_MODE_READ);
	length = File_GetSize(f);
	shp = malloc(length);
	decoded = malloc(SPRITE_DECODE_BUFFER_SIZE);
	if (shp == NULL || decoded == NULL || length < 6 || File_Read(f, shp, length) != length) goto done;
	count = READ_LE_UINT16(shp);
	if (count != 99 && count != 103) goto done;
	wide = READ_LE_UINT32(shp + 2) == 4 + (uint32)count * 4;
	if (length < 2 + (uint32)count * (wide ? 4 : 2)) goto done;
	Video_Atari_SetOfflinePlanarPalette(palette, mono, whiteIsOne);
	Video_Atari_GetPlanarCacheInfo(&mode);
	{
		uint32 format = HTOBE32(mode.format), hash = HTOBE32(AtariTiles_PaletteHash(palette));
		memcpy(header + 4, &format, 4);
		memcpy(header + 8, &hash, 4);
	}
	out = AtariPack_InstallOpen(name);
	if (out == NULL || fwrite(header, 1, sizeof(header), out) != sizeof(header)) goto done;
	for (uint16 id = SHAPES_FIRST; id <= SHAPES_LAST; id++) {
		uint8 chunky[64 * 48] = {0}, record[4];
		uint16 bits[4 * 48 * 5] = {0};
		uint16 index = id - 12, w, h, stride, cells, size, words;
		uint32 pos;
		bool opaque;
		if (!AtariShapes_Prepared(id)) continue;
		pos = wide ? READ_LE_UINT32(shp + 2 + index * 4) : READ_LE_UINT16(shp + 2 + index * 2);
		if (pos == 0 || pos > length - 12) goto done;
		if (wide) pos += 2;
		w = READ_LE_UINT16(shp + pos + 3);
		h = shp[pos + 2];
		size = READ_LE_UINT16(shp + pos + 6);
		if (!w || w > 64 || !h || h > 48 || size < 10 || size > length - pos) goto done;
		stride = (w + 15) & ~15;
		cells = stride / 16 * h;
		if (!AtariShapes_Decode(shp + pos, size, w, h, chunky, bits + cells * 4, decoded)) goto done;
		if (AtariShapes_Radar(id)) {
			/* The mask is left-aligned to a 16-pixel group. Keep logical
			 * palette indices so radar follows the live flat pen mapping. */
			if ((w != 2 && w != 3) || h != w) goto done;
			record[0] = 16; record[1] = (uint8)h;
			record[2] = 0; record[3] = (uint8)w;
			if (fwrite(record, 1, sizeof(record), out) != sizeof(record)) goto done;
			for (uint16 y = 0; y < h; y++) {
				record[0] = bits[cells * 4 + y] >> 8;
				memcpy(record + 1, chunky + y * stride, 3);
				if (fwrite(record, 1, sizeof(record), out) != sizeof(record)) goto done;
			}
			bytes += 4 + 4 * h;
			continue;
		}
		opaque = w == 32 && h == 24 && ((id >= 28 && id <= 30) || id >= 65);
		if (id >= 24 && id <= 26 && w == (id == 24 ? 5 : 8) && h == w)
			for (uint16 i = 0; i < cells; i++) bits[cells * 4 + i] = 0xffffu << (16 - w);
		Video_Atari_EncodePlanar(chunky, bits, stride, h);
		record[0] = (uint8)stride; record[1] = (uint8)h;
		record[2] = opaque; record[3] = (uint8)w;
		words = cells * (opaque ? 4 : 5);
		for (uint16 i = 0; i < words; i++) bits[i] = HTOBE16(bits[i]);
		if (fwrite(record, 1, sizeof(record), out) != sizeof(record) ||
		    fwrite(bits, 2, words, out) != words) goto done;
		bytes += sizeof(record) + words * 2;
	}
	ok = true;
	printf("%lu B prepared; ", (unsigned long)bytes);
done:
	File_Close(f);
	free(decoded);
	free(shp);
	if (out != NULL) ok = AtariPack_InstallClose(name, out, ok);
	return ok;
}

/* Stream: word-sized control count, byte controls, even padding,
 * then aligned big-endian literals. Deltas XOR against the base image. */
static bool AtariBattleSprites_WriteWords(FILE *out, const uint16 *bits,
	const uint16 *base, uint16 words)
{
	uint8 controls[256];
	uint16 literals[256], runs = 0, count = 0;
	for (uint16 i = 0; i < words;) {
		uint16 start = i;
		bool literal = (bits[i] ^ (base != NULL ? base[i] : 0)) != 0;
		do {
			if (literal) literals[count++] = HTOBE16(bits[i] ^ (base != NULL ? base[i] : 0));
			i++;
		} while (i < words && i - start < 128 &&
		    ((bits[i] ^ (base != NULL ? base[i] : 0)) != 0) == literal);
		controls[runs++] = (uint8)((literal ? 128 : 0) | (i - start - 1));
	}
	uint16 storedRuns = HTOBE16(runs);
	return fwrite(&storedRuns, 2, 1, out) == 1 &&
	    fwrite(controls, 1, runs, out) == runs &&
	    (!(runs & 1) || fputc(0, out) != EOF) &&
	    fwrite(literals, 2, count, out) == count;
}

static void AtariBattleSprites_Crop(const uint16 *masks, uint16 w, uint16 h, uint8 crop[4])
{
	uint16 stride = (w + 15) / 16;
	uint16 left = w, top = h, right = 0, bottom = 0;

	for (uint16 y = 0; y < h; y++) {
		for (uint16 x = 0; x < w; x++) {
			if ((masks[y * stride + (x >> 4)] & (0x8000u >> (x & 15))) == 0) continue;
			if (x < left) left = x;
			if (y < top) top = y;
			if (x >= right) right = x + 1;
			bottom = y + 1;
		}
	}
	crop[0] = right ? left : 0;
	crop[1] = right ? top : 0;
	crop[2] = right;
	crop[3] = bottom;
}

static void AtariBattleSprites_Compact(uint16 *words, const uint8 *record,
    uint16 step, uint16 subrows)
{
	uint16 stride = ((record[0] + 15) >> 4) * step;
	uint16 width = AtariBattleSprites_CropColumns(record) * step;
	uint16 rows = AtariBattleSprites_CropRows(record) * subrows;
	uint16 left = (record[4] >> 4) * step, top = record[5] * subrows;

	for (uint16 y = 0; y < rows; y++)
		memmove(words + y * width, words + (top + y) * stride + left, width * sizeof(*words));
}

bool AtariBattleSprites_Install(const uint8 *palette, bool mono, bool whiteIsOne)
{
	const char *name = AtariBattleSprites_Name(mono);
	static const char *const files[] = {"UNITS2.SHP", "UNITS1.SHP", "UNITS.SHP"};
	static const uint16 counts[] = {40, 87, 117};
	VideoAtariPlanarCacheInfo mode;
	uint8 header[SHAPES_HEADER] = {'U', 'S', 'B', '4'};
	uint32 offsets[BATTLE_COUNT] = {0};
	uint16 id = 0;
	uint8 *shp = NULL, *decoded = malloc(SPRITE_DECODE_BUFFER_SIZE);
	uint8 f = FILE_INVALID;
	FILE *out = NULL;
	bool ok = false;

	if (decoded == NULL) goto done;
	Video_Atari_SetOfflinePlanarPalette(palette, mono, whiteIsOne);
	Video_Atari_GetPlanarCacheInfo(&mode);
	uint32 format = HTOBE32(mode.format), hash = HTOBE32(AtariTiles_PaletteHash(palette));
	memcpy(header + 4, &format, 4);
	memcpy(header + 8, &hash, 4);
	out = AtariPack_InstallOpen(name);
	if (out == NULL || fwrite(header, 1, sizeof(header), out) != sizeof(header) ||
	    fwrite(offsets, sizeof(offsets[0]), BATTLE_COUNT, out) != BATTLE_COUNT) goto done;
	for (uint16 bank = 0; bank < 3; bank++) {
		uint16 count = counts[bank];
		uint32 length;
		bool wide;
		if (!File_Exists(files[bank])) goto done;
		f = File_Open(files[bank], FILE_MODE_READ);
		length = File_GetSize(f);
		shp = malloc(length);
		if (shp == NULL || length < 6 || File_Read(f, shp, length) != length) goto done;
		File_Close(f);
		f = FILE_INVALID;
		wide = READ_LE_UINT32(shp + 2) == 4 + (uint32)count * 4;
		if (READ_LE_UINT16(shp) != count || length < 2 + (uint32)count * (wide ? 4 : 2)) goto done;
		for (uint16 i = 0; i < count; i++) {
			union { uint32 align; uint8 bytes[32 * 32]; } chunky = {0}, mapped;
			uint16 masks[2 * 32] = {0}, base[32 * 32 / 4], alt[32 * 32 / 4];
			uint32 pos = wide ? READ_LE_UINT32(shp + 2 + i * 4) : READ_LE_UINT16(shp + 2 + i * 2);
			uint16 w, h, stride, cells, size;
			uint8 record[BATTLE_RECORD_HEADER];
			uint16 streams[BATTLE_MAX_VARIANTS] = {0};
			if (pos == 0 || pos > length - 12) goto done;
			if (wide) pos += 2;
			w = READ_LE_UINT16(shp + pos + 3);
			h = shp[pos + 2];
			size = READ_LE_UINT16(shp + pos + 6);
			if (!w || w > 32 || !h || h > 32 || size < 10 || size > length - pos) goto done;
			stride = (w + 15) & ~15;
			if (!AtariShapes_Decode(shp + pos, size, w, h, chunky.bytes, masks, decoded)) goto done;
			record[0] = w; record[1] = h; record[2] = shp[pos] & 1; record[3] = 0;
			AtariBattleSprites_Crop(masks, w, h, record + 4);
			AtariBattleSprites_Compact(masks, record, 1, 1);
			cells = AtariBattleSprites_CropColumns(record) * AtariBattleSprites_CropRows(record);
			uint16 variants = AtariBattleSprites_Variants(record[2] != 0, mono);
			long recordStart = ftell(out);
			if (recordStart < 0 || fwrite(record, 1, sizeof(record), out) != sizeof(record) ||
			    fwrite(streams, 2, variants, out) != variants ||
			    !AtariBattleSprites_WriteWords(out, masks, NULL, cells)) goto done;
			offsets[id++] = HTOBE32((uint32)recordStart);
			for (uint16 contrast = 0; contrast <= mono; contrast++) {
				/* House zero and the embedded palette are identical. */
				for (uint16 house = 0; house <= (record[2] ? 5 : 0); house++) {
					const AtariDitherSource source = {mapped.bytes, stride, h, stride, 0, 0, 1, 1};
					uint16 *bits = contrast == 0 && house == 0 ? base : alt;
					for (uint16 pixel = 0; pixel < stride * h; pixel++) {
						uint8 v = chunky.bytes[pixel];
						mapped.bytes[pixel] = v >= 0x90 && v <= 0x98 ? v + (house << 4) : v;
					}
					if (contrast) Video_Atari_PrepareUnitPlanar(&source, bits);
					else Video_Atari_PreparePlanar(&source, NULL, bits);
					AtariBattleSprites_Compact(bits, record, mono ? 2 : 4, mono ? 2 : 1);
					if (bits != base && memcmp(bits, base, cells * 8) == 0) continue;
					long start = ftell(out);
					if (start < recordStart || start - recordStart > UINT16_MAX) goto done;
					streams[contrast * (record[2] ? 6 : 1) + house] = HTOBE16((uint16)(start - recordStart));
					if (!AtariBattleSprites_WriteWords(out, bits, bits == base ? NULL : base, cells * 4))
						goto done;
				}
			}
			long end = ftell(out);
			if (end < 0 || fseek(out, recordStart + BATTLE_RECORD_HEADER, SEEK_SET) != 0 ||
			    fwrite(streams, 2, variants, out) != variants || fseek(out, end, SEEK_SET) != 0) goto done;
		}
		free(shp);
		shp = NULL;
	}
	printf("%ld B prepared; ", ftell(out));
	ok = fseek(out, SHAPES_HEADER, SEEK_SET) == 0 &&
	    fwrite(offsets, sizeof(offsets[0]), BATTLE_COUNT, out) == BATTLE_COUNT;
done:
	File_Close(f);
	free(decoded);
	free(shp);
	if (out != NULL) ok = AtariPack_InstallClose(name, out, ok);
	return ok;
}
#else
static uint8 *s_shapesBank;
static uint16 s_shapesOffsets[SHAPES_LAST - SHAPES_FIRST + 1];
static uint16 s_shapesOpaque[48];
static uint8 *s_battleSprites;
static bool s_battleMono;

static inline uint16 AtariBattleSprites_Word(const uint8 *p)
{
	return BETOH16(*(const uint16 *)p);
}

static inline uint32 AtariBattleSprites_Offset(const uint8 *bank, uint16 index)
{
	const uint32 *offsets = (const uint32 *)(bank + SHAPES_HEADER);
	return BETOH32(offsets[index]);
}

static const uint8 *AtariBattleSprites_CheckStream(const uint8 *p, const uint8 *end, uint16 words)
{
	if (end - p < 2) return NULL;
	uint16 runs = AtariBattleSprites_Word(p), padded = (runs + 1u) & ~1u;
	p += 2;
	if (runs > words || end - p < padded) return NULL;
	uint16 literals = 0;
	for (uint16 i = 0; i < runs; i++) {
		uint8 code = p[i];
		uint16 n = (code & 127) + 1;
		if (n > words) return NULL;
		words -= n;
		if (code & 128) literals += n;
	}
	p += padded;
	return words == 0 && end - p >= literals * 2 ? p + literals * 2 : NULL;
}

bool AtariBattleSprites_Load(void)
{
	if (s_battleSprites != NULL) return true;
	bool mono = Video_Atari_Mono();
	const char *name = AtariBattleSprites_Name(mono);
	AtariAsset f = AtariAsset_Open(name, mono);
	uint8 palette[768], *bank = NULL;
	VideoAtariPlanarCacheInfo mode;
	if (f == ATARI_ASSET_INVALID) goto fail;
	long size = AtariAsset_Size(f);
	if (size <= SHAPES_HEADER + BATTLE_COUNT * 4 || size > 1024L * 1024) goto fail;
	bank = malloc(size);
	if (bank == NULL || AtariAsset_Read(bank, 1, size, f) != (size_t)size) goto fail;
	Video_Atari_GetPlanarCacheInfo(&mode);
	if (memcmp(bank, "USB4", 4) != 0 || READ_BE_UINT32(bank + 4) != mode.format ||
	    !File_Exists("IBM.PAL") || File_ReadBlockFile("IBM.PAL", palette, sizeof(palette)) != sizeof(palette) ||
	    READ_BE_UINT32(bank + 8) != AtariTiles_PaletteHash(palette)) goto fail;
	const uint8 *p = bank + SHAPES_HEADER + BATTLE_COUNT * 4, *end = bank + size;
	for (uint16 i = 0; i < BATTLE_COUNT; i++) {
		const uint8 *record = p;
		if (AtariBattleSprites_Offset(bank, i) != (uint32)(p - bank) ||
		    end - p < BATTLE_RECORD_HEADER || p[0] == 0 || p[0] > 32 ||
		    p[1] == 0 || p[1] > 32 || p[2] > 1 || p[3] != 0 ||
		    p[6] > p[0] || p[7] > p[1] ||
		    ((p[4] >= p[6] || p[5] >= p[7]) && (p[4] | p[5] | p[6] | p[7]) != 0)) goto fail;
		uint16 cells = AtariBattleSprites_CropColumns(p) * AtariBattleSprites_CropRows(p);
		uint16 variants = AtariBattleSprites_Variants(p[2] != 0, mono);
		const uint8 *streams = p + BATTLE_RECORD_HEADER;
		if (end - streams < variants * 2) goto fail;
		p = AtariBattleSprites_CheckStream(streams + variants * 2, end, cells);
		if (p == NULL) goto fail;
		for (uint16 j = 0; j < variants; j++) {
			uint16 offset = AtariBattleSprites_Word(streams + j * 2);
			if (j != 0 && offset == 0) continue;
			if (offset != p - record) goto fail;
			p = AtariBattleSprites_CheckStream(p, end, cells * 4);
			if (p == NULL) goto fail;
		}
	}
	if (p != end) goto fail;
	AtariAsset_Close(f);
	s_battleMono = mono;
	s_battleSprites = bank;
	return true;
fail:
	if (f != ATARI_ASSET_INVALID) AtariAsset_Close(f);
	free(bank);
	Error("Cannot load prepared %s. Check available RAM or rerun INSTALL.TOS.\n", name);
	return false;
}

void AtariBattleSprites_Free(void)
{
	free(s_battleSprites);
	s_battleSprites = NULL;
}

const uint8 *AtariBattleSprites_Record(uint16 id)
{
	if (s_battleSprites == NULL || !AtariBattleSprites_Contains(id)) return NULL;
	return s_battleSprites + AtariBattleSprites_Offset(s_battleSprites, id - ATARI_BATTLE_SPRITE_FIRST);
}

const uint8 *AtariBattleSprites_CropRect(const uint8 *record)
{
	return record + 4;
}

static uint16 AtariBattleSprites_Reverse(uint16 word)
{
	word = ((word & 0x5555u) << 1) | ((word >> 1) & 0x5555u);
	word = ((word & 0x3333u) << 2) | ((word >> 2) & 0x3333u);
	word = ((word & 0x0f0fu) << 4) | ((word >> 4) & 0x0f0fu);
	return (word << 8) | (word >> 8);
}

static void AtariBattleSprites_ReadStream(const uint8 *p, uint16 *dst)
{
	/* All stream bounds and counts were checked when mounting the bank. */
	uint16 runs = AtariBattleSprites_Word(p);
	const uint8 *control = p + 2;
	const uint16 *literal = (const uint16 *)(control + ((runs + 1u) & ~1u));
	do {
		uint8 code = *control++;
		uint16 n = (code & 127) + 1;
		if (code & 128) {
			do {
				*dst++ ^= BETOH16(*literal++);
			} while (--n != 0);
		} else {
			dst += n;
		}
	} while (--runs != 0);
}

static void AtariBattleSprites_RestoreCanvas(uint16 *words, const uint8 *record,
    uint16 step, uint16 subrows)
{
	uint16 stride = ((record[0] + 15) >> 4) * step;
	uint16 width = AtariBattleSprites_CropColumns(record) * step;
	uint16 rows = AtariBattleSprites_CropRows(record) * subrows;
	uint16 left = (record[4] >> 4) * step, top = record[5] * subrows;
	uint16 total = record[1] * subrows * stride;
	uint16 end = total;

	if (width == stride && rows * width == total) return;
	/* Work backwards so inserted padding never overwrites unread words. */
	while (rows != 0) {
		rows--;
		uint16 start = (top + rows) * stride + left;
		memmove(words + start, words + rows * width, width * sizeof(*words));
		memset(words + start + width, 0, (end - start - width) * sizeof(*words));
		end = start;
	}
	memset(words, 0, end * sizeof(*words));
}

void AtariBattleSprites_Masks(const uint8 *record, uint16 *rows)
{
	uint16 groups = (record[0] + 15) / 16, cells = groups * record[1];
	memset(rows, 0, cells * 2);
	AtariBattleSprites_ReadStream(record + BATTLE_RECORD_HEADER +
	    AtariBattleSprites_Variants(record[2] != 0, s_battleMono) * 2, rows);
	AtariBattleSprites_RestoreCanvas(rows, record, 1, 1);
	for (uint16 y = 0; y < record[1]; y++) {
		const uint16 *src = rows + y * groups;
		uint32 bits = AtariBattleSprites_Reverse(src[groups - 1]);
		if (groups == 2) bits = (bits << 16) | AtariBattleSprites_Reverse(src[0]);
		bits <<= groups * 16 - record[0];
		for (uint16 i = groups; i != 0; i--, bits >>= 16)
			rows[cells + y * groups + i - 1] = bits;
	}
}

void AtariBattleSprites_Read(const uint8 *record, uint8 house, bool contrast,
	uint16 flags, uint16 *pixels)
{
	uint16 w = record[0], h = record[1], groups = (w + 15) / 16;
	uint16 stride = groups * 4, words = stride * h, base[32 * 32 / 4];
	uint16 houses = record[2] ? 6 : 1;
	uint16 variant = (contrast && s_battleMono ? houses : 0) + (houses > 1 && house < 6 ? house : 0);
	const uint8 *streams = record + BATTLE_RECORD_HEADER;
	uint16 *dst = (flags & 3) ? base : pixels;
	memset(dst, 0, words * 2);
	AtariBattleSprites_ReadStream(record + AtariBattleSprites_Word(streams), dst);
	if (variant != 0) {
		uint16 offset = AtariBattleSprites_Word(streams + variant * 2);
		if (offset != 0) AtariBattleSprites_ReadStream(record + offset, dst);
	}
	AtariBattleSprites_RestoreCanvas(dst, record, s_battleMono ? 2 : 4, s_battleMono ? 2 : 1);
	if (!(flags & 3)) return;
	/* Dither is anchored to source pixels. Reflect native bits (including
	 * both subpixels/subrows on mono) without remapping any colours. */
	for (uint16 y = 0; y < h; y++) {
		const uint16 *src = base + ((flags & 2) ? h - 1 - y : y) * stride;
		uint16 *out = pixels + y * stride;
		if (s_battleMono) {
			uint16 half = stride / 2;
			for (uint16 row = 0; row < 2; row++, out += half) {
				const uint16 *line = src + ((flags & 2) ? 1 - row : row) * half;
				if (!(flags & 1)) memcpy(out, line, half * 2);
				else {
					memset(out, 0, half * 2);
					for (uint16 x = 0; x < w; x++) {
						uint16 mirror = w - 1 - x;
						uint16 pair = (line[mirror / 8] >> (14 - (mirror & 7) * 2)) & 3;
						out[x / 8] |= ((pair >> 1) | ((pair & 1) << 1)) << (14 - (x & 7) * 2);
					}
				}
			}
		} else if (!(flags & 1)) {
			memcpy(out, src, stride * 2);
		} else {
			for (uint16 plane = 0; plane < 4; plane++) {
				uint32 bits = AtariBattleSprites_Reverse(src[(groups - 1) * 4 + plane]);
				if (groups == 2) bits = (bits << 16) | AtariBattleSprites_Reverse(src[plane]);
				bits <<= groups * 16 - w;
				if (groups == 2) out[plane + 4] = bits;
				out[plane] = groups == 2 ? bits >> 16 : bits;
			}
		}
	}
}

bool AtariShapes_Load(void)
{
	const bool mono = Video_Atari_Mono();
	const char *name = AtariShapes_Name(mono);
	AtariAsset f = AtariAsset_Open(name, mono);
	VideoAtariPlanarCacheInfo mode;
	uint8 palette[768], *bank = NULL;
	long size;
	uint32 pos = SHAPES_HEADER;
	bool ok = false;

	if (f == ATARI_ASSET_INVALID) goto done;
	size = AtariAsset_Size(f);
	if (size <= SHAPES_HEADER || size > 65535) goto done;
	bank = malloc(size);
	if (bank == NULL || AtariAsset_Read(bank, 1, size, f) != (size_t)size) goto done;
	Video_Atari_GetPlanarCacheInfo(&mode);
	if (memcmp(bank, "SHB2", 4) != 0 || READ_BE_UINT32(bank + 4) != mode.format ||
	    !File_Exists("IBM.PAL") || File_ReadBlockFile("IBM.PAL", palette, sizeof(palette)) != sizeof(palette) ||
	    READ_BE_UINT32(bank + 8) != AtariTiles_PaletteHash(palette)) goto done;
	for (uint16 id = SHAPES_FIRST; id <= SHAPES_LAST; id++) {
		uint16 w, h, words;
		if (!AtariShapes_Prepared(id)) continue;
		if (pos + 4 > (uint32)size) goto done;
		w = bank[pos]; h = bank[pos + 1];
		if (!w || w > 64 || (w & 15) || !h || h > 48 ||
		    bank[pos + 3] <= w - 16 || bank[pos + 3] > w ||
		    bank[pos + 2] > 1 || (bank[pos + 2] && (bank[pos + 3] != 32 || h != 24))) goto done;
		if (AtariShapes_Radar(id)) {
			if (w != 16 || (h != 2 && h != 3) || bank[pos + 3] != h ||
			    pos + 4 + 4 * h > (uint32)size) goto done;
			s_shapesOffsets[id - SHAPES_FIRST] = pos;
			pos += 4 + 4 * h;
			continue;
		}
		words = (w / 16) * h * (bank[pos + 2] ? 4 : 5);
		if (pos + 4 + words * 2 > (uint32)size) goto done;
		s_shapesOffsets[id - SHAPES_FIRST] = pos;
#if __BYTE_ORDER != __BIG_ENDIAN
		for (uint16 i = 0; i < words; i++) {
			uint16 *word = (uint16 *)(bank + pos + 4 + i * 2);
			*word = BETOH16(*word);
		}
#endif
		pos += 4 + words * 2;
	}
	if (pos != (uint32)size) goto done;
	memset(s_shapesOpaque, 0xff, sizeof(s_shapesOpaque));
	s_shapesBank = bank;
	ok = true;
done:
	if (f != ATARI_ASSET_INVALID) AtariAsset_Close(f);
	if (!ok) {
		free(bank);
		Error("Cannot load prepared %s. Check available RAM or rerun INSTALL.TOS.\n", name);
	}
	return ok;
}

void AtariShapes_Free(void)
{
	free(s_shapesBank);
	s_shapesBank = NULL;
}

bool AtariShapes_Get(uint16 id, AtariShape *shape)
{
	const uint8 *entry;
	if (s_shapesBank == NULL || !AtariShapes_Prepared(id) || AtariShapes_Radar(id)) return false;
	entry = s_shapesBank + s_shapesOffsets[id - SHAPES_FIRST];
	shape->width = entry[0];
	shape->height = entry[1];
	shape->logicalWidth = entry[3];
	shape->opaque = entry[2] != 0;
	shape->pixels = (const uint16 *)(entry + 4);
	shape->masks = shape->opaque ? s_shapesOpaque : shape->pixels + (entry[0] / 4) * entry[1];
	return true;
}

const uint8 *AtariShapes_GetRadar(uint16 id, uint16 *size)
{
	const uint8 *entry;
	if (s_shapesBank == NULL || !AtariShapes_Radar(id)) return NULL;
	entry = s_shapesBank + s_shapesOffsets[id - SHAPES_FIRST];
	*size = entry[1];
	return entry + 4;
}
#endif
#endif
