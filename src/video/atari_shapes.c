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

enum { SHAPES_FIRST = 24, SHAPES_LAST = 105, SHAPES_HEADER = 16 };
enum { BATTLE_COUNT = ATARI_BATTLE_SPRITE_END - ATARI_BATTLE_SPRITE_FIRST };

static const char *AtariShapes_Name(bool mono) { return mono ? "SHAPES.PMS" : "SHAPES.PCS"; }
static const char *AtariBattleSprites_Name(bool mono) { return mono ? "UNITS.PMS" : "UNITS.PCS"; }

#ifdef ATARI_WSA_INSTALLER
#include "../codec/format80.h"
#include "../sprites.h"

static bool AtariShapes_Decode(const uint8 *src, uint32 length, uint16 w, uint16 h,
	uint8 *chunky, uint16 *masks, uint8 *decoded)
{
	uint16 flags = READ_LE_UINT16(src), count = READ_LE_UINT16(src + 8);
	uint16 header = flags & 1 ? 26 : 10, stride = (w + 15) & ~15;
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
				masks[y * (stride / 16) + x / 16] |= 0x8000u >> (x & 15);
				x++;
			}
		}
	}
	return true;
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

/* A native word stream: low control bytes skip zeros; high bytes copy
 * literal words. Alternate images encode XOR against the embedded image. */
static bool AtariBattleSprites_WriteWords(FILE *out, const uint16 *bits,
	const uint16 *base, uint16 words)
{
	uint8 encoded[32 * 32 / 2 + 256];
	uint16 pos = 0;
	for (uint16 i = 0; i < words;) {
		uint16 start = i;
		bool literal = (bits[i] ^ (base != NULL ? base[i] : 0)) != 0;
		do {
			if (literal) {
				uint16 word = bits[i] ^ (base != NULL ? base[i] : 0);
				encoded[pos + 1 + (i - start) * 2] = word >> 8;
				encoded[pos + 2 + (i - start) * 2] = word;
			}
			i++;
		} while (i < words && i - start < 128 &&
		    ((bits[i] ^ (base != NULL ? base[i] : 0)) != 0) == literal);
		encoded[pos] = (uint8)((literal ? 128 : 0) | (i - start - 1));
		pos += 1 + (literal ? (i - start) * 2 : 0);
	}
	return fputc(pos >> 8, out) != EOF && fputc(pos & 255, out) != EOF &&
	    fwrite(encoded, 1, pos, out) == pos;
}

bool AtariBattleSprites_Install(const uint8 *palette, bool mono, bool whiteIsOne)
{
	const char *name = AtariBattleSprites_Name(mono);
	static const char *const files[] = {"UNITS2.SHP", "UNITS1.SHP", "UNITS.SHP"};
	static const uint16 counts[] = {40, 87, 117};
	VideoAtariPlanarCacheInfo mode;
	uint8 header[SHAPES_HEADER] = {'U', 'S', 'B', '1'};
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
	if (out == NULL || fwrite(header, 1, sizeof(header), out) != sizeof(header)) goto done;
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
			uint8 record[4];
			if (pos == 0 || pos > length - 12) goto done;
			if (wide) pos += 2;
			w = READ_LE_UINT16(shp + pos + 3);
			h = shp[pos + 2];
			size = READ_LE_UINT16(shp + pos + 6);
			if (!w || w > 32 || !h || h > 32 || size < 10 || size > length - pos) goto done;
			stride = (w + 15) & ~15;
			cells = stride / 16 * h;
			if (!AtariShapes_Decode(shp + pos, size, w, h, chunky.bytes, masks, decoded)) goto done;
			record[0] = w; record[1] = h; record[2] = shp[pos] & 1; record[3] = 0;
			if (fwrite(record, 1, sizeof(record), out) != sizeof(record) ||
			    !AtariBattleSprites_WriteWords(out, masks, NULL, cells)) goto done;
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
					if (!AtariBattleSprites_WriteWords(out, bits, bits == base ? NULL : base, cells * 4))
						goto done;
				}
			}
		}
		free(shp);
		shp = NULL;
	}
	printf("%ld B prepared; ", ftell(out));
	ok = true;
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
static uint32 s_battleOffsets[BATTLE_COUNT];
static bool s_battleMono;

static uint16 AtariBattleSprites_BEWord(const uint8 *p)
{
	return ((uint16)p[0] << 8) | p[1];
}

static const uint8 *AtariBattleSprites_Stream(const uint8 *in, const uint8 *end,
	uint16 *dst, uint16 words)
{
	if (end - in < 2) return NULL;
	uint16 bytes = AtariBattleSprites_BEWord(in);
	in += 2;
	if (end - in < bytes) return NULL;
	end = in + bytes;
	while (in < end) {
		uint8 code = *in++;
		uint16 n = (code & 127) + 1;
		if (n > words) return NULL;
		words -= n;
		if (!(code & 128)) {
			if (dst != NULL) dst += n;
			continue;
		}
		if (end - in < n * 2) return NULL;
		for (; n != 0; n--, in += 2)
			if (dst != NULL) *dst++ ^= AtariBattleSprites_BEWord(in);
	}
	return words == 0 ? end : NULL;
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
	if (size <= SHAPES_HEADER || size > 1024L * 1024) goto fail;
	bank = malloc(size);
	if (bank == NULL || AtariAsset_Read(bank, 1, size, f) != (size_t)size) goto fail;
	Video_Atari_GetPlanarCacheInfo(&mode);
	if (memcmp(bank, "USB1", 4) != 0 || READ_BE_UINT32(bank + 4) != mode.format ||
	    !File_Exists("IBM.PAL") || File_ReadBlockFile("IBM.PAL", palette, sizeof(palette)) != sizeof(palette) ||
	    READ_BE_UINT32(bank + 8) != AtariTiles_PaletteHash(palette)) goto fail;
	const uint8 *p = bank + SHAPES_HEADER, *end = bank + size;
	for (uint16 i = 0; i < BATTLE_COUNT; i++) {
		if (end - p < 4 || p[0] == 0 || p[0] > 32 || p[1] == 0 || p[1] > 32 ||
		    p[2] > 1 || p[3] != 0) goto fail;
		s_battleOffsets[i] = p - bank;
		uint16 cells = ((p[0] + 15) / 16) * p[1];
		uint16 variants = (p[2] != 0 ? 6 : 1) * (mono ? 2 : 1);
		p = AtariBattleSprites_Stream(p + 4, end, NULL, cells);
		if (p == NULL) goto fail;
		for (uint16 j = 0; j < variants; j++) {
			p = AtariBattleSprites_Stream(p, end, NULL, cells * 4);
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
	return s_battleSprites + s_battleOffsets[id - ATARI_BATTLE_SPRITE_FIRST];
}

static uint16 AtariBattleSprites_Reverse(uint16 word)
{
	word = ((word & 0x5555u) << 1) | ((word >> 1) & 0x5555u);
	word = ((word & 0x3333u) << 2) | ((word >> 2) & 0x3333u);
	word = ((word & 0x0f0fu) << 4) | ((word >> 4) & 0x0f0fu);
	return (word << 8) | (word >> 8);
}

static const uint8 *AtariBattleSprites_ReadStream(const uint8 *p, uint16 *dst, uint16 words)
{
	/* All stream bounds and counts were checked when mounting the bank. */
	return AtariBattleSprites_Stream(p, p + 2 + AtariBattleSprites_BEWord(p), dst, words);
}

void AtariBattleSprites_Masks(const uint8 *record, uint16 *rows)
{
	uint16 groups = (record[0] + 15) / 16, cells = groups * record[1];
	memset(rows, 0, cells * 2);
	AtariBattleSprites_ReadStream(record + 4, rows, cells);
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
	const uint8 *p = record + 4;
	p += 2 + AtariBattleSprites_BEWord(p);
	uint16 *dst = (flags & 3) ? base : pixels;
	memset(dst, 0, words * 2);
	p = AtariBattleSprites_ReadStream(p, dst, words);
	if (variant != 0) {
		for (uint16 i = 1; i < variant; i++) p += 2 + AtariBattleSprites_BEWord(p);
		AtariBattleSprites_ReadStream(p, dst, words);
	}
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
