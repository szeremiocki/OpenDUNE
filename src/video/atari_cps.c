/** @file atari_cps.c Prepared ST/STE still images. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "atari_cps.h"
#include "atari_mono.h"
#include "video.h"
#include "../file.h"
#include "../atari_pack.h"
#include "../gfx.h"
#include "../os/endian.h"
#include "../os/error.h"
#include "../os/strings.h"

enum {
	CPS_BAND_ROWS = 4,
	CPS_BAND_BYTES = SCREEN_WIDTH / 2 * CPS_BAND_ROWS,
	CPS_BAND_GROUPS = CPS_BAND_BYTES / 8,
	CPS_MASK_MAP_BYTES = (CPS_BAND_GROUPS + 7) / 8,
	CPS_VARIANTS = 3
};

enum {
	REGION_LEFT = 8, REGION_TOP = 24, REGION_WIDTH = 304, REGION_HEIGHT = 120,
	REGION_INDEX_WORDS = REGION_HEIGHT + 1, REGION_ID_SHIFT = 11,
	REGION_RUN_MASK = (1 << REGION_ID_SHIFT) - 1
};

typedef struct AtariCPSHeader {
	char magic[4];
	uint32 format;
	uint16 variants, paletteBytes;
	struct {
		uint32 offset, mapping;
		uint8 colours[32];
	} page[CPS_VARIANTS];
} AtariCPSHeader;
assert_compile(sizeof(AtariCPSHeader) == 132);

typedef struct AtariCreditsPictureHeader {
	char magic[4];
	uint32 format, mapping;
	uint16 width, height;
	uint8 colours[32];
} AtariCreditsPictureHeader;
assert_compile(sizeof(AtariCreditsPictureHeader) == 48);

void AtariCPS_SetCreditsWhite(uint8 palette[768])
{
	memset(palette + 255 * 3, 0x3f, 3);
}

bool AtariCPS_CreditsPictureName(const char *source, bool mono, char name[13])
{
	const char *suffix = strrchr(source, '.');
	size_t length;

	if (suffix == NULL || strcasecmp(suffix, ".SHP") != 0 ||
	    strncasecmp(source, "CREDIT", 6) != 0) return false;
	length = suffix - source;
	if (!((length == 7 && source[6] >= '1' && source[6] <= '9') ||
	      (length == 8 && source[6] == '1' && (source[7] == '0' || source[7] == '1')))) return false;
	memcpy(name, source, length);
	strcpy(name + length, mono ? ".CRM" : ".CRP");
	return true;
}

static uint16 AtariCPS_CreditsPhaseCount(uint16 height, bool mono)
{
	/* Only pictures that cannot reach the first aligned row need other phases. */
	if (height <= ATARI_CREDITS_PANE_HEIGHT - ((-ATARI_CREDITS_PANE_TOP) & 15)) return 1;
	return mono ? 2 : 4;
}

static uint32 AtariCPS_CreditsPhaseBytes(uint16 width, uint16 height)
{
	if (height > ATARI_CREDITS_PANE_HEIGHT) height = ATARI_CREDITS_PANE_HEIGHT;
	return (uint32)((width + 15) & ~15) / 2 * height;
}

static AtariAsset AtariCPS_OpenCreditsPicture(const char *source, uint16 *width, uint16 *height)
{
	AtariCreditsPictureHeader header;
	VideoAtariPlanarCacheInfo native;
	uint16 w, h;
	char name[13];
	AtariAsset file;

	if (!AtariCPS_CreditsPictureName(source, Video_Atari_Mono(), name)) return ATARI_ASSET_INVALID;
	file = AtariAsset_Open(name, Video_Atari_Mono());
	if (file == ATARI_ASSET_INVALID) return ATARI_ASSET_INVALID;
	if (AtariAsset_Read(&header, sizeof(header), 1, file) != 1) goto done;
	Video_Atari_GetPlanarCacheInfo(&native);
	w = BETOH16(header.width);
	h = BETOH16(header.height);
	if (memcmp(header.magic, "CRP1", 4) != 0 || BETOH32(header.format) != native.format ||
	    w == 0 || w > 255 || h == 0 || h > 255 ||
	    BETOH32(header.mapping) != Video_Atari_PlanarMappingHash(header.colours)) goto done;
	if (AtariAsset_Size(file) != (long)(sizeof(header) + AtariCPS_CreditsPhaseBytes(w, h) *
	        AtariCPS_CreditsPhaseCount(h, Video_Atari_Mono())) ||
	    !AtariAsset_Seek(file, sizeof(header), SEEK_SET)) goto done;
	*width = w;
	*height = h;
	return file;
done:
	AtariAsset_Close(file);
	return ATARI_ASSET_INVALID;
}

bool AtariCPS_CreditsPictureSize(const char *source, uint16 *width, uint16 *height)
{
	AtariAsset file = AtariCPS_OpenCreditsPicture(source, width, height);
	if (file == ATARI_ASSET_INVALID) return false;
	AtariAsset_Close(file);
	return true;
}

/* dst points at the aligned picture position in the retained credits background. */
bool AtariCPS_LoadCreditsPicture(const char *source, uint16 *dst, uint16 stride,
    uint16 width, uint16 height, uint16 originY)
{
	uint16 w, h;
	AtariAsset file = AtariCPS_OpenCreditsPicture(source, &w, &h);
	bool mono = Video_Atari_Mono(), ok = false;
	uint16 words = width / (mono ? 8 : 4), rows = height * (mono ? 2 : 1);
	uint16 step = stride / (mono ? 2 : 1);

	if (file == ATARI_ASSET_INVALID) return false;
	if (width != ((w + 15) & ~15) || height > h || height > ATARI_CREDITS_PANE_HEIGHT ||
	    stride < width / 4) goto done;
	if (!AtariAsset_Seek(file, (originY & (AtariCPS_CreditsPhaseCount(h, mono) - 1)) *
	    AtariCPS_CreditsPhaseBytes(w, h), SEEK_CUR)) goto done;
	for (uint16 row = 0; row < rows; row++) {
		uint16 *line = dst + (uint32)row * step;
		if (AtariAsset_Read(line, sizeof(*line), words, file) != words) goto done;
#if __BYTE_ORDER != __BIG_ENDIAN
		for (uint16 i = 0; i < words; i++) line[i] = BETOH16(line[i]);
#endif
	}
	ok = true;
done:
	AtariAsset_Close(file);
	return ok;
}

/* Preserve the source basename and distinguish localized files in the extension. */
bool AtariCPS_Name(const char *source, bool mono, char name[13])
{
	const char *suffix = strrchr(source, '.');
	size_t length;
	char language;

	if (suffix == NULL) return false;
	length = suffix - source;
	if (length == 0 || length > 8) return false;
	if (!strcasecmp(suffix, ".CPS")) language = 'P';
	else if (!strcasecmp(suffix, ".ENG")) language = 'E';
	else if (!strcasecmp(suffix, ".FRE")) language = 'F';
	else if (!strcasecmp(suffix, ".GER")) language = 'G';
	else if (!strcasecmp(suffix, ".ITA")) language = 'I';
	else if (!strcasecmp(suffix, ".SPA")) language = 'S';
	else return false;
	memcpy(name, source, length);
	name[length] = '.';
	name[length + 1] = 'P';
	name[length + 2] = mono ? 'M' : 'C';
	name[length + 3] = language;
	name[length + 4] = '\0';
	return true;
}

#ifdef ATARI_ST_ONLY
/* Sprite pairs are in widget ID order; the 40-pixel Starport buttons start at phase 8. */
static const uint8 s_factoryButtonWidths[] = {48, 48, 88, 120, 120, 120, 40, 40, 88};

/* Each variant ends with its used-ink bitset and mapping hash. */
enum { FACTORY_BUTTON_MAPPING_BYTES = 32 + 4 };
enum { HEADER_BUTTON_COUNT = 4, HEADER_BUTTON_WORDS = (80 + 96) * ATARI_HEADER_BUTTON_HEIGHT / 2 };

static uint16 AtariCPS_HeaderStride(uint16 index) { return index < 2 ? 80 : 96; }

static bool AtariCPS_HeaderButtonsName(const char *source, bool mono, char name[13])
{
	if (!strcasecmp(source, "SHAPES.SHP")) return AtariCPS_Name("HBUTTON.CPS", mono, name);
	return !strncasecmp(source, "BTTN.", 5) && AtariCPS_Name(source, mono, name);
}

static uint16 AtariCPS_FactoryStride(uint16 index)
{
	return (s_factoryButtonWidths[index / 2] + 15) & ~15;
}

#ifndef ATARI_WSA_INSTALLER
static uint16 AtariCPS_FactoryWords(uint16 count)
{
	uint16 words = 0;
	for (uint16 i = 0; i < count; i++) words += AtariCPS_FactoryStride(i) / 16 * ATARI_FACTORY_BUTTON_HEIGHT * 5;
	return words;
}

const uint16 *AtariCPS_FactoryButton(const uint16 *bank, uint16 index, uint16 *stride)
{
	if (bank == NULL || index >= ATARI_FACTORY_BUTTON_COUNT) return NULL;
	*stride = AtariCPS_FactoryStride(index);
	return bank + AtariCPS_FactoryWords(index);
}
#endif

#ifndef ATARI_WSA_INSTALLER
static
#endif
bool AtariCPS_FactoryButtonsName(const char *source, bool mono, char name[13])
{
	char localized[13] = "CHOAMBT";
	if (!strcasecmp(source, ATARI_FACTORY_BUTTON_FALLBACK))
		return AtariCPS_Name("CHOAMBT.CPS", mono, name);
	if (strlen(source) != 9 || strncasecmp(source, "CHOAM.", 6) || !strcasecmp(source + 5, ".CPS")) return false;
	memcpy(localized + 7, source + 5, 5);
	return AtariCPS_Name(localized, mono, name);
}

#ifndef ATARI_WSA_INSTALLER
static uint16 *s_headerButtons;

void AtariCPS_FreeHeaderButtons(void)
{
	free(s_headerButtons);
	s_headerButtons = NULL;
}

bool AtariCPS_LoadHeaderButtons(const char *source, uint8 house)
{
	bool mono = Video_Atari_Mono(), ok = false;
	char name[13];
	uint8 header[8];
	const uint32 bytes = HEADER_BUTTON_WORDS * 2u;
	VideoAtariPlanarCacheInfo native;
	AtariAsset file;

	if (s_headerButtons != NULL) return true;
	if (house >= CPS_VARIANTS || !AtariCPS_HeaderButtonsName(source, mono, name)) return false;
	file = AtariAsset_Open(name, mono);
	if (file == ATARI_ASSET_INVALID) return false;
	Video_Atari_GetPlanarCacheInfo(&native);
	if (AtariAsset_Size(file) != (long)(sizeof(header) + bytes * (mono ? 1 : CPS_VARIANTS)) ||
	    AtariAsset_Read(header, 1, sizeof(header), file) != sizeof(header) ||
	    memcmp(header, "HBT1", 4) != 0 || READ_BE_UINT32(header + 4) != native.format ||
	    !AtariAsset_Seek(file, sizeof(header) + (mono ? 0 : bytes * house), SEEK_SET)) goto done;
	s_headerButtons = malloc(bytes);
	if (s_headerButtons == NULL || AtariAsset_Read(s_headerButtons, 1, bytes, file) != bytes) goto done;
#if __BYTE_ORDER != __BIG_ENDIAN
	for (uint16 i = 0; i < HEADER_BUTTON_WORDS; i++) s_headerButtons[i] = BETOH16(s_headerButtons[i]);
#endif
	ok = true;
done:
	AtariAsset_Close(file);
	if (!ok) AtariCPS_FreeHeaderButtons();
	return ok;
}

bool AtariCPS_DrawHeaderButton(uint16 button, bool pressed, uint16 x, uint16 y)
{
	uint16 index = 2 * button + pressed, stride = AtariCPS_HeaderStride(index);
	uint16 offset = ((button ? 160 : 0) + (pressed ? stride : 0)) * ATARI_HEADER_BUTTON_HEIGHT / 4;
	if (s_headerButtons == NULL || button >= 2 || (x & 15) != (button ? 8 : 0) ||
	    x + ATARI_HEADER_BUTTON_WIDTH > SCREEN_WIDTH || y + ATARI_HEADER_BUTTON_HEIGHT > SCREEN_HEIGHT) return false;
	Video_Atari_PublishNativeRect(s_headerButtons + offset, NULL, stride, x & 15,
	    ATARI_HEADER_BUTTON_WIDTH, ATARI_HEADER_BUTTON_HEIGHT, x, y);
	return true;
}

uint16 *AtariCPS_LoadFactoryButtons(const char *source, uint8 house)
{
	bool mono = Video_Atari_Mono();
	char name[13];
	uint8 header[8];
	uint8 mapping[FACTORY_BUTTON_MAPPING_BYTES];
	uint32 bytes = AtariCPS_FactoryWords(ATARI_FACTORY_BUTTON_COUNT) * 2u;
	uint32 variantBytes = bytes + sizeof(mapping), offset;
	uint16 *pixels = NULL;
	VideoAtariPlanarCacheInfo native;
	AtariAsset file;

	if (house >= CPS_VARIANTS || !AtariCPS_FactoryButtonsName(source, mono, name)) return NULL;
	file = AtariAsset_Open(name, mono);
	if (file == ATARI_ASSET_INVALID) return NULL;
	Video_Atari_GetPlanarCacheInfo(&native);
	offset = sizeof(header) + (mono ? 0 : variantBytes * house);
	if (AtariAsset_Size(file) != (long)(sizeof(header) + variantBytes * (mono ? 1 : CPS_VARIANTS)) ||
	    AtariAsset_Read(header, 1, sizeof(header), file) != sizeof(header) ||
	    memcmp(header, "FBT1", 4) != 0 || READ_BE_UINT32(header + 4) != native.format ||
	    !AtariAsset_Seek(file, offset + bytes, SEEK_SET) ||
	    AtariAsset_Read(mapping, 1, sizeof(mapping), file) != sizeof(mapping) ||
	    READ_BE_UINT32(mapping + 32) != Video_Atari_PlanarMappingHash(mapping) ||
	    !AtariAsset_Seek(file, offset, SEEK_SET)) goto done;
	pixels = malloc(bytes);
	if (pixels == NULL) {
		Error("Out of memory loading Factory buttons %s (%lu bytes)\n", name, (unsigned long)bytes);
		goto done;
	}
	if (AtariAsset_Read(pixels, 1, bytes, file) != bytes) {
		free(pixels);
		pixels = NULL;
		goto done;
	}
#if __BYTE_ORDER != __BIG_ENDIAN
	for (uint16 i = 0; i < bytes / 2; i++) pixels[i] = BETOH16(pixels[i]);
#endif
done:
	AtariAsset_Close(file);
	if (pixels == NULL) Warning("Cannot load prepared Factory buttons %s\n", name);
	return pixels;
}
#endif
#endif

bool AtariCPS_ReadPalette(const char *source, uint8 palette[768])
{
	AtariCPSHeader header;
	char name[13];
	AtariAsset file;
	bool ok;

	if (!AtariCPS_Name(source, Video_Atari_Mono(), name)) return false;
	file = AtariAsset_Open(name, Video_Atari_Mono());
	if (file == ATARI_ASSET_INVALID) return false;
	ok = AtariAsset_Read(&header, sizeof(header), 1, file) == 1 &&
	    (memcmp(header.magic, "CPS1", 4) == 0 || memcmp(header.magic, "CPS2", 4) == 0);
	if (ok && header.paletteBytes != 0)
		ok = BETOH16(header.paletteBytes) == 768 && AtariAsset_Read(palette, 768, 1, file) == 1;
	AtariAsset_Close(file);
	return ok;
}

static bool AtariCPS_ReadMasks(AtariAsset file, uint16 *page, uint16 row,
    const uint8 range[2], const uint8 *remap, bool mono)
{
	uint16 mask[CPS_BAND_GROUPS];
	uint16 i;
	uint8 present;

	if (AtariAsset_Read(&present, 1, 1, file) != 1 || present >= (1 << range[1])) return false;
	for (i = 0; i < range[1]; i++) {
		uint8 groups[CPS_MASK_MAP_BYTES];
		uint16 packed[CPS_BAND_GROUPS], count = 0, pos = 0;
		uint8 colour = range[0] + i;
		if ((present & (1 << i)) == 0) continue;
		if (AtariAsset_Read(groups, 1, sizeof(groups), file) != sizeof(groups)) return false;
		for (uint16 j = 0; j < CPS_BAND_GROUPS; j++)
			if (groups[j / 8] & (1u << (j & 7))) count++;
		if (count == 0 || AtariAsset_Read(packed, sizeof(*packed), count, file) != count) return false;
		if (remap == NULL || remap[colour] == colour) continue;
		for (uint16 j = 0; j < CPS_BAND_GROUPS; j++)
			mask[j] = (groups[j / 8] & (1u << (j & 7))) ? BETOH16(packed[pos++]) : 0;
		if (!mono) {
			Video_Atari_PaintPlanar(page, SCREEN_WIDTH / 4, 0, 0, SCREEN_WIDTH, CPS_BAND_ROWS,
			    mask, SCREEN_WIDTH / 16, Video_Atari_GetPalettePen(remap[colour]), 0, row);
		} else {
			for (uint16 y = 0; y < CPS_BAND_ROWS; y++) {
				uint16 fill[4], *line = page + y * (SCREEN_WIDTH / 4);
				Video_Atari_MonoColourWords(remap[colour], row + y, fill);
				for (uint16 x = 0; x < SCREEN_WIDTH / 16; x++) {
					uint16 opacity[4], bits = mask[y * (SCREEN_WIDTH / 16) + x];
					if (bits == 0) continue;
					Video_Atari_MonoMaskWords(bits, opacity);
					for (uint16 w = 0; w < 4; w++) {
						uint16 *dst = line + x * 2 + (w / 2) * (SCREEN_WIDTH / 8) + (w & 1);
						*dst = (*dst & ~opacity[w]) | (fill[w] & opacity[w]);
					}
				}
			}
		}
	}
	return true;
}

static bool AtariCPS_LoadInternal(const char *source, uint16 variant, uint16 *page,
    const uint8 *remap, uint8 *sample, bool requireMasks)
{
	VideoAtariPlanarCacheInfo native;
	AtariCPSHeader header;
	uint16 stream[(CPS_BAND_BYTES + 2) / 2];
	uint16 row, bytes, paletteBytes;
	uint32 offset;
	char name[13];
	AtariAsset file;
	uint8 range[2];
	bool ok, masked, mono = Video_Atari_Mono();

	if (page == NULL || variant >= CPS_VARIANTS || !AtariCPS_Name(source, mono, name)) return false;
	file = AtariAsset_Open(name, Video_Atari_Mono());
	if (file == ATARI_ASSET_INVALID) return false;

	Video_Atari_GetPlanarCacheInfo(&native);
	ok = AtariAsset_Read(&header, sizeof(header), 1, file) == 1;
	masked = ok && memcmp(header.magic, "CPS2", 4) == 0;
	if (masked) variant = 0;
	paletteBytes = ok ? BETOH16(header.paletteBytes) : 0;
	offset = ok ? BETOH32(header.page[variant].offset) : 0;
	ok = ok && (masked || memcmp(header.magic, "CPS1", 4) == 0) && BETOH32(header.format) == native.format &&
	    (!requireMasks || masked) &&
	    BETOH16(header.variants) <= CPS_VARIANTS && variant < BETOH16(header.variants) &&
	    (paletteBytes == 0 || paletteBytes == 768) &&
	    offset >= sizeof(header) + paletteBytes &&
	    offset <= sizeof(header) + paletteBytes +
	        (CPS_VARIANTS - 1UL) * (CPS_BAND_BYTES + 4) * (SCREEN_HEIGHT / CPS_BAND_ROWS) &&
	    BETOH32(header.page[variant].mapping) == Video_Atari_PlanarMappingHash(header.page[variant].colours);
	if (ok && masked) {
		ok = BETOH16(header.variants) == 1 && offset == sizeof(header) + paletteBytes + sizeof(range) &&
		    AtariAsset_Seek(file, sizeof(header) + paletteBytes, SEEK_SET) &&
		    AtariAsset_Read(range, 1, sizeof(range), file) == sizeof(range) &&
		    range[1] > 0 && range[1] <= 8 && (uint16)range[0] + range[1] <= 256;
	}
	ok = ok && AtariAsset_Seek(file, offset, SEEK_SET);
	for (row = 0; ok && row < SCREEN_HEIGHT; row += CPS_BAND_ROWS) {
		uint16 *band = page + (uint32)row * (SCREEN_WIDTH / 4);
		ok = AtariAsset_Read(&bytes, sizeof(bytes), 1, file) == 1;
		if (!ok) break;
		bytes = BETOH16(bytes);
		ok = bytes <= sizeof(stream) && !(bytes & 1) && AtariAsset_Read(stream, 1, bytes, file) == bytes;
		if (!ok) break;
#if __BYTE_ORDER != __BIG_ENDIAN
		for (uint16 i = 0; i < bytes / 2; i++) stream[i] = BETOH16(stream[i]);
#endif
		ok = Video_Atari_UnpackPlanarRle(band, stream, bytes, CPS_BAND_GROUPS) &&
		    (!masked || AtariCPS_ReadMasks(file, band, row, range, remap, mono));
	}
	if (ok && sample != NULL) {
		char tag[4];
		uint8 index;
		ok = BETOH16(header.variants) == 1 && AtariAsset_Read(tag, 1, sizeof(tag), file) == sizeof(tag) &&
		    memcmp(tag, "IDX1", 4) == 0 && AtariAsset_Read(&index, 1, 1, file) == 1;
		if (ok) *sample = index;
	}
	AtariAsset_Close(file);
	return ok;
}

bool AtariCPS_Load(const char *source, uint16 variant, uint16 *page, const uint8 *remap, uint8 *sample)
{
	return AtariCPS_LoadInternal(source, variant, page, remap, sample, false);
}

bool AtariCPS_LoadMasked(const char *source, uint16 *page, const uint8 *remap)
{
	return AtariCPS_LoadInternal(source, 0, page, remap, NULL, true);
}

uint16 *AtariCPS_LoadRegionClick(void)
{
	AtariAsset file = AtariAsset_Open(ATARI_REGION_CLICK_FILE, Video_Atari_Mono());
	char tag[4];
	uint16 *map = NULL;
	long size;
	size_t words;
	bool valid = false;

	if (file == ATARI_ASSET_INVALID) return NULL;
	if ((size = AtariAsset_Size(file)) < 0 ||
	    size < 4L + 2L * (REGION_INDEX_WORDS + REGION_HEIGHT) ||
	    size > 4L + 2L * (REGION_INDEX_WORDS + (long)REGION_WIDTH * REGION_HEIGHT) ||
	    (size & 1) != 0 || !AtariAsset_Seek(file, 0, SEEK_SET) ||
	    AtariAsset_Read(tag, 1, sizeof(tag), file) != sizeof(tag) || memcmp(tag, "RGC1", 4) != 0)
		goto done;

	words = (size - sizeof(tag)) / sizeof(*map);
	map = malloc(words * sizeof(*map));
	if (map == NULL || AtariAsset_Read(map, sizeof(*map), words, file) != words) goto done;
#if __BYTE_ORDER != __BIG_ENDIAN
	for (size_t i = 0; i < words; i++) map[i] = BETOH16(map[i]);
#endif
	if (map[0] != 0 || map[REGION_HEIGHT] != words - REGION_INDEX_WORDS) goto done;
	for (uint16 y = 0; y < REGION_HEIGHT; y++) {
		uint16 width = 0, end = map[y + 1];
		const uint16 *runs = map + REGION_INDEX_WORDS;
		if (map[y] >= end || end > map[REGION_HEIGHT]) goto done;
		for (uint16 i = map[y]; i < end; i++) {
			uint16 run = runs[i] & REGION_RUN_MASK;
			if (run == 0 || run > REGION_WIDTH - width) goto done;
			width += run;
		}
		if (width != REGION_WIDTH) goto done;
	}
	valid = true;
done:
	AtariAsset_Close(file);
	if (!valid) {
		free(map);
		return NULL;
	}
	return map;
}

uint8 AtariCPS_RegionAt(const uint16 *map, uint16 x, uint16 y)
{
	const uint16 *runs;

	if (map == NULL || x >= REGION_WIDTH || y >= REGION_HEIGHT) return 0;
	runs = map + REGION_INDEX_WORDS;
	for (uint16 i = map[y]; i < map[y + 1]; i++) {
		uint16 run = runs[i] & REGION_RUN_MASK;
		if (x < run) return runs[i] >> REGION_ID_SHIFT;
		x -= run;
	}
	return 0;
}

#ifdef ATARI_WSA_INSTALLER
/* CPS length and back-references must stay within the file and output image. */
static bool AtariCPS_Decode(const uint8 *src, size_t bytes, uint8 *dst, uint32 limit, bool requireEnd)
{
	uint32 pos = 0;
	const uint8 *end = src + bytes;

	while (src < end) {
		uint8 command = *src++;
		uint16 count;
		uint32 offset;

		if (!requireEnd && pos == limit) return true;
		if (command == 0x80) return pos == limit;
		if (command < 0x80) {
			uint16 distance;
			if (src == end) return false;
			count = (command >> 4) + 3;
			distance = ((command & 15) << 8) | *src++;
			if (distance == 0 || distance > pos) return false;
			offset = pos - distance;
		} else if (command < 0xC0) {
			count = command & 63;
			if (count > end - src || count > limit - pos) return false;
			memcpy(dst + pos, src, count);
			pos += count;
			src += count;
			continue;
		} else if (command == 0xFE) {
			if (end - src < 3) return false;
			count = READ_LE_UINT16(src);
			if (count > limit - pos) return false;
			memset(dst + pos, src[2], count);
			pos += count;
			src += 3;
			continue;
		} else {
			if (command == 0xFF) {
				if (end - src < 4) return false;
				count = READ_LE_UINT16(src);
				src += 2;
			} else {
				if (end - src < 2) return false;
				count = (command & 63) + 3;
			}
			offset = READ_LE_UINT16(src);
			src += 2;
		}
		if (offset >= pos || count > limit - pos) return false;
		while (count-- != 0) dst[pos++] = dst[offset++];
	}
	return !requireEnd && pos == limit;
}

#ifdef ATARI_ST_ONLY
static bool AtariCPS_DecodeButton(const uint8 *shp, uint32 bytes, uint16 count, uint16 index,
    uint8 *chunky, uint16 stride, uint16 width, uint16 phase, uint16 variant, bool mono, bool opaque)
{
	bool old = READ_LE_UINT32(shp + 2) != 4u + 4u * count;
	const uint8 *slot = shp + 2 + index * (old ? 2 : 4);
	uint32 offset = old ? (uint32)READ_LE_UINT16(slot) : READ_LE_UINT32(slot);
	uint8 decoded[128 * ATARI_FACTORY_BUTTON_HEIGHT * 2];
	const uint8 *src, *end, *palette;
	uint16 flags, size, length, header;

	if (offset < 2u + count * (old ? 2u : 4u) ||
	    offset > bytes || bytes - offset < (old ? 10u : 12u)) return false;
	if (!old) offset += 2;
	src = shp + offset;
	flags = READ_LE_UINT16(src);
	size = READ_LE_UINT16(src + 6);
	length = READ_LE_UINT16(src + 8);
	header = flags & 1 ? 26 : 10;
	if (flags & ~3u || size < header || size > bytes - offset || length > sizeof(decoded) ||
	    src[2] != ATARI_FACTORY_BUTTON_HEIGHT || READ_LE_UINT16(src + 3) != width) return false;
	palette = flags & 1 ? src + 10 : NULL;
	src += header;
	if (flags & 2) {
		if (length > size - header) return false;
	} else {
		if (!AtariCPS_Decode(src, size - header, decoded, length, false)) return false;
		src = decoded;
	}
	end = src + length;
	memset(chunky, 0, stride * ATARI_FACTORY_BUTTON_HEIGHT);
	for (uint16 y = 0; y < ATARI_FACTORY_BUTTON_HEIGHT; y++) {
		for (uint16 x = 0; x < width;) {
			uint8 colour;
			if (src == end) return false;
			colour = *src++;
			if (colour == 0) {
				if (opaque || src == end || *src == 0 || *src > width - x) return false;
				x += *src++;
				continue;
			}
			if (palette != NULL) {
				if (colour >= 16) return false;
				colour = palette[colour];
			}
			if (opaque && colour == 0) return false;
			if (colour >= 0x90 && colour <= 0x96)
				colour = mono ? 12 : colour + 16 * variant;
			chunky[y * stride + phase + x++] = colour;
		}
	}
	return src == end;
}

static bool AtariCPS_DecodeFactoryButton(const uint8 *shp, uint32 bytes, uint16 index,
    uint8 *chunky, uint16 stride, uint16 variant, bool mono)
{
	uint16 width = s_factoryButtonWidths[index / 2];
	return AtariCPS_DecodeButton(shp, bytes, ATARI_FACTORY_BUTTON_COUNT, index,
	    chunky, stride, width, width == 40 ? 8 : 0, variant, mono, false);
}

bool AtariCPS_InstallHeaderButtons(const char *source, const uint8 *palette, bool mono, bool monoWhiteIsOne)
{
	char name[13];
	uint8 *shp = NULL;
	FILE *file = NULL;
	bool legacy = !strcasecmp(source, "SHAPES.SHP"), ok = false;
	uint16 count;
	uint32 bytes, format;
	VideoAtariPlanarCacheInfo native;
	uint8 input;

	if (!AtariCPS_HeaderButtonsName(source, mono, name)) return false;
	input = File_Open(source, FILE_MODE_READ);
	if (input == FILE_INVALID) return false;
	bytes = File_GetSize(input);
	shp = bytes >= 6 ? malloc(bytes) : NULL;
	ok = shp != NULL && File_Read(input, shp, bytes) == bytes;
	File_Close(input);
	if (!ok) goto done;
	count = READ_LE_UINT16(shp);
	if (legacy && count == 99) goto done; /* No embedded BTTN records. */
	if (count != (legacy ? 103 : 5) || bytes < 2 + count *
	    (READ_LE_UINT32(shp + 2) == 4u + 4u * count ? 4u : 2u)) {
		ok = false;
		goto done;
	}
	Video_Atari_SetOfflinePlanarPalette(palette, mono, monoWhiteIsOne);
	Video_Atari_GetPlanarCacheInfo(&native);
	format = HTOBE32(native.format);
	file = AtariPack_InstallOpen(name);
	ok = file != NULL && fwrite("HBT1", 1, 4, file) == 4 && fwrite(&format, 4, 1, file) == 1;
	for (uint16 variant = 0; ok && variant < (mono ? 1 : CPS_VARIANTS); variant++) {
		for (uint16 i = 0; ok && i < HEADER_BUTTON_COUNT; i++) {
			uint8 chunky[96 * ATARI_HEADER_BUTTON_HEIGHT];
			uint16 pixels[96 * ATARI_HEADER_BUTTON_HEIGHT / 4];
			uint16 stride = AtariCPS_HeaderStride(i), phase = i < 2 ? 0 : 8;
			uint16 words = stride * ATARI_HEADER_BUTTON_HEIGHT / 4;
			const AtariDitherSource dither = {chunky, stride, ATARI_HEADER_BUTTON_HEIGHT,
			    stride, -(int16)phase, 0, 1, 1};
			ok = AtariCPS_DecodeButton(shp, bytes, count, (legacy ? 94 : 0) + i, chunky, stride,
			    ATARI_HEADER_BUTTON_WIDTH, phase, variant, mono, true);
			if (!ok) break;
			Video_Atari_PreparePlanar(&dither, NULL, pixels);
#if __BYTE_ORDER != __BIG_ENDIAN
			for (uint16 word = 0; word < words; word++) pixels[word] = HTOBE16(pixels[word]);
#endif
			ok = fwrite(pixels, sizeof(*pixels), words, file) == words;
		}
	}
done:
	free(shp);
	return file == NULL ? ok : AtariPack_InstallClose(name, file, ok);
}

bool AtariCPS_InstallFactoryButtons(const char *source, const uint8 *palette, bool mono, bool monoWhiteIsOne)
{
	char name[13];
	uint32 bytes;
	uint8 *shp;
	FILE *file = NULL;
	bool ok = false;
	VideoAtariPlanarCacheInfo native;
	uint32 format;
	uint8 input;

	if (!AtariCPS_FactoryButtonsName(source, mono, name)) return false;
	input = File_Open(source, FILE_MODE_READ);
	if (input == FILE_INVALID) return false;
	bytes = File_GetSize(input);
	shp = bytes >= 2 + 2 * ATARI_FACTORY_BUTTON_COUNT ? malloc(bytes) : NULL;
	ok = shp != NULL && File_Read(input, shp, bytes) == bytes;
	File_Close(input);
	if (shp == NULL) return false;
	if (!ok || READ_LE_UINT16(shp) != ATARI_FACTORY_BUTTON_COUNT ||
	    (READ_LE_UINT32(shp + 2) == 4 + 4 * ATARI_FACTORY_BUTTON_COUNT &&
	    bytes < 2 + 4 * ATARI_FACTORY_BUTTON_COUNT)) goto done;
	Video_Atari_SetOfflinePlanarPalette(palette, mono, monoWhiteIsOne);
	Video_Atari_GetPlanarCacheInfo(&native);
	format = HTOBE32(native.format);
	file = AtariPack_InstallOpen(name);
	ok = file != NULL && fwrite("FBT1", 1, 4, file) == 4 && fwrite(&format, 4, 1, file) == 1;
	for (uint16 variant = 0; ok && variant < (mono ? 1 : CPS_VARIANTS); variant++) {
		uint8 colours[32] = {0};
		uint32 mapping;
		for (uint16 i = 0; ok && i < ATARI_FACTORY_BUTTON_COUNT; i++) {
			uint8 chunky[128 * ATARI_FACTORY_BUTTON_HEIGHT];
			uint16 nativeButton[128 / 16 * ATARI_FACTORY_BUTTON_HEIGHT * 5];
			uint16 stride = AtariCPS_FactoryStride(i);
			uint16 cells = stride / 16 * ATARI_FACTORY_BUTTON_HEIGHT;
			const AtariDitherSource dither = {chunky, stride, ATARI_FACTORY_BUTTON_HEIGHT, stride,
			    s_factoryButtonWidths[i / 2] == 40 ? -8 : 0, 0, 1, 1};

			ok = AtariCPS_DecodeFactoryButton(shp, bytes, i, chunky, stride, variant, mono);
			if (!ok) break;
			Video_Atari_PreparePlanar(&dither, NULL, nativeButton);
			for (uint16 cell = 0; cell < cells; cell++) {
				uint16 mask = 0;
				for (uint16 bit = 0; bit < 16; bit++) {
					uint8 ink = chunky[cell * 16 + bit];
					if (ink != 0) colours[ink >> 3] |= 1u << (ink & 7);
					mask = (mask << 1) | (ink != 0);
				}
				nativeButton[cells * 4 + cell] = mask;
			}
#if __BYTE_ORDER != __BIG_ENDIAN
			for (uint16 word = 0; word < cells * 5; word++) nativeButton[word] = HTOBE16(nativeButton[word]);
#endif
			ok = fwrite(nativeButton, sizeof(*nativeButton), cells * 5, file) == cells * 5;
		}
		mapping = HTOBE32(Video_Atari_PlanarMappingHash(colours));
		ok = ok && fwrite(colours, 1, sizeof(colours), file) == sizeof(colours) &&
		    fwrite(&mapping, sizeof(mapping), 1, file) == 1;
	}
done:
	free(shp);
	return file != NULL && AtariPack_InstallClose(name, file, ok);
}
#endif

static uint8 *AtariCPS_ReadOriginal(const char *source, uint8 *rgb, uint16 *embedded)
{
	uint8 imageHeader[10];
	const uint32 pixelCount = SCREEN_WIDTH * (uint32)SCREEN_HEIGHT;
	uint8 index = File_Open(source, FILE_MODE_READ);
	uint8 *input = NULL, *pixels = NULL;
	uint32 end;
	uint16 codec;
	bool ok = false;

	if (index == FILE_INVALID) return NULL;
	if (File_Read(index, imageHeader, sizeof(imageHeader)) != sizeof(imageHeader)) goto done;
	end = READ_LE_UINT16(imageHeader) + 2UL;
	codec = READ_LE_UINT16(imageHeader + 2);
	*embedded = READ_LE_UINT16(imageHeader + 8);
	if (READ_LE_UINT32(imageHeader + 4) != pixelCount || end > File_GetSize(index) ||
	    end <= sizeof(imageHeader) + (uint32)*embedded || *embedded > 768 || *embedded % 3 != 0) goto done;
	if (*embedded != 0 && (rgb == NULL || File_Read(index, rgb, *embedded) != *embedded)) goto done;
	end -= sizeof(imageHeader) + *embedded;
	pixels = malloc(pixelCount);
	if (pixels == NULL) goto done;
	if (codec == 0 && end == pixelCount) {
		ok = File_Read(index, pixels, end) == end;
	} else if (codec == 4) {
		input = malloc(end);
		ok = input != NULL && File_Read(index, input, end) == end &&
		    AtariCPS_Decode(input, end, pixels, pixelCount, true);
	}
done:
	File_Close(index);
	free(input);
	if (!ok) {
		free(pixels);
		return NULL;
	}
	return pixels;
}

bool AtariCPS_InstallRegionClick(const char *source)
{
	uint16 embedded, offsets[REGION_INDEX_WORDS] = {0}, total = 0;
	uint8 *pixels = AtariCPS_ReadOriginal(source, NULL, &embedded);
	FILE *file;
	bool ok;

	if (pixels == NULL) return false;
	file = AtariPack_InstallOpen(ATARI_REGION_CLICK_FILE);
	ok = file != NULL && fwrite("RGC1", 1, 4, file) == 4 &&
	    fwrite(offsets, sizeof(*offsets), REGION_INDEX_WORDS, file) == REGION_INDEX_WORDS;
	for (uint16 y = 0; ok && y < REGION_HEIGHT; y++) {
		uint16 runs[REGION_WIDTH], count = 0;
		const uint8 *row = pixels + (y + REGION_TOP) * SCREEN_WIDTH + REGION_LEFT;
		for (uint16 x = 0; x < REGION_WIDTH;) {
			uint16 id = row[x], start = x++;
			if (id > ATARI_REGION_ID_MAX) { ok = false; break; }
			while (x < REGION_WIDTH && row[x] == id) x++;
			runs[count++] = HTOBE16((id << REGION_ID_SHIFT) | (x - start));
		}
		total += count;
		offsets[y + 1] = HTOBE16(total);
		ok = ok && fwrite(runs, sizeof(*runs), count, file) == count;
	}
	if (file != NULL) {
		ok = ok && fseek(file, 4, SEEK_SET) == 0 &&
		    fwrite(offsets, sizeof(*offsets), REGION_INDEX_WORDS, file) == REGION_INDEX_WORDS;
		ok = AtariPack_InstallClose(ATARI_REGION_CLICK_FILE, file, ok);
	}
	free(pixels);
	return ok;
}

static bool AtariCPS_WriteMasks(FILE *file, const uint8 *band, const uint8 range[2])
{
	uint16 mask[CPS_BAND_GROUPS];
	uint16 present = 0, i, j;

	for (j = 0; j < SCREEN_WIDTH * CPS_BAND_ROWS; j++) {
		int index = (int)band[j] - range[0];
		if (index >= 0 && index < range[1]) present |= 1 << index;
	}
	if (fputc(present, file) == EOF) return false;
	for (i = 0; i < range[1]; i++) {
		uint8 groups[CPS_MASK_MAP_BYTES] = {0};
		uint16 count = 0;
		if ((present & (1 << i)) == 0) continue;
		for (j = 0; j < CPS_BAND_GROUPS; j++) {
			uint16 bits = 0;
			for (uint16 x = 0; x < 16; x++)
				if (band[j * 16 + x] == range[0] + i) bits |= 0x8000u >> x;
			if (bits != 0) {
				groups[j / 8] |= 1u << (j & 7);
				mask[count++] = HTOBE16(bits);
			}
		}
		if (fwrite(groups, 1, sizeof(groups), file) != sizeof(groups) ||
		    fwrite(mask, sizeof(*mask), count, file) != count) return false;
	}
	return true;
}

bool AtariCPS_InstallCreditsPicture(const char *source, const uint8 palette[768], bool mono, bool monoWhiteIsOne)
{
	AtariCreditsPictureHeader header = {{'C', 'R', 'P', '1'}, 0, 0, 0, 0, {0}};
	VideoAtariPlanarCacheInfo native;
	uint8 *input = NULL, *expanded = NULL, *chunky = NULL;
	const uint8 *sprite, *data, *end, *indices;
	uint16 size, flags, w, h, stride, decoded;
	uint32 length, offset;
	uint16 planar[256];
	char name[13];
	FILE *file = NULL;
	bool ok = false;
	uint8 index;

	if (!AtariCPS_CreditsPictureName(source, mono, name)) return false;
	index = File_Open(source, FILE_MODE_READ);
	if (index == FILE_INVALID) return false;
	length = File_GetSize(index);
	if (length >= 14 && length <= 65545UL) input = malloc(length);
	if (input != NULL && File_Read(index, input, length) != length) {
		free(input);
		input = NULL;
	}
	File_Close(index);
	if (input == NULL || READ_LE_UINT16(input) != 1) goto done;
	offset = READ_LE_UINT32(input + 2) == 8 ? 10 : READ_LE_UINT16(input + 2);
	if (offset < 4 || offset > length - 10) goto done;
	sprite = input + offset;
	flags = READ_LE_UINT16(sprite);
	w = READ_LE_UINT16(sprite + 3);
	h = sprite[2];
	size = READ_LE_UINT16(sprite + 6);
	decoded = READ_LE_UINT16(sprite + 8);
	if (w == 0 || w > 255 || h == 0 || size > length - offset ||
	    size <= ((flags & 1) ? 26 : 10)) goto done;
	indices = (flags & 1) ? sprite + 10 : NULL;
	data = sprite + (indices != NULL ? 26 : 10);
	end = sprite + size;
	if (!(flags & 2)) {
		if (decoded == 0) goto done;
		expanded = malloc(decoded);
		if (expanded == NULL || !AtariCPS_Decode(data, end - data, expanded, decoded, false)) goto done;
		data = expanded;
		end = expanded + decoded;
	}
	stride = (w + 15) & ~15;
	chunky = calloc(h, stride);
	if (chunky == NULL) goto done;
	for (uint16 y = 0; y < h; y++) {
		for (uint16 x = 0; x < w;) {
			uint8 colour;
			if (data == end) goto done;
			colour = *data++;
			if (colour == 0) {
				if (data == end || *data == 0 || *data > w - x) goto done;
				x += *data++;
			} else {
				if (indices != NULL && colour >= 16) goto done;
				chunky[(size_t)y * stride + x++] = indices != NULL ? indices[colour] : colour;
			}
		}
	}
	for (size_t i = 0; i < (size_t)stride * h; i++)
		header.colours[chunky[i] >> 3] |= 1u << (chunky[i] & 7);
	Video_Atari_SetOfflinePlanarPalette(palette, mono, monoWhiteIsOne);
	Video_Atari_GetPlanarCacheInfo(&native);
	header.format = HTOBE32(native.format);
	header.mapping = HTOBE32(Video_Atari_PlanarMappingHash(header.colours));
	header.width = HTOBE16(w);
	header.height = HTOBE16(h);
	file = AtariPack_InstallOpen(name);
	ok = file != NULL && fwrite(&header, sizeof(header), 1, file) == 1;
	for (uint16 phase = 0; ok && phase < AtariCPS_CreditsPhaseCount(h, mono); phase++) {
		uint16 visible = h < ATARI_CREDITS_PANE_HEIGHT ? h : ATARI_CREDITS_PANE_HEIGHT;
		for (uint16 y = 0; ok && y < visible; y += 4) {
			uint16 rows = visible - y < 4 ? visible - y : 4;
			size_t words = (size_t)stride * rows / 4;
			const AtariDitherSource band = {chunky + (size_t)y * stride, stride, rows, stride, 0, y + phase, 1, 1};
			Video_Atari_PreparePlanar(&band, NULL, planar);
#if __BYTE_ORDER != __BIG_ENDIAN
			for (size_t i = 0; i < words; i++) planar[i] = HTOBE16(planar[i]);
#endif
			ok = fwrite(planar, sizeof(*planar), words, file) == words;
		}
	}
done:
	if (file != NULL) {
		ok = AtariPack_InstallClose(name, file, ok);
	}
	free(chunky);
	free(expanded);
	free(input);
	return ok;
}

bool AtariCPS_Install(const char *source, const uint8 *palette, bool mono,
    bool monoWhiteIsOne, bool useEmbeddedPalette, uint8 maskFirst, uint8 maskCount, int32 sampleOffset)
{
	const uint32 pixelCount = SCREEN_WIDTH * (uint32)SCREEN_HEIGHT;
	AtariCPSHeader header = {{'C', 'P', 'S', '1'}, 0, 0, 0, {{0, 0, {0}}}};
	VideoAtariPlanarCacheInfo native;
	uint16 planar[CPS_BAND_BYTES / 2], stream[(CPS_BAND_BYTES + 2) / 2];
	uint8 band[SCREEN_WIDTH * CPS_BAND_ROWS], rgb[768], *pixels;
	uint16 embedded, paletteBytes, row;
	uint8 range[2] = {maskFirst, maskCount};
	char name[13];
	FILE *file = NULL;
	bool ok;

	if (maskCount > 8 || (uint16)maskFirst + maskCount > 256 ||
	    sampleOffset < -1 || (sampleOffset >= 0 && (uint32)sampleOffset >= pixelCount) ||
	    !AtariCPS_Name(source, mono, name)) return false;
	memcpy(rgb, palette, sizeof(rgb));
	pixels = AtariCPS_ReadOriginal(source, rgb, &embedded);
	if (pixels == NULL) return false;

	Video_Atari_SetOfflinePlanarPalette(useEmbeddedPalette ? rgb : palette, mono, monoWhiteIsOne);
	Video_Atari_GetPlanarCacheInfo(&native);
	paletteBytes = useEmbeddedPalette && embedded != 0 ? sizeof(rgb) : 0;
	header.format = HTOBE32(native.format);
	header.variants = HTOBE16(1);
	header.paletteBytes = HTOBE16(paletteBytes);
	if (maskCount != 0) header.magic[3] = '2';
	header.page[0].offset = HTOBE32(sizeof(header) + paletteBytes + (maskCount != 0 ? sizeof(range) : 0));
	file = AtariPack_InstallOpen(name);
	ok = file != NULL && fwrite(&header, sizeof(header), 1, file) == 1 &&
	    fwrite(rgb, 1, paletteBytes, file) == paletteBytes &&
	    (maskCount == 0 || fwrite(range, 1, sizeof(range), file) == sizeof(range));
	for (row = 0; ok && row < SCREEN_HEIGHT; row += CPS_BAND_ROWS) {
		const AtariDitherSource bandSource = {band, SCREEN_WIDTH, CPS_BAND_ROWS, SCREEN_WIDTH, 0, row, 1, 1};
		uint16 i, bytes, diskBytes;
		memcpy(band, pixels + (uint32)row * SCREEN_WIDTH, sizeof(band));
		for (i = 0; i < sizeof(band); i++) {
			uint8 colour = band[i];
			header.page[0].colours[colour >> 3] |= 1u << (colour & 7);
		}
		Video_Atari_PreparePlanar(&bandSource, NULL, planar);
		bytes = Video_Atari_PackPlanarRle(planar, stream, CPS_BAND_GROUPS);
		diskBytes = HTOBE16(bytes);
#if __BYTE_ORDER != __BIG_ENDIAN
		for (i = 0; i < bytes / 2; i++) stream[i] = HTOBE16(stream[i]);
#endif
		ok = fwrite(&diskBytes, sizeof(diskBytes), 1, file) == 1 && fwrite(stream, 1, bytes, file) == bytes &&
		    (maskCount == 0 || AtariCPS_WriteMasks(file, band, range));
	}
	if (ok && sampleOffset >= 0)
		ok = fwrite("IDX1", 1, 4, file) == 4 && fputc(pixels[sampleOffset], file) != EOF;
	header.page[0].mapping = HTOBE32(Video_Atari_PlanarMappingHash(header.page[0].colours));
	if (file != NULL) {
		ok = ok && fseek(file, 0, SEEK_SET) == 0 && fwrite(&header, sizeof(header), 1, file) == 1;
		ok = AtariPack_InstallClose(name, file, ok);
	}
	free(pixels);
	return ok;
}
#endif
