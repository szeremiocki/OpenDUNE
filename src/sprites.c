/** @file src/sprites.c Sprite routines. */

#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "multichar.h"
#include "types.h"
#include "os/common.h"
#include "os/endian.h"
#include "os/sleep.h"
#include "os/strings.h"
#include "os/error.h"

#if defined(TOS) && defined(GFX_TILE_SIZE_STATS_ENABLE)
#include <mint/osbind.h>
#endif

#include "sprites.h"

#include "opendune.h"
#include "codec/format80.h"
#include "file.h"
#include "gfx.h"
#include "house.h"
#include "ini.h"
#include "input/mouse.h"
#include "gui/gui.h"
#include "gui/widget.h"
#include "script/script.h"
#include "string.h"
#include "tile.h"
#include "video/video.h"
#ifdef TOS
#include "video/atari_cps.h"
#include "video/atari_shapes.h"
#endif


uint8 **g_sprites = NULL;
static uint16 s_spritesCount = 0;
#ifndef ATARI_ST_ONLY
uint8 *g_iconRTBL = NULL;
uint8 *g_iconRPAL = NULL;
uint8 *g_tilesPixels = NULL;
#endif
uint16 *g_iconMap = NULL;

static uint8 *s_regionClickPixels;
#ifdef TOS
static uint16 *s_regionClickRuns;
#endif
void *g_fileRegionINI = NULL;
uint16 *g_regions = NULL;

uint16 g_veiledTileID;
uint16 g_bloomTileID;
uint16 g_landscapeTileID;
uint16 g_builtSlabTileID;
uint16 g_wallTileID;

void *g_mouseSprite = NULL;
void *g_mouseSpriteBuffer = NULL;

static uint16 s_mouseSpriteSize = 0;
static uint16 s_mouseSpriteBufferSize = 0;

static bool s_iconLoaded = false;

/**
 * Loads the sprites.
 *
 * @param index The index of the list of sprite files to load.
 * @param sprites The array where to store CSIP for each loaded sprite.
 */
static void Sprites_Load(const char *filename, const char *altFilename, uint16 expectedCount)
{
	uint8 *buffer;
	uint16 count;
	uint16 i;
	uint16 size;
	bool oldFormat;	// true for Dune2 v1.0 format
	bool unpack = g_unpackSHPonLoad;

#ifdef ATARI_ST_ONLY
	if (!strcasecmp(filename, "SHAPES.SHP")) unpack = false;
#endif

	if (!File_Exists(filename)) {
		if (altFilename != NULL && File_Exists(altFilename)) {
			Warning("%s Does not exists, using %s instead\n", filename, altFilename);
			filename = altFilename;
		} else {
			Warning("%s Does not exists\n", filename);
			s_spritesCount += expectedCount;
			g_sprites = (uint8 **)realloc(g_sprites, s_spritesCount * sizeof(uint8 *));
			for (i = s_spritesCount - expectedCount; i < s_spritesCount; i++) g_sprites[i] = NULL;
			return;
		}
	}
	buffer = File_ReadWholeFile(filename);
	if (buffer == NULL) return;

	count = READ_LE_UINT16(buffer);
	Debug("%s: %d %d\n", filename, count, expectedCount);
	oldFormat = (4 + (uint32)count * 4) != READ_LE_UINT32(buffer + 2);

	s_spritesCount += count;
	g_sprites = (uint8 **)realloc(g_sprites, s_spritesCount * sizeof(uint8 *));

	for (i = 0; i < count; i++) {
		uint8 *dst = NULL;
		uint32 offset = oldFormat ? (uint32)READ_LE_UINT16(buffer + 2 + 2 * i) : READ_LE_UINT32(buffer + 2 + 4 * i);

#ifdef ATARI_ST_ONLY
		if (expectedCount == 99 && (count == 99 || count == 103) &&
		    !(count == 103 && i >= 94 && i < 98)) {
			uint16 id = 12 + i - (count == 103 && i >= 98 ? 4 : 0);
			if (AtariShapes_Prepared(id)) {
				g_sprites[s_spritesCount - count + i] = NULL;
				continue;
			}
		}
#endif
		if (offset == 0) {
			Warning("Sprites %-12s %3d : Load Error\n", filename, i);
		} else {
			const uint8 *src = buffer + offset;
			if (!oldFormat) src += 2;
			Debug("Sprites %-12s %3d : 0x%04x %2dx%2d %2d %5d %5d\n", filename, i,
			      READ_LE_UINT16(src)/*Flags*/, READ_LE_UINT16(src+3)/*Width*/, src[2], /* height */
			      src[5] /* height */, READ_LE_UINT16(src+6) /* packed size */, READ_LE_UINT16(src+8) /* decoded size */);
			if (unpack && (src[0] & 0x2) == 0) {
				size = READ_LE_UINT16(src+8) + 10;
				if (READ_LE_UINT16(src) & 0x1) {
					size += 16;	/* 16 bytes more for the palette */
				}
				dst = (uint8 *)malloc(size);
				if (dst == NULL) {
					Error("Sprites_Load(%s) failed to allocate %u bytes\n", filename, size);
				} else {
					const uint8 *encoded_data = src;
					uint8 *decoded_data = dst;
					*decoded_data++ = *encoded_data++ | 0x2;	/* the sprite is not Format80 encoded any more */
					memcpy(decoded_data, encoded_data, 5);
					decoded_data += 5;
					WRITE_LE_UINT16(decoded_data, size);  /* new packed size */
					decoded_data += 2;
					encoded_data += 7;
					*decoded_data++ = *encoded_data++;    /* copy pixel size */
					*decoded_data++ = *encoded_data++;
					if (READ_LE_UINT16(src) & 0x1) {
						memcpy(decoded_data, encoded_data, 16);	/* copy palette */
						decoded_data += 16;
						encoded_data += 16;
					}
					Format80_Decode(decoded_data, encoded_data, READ_LE_UINT16(src+8));
				}
			} else {
				size = READ_LE_UINT16(src + 6);	/* "packed" size */
				dst = (uint8 *)malloc(size);
				if (dst == NULL) {
					Error("Sprites_Load(%s) failed to allocate %u bytes\n", filename, size);
				} else {
					memcpy(dst, src, size);
				}
			}
		}

		g_sprites[s_spritesCount - count + i] = dst;
	}
	if (expectedCount == 99 && count == 103) {
		// relocation of BTTN when loading SHAPES.SHP of Dune2 v1.0
		memcpy(g_sprites + 7, g_sprites + (s_spritesCount - count + 94), 4 * sizeof(uint8 *));
		memmove(g_sprites + (s_spritesCount - count + 94), g_sprites + (s_spritesCount - count + 98), (count - 98) * sizeof(uint8 *));
		s_spritesCount -= 4;
	} else if (expectedCount != count) {
		Warning("Sprites %-12s : %d sprites expected, found %d\n", filename, expectedCount, count);
	}

	free(buffer);
}

#ifndef ATARI_ST_ONLY
/* Credits use standalone one-sprite files. Return an owned sprite record
 * without adding it to the resident sprite table or unpacking it twice. */
uint8 *Sprite_LoadSingle(const char *filename)
{
	uint8 file;
	uint8 *buffer = NULL;
	uint32 length, offset;
	uint16 flags, size;

	if (!File_Exists(filename)) return NULL;
	file = File_Open(filename, FILE_MODE_READ);
	length = File_GetSize(file);
	if (length >= 14) buffer = malloc(length);
	if (buffer == NULL || File_Read(file, buffer, length) != length) {
		File_Close(file);
		free(buffer);
		return NULL;
	}
	File_Close(file);

	if (READ_LE_UINT16(buffer) != 1) goto invalid;
	offset = READ_LE_UINT32(buffer + 2) == 8 ? 10 : READ_LE_UINT16(buffer + 2);
	if (offset < 4 || offset > length - 10) goto invalid;
	flags = READ_LE_UINT16(buffer + offset);
	size = READ_LE_UINT16(buffer + offset + 6);
	if (size <= ((flags & 1) ? 26 : 10) || size > length - offset) goto invalid;
	if (!(flags & 2) && READ_LE_UINT16(buffer + offset + 8) > SPRITE_DECODE_BUFFER_SIZE) goto invalid;
	memmove(buffer, buffer + offset, size);
	return buffer;

invalid:
	free(buffer);
	return NULL;
}
#endif

/**
 * Gets the width of the given sprite.
 *
 * @param sprite The sprite.
 * @return The width.
 */
uint8 Sprite_GetWidth(uint8 *sprite)
{
	if (sprite == NULL) return 0;

	return sprite[3];
}

/**
 * Gets the height of the given sprite.
 *
 * @param sprite The sprite.
 * @return The height.
 */
uint8 Sprite_GetHeight(uint8 *sprite)
{
	if (sprite == NULL) return 0;

	return sprite[2];
}

/**
 * Decodes an image.
 *
 * @param source The encoded image.
 * @param dest The place the decoded image will be.
 * @return The size of the decoded image.
 */
static uint32 Sprites_Decode(uint8 *source, uint8 *dest)
{
	uint32 size = 0;

	switch(*source) {
		case 0x0:
			source += 2;
			size = READ_LE_UINT32(source);
			source += 4;
			source += READ_LE_UINT16(source);
			source += 2;
			memmove(dest, source, size);
			break;

		case 0x4:
			source += 6;
			source += READ_LE_UINT16(source);
			source += 2;
			size = Format80_Decode(dest, source, 0xFFFF);
			break;

		default: break;
	}

	return size;
}

#ifdef GFX_TILE_SIZE_STATS
/**
 * Report free memory, to judge whether pre-decoded tiles would fit.
 * See ATARI_TODO_TILE_PREDECODE.md.
 */
static void Tiles_Report_FreeMemory(void)
{
#if defined(TOS)
	/* Malloc(-1) reports the largest free block without allocating it.
	 * Under MiNT this is the largest contiguous block, not the total. */
	long biggest = (long)Malloc(-1L);
	Error("TILESTATS: largest free block %ld bytes (%ld KB)\n",
	      biggest, biggest / 1024);
#else
	Error("TILESTATS: free memory probe is TOS-only\n");
#endif
}
#endif /* GFX_TILE_SIZE_STATS */

#ifndef ATARI_ST_ONLY
/**
 * Allocate storage required by the tile loader before reading into it.
 */
static uint8 *Tiles_AllocChunk(uint32 length, const char *name)
{
	uint8 *buffer = calloc(1, length);
	if (buffer == NULL) {
		Error("Out of memory loading ICON.ICN %s (%lu bytes)\n", name, (unsigned long)length);
		exit(1);
	}
	return buffer;
}

/**
 * Loads an ICN file.
 * NOTE : should be called "tiles"
 *
 * @param filename The name of the file to load.
 * @param screenID The index of a memory block where to store loaded sprites.
 */
static void Tiles_LoadICNFile(const char *filename)
{
	uint8  fileIndex;

	uint32 tilesDataLength;
	uint32 tableLength;
	uint32 paletteLength;
	int8   info[4];

	fileIndex = ChunkFile_Open(filename);

	/* Get the length of the chunks */
	tilesDataLength = ChunkFile_Seek(fileIndex, HTOBE32(CC_SSET));
	tableLength     = ChunkFile_Seek(fileIndex, HTOBE32(CC_RTBL));
	paletteLength   = ChunkFile_Seek(fileIndex, HTOBE32(CC_RPAL));

	/* Read the header information */
	ChunkFile_Read(fileIndex, HTOBE32(CC_SINF), info, 4);
	GFX_Init_TilesInfo(info[0], info[1]);

	/* Get the SpritePixels chunk */
	free(g_tilesPixels);
	g_tilesPixels = Tiles_AllocChunk(tilesDataLength, "pixels");
	ChunkFile_Read(fileIndex, HTOBE32(CC_SSET), g_tilesPixels, tilesDataLength);
	tilesDataLength = Sprites_Decode(g_tilesPixels, g_tilesPixels);
	/*g_tilesPixels = realloc(g_tilesPixels, tilesDataLength);*/
#ifdef GFX_TILE_SIZE_STATS
	GFX_Report_TilesInfo(tilesDataLength);
	Tiles_Report_FreeMemory();
#endif


	/* Get the Table chunk */
	free(g_iconRTBL);
	g_iconRTBL = Tiles_AllocChunk(tableLength, "palette indices");
	ChunkFile_Read(fileIndex, HTOBE32(CC_RTBL), g_iconRTBL, tableLength);

	/* Get the Palette chunk */
	free(g_iconRPAL);
	g_iconRPAL = Tiles_AllocChunk(paletteLength, "palettes");
	ChunkFile_Read(fileIndex, HTOBE32(CC_RPAL), g_iconRPAL, paletteLength);

#ifndef ATARI_ST_ONLY
	/* The tile lookup tables identify a palette by its index into
	 * g_iconRPAL, so they must be dropped when its contents change. */
	GFX_InvalidateTileLut();

	/* Pre-decode tiles to one byte per pixel. Needs the pixels, the table
	 * and the palettes, so it has to come after all three are loaded. */
	GFX_Init_DecodedTiles(tilesDataLength);
#endif

#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		uint8 palette[256 * 3];
		if (File_ReadBlockFile("IBM.PAL", palette, sizeof(palette)) == sizeof(palette)) {
			GFX_InitPlanarTiles(tilesDataLength, palette);
		} else {
			Warning("Planar tile cache disabled: failed to read IBM.PAL\n");
		}
	}
#endif

	ChunkFile_Close(fileIndex);
}
#endif

static uint32 Sprites_ReadTileMap(void)
{
	uint32 iconMapWords;

	free(g_iconMap);
	g_iconMap = File_ReadWholeFileLE16("ICON.MAP", &iconMapWords);
	if (g_iconMap == NULL) {
		Error("Cannot load mandatory tile index ICON.MAP\n");
		exit(1);
	}

	g_veiledTileID    = g_iconMap[g_iconMap[ICM_ICONGROUP_FOG_OF_WAR] + 16];
	g_bloomTileID     = g_iconMap[g_iconMap[ICM_ICONGROUP_SPICE_BLOOM]];
	g_builtSlabTileID = g_iconMap[g_iconMap[ICM_ICONGROUP_CONCRETE_SLAB] + 2];
	g_landscapeTileID = g_iconMap[g_iconMap[ICM_ICONGROUP_LANDSCAPE]];
	g_wallTileID      = g_iconMap[g_iconMap[ICM_ICONGROUP_WALLS]];
	return iconMapWords;
}

#ifdef ATARI_ST_ONLY
static uint32 s_iconMapWords;

void Sprites_LoadTileMap(void)
{
	if (g_iconMap == NULL) s_iconMapWords = Sprites_ReadTileMap();
}
#endif

void Sprites_LoadTiles(void)
{
	uint32 iconMapWords;
	if (s_iconLoaded) return;

#ifdef ATARI_ST_ONLY
	Sprites_LoadTileMap();
	s_iconLoaded = GFX_LoadPlanarTiles(s_iconMapWords);
#else
	s_iconLoaded = true;
	Tiles_LoadICNFile("ICON.ICN");
	iconMapWords = Sprites_ReadTileMap();

#ifdef TOS
	GFX_ClassifyPlanarBuildingTiles(iconMapWords);
	GFX_InitPlanarRockArtwork(iconMapWords);
	GFX_InitPlanarSandArtwork(iconMapWords);
#endif
#ifdef TOS
	if (Video_Atari_CursorDirect()) return;
#endif
	Script_LoadFromFile("UNIT.EMC", g_scriptUnit, g_scriptFunctionsUnit, GFX_Screen_Get_ByIndex(SCREEN_2));
#endif
}

/**
 * Unloads the sprites for tiles.
 */
void Sprites_UnloadTiles(void)
{
	s_iconLoaded = false;
#ifdef ATARI_ST_ONLY
	AtariCPS_FreeHeaderButtons();
#endif
#ifdef TOS
	GUI_Widget_Viewport_ReleaseCursor();
	GFX_FreePlanarTiles();
#endif
}

/**
 * Loads a CPS file.
 *
 * @param filename The name of the file to load.
 * @param screenID The index of a memory block where to store loaded data.
 * @param palette Where to store the palette, if any.
 * @return The size of the loaded image.
 */
static uint32 Sprites_LoadCPSFile(const char *filename, Screen screenID, uint8 *palette)
{
	uint8 index;
	uint16 size;
	uint8 *buffer;
	uint8 *buffer2;
	uint16 paletteSize;

	buffer = GFX_Screen_Get_ByIndex(screenID);

	index = File_Open(filename, FILE_MODE_READ);
	if (index == FILE_INVALID) {
		Warning("Failed to open %s\n", filename);
		return 0;
	}

	size = File_Read_LE16(index);

	File_Read(index, buffer, 8);

	size -= 8;

	paletteSize = READ_LE_UINT16(buffer + 6);

	if (palette != NULL && paletteSize != 0) {
		File_Read(index, palette, paletteSize);
	} else {
		File_Seek(index, paletteSize, 1);
	}

	buffer[6] = 0;	/* dont read palette next time */
	buffer[7] = 0;
	size -= paletteSize;

	buffer2 = GFX_Screen_Get_ByIndex(screenID);
	buffer2 += GFX_Screen_GetSize_ByIndex(screenID) - size - 8;

	memmove(buffer2, buffer, 8);
	File_Read(index, buffer2 + 8, size);

	File_Close(index);

	return Sprites_Decode(buffer2, buffer);
}

/**
 * Loads an image.
 *
 * @param filename The name of the file to load.
 * @param memory1 The index of a memory block where to store loaded data.
 * @param memory2 The index of a memory block where to store loaded data.
 * @param palette Where to store the palette, if any.
 * @return The size of the loaded image.
 */
uint16 Sprites_LoadImage(const char *filename, Screen screenID, uint8 *palette)
{
#if 0
	uint8 index;
	uint32 header;

	index = File_Open(filename, FILE_MODE_READ);
	if (index == FILE_INVALID) return 0;

	File_Read(index, &header, 4);
	File_Close(index);
#endif
	return Sprites_LoadCPSFile(filename, screenID, palette) / 8000;
}

uint16 g_mouseSpriteIconIndex = 0xffff;	/*!< Index of `sprite` within g_sprites[], or 0xffff if not one of them.
                                          *   ENHANCEMENT -- lets the Atari ST/STE direct-planar cursor identify
                                          *   *which* MOUSE.SHP icon is being selected, so it can use a persistent
                                          *   per-icon pre-shifted bitplane cache (see Video_Atari_CursorUseIcon())
                                          *   instead of a pointer-identity cache key: g_mouseSprite is a single
                                          *   realloc()'d buffer reused (same address) across every icon, so
                                          *   comparing sprite pointers cannot tell two icons of the same size
                                          *   apart. */

void Sprites_SetMouseSprite(uint16 hotSpotX, uint16 hotSpotY, const uint8 *sprite)
{
	uint16 size;

	if (sprite == NULL || g_mouseDisabled != 0) return;

	g_mouseSpriteIconIndex = 0xffff;
	if (g_sprites != NULL) {
		uint16 i;
		for (i = 0; i < s_spritesCount; i++) {
			if (g_sprites[i] == sprite) {
				g_mouseSpriteIconIndex = i;
				break;
			}
		}
	}

	while (g_mouseLock != 0) sleepIdle();

	g_mouseLock++;

	GUI_Mouse_Hide();

	size = GFX_GetSize(READ_LE_UINT16(sprite + 3) + 16, sprite[5]);

	if (s_mouseSpriteBufferSize < size) {
		g_mouseSpriteBuffer = realloc(g_mouseSpriteBuffer, size);
		s_mouseSpriteBufferSize = size;
	}

	size = READ_LE_UINT16(sprite + 8) + 10;
	if ((*sprite & 0x1) != 0) size += 16;

	if (s_mouseSpriteSize < size) {
		g_mouseSprite = realloc(g_mouseSprite, size);
		s_mouseSpriteSize = size;
	}

	if ((*sprite & 0x2) != 0) {
		memcpy(g_mouseSprite, sprite, READ_LE_UINT16(sprite + 6));
	} else {
		uint8 *dst = (uint8 *)g_mouseSprite;
		uint8 flags = sprite[0] | 0x2;

		dst[0] = flags;
		dst[1] = sprite[1];
		dst += 2;
		sprite += 2;

		memcpy(dst, sprite, 6);
		dst += 6;
		sprite += 6;

		size = READ_LE_UINT16(sprite);
		dst[0] = sprite[0];
		dst[1] = sprite[1];
		dst += 2;
		sprite += 2;

		if ((flags & 0x1) != 0) {
			memcpy(dst, sprite, 16);
			dst += 16;
			sprite += 16;
		}

		Format80_Decode(dst, sprite, size);
	}

	g_mouseSpriteHotspotX = hotSpotX;
	g_mouseSpriteHotspotY = hotSpotY;

	sprite = g_mouseSprite;
	g_mouseHeight = sprite[5];
	g_mouseWidth = (READ_LE_UINT16(sprite + 3) >> 3) + 2;

	GUI_Mouse_Show();

	g_mouseLock--;
}

static void InitRegions(void)
{
	uint16 *regions = g_regions;
	uint16 i;
	char textBuffer[81];

	Ini_GetString("INFO", "TOTAL REGIONS", NULL, textBuffer, lengthof(textBuffer) - 1, g_fileRegionINI);

	sscanf(textBuffer, "%hu", &regions[0]);

	for (i = 0; i < regions[0]; i++) regions[i + 1] = 0xFFFF;
}

#ifdef TOS
void Sprites_CPS_FreeRegionClick(void)
{
	if (s_regionClickRuns == NULL) return;
	free(s_regionClickRuns); s_regionClickRuns = NULL;
	free(g_fileRegionINI); g_fileRegionINI = NULL;
	free(g_regions); g_regions = NULL;
}

static void Sprites_LoadInstalledRegionClick(const char *filename)
{
	char text[81], error[80], *end;
	uint8 index;
	uint32 length;
	long count;
	char *ini;
	bool readOK;

	Sprites_CPS_FreeRegionClick();
	s_regionClickRuns = AtariCPS_LoadRegionClick();
	if (s_regionClickRuns == NULL)
		GUI_Atari_ArtworkError("Missing or unusable region click map: ", ATARI_REGION_CLICK_FILE);

	snprintf(error, sizeof(error), "Missing or unusable strategic map data: %s", filename);
	index = File_Open(filename, FILE_MODE_READ);
	if (index == FILE_INVALID) {
		GUI_Atari_ArtworkError(error, NULL);
		return;
	}
	length = File_GetSize(index);
	ini = length != 0 && length < SIZE_MAX ? malloc((size_t)length + 1) : NULL;
	readOK = ini != NULL && File_Read(index, ini, length) == length;
	File_Close(index);
	g_fileRegionINI = ini;
	if (!readOK) {
		GUI_Atari_ArtworkError(error, NULL);
		return;
	}
	ini[length] = '\0';
	Ini_GetString("INFO", "TOTAL REGIONS", NULL, text, sizeof(text), ini);
	count = strtol(text, &end, 10);
	if (end == text || count < 0 || count > ATARI_REGION_ID_MAX) {
		GUI_Atari_ArtworkError(error, NULL);
		return;
	}
	g_regions = malloc(((size_t)count + 1) * sizeof(*g_regions));
	if (g_regions == NULL) {
		GUI_Atari_ArtworkError("Cannot allocate strategic map ownership table.", NULL);
		return;
	}
	g_regions[0] = (uint16)count;
	for (uint16 i = 1; i <= count; i++) g_regions[i] = 0xFFFF;
}
#endif

uint8 Sprites_CPS_RegionAt(uint16 x, uint16 y)
{
	if (x < 8 || x >= 312 || y < 24 || y >= 144) return 0;
	x -= 8;
	y -= 24;
#ifdef TOS
	if (s_regionClickRuns != NULL) return AtariCPS_RegionAt(s_regionClickRuns, x, y);
#endif
	return s_regionClickPixels != NULL ? s_regionClickPixels[y * 304 + x] : 0;
}

void Sprites_CPS_LoadRegionClick(void)
{
#ifndef ATARI_ST_ONLY
	uint8 *buf;
	uint8 i;
#endif
	char filename[16];

	snprintf(filename, sizeof(filename), "REGION%c.INI", g_table_houseInfo[g_playerHouseID].name[0]);
#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		Sprites_LoadInstalledRegionClick(filename);
		return;
	}
#endif
#ifndef ATARI_ST_ONLY
	buf = GFX_Screen_Get_ByIndex(SCREEN_2);

	s_regionClickPixels = buf;
	Sprites_LoadCPSFile("RGNCLK.CPS", SCREEN_2, NULL);
	for (i = 0; i < 120; i++) memcpy(buf + (i * 304), buf + 7688 + (i * 320), 304);
	buf += 120 * 304;

	g_fileRegionINI = buf;
	buf += File_ReadFile(filename, buf);

	/* REGION?.INI has an odd size for 2 of the 3 houses, which would leave
	 * g_regions on an odd address : uint16 access there is an address
	 * error on 68000 */
	if (((size_t)buf & 1) != 0) buf++;
	g_regions = (uint16 *)buf;

	InitRegions();
#endif
}

/**
 * Check if a spriteID is part of the veiling sprites.
 * @param spriteID The sprite to check for.
 * @return True if and only if the spriteID is part of the veiling sprites.
 */
bool Tile_IsUnveiled(uint16 tileID)
{
	if (tileID > g_veiledTileID) return true;
	if (tileID < g_veiledTileID - 15) return true;

	return false;
}

void Sprites_InitCursor(void)
{
#ifdef ATARI_ST_ONLY
	if (s_spritesCount != 0) return;
#endif
	Sprites_Load("MOUSE.SHP", NULL, 7);              /*   0 -   6 */
#ifdef TOS
	/* ENHANCEMENT -- pre-shift every cursor icon into all 16 possible
	 * horizontal sub-16px phases exactly once, right after it is loaded,
	 * instead of re-rendering/re-transposing it on almost every mouse
	 * move. See Video_Atari_CursorUseIcon() in video_atari.c. */
	Video_Atari_CursorPreloadIcons();
#endif /* TOS */
}

#ifdef ATARI_ST_ONLY
static bool s_uiSpritesLoaded;

enum {
	MENTAT_CONTROLS_FIRST = 373, MENTAT_CONTROLS_COUNT = 14,
	MENTAT_PORTRAIT_FIRST = 387, MENTAT_PORTRAIT_COUNT = 15,
	REGION_SPRITES_FIRST = 477, REGION_SPRITES_COUNT = 28
};
static uint8 *s_mentatControls, *s_mentatPortrait, *s_regionSprites;

/* The scene owns the packed file. Its sprite slots borrow pointers into it. */
static uint8 *Sprites_LoadSceneBank(const char *filename, uint16 first, uint16 count)
{
	uint8 *records[REGION_SPRITES_COUNT] = {NULL};
	uint8 file, *data;
	uint32 length, tableEnd;
	bool wide;

	if (!File_Exists(filename)) {
		Warning("Missing scene sprite bank %s\n", filename);
		return NULL;
	}
	file = File_Open(filename, FILE_MODE_READ);
	length = File_GetSize(file);
	data = malloc(length);
	if (data == NULL) {
		File_Close(file);
		Error("Out of memory loading %s (%lu bytes)\n", filename, (unsigned long)length);
		return NULL;
	}
	bool readOK = File_Read(file, data, length) == length;
	File_Close(file);
	if (!readOK || length < 6 || READ_LE_UINT16(data) != count) goto invalid;

	wide = READ_LE_UINT32(data + 2) == 4 + (uint32)count * 4;
	tableEnd = 2 + (uint32)count * (wide ? 4 : 2);
	if (tableEnd > length) goto invalid;
	for (uint16 i = 0; i < count; i++) {
		uint32 offset = wide ? READ_LE_UINT32(data + 2 + 4 * i) : READ_LE_UINT16(data + 2 + 2 * i);
		uint16 flags, size;
		if (offset == 0) continue;
		if (offset > length || (wide && length - offset < 2)) goto invalid;
		if (wide) offset += 2;
		if (offset < tableEnd || length - offset < 10) goto invalid;
		flags = READ_LE_UINT16(data + offset);
		size = READ_LE_UINT16(data + offset + 6);
		if (size < ((flags & 1) ? 26 : 10) || size > length - offset ||
		    (!(flags & 2) && READ_LE_UINT16(data + offset + 8) > SPRITE_DECODE_BUFFER_SIZE)) goto invalid;
		records[i] = data + offset;
	}
	memcpy(g_sprites + first, records, count * sizeof(*records));
	return data;

invalid:
	Error("Invalid scene sprite bank %s\n", filename);
	free(data);
	return NULL;
}

void Sprites_UnloadMentat(void)
{
	if (s_mentatControls == NULL) return;
	memset(g_sprites + MENTAT_CONTROLS_FIRST, 0,
	    (REGION_SPRITES_FIRST - MENTAT_CONTROLS_FIRST) * sizeof(*g_sprites));
	free(s_mentatControls);
	free(s_mentatPortrait);
	s_mentatControls = s_mentatPortrait = NULL;
}

bool Sprites_LoadMentat(uint8 houseID)
{
	static const char * const portraits[HOUSE_MAX] = {
		"MENSHPH.SHP", "MENSHPA.SHP", "MENSHPO.SHP",
		"MENSHPM.SHP", "MENSHPM.SHP", "MENSHPM.SHP"
	};
	const char *controls = String_GenerateFilename("MENTAT");

	assert(s_mentatControls == NULL && houseID < HOUSE_MAX);
	if (!File_Exists(controls)) controls = "MENTAT.SHP";
	s_mentatControls = Sprites_LoadSceneBank(controls, MENTAT_CONTROLS_FIRST, MENTAT_CONTROLS_COUNT);
	if (s_mentatControls == NULL) return false;
	s_mentatPortrait = Sprites_LoadSceneBank(portraits[houseID],
	    MENTAT_PORTRAIT_FIRST + houseID * MENTAT_PORTRAIT_COUNT, MENTAT_PORTRAIT_COUNT);
	if (s_mentatPortrait != NULL) return true;
	Sprites_UnloadMentat();
	return false;
}

bool Sprites_LoadStrategicPieces(void)
{
	assert(s_regionSprites == NULL);
	s_regionSprites = Sprites_LoadSceneBank("PIECES.SHP", REGION_SPRITES_FIRST, REGION_SPRITES_COUNT);
	return s_regionSprites != NULL;
}

void Sprites_UnloadStrategicPieces(void)
{
	if (s_regionSprites == NULL) return;
	memset(g_sprites + REGION_SPRITES_FIRST, 0, REGION_SPRITES_COUNT * sizeof(*g_sprites));
	free(s_regionSprites);
	s_regionSprites = NULL;
}
#endif

void Sprites_InitUI(void)
{
#ifdef ATARI_ST_ONLY
	if (s_uiSpritesLoaded) return;
	s_uiSpritesLoaded = true;
#endif
	Sprites_Load(String_GenerateFilename("BTTN"), NULL, 5); /*   7 -  11 */
#ifdef ATARI_ST_ONLY
	if (!AtariShapes_Load())
		GUI_Atari_ArtworkError("Cannot load prepared SHAPES artwork. See error.log.", NULL);
#endif
	Sprites_Load("SHAPES.SHP", NULL, 99);            /*  12 - 110 */
#ifdef TOS
	GUI_InitCreditsCache();
#ifndef ATARI_ST_ONLY
	GUI_InitMinimapIconCache();
#endif
#endif
}

void Sprites_Init(void)
{
#ifdef ATARI_ST_ONLY
	static bool loaded;
	if (loaded) return;
	loaded = true;
#endif
	Sprites_InitCursor();
	Sprites_InitUI();
#ifndef ATARI_ST_ONLY
	Sprites_Load("UNITS2.SHP", NULL, 40);            /* 111 - 150 */
	Sprites_Load("UNITS1.SHP", NULL, 87);            /* 151 - 237 */
	Sprites_Load("UNITS.SHP", NULL, 117);            /* 238 - 354 */
#endif
#ifdef ATARI_ST_ONLY
	/* Keep the original IDs for the scene-local banks and strategic arrows. */
	const uint16 count = ATARI_FACTORY_BUTTON_COUNT + REGION_SPRITES_FIRST +
	    REGION_SPRITES_COUNT - s_spritesCount;
	uint8 **slots = realloc(g_sprites, (s_spritesCount + count) * sizeof(*g_sprites));
	if (slots == NULL) {
		Error("Cannot reserve scene sprite IDs\n");
		exit(EXIT_FAILURE);
	}
	g_sprites = slots;
	memset(g_sprites + s_spritesCount, 0, count * sizeof(*g_sprites));
	s_spritesCount += count;
#else
	Sprites_Load(String_GenerateFilename("CHOAM"), "CHOAMSHP.SHP", 18); /* 355 - 372 */
	Sprites_Load(String_GenerateFilename("MENTAT"), "MENTAT.SHP", 14);  /* 373 - 386 */
	Sprites_Load("MENSHPH.SHP", NULL, 15);           /* 387 - 401 */
	Sprites_Load("MENSHPA.SHP", NULL, 15);           /* 402 - 416 */
	Sprites_Load("MENSHPO.SHP", NULL, 15);                    /* 417 - 431 */
	Sprites_Load("MENSHPM.SHP", NULL, 15);                    /* 432 - 446 (Placeholder - Fremen) */
	Sprites_Load("MENSHPM.SHP", NULL, 15);                    /* 447 - 461 (Placeholder - Sardaukar) */
	Sprites_Load("MENSHPM.SHP", NULL, 15);                    /* 462 - 476 */
	Sprites_Load("PIECES.SHP", NULL, 28);                     /* 477 - 504 */
#endif
	Sprites_Load("ARROWS.SHP", NULL, 9);                      /* 505 - 513 */
#if defined(TOS) && !defined(ATARI_ST_ONLY)
	GUI_InitViewportSpriteCache();
#endif
}

void Sprites_Uninit(void)
{
	uint16 i;
#ifdef TOS
	Sprites_CPS_FreeRegionClick();
	GUI_FreeViewportSpriteCache();
#ifndef ATARI_ST_ONLY
	GUI_FreeMinimapIconCache();
#endif
#endif

#ifdef ATARI_ST_ONLY
	AtariShapes_Free();
	Sprites_UnloadMentat();
	Sprites_UnloadStrategicPieces();
#endif
	for (i = 0; i < s_spritesCount; i++) free(g_sprites[i]);
	free(g_sprites); g_sprites = NULL;

	free(g_mouseSpriteBuffer); g_mouseSpriteBuffer = NULL;
	free(g_mouseSprite); g_mouseSprite = NULL;

#ifdef ATARI_ST_ONLY
	AtariCPS_FreeHeaderButtons();
	GFX_FreePlanarTiles();
#else
	free(g_tilesPixels); g_tilesPixels = NULL;
	free(g_iconRTBL); g_iconRTBL = NULL;
	free(g_iconRPAL); g_iconRPAL = NULL;
	GFX_FreeDecodedTiles();
	GFX_InvalidateTileLut();
#endif

	free(g_iconMap); g_iconMap = NULL;
}
