/** @file atari_cps.c Prepared ST/STE still images. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "atari_cps.h"
#include "atari_mono.h"
#include "video.h"
#include "../file.h"
#include "../gfx.h"
#include "../os/endian.h"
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

static FILE *AtariCPS_OpenCreditsPicture(const char *source, uint16 *width, uint16 *height)
{
	AtariCreditsPictureHeader header;
	VideoAtariPlanarCacheInfo native;
	uint16 w, h;
	char name[13];
	FILE *file;

	if (!AtariCPS_CreditsPictureName(source, Video_Atari_Mono(), name)) return NULL;
	file = fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, name, "rb");
	if (file == NULL) return NULL;
	if (fread(&header, sizeof(header), 1, file) != 1) goto done;
	Video_Atari_GetPlanarCacheInfo(&native);
	w = BETOH16(header.width);
	h = BETOH16(header.height);
	if (memcmp(header.magic, "CRP1", 4) != 0 || BETOH32(header.format) != native.format ||
	    w == 0 || w > 255 || h == 0 || h > 255 ||
	    BETOH32(header.mapping) != Video_Atari_PlanarMappingHash(header.colours)) goto done;
	if (fseek(file, 0, SEEK_END) != 0 ||
	    ftell(file) != (long)(sizeof(header) + AtariCPS_CreditsPhaseBytes(w, h) *
	        AtariCPS_CreditsPhaseCount(h, Video_Atari_Mono())) ||
	    fseek(file, sizeof(header), SEEK_SET) != 0) goto done;
	*width = w;
	*height = h;
	return file;
done:
	fclose(file);
	return NULL;
}

bool AtariCPS_CreditsPictureSize(const char *source, uint16 *width, uint16 *height)
{
	FILE *file = AtariCPS_OpenCreditsPicture(source, width, height);
	if (file == NULL) return false;
	fclose(file);
	return true;
}

/* dst points at the aligned picture position in the retained credits background. */
bool AtariCPS_LoadCreditsPicture(const char *source, uint16 *dst, uint16 stride,
    uint16 width, uint16 height, uint16 originY)
{
	uint16 w, h;
	FILE *file = AtariCPS_OpenCreditsPicture(source, &w, &h);
	bool mono = Video_Atari_Mono(), ok = false;
	uint16 words = width / (mono ? 8 : 4), rows = height * (mono ? 2 : 1);
	uint16 step = stride / (mono ? 2 : 1);

	if (file == NULL) return false;
	if (width != ((w + 15) & ~15) || height > h || height > ATARI_CREDITS_PANE_HEIGHT ||
	    stride < width / 4) goto done;
	if (fseek(file, (originY & (AtariCPS_CreditsPhaseCount(h, mono) - 1)) *
	    AtariCPS_CreditsPhaseBytes(w, h), SEEK_CUR) != 0) goto done;
	for (uint16 row = 0; row < rows; row++) {
		uint16 *line = dst + (uint32)row * step;
		if (fread(line, sizeof(*line), words, file) != words) goto done;
#if __BYTE_ORDER != __BIG_ENDIAN
		for (uint16 i = 0; i < words; i++) line[i] = BETOH16(line[i]);
#endif
	}
	ok = true;
done:
	fclose(file);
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

bool AtariCPS_ReadPalette(const char *source, uint8 palette[768])
{
	AtariCPSHeader header;
	char name[13];
	FILE *file;
	bool ok;

	if (!AtariCPS_Name(source, Video_Atari_Mono(), name)) return false;
	file = fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, name, "rb");
	if (file == NULL) return false;
	ok = fread(&header, sizeof(header), 1, file) == 1 &&
	    (memcmp(header.magic, "CPS1", 4) == 0 || memcmp(header.magic, "CPS2", 4) == 0);
	if (ok && header.paletteBytes != 0)
		ok = BETOH16(header.paletteBytes) == 768 && fread(palette, 768, 1, file) == 1;
	fclose(file);
	return ok;
}

static bool AtariCPS_ReadMasks(FILE *file, uint16 *page, uint16 row,
    const uint8 range[2], const uint8 *remap, bool mono)
{
	uint16 mask[CPS_BAND_GROUPS];
	uint16 i;
	int present = fgetc(file);

	if (present == EOF || present >= (1 << range[1])) return false;
	for (i = 0; i < range[1]; i++) {
		uint8 groups[CPS_MASK_MAP_BYTES];
		uint16 packed[CPS_BAND_GROUPS], count = 0, pos = 0;
		uint8 colour = range[0] + i;
		if ((present & (1 << i)) == 0) continue;
		if (fread(groups, 1, sizeof(groups), file) != sizeof(groups)) return false;
		for (uint16 j = 0; j < CPS_BAND_GROUPS; j++)
			if (groups[j / 8] & (1u << (j & 7))) count++;
		if (count == 0 || fread(packed, sizeof(*packed), count, file) != count) return false;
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
	FILE *file;
	uint8 range[2];
	bool ok, masked, mono = Video_Atari_Mono();

	if (page == NULL || variant >= CPS_VARIANTS || !AtariCPS_Name(source, mono, name)) return false;
	file = fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, name, "rb");
	if (file == NULL) return false;

	Video_Atari_GetPlanarCacheInfo(&native);
	ok = fread(&header, sizeof(header), 1, file) == 1;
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
		    fseek(file, sizeof(header) + paletteBytes, SEEK_SET) == 0 &&
		    fread(range, 1, sizeof(range), file) == sizeof(range) &&
		    range[1] > 0 && range[1] <= 8 && (uint16)range[0] + range[1] <= 256;
	}
	ok = ok && fseek(file, (long)offset, SEEK_SET) == 0;
	for (row = 0; ok && row < SCREEN_HEIGHT; row += CPS_BAND_ROWS) {
		uint16 *band = page + (uint32)row * (SCREEN_WIDTH / 4);
		ok = fread(&bytes, sizeof(bytes), 1, file) == 1;
		if (!ok) break;
		bytes = BETOH16(bytes);
		ok = bytes <= sizeof(stream) && !(bytes & 1) && fread(stream, 1, bytes, file) == bytes;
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
		ok = BETOH16(header.variants) == 1 && fread(tag, 1, sizeof(tag), file) == sizeof(tag) &&
		    memcmp(tag, "IDX1", 4) == 0 && fread(&index, 1, 1, file) == 1;
		if (ok) *sample = index;
	}
	fclose(file);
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
	FILE *file = fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, ATARI_REGION_CLICK_FILE, "rb");
	char tag[4];
	uint16 *map = NULL;
	long size;
	size_t words;
	bool valid = false;

	if (file == NULL) return NULL;
	if (fseek(file, 0, SEEK_END) != 0 || (size = ftell(file)) < 0 ||
	    size < 4L + 2L * (REGION_INDEX_WORDS + REGION_HEIGHT) ||
	    size > 4L + 2L * (REGION_INDEX_WORDS + (long)REGION_WIDTH * REGION_HEIGHT) ||
	    (size & 1) != 0 || fseek(file, 0, SEEK_SET) != 0 ||
	    fread(tag, 1, sizeof(tag), file) != sizeof(tag) || memcmp(tag, "RGC1", 4) != 0)
		goto done;

	words = (size - sizeof(tag)) / sizeof(*map);
	map = malloc(words * sizeof(*map));
	if (map == NULL || fread(map, sizeof(*map), words, file) != words) goto done;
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
	fclose(file);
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
	file = fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, ATARI_REGION_CLICK_FILE, "wb");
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
		if (fclose(file) != 0) ok = false;
		if (!ok) File_Delete_Personal(ATARI_REGION_CLICK_FILE);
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
	file = fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, name, "wb");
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
		if (fclose(file) != 0) ok = false;
		if (!ok) File_Delete_Personal(name);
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
	file = fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, name, "wb");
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
		if (fclose(file) != 0) ok = false;
		if (!ok) File_Delete_Personal(name);
	}
	free(pixels);
	return ok;
}
#endif
