/** @file src/gfx.c Graphics routines. */

#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"

#include "gfx.h"

#include "gui/widget.h"
#include "house.h"
#ifdef TOS
#include "map.h"
#endif
#include "opendune.h"
#include "sprites.h"
#include "video/video.h"
#include "os/common.h"
#include "os/error.h"
#ifdef ATARI_ST_ONLY
#include "atari_pack.h"
#include "os/endian.h"
#include "video/atari_tiles.h"
#endif
#if defined(ATARI_ST_ONLY) && defined(ATARI_WSA_INSTALLER)
#include <multichar.h>
#include "inifile.h"
uint8 *g_tilesPixels, *g_iconRTBL, *g_iconRPAL;
uint16 *g_iconMap;
bool g_dune2_enhanced;
#endif

uint8 g_paletteActive[256 * 3];uint8 *g_palette1 = NULL;
uint8 *g_palette2 = NULL;
uint8 *g_paletteMapping1 = NULL;
uint8 *g_paletteMapping2 = NULL;

#if !defined(ATARI_ST_ONLY) || defined(GFX_TILE_SIZE_STATS)
static uint16 s_tileSpacing  = 0;	/* bytes to skip between each line. == SCREEN_WIDTH - 2*s_tileWidth */
#endif
static uint16 s_tileHeight   = 0;	/* "icon" sprites height (lines) */
static uint16 s_tileWidth    = 0;	/* "icon" sprites width in bytes. each bytes contains 2 pixels. 4 MSB = left, 4 LSB = right */
static uint8  s_tileMode     = 0;
static uint8  s_tileByteSize = 0;	/* size in byte of one sprite pixel data = s_tileHeight * s_tileWidth / 2 */

#ifndef ATARI_ST_ONLY
/* ENHANCEMENT -- Tiles pre-decoded to one byte per pixel at load time.
 *
 * g_tilesPixels packs two pixels per byte, so GFX_DrawTile had to split each
 * byte and map both nibbles through the tile's palette on every draw. That
 * expansion is a pure function of the tile data and its palette, so it is
 * hoisted to load time: tiles are decoded once into 8-bit chunky pixels and
 * the inner loop becomes a block copy.
 *
 * This is possible because g_iconRPAL entries are not RGB palettes but 16
 * bytes of 8-bit indices into the main 256-colour palette; the drawn pixel
 * is an ordinary main-palette index either way.
 *
 * Measured on ICON.ICN: 389 tiles of 16x16, 128 bytes packed -> 256 decoded,
 * so the cache costs 97 KB (49 KB more than the packed data it supplements)
 * against 979 KB free. If the allocation fails the old nibble-LUT path is
 * used unchanged, so this degrades gracefully.
 *
 * House recolouring (the 0x9x band, ~1.5% of calls) synthesises a palette
 * per call and cannot be pre-decoded; those calls keep the old path.
 *
 * Measured on m68000, at a comparable workload (viewport tiles 11838 ->
 * 11665): GFX_DrawTile 6.706% -> 2.853% of runtime, 12818 -> 5932 cycles
 * per call (-53.7%). The opaque inner loop went from 80.09 cycles per
 * source byte to 8.71, and the transparent one from 98.18 per byte to
 * 45.02 per pixel. */
static uint8 *s_tilesDecoded = NULL;	/* tileCount * (s_tileByteSize * 2) bytes, or NULL */
static uint8 *s_tileHasTransparency = NULL;	/* one flag per tile */
static uint16 s_tileCount = 0;
#endif

#if !defined(ATARI_ST_ONLY) || defined(ATARI_WSA_INSTALLER)
static uint8 GFX_TileHouseColor(uint8 colour, uint8 houseID)
{
	if ((colour & 0xf0) == 0x90 && (colour <= 0x96 || !g_dune2_enhanced)) colour += houseID << 4;
	return colour;
}
#endif

#ifdef TOS
uint16 *s_planarTiles;	/* the three below are read by atari_viewport_tile.s */
static uint16 *s_planarTileMasks;
static uint16 *s_planarTileIndex;
uint8 *s_planarTileReady;	/* opacity class; zero only in the generic lazy path */
uint16 *s_planarTileHouse[HOUSE_MAX];	/* per-house base of s_planarTileIndex */
static uint16 s_planarTileCount, s_planarVariants;
#if !defined(ATARI_ST_ONLY) || defined(ATARI_WSA_INSTALLER)
static uint8 s_planarBuildingTiles[512 / 8];
static uint16 s_planarRockTile = 0xffff, s_planarRockArtwork;
static uint16 s_planarSandTile = 0xffff, s_planarSandArtwork;
#endif
static uint16 s_viewportFogPixels[64], s_viewportFogMasks[16];
static bool s_viewportFogReady;
static uint16 s_fogWritable[17][16];
static uint8 s_fogType[128];
static uint32 s_protectionDirtyRows[10];
static bool s_fogWritableReady, s_protectionDebug, s_protectionDirty;
static uint16 s_protectionPosition = 0xffff;
static uint16 s_protectionColumns;
/* Ground + overlay composites are pinned to the map cell: the slot is
 * (x & 15) + 16 * (y mod 10), so a 15x10 viewport window never has two cells in
 * one slot and scrolling reuses slots without moving data (the cell entering
 * an edge takes the slot of the cell leaving the opposite edge). Each slot is
 * tagged with its (ground index, overlay index) pair; a mismatch recomposes
 * that slot only. */
enum { PLANAR_COMPOSITE_SLOTS = 160 };
static uint8 s_planarCompositeReady[PLANAR_COMPOSITE_SLOTS];
static uint32 s_planarCompositeTag[PLANAR_COMPOSITE_SLOTS];
static uint8 s_planarRowSlot[64];	/* (y mod 10) * 16 */
static uint16 s_planarComposites[PLANAR_COMPOSITE_SLOTS][64];
static uint16 s_planarCompositeMasks[PLANAR_COMPOSITE_SLOTS][16];
static struct {
	uint32 tiles;
	uint16 style;
	bool opaque;
	uint16 pixels[64], masks[16];
} s_selectionTiles[9];

enum { PLANAR_TILE_MIXED = 1, PLANAR_TILE_EMPTY, PLANAR_TILE_OPAQUE };

#ifndef ATARI_ST_ONLY
static const uint16 *GFX_PlanarTileCopySource(const uint16 *pixels, uint8 opacity,
                                            const uint16 *overlayPixels, uint8 overlayOpacity)
{
	if (overlayPixels != NULL && overlayOpacity == PLANAR_TILE_OPAQUE) return overlayPixels;
	if (opacity == PLANAR_TILE_OPAQUE &&
	    (overlayPixels == NULL || overlayOpacity == PLANAR_TILE_EMPTY)) return pixels;
	return NULL;
}
#endif

void GFX_FreePlanarTiles(void)
{
#ifndef ATARI_WSA_INSTALLER
	Video_Atari_DisplayListFlush();
	Video_Atari_ResetViewportProtection();
	s_fogWritableReady = false;
	s_protectionPosition = 0xffff;
	s_protectionDirty = false;
	memset(s_protectionDirtyRows, 0, sizeof(s_protectionDirtyRows));
	s_viewportFogReady = false;
	memset(s_selectionTiles, 0, sizeof(s_selectionTiles));
	memset(s_planarCompositeReady, 0, sizeof(s_planarCompositeReady));
#endif
	memset(s_planarTileHouse, 0, sizeof(s_planarTileHouse));
#if !defined(ATARI_ST_ONLY) || defined(ATARI_WSA_INSTALLER)
	memset(s_planarBuildingTiles, 0, sizeof(s_planarBuildingTiles));
	s_planarRockTile = 0xffff;
	s_planarSandTile = 0xffff;
#endif
	free(s_planarTiles);
	free(s_planarTileMasks);
	free(s_planarTileIndex);
	free(s_planarTileReady);
	s_planarTiles = s_planarTileMasks = s_planarTileIndex = NULL;
	s_planarTileReady = NULL;
	s_planarTileCount = s_planarVariants = 0;
}

bool GFX_PlanarTilesReady(void)
{
	return s_planarTiles != NULL;
}

#if !defined(ATARI_ST_ONLY) || defined(ATARI_WSA_INSTALLER)
void GFX_ClassifyPlanarBuildingTiles(uint32 iconMapWords)
{
	uint16 first, buildings;
	uint32 i;

	if (!GFX_PlanarTilesReady() || !Video_Atari_Mono()) return;
	if (iconMapWords <= ICM_ICONGROUP_HOUSE_PALACE) goto bad_map;
	first = g_iconMap[ICM_ICONGROUP_ROCK_CRATERS];
	buildings = g_iconMap[ICM_ICONGROUP_HOUSE_PALACE];
	if (first <= ICM_ICONGROUP_HOUSE_PALACE || first > buildings || buildings >= iconMapWords) goto bad_map;
	/* Building groups run to the end of ICON.MAP, including animation
	 * frames. Shared icons (e.g. slabs) keep their ordinary tile mapping. */
	for (i = buildings; i < iconMapWords; i++) {
		uint16 id = g_iconMap[i];
		if (id < 512 && id < s_planarTileCount) s_planarBuildingTiles[id >> 3] |= 1u << (id & 7);
	}
	for (i = first; i < buildings; i++) {
		uint16 id = g_iconMap[i];
		if (id < 512) s_planarBuildingTiles[id >> 3] &= ~(1u << (id & 7));
	}
	s_planarBuildingTiles[0] &= ~1u;
	return;

bad_map:
	Warning("Invalid ICON.MAP building range; using regular tile dithering\n");
}

void GFX_InitPlanarRockArtwork(uint32 iconMapWords)
{
	enum { ROCK_INTERIOR = 16, MOUNTAIN_INTERIOR = 48 };
	uint32 landscape;
	uint16 rock, mountain;

	if (!GFX_PlanarTilesReady() || !Video_Atari_Mono()) return;
	if (iconMapWords <= ICM_ICONGROUP_LANDSCAPE) goto bad_map;
	landscape = g_iconMap[ICM_ICONGROUP_LANDSCAPE];
	if (landscape + MOUNTAIN_INTERIOR >= iconMapWords) goto bad_map;
	rock = g_iconMap[landscape + ROCK_INTERIOR] & 0x1ff;
	mountain = g_iconMap[landscape + MOUNTAIN_INTERIOR] & 0x1ff;
	if (rock == 0 || mountain == 0 || rock >= s_planarTileCount || mountain >= s_planarTileCount) goto bad_map;
	s_planarRockTile = rock;
	s_planarRockArtwork = mountain;
	return;

bad_map:
	Warning("Invalid ICON.MAP rock or mountain tile; keeping original rock artwork\n");
}

void GFX_InitPlanarSandArtwork(uint32 iconMapWords)
{
	enum { LIGHT_SPICE_INTERIOR = 49 + 15 };
	uint16 landscape, sand, spice;

	if (!GFX_PlanarTilesReady() || Video_Atari_Mono()) return;
	if (iconMapWords <= ICM_ICONGROUP_LANDSCAPE) goto bad_map;
	landscape = g_iconMap[ICM_ICONGROUP_LANDSCAPE];
	if (landscape <= ICM_ICONGROUP_LANDSCAPE || (uint32)landscape + LIGHT_SPICE_INTERIOR >= iconMapWords) goto bad_map;
	sand = g_iconMap[landscape] & 0x1ff;
	spice = g_iconMap[landscape + LIGHT_SPICE_INTERIOR] & 0x1ff;
	if (sand == 0 || spice == 0 || sand == spice || sand >= s_planarTileCount || spice >= s_planarTileCount) goto bad_map;
	s_planarSandTile = sand;
	s_planarSandArtwork = spice;
	return;

bad_map:
	Warning("Invalid ICON.MAP sand or spice tile; keeping original sand artwork\n");
}

static uint16 GFX_FillPlanarTile(uint16 tileID, uint8 houseID, uint16 index)
{
	const uint8 *source, *palette;
	uint8 colours[16];
	uint16 line, col;
	uint16 allMask = 0xffff, anyMask = 0;

	source = g_tilesPixels + (uint32)tileID * s_tileByteSize;
	palette = g_iconRPAL + (g_iconRTBL[tileID] << 4);
	for (col = 0; col < 16; col++) colours[col] = GFX_TileHouseColor(palette[col], houseID);
	for (line = 0; line < 16; line++) {
		uint16 mask = 0xffff;
		if (palette[0] == 0) {
			mask = 0;
			for (col = 0; col < 8; col++) {
				uint8 pair = source[line * 8 + col];
				if (palette[pair >> 4] != 0) mask |= 0x8000u >> (col * 2);
				if (palette[pair & 15] != 0) mask |= 0x4000u >> (col * 2);
			}
		}
		s_planarTileMasks[(uint32)tileID * 16 + line] = mask;
		allMask &= mask;
		anyMask |= mask;
	}
	if (tileID == s_planarRockTile && allMask == 0xffff) {
		/* Replace only the pixels, keeping the rock tile's cache key and mask. */
		source = g_tilesPixels + (uint32)s_planarRockArtwork * s_tileByteSize;
		palette = g_iconRPAL + (g_iconRTBL[s_planarRockArtwork] << 4);
		Video_Atari_DecodePlanarBuildingTile(source, palette, s_planarTiles + (uint32)index * 64);
	} else if (tileID == s_planarSandTile && allMask == 0xffff) {
		enum { RED_SPICE = 218, LIGHT_SAND = 88 }; /* IBM.PAL indices */

		source = g_tilesPixels + (uint32)s_planarSandArtwork * s_tileByteSize;
		palette = g_iconRPAL + (g_iconRTBL[s_planarSandArtwork] << 4);
		for (col = 0; col < 16; col++) colours[col] = palette[col] == RED_SPICE ? LIGHT_SAND : palette[col];
		Video_Atari_DecodePlanarTile(source, colours, s_planarTiles + (uint32)index * 64);
	} else if (tileID < 512 && (s_planarBuildingTiles[tileID >> 3] & (1u << (tileID & 7))) != 0)
		Video_Atari_DecodePlanarBuildingTile(source, colours, s_planarTiles + (uint32)index * 64);
	else
		Video_Atari_DecodePlanarTile(source, colours, s_planarTiles + (uint32)index * 64);
	s_planarTileReady[index] = allMask == 0xffff ? PLANAR_TILE_OPAQUE :
	                          anyMask == 0 ? PLANAR_TILE_EMPTY : PLANAR_TILE_MIXED;
	return index;
}
#endif

static inline uint16 GFX_GetPlanarTile(uint16 tileID, uint8 houseID)
{
	uint16 index = s_planarTileHouse[houseID][tileID];

#ifndef ATARI_ST_ONLY
	if (s_planarTileReady[index]) return index;
	return GFX_FillPlanarTile(tileID, houseID, index);
#else
	return index;
#endif
}

void GFX_InvalidateViewportProtection(uint16 packed)
{
	uint16 offset = packed - s_protectionPosition;
	uint16 row = offset >> 6, col = offset & 63;

	if (s_protectionPosition == 0xffff || row >= 10 || col >= g_viewportColumns) return;
	s_protectionDirtyRows[row] |= 1UL << col;
	s_protectionDirty = true;
}

void GFX_PrepareViewportProtection(bool force)
{
	uint16 row, col;

	if (!s_fogWritableReady) {
		const uint16 *fog = &g_iconMap[g_iconMap[ICM_ICONGROUP_FOG_OF_WAR]];
		uint16 i, line;
		memset(s_fogType, 0, sizeof(s_fogType));
		memset(s_fogWritable, 0, sizeof(s_fogWritable));
		for (i = 1; i < 16; i++) {
			uint16 id = fog[i];
			assert(id < lengthof(s_fogType));
			s_fogType[id] = i;
			if (i == 15) continue;
			GFX_GetPlanarTile(id, 0);
			for (line = 0; line < 16; line++)
				s_fogWritable[i][line] = (uint16)~s_planarTileMasks[id * 16 + line];
		}
		assert(g_veiledTileID < lengthof(s_fogType));
		s_fogType[g_veiledTileID] = 16;
		s_fogWritableReady = true;
		force = true;
	}
	force |= s_protectionPosition == 0xffff || s_protectionColumns != g_viewportColumns ||
	    s_protectionDebug != g_debugScenario;
	if (!force && s_protectionPosition != g_viewportPosition) {
		int16 dx = (g_viewportPosition & 63) - (s_protectionPosition & 63);
		int16 dy = (g_viewportPosition >> 6) - (s_protectionPosition >> 6);
		force = !Video_Atari_ShiftViewportFog(dx, dy, s_protectionDirtyRows);
		s_protectionDirty = true;
	}
	if (!force && !s_protectionDirty) return;
	for (row = 0; row < 10; row++) {
		uint32 pending = force ? VIEWPORT_COLUMN_BITS : s_protectionDirtyRows[row];
		for (col = 0; pending != 0; col++, pending >>= 1) {
			uint16 overlay, type;
			if ((pending & 1) == 0) continue;
			overlay = g_map[g_viewportPosition + (row << 6) + col].overlayTileID;
			type = g_debugScenario ? 0 : s_fogType[overlay];
			Video_Atari_SetViewportFog(col, row, type != 0 ? s_fogWritable[type] : NULL);
		}
		s_protectionDirtyRows[row] = 0;
	}
	Video_Atari_UpdateViewportFogColumns();
	s_protectionDirty = false;
	s_protectionPosition = g_viewportPosition;
	s_protectionColumns = g_viewportColumns;
	s_protectionDebug = g_debugScenario;
}

#ifndef ATARI_ST_ONLY
void GFX_DrawPlanarTile(uint16 tileID, uint16 x, uint16 y, uint8 houseID)
{
	uint16 index;
	assert(s_planarTiles != NULL && tileID < s_planarTileCount && houseID < HOUSE_MAX);
	index = GFX_GetPlanarTile(tileID, houseID);
	Video_Atari_DrawPlanarTile(s_planarTiles + (uint32)index * 64,
	    s_planarTileMasks + (uint32)tileID * 16, x, y,
	    GFX_PlanarTileCopySource(s_planarTiles + (uint32)index * 64,
	        s_planarTileReady[index], NULL, PLANAR_TILE_EMPTY));
}
#endif

static uint8 GFX_ComposePlanarTile(const uint16 *pixels, const uint16 *masks,
                                  const uint16 *overlay, const uint16 *overlayMasks,
                                  uint16 *result, uint16 *resultMasks)
{
	uint16 row, allMask = 0xffff, anyMask = 0;

	Video_Atari_ComposePlanarTile(pixels, masks, overlay, overlayMasks, result, resultMasks);
	for (row = 0; row < 16; row++) {
		allMask &= resultMasks[row];
		anyMask |= resultMasks[row];
	}
	return allMask == 0xffff ? PLANAR_TILE_OPAQUE :
	       anyMask == 0 ? PLANAR_TILE_EMPTY : PLANAR_TILE_MIXED;
}

static uint16 GFX_PlanarCompositeSlot(uint16 tileID, uint16 fogTileID, uint8 houseID, uint16 packed)
{
	const uint16 *map = s_planarTileHouse[houseID];
	uint16 index = map[tileID], fogIndex = map[fogTileID];
	uint16 slot = (packed & 15) + s_planarRowSlot[packed >> 6];
	uint32 tag = ((uint32)index << 16) | fogIndex;

	if (s_planarCompositeReady[slot] != 0 && s_planarCompositeTag[slot] == tag) return slot;
	if (s_planarCompositeReady[slot] != 0) Video_Atari_DisplayListFlush();
#ifndef ATARI_ST_ONLY
	if (s_planarTileReady[index] == 0) GFX_FillPlanarTile(tileID, houseID, index);
	if (s_planarTileReady[fogIndex] == 0) GFX_FillPlanarTile(fogTileID, houseID, fogIndex);
#endif
	s_planarCompositeReady[slot] = GFX_ComposePlanarTile(
	    s_planarTiles + (uint32)index * 64, s_planarTileMasks + (uint32)tileID * 16,
	    s_planarTiles + (uint32)fogIndex * 64, s_planarTileMasks + (uint32)fogTileID * 16,
	    s_planarComposites[slot], s_planarCompositeMasks[slot]);
	s_planarCompositeTag[slot] = tag;
	return slot;
}

#ifndef ATARI_ST_ONLY
void GFX_DrawPlanarTileFogged(uint16 tileID, uint16 fogTileID, uint16 x, uint16 y, uint8 houseID, uint16 packed)
{
	uint16 slot;

	assert(s_planarTiles != NULL && tileID < s_planarTileCount && fogTileID < s_planarTileCount && houseID < HOUSE_MAX);
	slot = GFX_PlanarCompositeSlot(tileID, fogTileID, houseID, packed);
	Video_Atari_DrawPlanarTile(s_planarComposites[slot], s_planarCompositeMasks[slot], x, y,
	    s_planarCompositeReady[slot] == PLANAR_TILE_OPAQUE ? s_planarComposites[slot] : NULL);
}
#endif

static void GFX_PreparePlanarFogTile(void)
{
	assert(s_planarTiles != NULL);
	if (!s_viewportFogReady) {
#ifndef ATARI_ST_ONLY
		uint8 source[128] = {0}, colours[16];
		memset(colours, 12, sizeof(colours));
		Video_Atari_DecodePlanarTile(source, colours, s_viewportFogPixels);
#endif
		memset(s_viewportFogMasks, 0xff, sizeof(s_viewportFogMasks));
		s_viewportFogReady = true;
	}
}

#ifndef ATARI_ST_ONLY
void GFX_DrawPlanarFogTile(uint16 x, uint16 y)
{
	GFX_PreparePlanarFogTile();
	Video_Atari_DrawPlanarTile(s_viewportFogPixels, s_viewportFogMasks, x, y, s_viewportFogPixels);
}
#endif

/* Viewport repair entry points: col is 0..14, row 0..9 within the viewport.
 * Cached opaque tiles queue on either backend; cursor overlaps and
 * transparent tiles use the general draw. */
void GFX_DrawPlanarViewportFog(uint16 col, uint16 row)
{
	GFX_PreparePlanarFogTile();
	if (Video_Atari_QueueViewportTile(s_viewportFogPixels, col, row)) return;
	Video_Atari_DrawPlanarTile(s_viewportFogPixels, s_viewportFogMasks, col << 4, (row << 4) + 40,
	    s_viewportFogPixels);
}

#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_DIRECT_TERRAIN)
#ifdef ATARI_EXPERIMENT_UNGUARDED_TERRAIN
static const uint16 *GFX_ResolveDirectTerrainPixels(uint16 packed)
#else
bool GFX_TryQueueTerrainTile(uint16 packed, uint16 col, uint16 row)
#endif
{
	const Tile *t = &g_map[packed];
	uint16 overlay = g_debugScenario ? 0 : t->overlayTileID;
	const uint16 *pixels;

	if (overlay == 0) {
		uint16 index = GFX_GetPlanarTile(t->groundTileID, t->houseID);
#ifndef ATARI_EXPERIMENT_UNGUARDED_TERRAIN
		if (s_planarTileReady[index] != PLANAR_TILE_OPAQUE) return false;
#endif
		pixels = s_planarTiles + (uint32)index * 64;
	} else if (overlay == g_veiledTileID || overlay == g_iconMap[g_iconMap[ICM_ICONGROUP_FOG_OF_WAR] + 15]) {
		GFX_PreparePlanarFogTile();
		pixels = s_viewportFogPixels;
	} else {
		uint16 slot = GFX_PlanarCompositeSlot(t->groundTileID, overlay, t->houseID, packed);
#ifndef ATARI_EXPERIMENT_UNGUARDED_TERRAIN
		if (s_planarCompositeReady[slot] != PLANAR_TILE_OPAQUE) return false;
#endif
		pixels = s_planarComposites[slot];
	}
#ifdef ATARI_EXPERIMENT_UNGUARDED_TERRAIN
	return pixels;
#else
	Video_Atari_DisplayListCheck(VIDEO_ATARI_DISPLAY_TILE_ROW_BYTES / VIEWPORT_MAX_COLUMNS);
	return Video_Atari_QueueViewportTile(pixels, col, row);
#endif
}

#ifdef ATARI_EXPERIMENT_UNGUARDED_TERRAIN
const uint16 *g_gfxDirectTerrainPixels[GFX_DIRECT_TERRAIN_ROWS][GFX_DIRECT_TERRAIN_COLUMNS];
static uint16 s_directTerrainOrigin = 0xffff;

void GFX_PrimeDirectTerrainPixels(uint16 origin)
{
	if (s_directTerrainOrigin == origin) return;
	for (uint16 y = 0; y < GFX_DIRECT_TERRAIN_ROWS; y++)
		for (uint16 x = 0; x < GFX_DIRECT_TERRAIN_COLUMNS; x++)
			GFX_RefreshDirectTerrainPixels(origin + (y << 6) + x, x, y);
	s_directTerrainOrigin = origin;
}

void GFX_RefreshDirectTerrainPixels(uint16 packed, uint16 col, uint16 row)
{
	g_gfxDirectTerrainPixels[row][col] = GFX_ResolveDirectTerrainPixels(packed);
}

void GFX_InvalidateDirectTerrainPixels(void)
{
	s_directTerrainOrigin = 0xffff;
}
#endif
#endif

void GFX_DrawPlanarViewportTile(uint16 tileID, uint16 overlayID, uint16 col, uint16 row, uint8 houseID, uint16 packed, const VideoAtariTerrainRipple *ripple)
{
	uint16 index, slot;
	const uint16 *pixels, *masks;
	uint8 opacity;

	assert(s_planarTiles != NULL && tileID < s_planarTileCount && overlayID < s_planarTileCount && houseID < HOUSE_MAX);
	if (overlayID == 0) {
		index = GFX_GetPlanarTile(tileID, houseID);
		opacity = s_planarTileReady[index];
		pixels = s_planarTiles + (uint32)index * 64;
		masks = s_planarTileMasks + (uint32)tileID * 16;
	} else {
		slot = GFX_PlanarCompositeSlot(tileID, overlayID, houseID, packed);
		opacity = s_planarCompositeReady[slot];
		pixels = s_planarComposites[slot];
		masks = s_planarCompositeMasks[slot];
	}
	if (ripple != NULL) {
		Video_Atari_DrawRippleTile(pixels, masks, col, row, ripple, NULL);
		return;
	}
	if (opacity == PLANAR_TILE_OPAQUE) {
		if (overlayID != 0 && GFX_QueueViewportPixelsFast((unsigned long)pixels, col, row)) return;
		if (Video_Atari_QueueViewportTile(pixels, col, row)) return;
		Video_Atari_DrawPlanarTile(pixels, masks, col << 4, (row << 4) + 40, pixels);
		return;
	}
	Video_Atari_DrawPlanarTile(pixels, masks, col << 4, (row << 4) + 40, NULL);
}

void GFX_DrawPlanarSelectionTile(uint16 tileID, uint16 overlayID, uint16 x, uint16 y, uint8 houseID, uint8 selection, uint8 pen, const VideoAtariTerrainRipple *ripple)
{
	const uint16 slot = selection & 15;
	const uint32 tiles = tileID | ((uint32)overlayID << 16);
	const uint16 style = 0x8000 | (pen << 8) | (selection & 0xf0) | houseID;
	assert(slot < lengthof(s_selectionTiles) && (selection & 0xf0) != 0 && pen < 16);
	assert(s_planarTiles != NULL && tileID < s_planarTileCount && houseID < HOUSE_MAX);
	assert(overlayID == 0xffff || overlayID < s_planarTileCount);
	if (s_selectionTiles[slot].tiles != tiles || s_selectionTiles[slot].style != style) {
		const uint16 *pixels, *masks, *overlay = NULL, *overlayMasks = NULL;
		uint16 row, edges[16], allMask = 0xffff;
		if (s_selectionTiles[slot].style != 0) Video_Atari_DisplayListFlush();
		if (overlayID == 0xffff) {
			GFX_PreparePlanarFogTile();
			pixels = s_viewportFogPixels;
			masks = s_viewportFogMasks;
		} else {
			uint16 index = GFX_GetPlanarTile(tileID, houseID);
			pixels = s_planarTiles + (uint32)index * 64;
			masks = s_planarTileMasks + (uint32)tileID * 16;
			if (overlayID != 0) {
				index = GFX_GetPlanarTile(overlayID, houseID);
				overlay = s_planarTiles + (uint32)index * 64;
				overlayMasks = s_planarTileMasks + (uint32)overlayID * 16;
			}
		}
		GFX_ComposePlanarTile(pixels, masks, overlay, overlayMasks,
		    s_selectionTiles[slot].pixels, s_selectionTiles[slot].masks);
		for (row = 0; row < 16; row++) {
			uint16 edge = 0;
			if (selection & GFX_SELECTION_LEFT) edge |= 0x8000;
			if (selection & GFX_SELECTION_RIGHT) edge |= 1;
			if ((row == 0 && (selection & GFX_SELECTION_TOP)) ||
			    (row == 15 && (selection & GFX_SELECTION_BOTTOM))) edge = 0xffff;
			s_selectionTiles[slot].masks[row] |= edge;
			allMask &= s_selectionTiles[slot].masks[row];
			edges[row] = edge;
		}
		Video_Atari_PaintPlanar(s_selectionTiles[slot].pixels, 4, 0, 0, 16, 16,
		    edges, 1, pen, 0, 0);
		s_selectionTiles[slot].tiles = tiles;
		s_selectionTiles[slot].style = style;
		s_selectionTiles[slot].opaque = allMask == 0xffff;
	}
	if (ripple != NULL && overlayID != 0xffff) {
		uint16 row, protected[16];
		uint16 edge = ((selection & GFX_SELECTION_LEFT) ? 0x8000 : 0) |
		              ((selection & GFX_SELECTION_RIGHT) ? 1 : 0);
		for (row = 0; row < 16; row++) protected[row] = edge;
		if (selection & GFX_SELECTION_TOP) protected[0] = 0xffff;
		if (selection & GFX_SELECTION_BOTTOM) protected[15] = 0xffff;
		Video_Atari_DrawRippleTile(s_selectionTiles[slot].pixels, s_selectionTiles[slot].masks,
		    x >> 4, (y - 40) >> 4, ripple, protected);
		return;
	}
	Video_Atari_DrawPlanarTile(s_selectionTiles[slot].pixels, s_selectionTiles[slot].masks, x, y,
	    s_selectionTiles[slot].opaque ? s_selectionTiles[slot].pixels : NULL);
}

#if !defined(ATARI_ST_ONLY) || defined(ATARI_WSA_INSTALLER)
void GCC_OPTIMIZE_SIZE GFX_InitPlanarTiles(uint32 tilesDataLength, const uint8 *palette)
{
	uint16 tile, house, variants;

	GFX_FreePlanarTiles();
	if (!Video_Atari_CursorDirect() || s_tileMode == 4 || s_tileWidth != 8 || s_tileHeight != 16) return;
	s_planarTileCount = (uint16)(tilesDataLength / s_tileByteSize);
	if (s_planarTileCount == 0) return;
	if (s_planarTileCount > 0xffff / HOUSE_MAX) {
		Warning("Planar tile cache disabled: too many house variants\n");
		GFX_FreePlanarTiles();
		return;
	}
	s_planarTileIndex = malloc((uint32)HOUSE_MAX * s_planarTileCount * sizeof(*s_planarTileIndex));
	if (s_planarTileIndex == NULL) goto no_memory;
	for (house = 0; house < HOUSE_MAX; house++) s_planarTileHouse[house] = s_planarTileIndex + (uint32)house * s_planarTileCount;
	variants = s_planarTileCount;
	for (tile = 0; tile < s_planarTileCount; tile++) {
		const uint8 *p = g_iconRPAL + (g_iconRTBL[tile] << 4);
		const uint8 *r = g_tilesPixels + (uint32)tile * s_tileByteSize;
		bool recolored = false;
		uint16 i;
		for (i = 0; i < s_tileByteSize; i++) {
			uint8 a = p[r[i] >> 4], b = p[r[i] & 15];
			if (GFX_TileHouseColor(a, 1) != a || GFX_TileHouseColor(b, 1) != b) {
				recolored = true;
				break;
			}
		}
		s_planarTileIndex[tile] = tile;
		for (house = 1; house < HOUSE_MAX; house++) {
			s_planarTileIndex[(uint32)house * s_planarTileCount + tile] = recolored ? variants++ : tile;
		}
	}
	s_planarTiles = malloc((uint32)variants * 128);
	s_planarTileMasks = malloc((uint32)s_planarTileCount * 32);
	s_planarTileReady = calloc(variants, sizeof(*s_planarTileReady));
	if (s_planarTiles == NULL || s_planarTileMasks == NULL || s_planarTileReady == NULL ||
	    false) goto no_memory;
	for (tile = 0; tile < 64; tile++) s_planarRowSlot[tile] = (uint8)((tile % 10) * 16);
	s_planarVariants = variants;
	Video_Atari_InitTileMapping(palette);
	Debug("Lazy planar tiles: %u tiles, %u stable house slots, %lu bytes\n", s_planarTileCount, variants,
	      (unsigned long)((uint32)variants * 129 + (uint32)s_planarTileCount * (32 + HOUSE_MAX * 2)));
	return;

no_memory:
	Warning("Planar tile cache disabled: out of memory\n");
	GFX_FreePlanarTiles();
}
#endif

#if defined(ATARI_ST_ONLY) && defined(ATARI_WSA_INSTALLER)
static bool GFX_ReadTileChunk(uint8 file, uint32 chunk, uint8 *dst, uint32 bytes)
{
	File_Seek(file, 0, SEEK_SET);
	if (ChunkFile_Seek(file, chunk) < bytes) return false;
	File_Seek(file, 8, SEEK_CUR);
	return File_Read(file, dst, bytes) == bytes;
}

bool GFX_InstallPlanarTiles(const uint8 *palette, bool mono, bool monoWhiteIsOne)
{
	AtariTileBankHeader header = {.magic = ATARI_TILE_BANK_MAGIC};
	VideoAtariPlanarCacheInfo native;
	uint8 info[4], sset[8], *pixelChunk = NULL;
	uint32 mapWords = 0, pixels, paletteBytes, tableBytes, chunkBytes, offset;
	uint8 input = FILE_INVALID;
	FILE *file = NULL;
	const char *name = AtariTiles_Name(mono);
	uint8 fogSource[128] = {0}, fogColours[16];
	bool ok = false;

	if (!File_Exists("ICON.MAP") || !File_Exists("ICON.ICN")) return false;
	g_iconMap = File_ReadWholeFileLE16("ICON.MAP", &mapWords);
	if (!g_iconMap || mapWords <= ICM_ICONGROUP_EOF || mapWords > 65535UL) goto done;
	input = ChunkFile_Open("ICON.ICN");
	if (input == FILE_INVALID) goto done;
	if (!GFX_ReadTileChunk(input, HTOBE32(CC_SINF), info, sizeof(info)) ||
	    info[0] != 2 || info[1] != 2) goto done;
	chunkBytes = ChunkFile_Seek(input, HTOBE32(CC_SSET));
	paletteBytes = ChunkFile_Seek(input, HTOBE32(CC_RPAL));
	tableBytes = ChunkFile_Seek(input, HTOBE32(CC_RTBL));
	if (chunkBytes < 8 || chunkBytes > 8 + 65535UL + 512 * 128UL ||
	    tableBytes == 0 || tableBytes > 512 || paletteBytes == 0 ||
	    paletteBytes > 256 * 16 || paletteBytes % 16 != 0) goto done;
	pixelChunk = malloc(chunkBytes);
	g_iconRTBL = malloc(tableBytes);
	g_iconRPAL = malloc(paletteBytes);
	if (!pixelChunk || !g_iconRTBL || !g_iconRPAL ||
	    !GFX_ReadTileChunk(input, HTOBE32(CC_SSET), pixelChunk, chunkBytes) ||
	    !GFX_ReadTileChunk(input, HTOBE32(CC_RTBL), g_iconRTBL, tableBytes) ||
	    !GFX_ReadTileChunk(input, HTOBE32(CC_RPAL), g_iconRPAL, paletteBytes)) goto done;
	memcpy(sset, pixelChunk, sizeof(sset));
	pixels = READ_LE_UINT32(sset + 2);
	offset = 8UL + READ_LE_UINT16(sset + 6);
	/* The stock ICON.ICN stores raw packed nibbles in SSET. */
	if (sset[0] != 0 || pixels != tableBytes * 128 || offset > chunkBytes ||
	    pixels > chunkBytes - offset) goto done;
	for (uint16 i = 0; i < tableBytes; i++)
		if (g_iconRTBL[i] >= paletteBytes / 16) goto done;
	g_tilesPixels = pixelChunk + offset;
	g_dune2_enhanced = IniFile_GetInteger("dune2_enhanced", 1) != 0;
	Video_Atari_SetOfflinePlanarPalette(palette, mono, monoWhiteIsOne);
	Video_Atari_GetPlanarCacheInfo(&native);
	GFX_Init_TilesInfo(info[0], info[1]);
	GFX_InitPlanarTiles(pixels, palette);
	if (!GFX_PlanarTilesReady()) goto done;
	GFX_ClassifyPlanarBuildingTiles(mapWords);
	GFX_InitPlanarRockArtwork(mapWords);
	GFX_InitPlanarSandArtwork(mapWords);
	memset(fogColours, 12, sizeof(fogColours));
	Video_Atari_DecodePlanarTile(fogSource, fogColours, s_viewportFogPixels);
	for (uint16 house = 0; house < HOUSE_MAX; house++)
		for (uint16 tile = 0; tile < s_planarTileCount; tile++) {
			uint16 index = s_planarTileHouse[house][tile];
			if (s_planarTileReady[index] == 0) GFX_FillPlanarTile(tile, house, index);
		}

	/* Compact byte-identical house variants of the same tile, not unrelated
	 * tiles: base ordinals and composite identity remain stable. */
	uint16 variants = s_planarTileCount;
	for (uint16 tile = 0; tile < s_planarTileCount; tile++)
		for (uint16 house = 1; house < HOUSE_MAX; house++) {
			uint16 *entry = &s_planarTileHouse[house][tile];
			uint16 index = *entry, prior;
			if (index == tile) break;
			for (prior = 0; prior < house; prior++) {
				uint16 candidate = s_planarTileHouse[prior][tile];
				if (memcmp(s_planarTiles + (uint32)candidate * 64,
				    s_planarTiles + (uint32)index * 64, 128) == 0) {
					*entry = candidate;
					break;
				}
			}
			if (prior == house) {
				memmove(s_planarTiles + (uint32)variants * 64,
				    s_planarTiles + (uint32)index * 64, 128);
				s_planarTileReady[variants] = s_planarTileReady[index];
				*entry = variants++;
			}
		}
	header.format = HTOBE32(native.format);
	header.paletteHash = HTOBE32(AtariTiles_PaletteHash(palette));
	header.mapHash = HTOBE32(AtariTiles_MapHash(g_iconMap, mapWords));
	header.tiles = HTOBE16(s_planarTileCount);
	header.variants = HTOBE16(variants);
	header.enhanced = HTOBE16(g_dune2_enhanced);
#if __BYTE_ORDER != __BIG_ENDIAN
	for (uint32 i = 0; i < (uint32)variants * 64; i++) s_planarTiles[i] = HTOBE16(s_planarTiles[i]);
	for (uint16 i = 0; i < s_planarTileCount * 16; i++) s_planarTileMasks[i] = HTOBE16(s_planarTileMasks[i]);
	for (uint16 i = 0; i < s_planarTileCount * HOUSE_MAX; i++) s_planarTileIndex[i] = HTOBE16(s_planarTileIndex[i]);
	for (uint16 i = 0; i < 64; i++) s_viewportFogPixels[i] = HTOBE16(s_viewportFogPixels[i]);
#endif
	file = AtariPack_InstallOpen(name);
	ok = file != NULL && fwrite(&header, sizeof(header), 1, file) == 1 &&
	    fwrite(s_viewportFogPixels, sizeof(s_viewportFogPixels), 1, file) == 1 &&
	    fwrite(s_planarTiles, 128, variants, file) == variants &&
	    fwrite(s_planarTileMasks, 32, s_planarTileCount, file) == s_planarTileCount &&
	    fwrite(s_planarTileIndex, 2, s_planarTileCount * HOUSE_MAX, file) == (size_t)s_planarTileCount * HOUSE_MAX &&
	    fwrite(s_planarTileReady, 1, variants, file) == variants;
	if (ok) printf("%u tiles, %u images, %lu B resident; ", s_planarTileCount, variants,
	    (unsigned long)((uint32)variants * 129 + (uint32)s_planarTileCount * (32 + HOUSE_MAX * 2)));

done:
	ChunkFile_Close(input);
	GFX_FreePlanarTiles();
	free(pixelChunk);
	free(g_iconRTBL);
	free(g_iconRPAL);
	free(g_iconMap);
	g_tilesPixels = g_iconRTBL = g_iconRPAL = NULL;
	g_iconMap = NULL;
	return file != NULL && AtariPack_InstallClose(name, file, ok);
}
#endif

#if defined(ATARI_ST_ONLY) && !defined(ATARI_WSA_INSTALLER)
bool GFX_LoadPlanarTiles(uint32 iconMapWords)
{
	AtariTileBankHeader header;
	VideoAtariPlanarCacheInfo native;
	uint8 palette[768];
	const bool mono = Video_Atari_Mono();
	const char *name = AtariTiles_Name(mono);
	const char *failure = "missing prepared asset";
	AtariAsset file;
	bool ok = false;

	GFX_FreePlanarTiles();
	file = AtariAsset_Open(name, mono);
	if (file == ATARI_ASSET_INVALID) goto done;
	failure = "invalid header or wrong video mode, palette, ICON.MAP, or dune2_enhanced setting";
	Video_Atari_GetPlanarCacheInfo(&native);
	if (AtariAsset_Read(&header, sizeof(header), 1, file) != 1) goto done;
	header.tiles = BETOH16(header.tiles);
	header.variants = BETOH16(header.variants);
	if (memcmp(header.magic, ATARI_TILE_BANK_MAGIC, 4) != 0 ||
	    BETOH32(header.format) != native.format || BETOH16(header.enhanced) != g_dune2_enhanced ||
	    header.reserved != 0 || header.tiles == 0 || header.tiles > 512 ||
	    header.variants < header.tiles || header.variants > header.tiles * HOUSE_MAX ||
	    BETOH32(header.mapHash) != AtariTiles_MapHash(g_iconMap, iconMapWords) ||
	    !File_Exists("IBM.PAL") ||
	    File_ReadBlockFile("IBM.PAL", palette, sizeof(palette)) != sizeof(palette) ||
	    BETOH32(header.paletteHash) != AtariTiles_PaletteHash(palette)) goto done;

	const uint32 pixelBytes = (uint32)header.variants * 128;
	const uint32 maskBytes = (uint32)header.tiles * 32;
	const uint32 indexWords = (uint32)header.tiles * HOUSE_MAX;
	failure = "invalid payload size";
	if (AtariAsset_Size(file) != (long)(sizeof(header) + sizeof(s_viewportFogPixels) + pixelBytes + maskBytes +
	    indexWords * 2 + header.variants)) goto done;
	failure = "out of memory";
	s_planarTiles = malloc(pixelBytes);
	s_planarTileMasks = malloc(maskBytes);
	s_planarTileIndex = malloc(indexWords * 2);
	s_planarTileReady = malloc(header.variants);
	if (!s_planarTiles || !s_planarTileMasks || !s_planarTileIndex || !s_planarTileReady) goto done;
	failure = "invalid payload";
	if (AtariAsset_Read(s_viewportFogPixels, sizeof(s_viewportFogPixels), 1, file) != 1 ||
	    AtariAsset_Read(s_planarTiles, 1, pixelBytes, file) != pixelBytes ||
	    AtariAsset_Read(s_planarTileMasks, 1, maskBytes, file) != maskBytes ||
	    AtariAsset_Read(s_planarTileIndex, 2, indexWords, file) != indexWords ||
	    AtariAsset_Read(s_planarTileReady, 1, header.variants, file) != header.variants) goto done;
#if __BYTE_ORDER != __BIG_ENDIAN
	for (uint32 i = 0; i < pixelBytes / 2; i++) s_planarTiles[i] = BETOH16(s_planarTiles[i]);
	for (uint16 i = 0; i < maskBytes / 2; i++) s_planarTileMasks[i] = BETOH16(s_planarTileMasks[i]);
	for (uint16 i = 0; i < indexWords; i++) s_planarTileIndex[i] = BETOH16(s_planarTileIndex[i]);
	for (uint16 i = 0; i < 64; i++) s_viewportFogPixels[i] = BETOH16(s_viewportFogPixels[i]);
#endif
	for (uint16 i = 0; i < indexWords; i++)
		if (s_planarTileIndex[i] >= header.variants) goto done;
	for (uint16 i = 0; i < header.variants; i++)
		if (s_planarTileReady[i] < PLANAR_TILE_MIXED || s_planarTileReady[i] > PLANAR_TILE_OPAQUE) goto done;
	for (uint32 i = 0; i < iconMapWords; i++) {
		if (i < g_iconMap[0]) continue;
		if ((g_iconMap[i] & 0x1ff) >= header.tiles) goto done;
	}
	s_planarTileCount = header.tiles;
	s_planarVariants = header.variants;
	for (uint16 i = 0; i < HOUSE_MAX; i++) s_planarTileHouse[i] = s_planarTileIndex + (uint32)i * header.tiles;
	for (uint16 i = 0; i < 64; i++) s_planarRowSlot[i] = (uint8)((i % 10) * 16);
	ok = true;

done:
	if (file != ATARI_ASSET_INVALID) AtariAsset_Close(file);
	if (!ok) {
		Error("%s: %s.\n", name, failure);
		GFX_FreePlanarTiles();
	}
	return ok;
}
#endif
#endif

#ifndef ATARI_ST_ONLY
/* ENHANCEMENT -- Nibble-expansion lookup tables for GFX_DrawTile.
 *
 * Each source byte holds two pixels (4 MSB = left, 4 LSB = right), so the
 * inner loop has to split it and index the 16-entry palette twice. On 68000
 * GCC did that with LSR.L #4 plus AND.L #$0F - both long-sized operations on
 * nibble data - which cost 0.69% of total runtime *each*, measured.
 *
 * Expanding the palette into two 256-entry tables indexed by the whole byte
 * removes the shift and the mask outright: one byte index serves both
 * lookups, so the loop becomes MOVE.B (A1)+,D0 / two table-indexed stores /
 * CMP / BNE, taking the opaque loop from 116.1 to 76 cycles per source byte.
 *
 * Both tables are pure replication, so a build is 128 longword stores
 * (~4,000 cycles) rather than the 512 byte load/store pairs (~19,600) a
 * naive build would cost:
 *
 *   lo[b] = palette[b & 0x0F]  ->  the 16 palette bytes repeated 16 times
 *   hi[b] = palette[b >> 4]    ->  each palette byte replicated 16 times
 *
 * One call saves ~5,100 cycles, more than a build costs, so this is
 * profitable even if every single call has to rebuild. That is what removes
 * the need for any cache policy: there is no hit rate below which this
 * turns into a loss, so slots can be handed out first-come and never
 * reclaimed.
 *
 * Measured with TILE_LUT_STATS: ICON.ICN holds 166 palettes, but a real
 * playthrough touched only 10 distinct ones (plus 4 house-recoloured, 1.5%
 * of calls). Slots are therefore assigned lazily via a 256-entry index map
 * rather than reserving all 166 (which would cost 83 KB to hold 10 live
 * tables). A palette is built at most once, so lookups are a single array
 * read and a compare - no LRU, no stamps, no eviction, no key space.
 *
 * Overflow past TILE_LUT_SLOTS falls back to a scratch slot rebuilt per
 * call. That is still a net win, so exceeding the slot count degrades
 * gracefully instead of failing. */
/*#define TILE_LUT_STATS*/

/* 10 palettes observed in use; 16 gives headroom at 512 bytes each = 8 KB. */
#define TILE_LUT_SLOTS 16
#define TILE_LUT_SCRATCH TILE_LUT_SLOTS	/* rebuilt per call on overflow */
#define TILE_LUT_UNBUILT 0xFF

typedef struct {
	union {			/* union gives the 4-byte alignment the fill needs */
		uint8  b[256];
		uint32 l[64];
	} hi, lo;
} TileLut;

static TileLut s_tileLut[TILE_LUT_SLOTS + 1];
/* Palette index -> slot, or TILE_LUT_UNBUILT. Identifies a slot's contents
 * outright, so the slots themselves need no key and no comparison. */
static uint8  s_tileLutSlotOf[256];
static uint8  s_tileLutNextSlot = 0;
static bool   s_tileLutInit = false;

/**
 * Expand a 16-colour palette into the two nibble lookup tables.
 */
static void GCC_OPTIMIZE_SIZE GFX_BuildTileLut(TileLut *lut, const uint8 *palette)
{
	union { uint8 b[4]; uint32 l; } q;
	uint32 *hi, *lo;
	uint32 a, b, c, d;
	int i;

	/* lo[] is the palette repeated 16 times. The palette is either
	 * g_iconRPAL + (index << 4), which inherits calloc's alignment, or a
	 * 16-byte local, so it may be misaligned; assembling through a byte
	 * union keeps this both alignment-safe and endian-neutral. */
	q.b[0] = palette[0];  q.b[1] = palette[1];  q.b[2] = palette[2];  q.b[3] = palette[3];  a = q.l;
	q.b[0] = palette[4];  q.b[1] = palette[5];  q.b[2] = palette[6];  q.b[3] = palette[7];  b = q.l;
	q.b[0] = palette[8];  q.b[1] = palette[9];  q.b[2] = palette[10]; q.b[3] = palette[11]; c = q.l;
	q.b[0] = palette[12]; q.b[1] = palette[13]; q.b[2] = palette[14]; q.b[3] = palette[15]; d = q.l;

	lo = lut->lo.l;
	for (i = 0; i < 16; i++) {
		*lo++ = a; *lo++ = b; *lo++ = c; *lo++ = d;
	}

	/* hi[] holds each palette byte replicated over 16 consecutive entries. */
	hi = lut->hi.l;
	for (i = 0; i < 16; i++) {
		uint32 v = palette[i];

		v |= v << 8;
		v |= v << 16;
		*hi++ = v; *hi++ = v; *hi++ = v; *hi++ = v;
	}
}

/**
 * Fetch the nibble tables for a palette held in g_iconRPAL, building on
 * first use.
 *
 * @param palette The 16-entry palette.
 * @param index Its index within g_iconRPAL; identifies it exactly.
 */
static TileLut *GFX_GetTileLut(const uint8 *palette, uint8 index)
{
	uint8 slot = s_tileLutSlotOf[index];

	if (slot != TILE_LUT_UNBUILT) return &s_tileLut[slot];

	if (s_tileLutNextSlot < TILE_LUT_SLOTS) {
		slot = s_tileLutNextSlot++;
		s_tileLutSlotOf[index] = slot;
	} else {
		slot = TILE_LUT_SCRATCH;	/* out of slots: rebuild every call */
	}

	GFX_BuildTileLut(&s_tileLut[slot], palette);
	return &s_tileLut[slot];
}

/**
 * Invalidate the tile lookup tables.
 * Must be called whenever the icon palette data itself may have changed,
 * since a slot is identified only by its index into g_iconRPAL.
 */
void GFX_InvalidateTileLut(void)
{
	memset(s_tileLutSlotOf, TILE_LUT_UNBUILT, sizeof(s_tileLutSlotOf));
	s_tileLutNextSlot = 0;
	s_tileLutInit = true;
}
#endif

/* SCREEN_0 = 320x200 = 64000 = 0xFA00   The main screen buffer, 0xA0000 Video RAM in DOS Dune 2
 * SCREEN_1 = 64500 = 0xFBF4   Legacy back buffer
 * SCREEN_2 = 320x200 = 64000 = 0xFA00   Legacy scratch
 * SCREEN_3 = 64781 = 0xFD0D    * NEVER ACTIVE * only used by legacy WSA playback */
#ifndef ATARI_ST_ONLY
static const uint16 s_screenBufferSize[] = {
	0xFA00, 0xFBF4, 0xFA00, 0xFD0D,
};
enum { GFX_SCREEN_BUFFER_COUNT = lengthof(s_screenBufferSize) };
static void *s_screenBuffer[GFX_SCREEN_BUFFER_COUNT];
#endif
#ifdef GFX_STORE_DIRTY_AREA
static bool s_screen0_is_dirty = false;
static bool s_dirtySuppress = false;
static struct dirty_area s_screen0_dirty_area = { 0, 0, 0, 0 };
#ifdef GFX_STORE_DIRTY_AREA_BLOCKS
uint32 g_dirty_blocks[200];
static bool s_screen0_battlefield_dirty = false;
bool g_screenViewportPlanar = false;
#endif
#endif

/* The active screen. Exposed (rather than static) so that the
 * GFX_Screen_SetDirty() macro in gfx.h can test the target screen inline
 * and discard the call entirely for non-visible screens. s_screenActiveID
 * remains as an alias so the rest of this file is unchanged. */
Screen g_screenActiveID = SCREEN_0;
#define s_screenActiveID g_screenActiveID

#if 0
/**
 * Get the codesegment of the active screen buffer.
 * @return The codesegment of the screen buffer.
 */
void *GFX_Screen_GetActive(void)
{
	return GFX_Screen_Get_ByIndex(s_screenActiveID);
}
#endif

#ifdef ATARI_ST_ONLY
void *GFX_RejectChunkyScreen(Screen screenID, const char *caller)
{
	Error("Unexpected chunky screen access: screen %d in %s (ST/STE build)\n",
	    (int)GFX_Screen_Resolve(screenID), caller);
	abort();
}
#endif

/**
 * Returns the size of a screenbuffer.
 * @param screenID The screenID to get the size of.
 * @return Some size value.
 */
uint16 GFX_Screen_GetSize_ByIndex(Screen screenID)
{
#ifdef ATARI_ST_ONLY
	GFX_RejectChunkyScreen(screenID, __func__);
#else
	screenID = GFX_Screen_Resolve(screenID);
	assert(screenID >= 0 && screenID < GFX_SCREEN_BUFFER_COUNT);
	return s_screenBufferSize[screenID];
#endif
}

/**
 * Get the pointer to a screenbuffer.
 * @param screenID The screenbuffer to get.
 * @return A pointer to the screenbuffer.
 */
#ifndef ATARI_ST_ONLY
void *GFX_Screen_Get_ByIndex(Screen screenID)
{
	screenID = GFX_Screen_Resolve(screenID);
	assert(screenID >= 0 && screenID < GFX_SCREEN_BUFFER_COUNT);
	return s_screenBuffer[screenID];
}
#endif

/**
 * Change the current active screen to the new value.
 * @param screenID The new screen to get active.
 * @return Old screenID that was currently active.
 */
#if !defined(TOS) || !defined(__m68k__)
Screen GFX_Screen_SetActive(Screen screenID)
{
	Screen oldScreen = s_screenActiveID;
	if (screenID != SCREEN_ACTIVE) {
		s_screenActiveID = screenID;
	}
	return oldScreen;
}
#endif

/**
* Checks if the screen is active.
* @param screenID The screen to check for being active
* @return true or false.
*/
bool GFX_Screen_IsActive(Screen screenID)
{
	if (screenID == SCREEN_ACTIVE) return true;
	return (screenID == s_screenActiveID);
}

#ifdef GFX_STORE_DIRTY_AREA
#ifdef GFX_DIRTY_SOURCE_STATS
static int s_dirtySource = DIRTY_SRC_OTHER;
static uint32 s_dirtyPx[DIRTY_SRC_COUNT];	/* pixels marked dirty, per producer */
static uint32 s_dirtyAlignedPx[DIRTY_SRC_COUNT];/* of those, in fully 16px-aligned boxes */
static uint32 s_dirtyCalls[DIRTY_SRC_COUNT];
/* Blocks newly set by this producer, i.e. excluding blocks another producer
 * already dirtied. This is the marginal cost each producer imposes on c2p. */
static uint32 s_dirtyNewBlocks[DIRTY_SRC_COUNT];
static uint32 s_dirtyReports = 0;

static const char * const s_dirtySourceName[DIRTY_SRC_COUNT] = {
	"viewport", "screencopy", "sprite", "mouserestore",
	"wsa", "text", "rect", "fullscreen", "other"
};

void GFX_Screen_SetDirtySource(int source)
{
	s_dirtySource = source;
}

void GFX_DirtyStats_Report(void)
{
	int i;
	uint32 totPx = 0, totNew = 0;

	for (i = 0; i < DIRTY_SRC_COUNT; i++) {
		totPx += s_dirtyPx[i];
		totNew += s_dirtyNewBlocks[i];
	}
	if (totPx == 0) return;

	Warning("dirty sources (report %lu):\n", (unsigned long)++s_dirtyReports);
	for (i = 0; i < DIRTY_SRC_COUNT; i++) {
		if (s_dirtyPx[i] == 0) continue;
		Warning("  %-12s %6lu calls, %8lu px (%2lu%%), aligned %2lu%%, new blocks %lu px\n",
		        s_dirtySourceName[i],
		        (unsigned long)s_dirtyCalls[i],
		        (unsigned long)s_dirtyPx[i],
		        (unsigned long)(s_dirtyPx[i] * 100 / totPx),
		        (unsigned long)(s_dirtyAlignedPx[i] * 100 / s_dirtyPx[i]),
		        (unsigned long)(s_dirtyNewBlocks[i] << 4));
	}
	Warning("  TOTAL marked %lu px, c2p-relevant new blocks %lu px\n",
	        (unsigned long)totPx, (unsigned long)(totNew << 4));

	memset(s_dirtyPx, 0, sizeof(s_dirtyPx));
	memset(s_dirtyAlignedPx, 0, sizeof(s_dirtyAlignedPx));
	memset(s_dirtyCalls, 0, sizeof(s_dirtyCalls));
	memset(s_dirtyNewBlocks, 0, sizeof(s_dirtyNewBlocks));
}
#endif /* GFX_DIRTY_SOURCE_STATS */

void GFX_Screen_SetDirtySuppress(bool suppress)
{
	s_dirtySuppress = suppress;
}

#ifdef GFX_STORE_DIRTY_AREA_BLOCKS
static bool GFX_Screen_DirtyIntersectsBattlefield(uint32 mask, uint16 top, uint16 bottom)
{
	return (mask & VIEWPORT_COLUMN_BITS) != 0 && top < SCREEN_HEIGHT && bottom > 40 && top < bottom;
}

static void GFX_Screen_SetDirtyBlocks(uint32 *blocks, uint32 mask, uint16 top, uint16 bottom)
{
	uint16 y;

	if (g_screenViewportPlanar) {
		uint16 topBottom = bottom < 40 ? bottom : 40;
		for (y = top; y < topBottom; y++) blocks[y] |= mask;
		mask &= ~VIEWPORT_COLUMN_BITS;
		if (top < 40) top = 40;
	}
	if (mask != 0) {
		for (y = top; y < bottom; y++) blocks[y] |= mask;
	}
}
#endif

void GFX_Screen_SetDirty_(uint16 left, uint16 top, uint16 right, uint16 bottom)
{
#ifdef GFX_STORE_DIRTY_AREA_BLOCKS
	uint32 mask;
#endif
	if (s_dirtySuppress) return;
#ifdef GFX_STORE_DIRTY_AREA_BLOCKS
	if (GFX_Screen_IsNativeViewportRect(left, top, right, bottom)) return;
#endif
	/* The SCREEN_ACTIVE resolution and the SCREEN_0 test are done by the
	 * GFX_Screen_SetDirty() macro in gfx.h, so callers that target another
	 * screen never reach here and the screen ID need not be passed. */
	s_screen0_is_dirty = true;
	if (left < s_screen0_dirty_area.left) s_screen0_dirty_area.left = left;
	if (top < s_screen0_dirty_area.top) s_screen0_dirty_area.top = top;
	if (right > s_screen0_dirty_area.right) s_screen0_dirty_area.right = right;
	if (bottom > s_screen0_dirty_area.bottom) s_screen0_dirty_area.bottom = bottom;
#ifdef GFX_STORE_DIRTY_AREA_BLOCKS
	mask = (1 << ((right + 15) >> 4)) - 1;
	mask -= (1 << (left >> 4)) - 1;
	if (!g_screenViewportPlanar && GFX_Screen_DirtyIntersectsBattlefield(mask, top, bottom)) s_screen0_battlefield_dirty = true;
#ifdef GFX_DIRTY_SOURCE_STATS
	{
		int src = s_dirtySource;
		uint32 px = (uint32)(right - left) * (bottom - top);
		uint16 y;

		if (g_screenViewportPlanar && left < VIEWPORT_PIXEL_WIDTH && bottom > 40 && top < bottom) {
			uint16 nativeRight = min(right, VIEWPORT_PIXEL_WIDTH);
			uint16 nativeTop = top > 40 ? top : 40;
			px -= (uint32)(nativeRight - left) * (bottom - nativeTop);
		}

		s_dirtyCalls[src]++;
		s_dirtyPx[src] += px;
		/* A box is c2p-friendly only if both edges land on 16px block
		 * boundaries: then the block mask covers exactly the box and a
		 * planar-direct blit would need no read-modify-write. */
		if ((left & 15) == 0 && (right & 15) == 0) s_dirtyAlignedPx[src] += px;
		for (y = top; y < bottom; y++) {
			uint32 rowMask = g_screenViewportPlanar && y >= 40 ? mask & ~VIEWPORT_COLUMN_BITS : mask;
			s_dirtyNewBlocks[src] += __builtin_popcount(rowMask & ~g_dirty_blocks[y]);
		}
	}
#endif
	GFX_Screen_SetDirtyBlocks(g_dirty_blocks, mask, top, bottom);
#endif
}

void GFX_Screen_SetClean(Screen screenID)
{
	if(screenID == SCREEN_ACTIVE) screenID = s_screenActiveID;
	if(screenID != SCREEN_0) return;
	s_screen0_is_dirty = false;
	s_screen0_dirty_area.left = 0xffff;
	s_screen0_dirty_area.top = 0xffff;
	s_screen0_dirty_area.right = 0;
	s_screen0_dirty_area.bottom = 0;
#ifdef GFX_STORE_DIRTY_AREA_BLOCKS
	memset(g_dirty_blocks, 0, sizeof(g_dirty_blocks));
	s_screen0_battlefield_dirty = false;
#endif
}

#ifdef GFX_STORE_DIRTY_AREA_BLOCKS
void GFX_Screen_ClearDirtyBattlefield(void)
{
	uint16 y;

	if (!s_screen0_battlefield_dirty) return;
	for (y = 40; y < SCREEN_HEIGHT; y++) g_dirty_blocks[y] &= ~VIEWPORT_COLUMN_BITS;
	s_screen0_battlefield_dirty = false;
}

void GFX_Screen_SetViewportPlanar(bool active)
{
	assert(!active || !g_screenViewportPlanar);
	/* Retire stale chunky publication before native publishers skip clears. */
	if (active) GFX_Screen_ClearDirtyBattlefield();
	g_screenViewportPlanar = active;
}
#endif

#if defined(GFX_STORE_DIRTY_AREA_BLOCKS) && !defined(ATARI_ST_ONLY)
/**
 * Drop the dirty state of a rectangle that has already been put on screen.
 *
 * Presentation (see Video_Atari_PresentChunky()) converts a rectangle to the
 * planar screen the moment it is written, so the per-tick c2p pass must not
 * convert it again. Only whole 16-pixel blocks can be dropped: a block that
 * the rectangle covers partially may still hold dirty pixels outside it.
 *
 * The bounding box is deliberately left alone -- it can only grow, and
 * shrinking it correctly would mean rescanning every block. Video_Tick()
 * walks the box but skips scanlines whose block mask came out empty, so a
 * stale box costs a cheap test per line and no conversion work.
 */
void GFX_Screen_ClearDirtyRect_(uint16 left, uint16 top, uint16 right, uint16 bottom)
{
	uint32 mask;
	uint16 y;

	if (left >= right || top >= bottom) return;
	if (bottom > SCREEN_HEIGHT) bottom = SCREEN_HEIGHT;

	/* Round inwards: partially covered edge blocks keep their dirty bit. */
	mask = (1 << (right >> 4)) - 1;
	mask &= ~((1 << ((left + 15) >> 4)) - 1);
	if (mask == 0) return;

	for (y = top; y < bottom; y++) g_dirty_blocks[y] &= ~mask;
}
#endif

bool GFX_Screen_IsDirty(Screen screenID)
{
	if(screenID == SCREEN_ACTIVE) screenID = s_screenActiveID;
	if(screenID != SCREEN_0) return true;
	return s_screen0_is_dirty;
}

struct dirty_area * GFX_Screen_GetDirtyArea(Screen screenID)
{
	if(screenID == SCREEN_ACTIVE) screenID = s_screenActiveID;
	if(screenID != SCREEN_0) return NULL;
	return &s_screen0_dirty_area;
}

#endif /* GFX_STORE_DIRTY_AREA */

/**
 * Initialize the GFX system.
 */
void GFX_Init(void)
{
#ifndef ATARI_ST_ONLY
	uint8 *screenBuffers;
	uint32 totalSize = 0;
	int i;
#endif

	/* init g_paletteActive with invalid values so first GFX_SetPalette() will be ok */
	memset(g_paletteActive, 0xff, 3*256);

#ifndef ATARI_ST_ONLY
	for (i = 1; i < GFX_SCREEN_BUFFER_COUNT; i++) {
		totalSize += GFX_Screen_GetSize_ByIndex(i);
	}

	screenBuffers = calloc(1, totalSize);

	for (i = 1; i < GFX_SCREEN_BUFFER_COUNT; i++) {
		s_screenBuffer[i] = screenBuffers;

		screenBuffers += GFX_Screen_GetSize_ByIndex(i);
	}
	/* special case for SCREEN_0 which is the MCGA frame buffer */
	s_screenBuffer[0] = Video_GetFrameBuffer(GFX_Screen_GetSize_ByIndex(0));
#endif

	s_screenActiveID = SCREEN_0;
}

/**
 * Uninitialize the GFX system.
 */
void GFX_Uninit(void)
{
#ifndef ATARI_ST_ONLY
	int i;

	free(s_screenBuffer[1]);

	for (i = 0; i < GFX_SCREEN_BUFFER_COUNT; i++) {
		s_screenBuffer[i] = NULL;
	}
#endif
}

#ifndef ATARI_ST_ONLY
/**
 * Draw a tile on the screen.
 * @param tileID The tile to draw.
 * @param x The x-coordinate to draw the sprite.
 * @param y The y-coordinate to draw the sprite.
 * @param houseID The house the sprite belongs (for recolouring).
 */
void GFX_DrawTile(uint16 tileID, uint16 x, uint16 y, uint8 houseID)
{
	int i, j;
	uint8 *icon_palette;
	uint8 *wptr;
	uint8 *rptr;
	uint8 local_palette[16];
	TileLut *lut;
	const uint8 *lutHi;
	const uint8 *lutLo;
	uint8 paletteIndex;

	assert(houseID < HOUSE_MAX);

	if (s_tileMode == 4) return;

	if (!s_tileLutInit) GFX_InvalidateTileLut();

	/* ENHANCEMENT -- Pre-decoded fast path, taken before any palette or LUT
	 * work: those exist only to expand nibbles, which is already done. */
	if (s_tilesDecoded != NULL && houseID == 0 && tileID < s_tileCount) {
		const uint8 *dr = s_tilesDecoded + ((uint32)tileID * s_tileByteSize * 2);
		const uint16 rowBytes = s_tileWidth * 2;

		wptr = GFX_Screen_GetActive();
		wptr += y * SCREEN_WIDTH + x;

		if (!s_tileHasTransparency[tileID]) {
			/* Longword copy needs both pointers long-aligned. The map draws
			 * come from viewport.c with left = x << 4 and SCREEN_WIDTH 320,
			 * so they always are; widget.c passes an arbitrary left, hence
			 * the runtime test and the byte fallback. */
			if ((((size_t)wptr | (size_t)dr | rowBytes) & 3) == 0) {
				/* 16x16 is the only geometry ICON.ICN actually uses, so the
				 * 16-byte row is straight-lined; the generic loop stays for
				 * the other sizes GFX_Init_TilesInfo can produce. */
				if (rowBytes == 16) {
					for (j = 0; j < s_tileHeight; j++) {
						const uint32 *r32 = (const uint32 *)dr;
						uint32 *w32 = (uint32 *)wptr;

						w32[0] = r32[0];
						w32[1] = r32[1];
						w32[2] = r32[2];
						w32[3] = r32[3];
						dr += 16;
						wptr += SCREEN_WIDTH;
					}
				} else {
					uint16 longs = rowBytes >> 2;

					for (j = 0; j < s_tileHeight; j++) {
						uint32 *w32 = (uint32 *)wptr;
						const uint32 *r32 = (const uint32 *)dr;

						for (i = 0; i < longs; i++) *w32++ = *r32++;
						dr += rowBytes;
						wptr += SCREEN_WIDTH;
					}
				}
			} else {
				for (j = 0; j < s_tileHeight; j++) {
					memcpy(wptr, dr, rowBytes);
					dr += rowBytes;
					wptr += SCREEN_WIDTH;
				}
			}
		} else {
			/* An end-pointer walk keeps both operands in post-increment
			 * form. Indexing by a counter instead made GCC emit
			 * MOVE.B (A2,D0.L) at 16 cycles where (A2)+ costs 8. */
			for (j = 0; j < s_tileHeight; j++) {
				uint8 *w = wptr;
				const uint8 *r = dr;
				const uint8 *rEnd = dr + rowBytes;

				do {
					uint8 c = *r++;

					if (c != 0) *w = c;
					w++;
				} while (r != rEnd);
				dr = rEnd;
				wptr += SCREEN_WIDTH;
			}
		}
		return;
	}

	paletteIndex = g_iconRTBL[tileID];
	icon_palette = g_iconRPAL + (paletteIndex << 4);

	if (houseID != 0) {
		/* Remap colors for the right house */
		for (i = 0; i < 16; i++) {
			uint8 colour = icon_palette[i];

			/* ENHANCEMENT -- Dune2 recolours too many colours, causing clear graphical glitches in the IX building */
			local_palette[i] = GFX_TileHouseColor(colour, houseID);
		}
		icon_palette = local_palette;
	}

	/* The recoloured palette is synthesised per call and is not in
	 * g_iconRPAL, so it cannot be identified by index. It is only 1.5% of
	 * calls and a build costs less than a call saves, so it simply uses
	 * the scratch slot rather than needing a key space of its own. */
	if (houseID != 0) {
		lut = &s_tileLut[TILE_LUT_SCRATCH];
		GFX_BuildTileLut(lut, icon_palette);
	} else {
		lut = GFX_GetTileLut(icon_palette, paletteIndex);
	}
	/* Hold the two tables in locals: reaching through the struct makes GCC
	 * derive the second base with an extra LEA inside the inner loop. */
	lutHi = lut->hi.b;
	lutLo = lut->lo.b;

	wptr = GFX_Screen_GetActive();
	wptr += y * SCREEN_WIDTH + x;
	rptr = g_tilesPixels + (tileID * s_tileByteSize);

	/* tiles with transparent pixels : [1 : 33] U [108 : 122] and 124
	 * palettes 1 to 18 and 22 and 24 */
	/*if (tileID <= 33 || (tileID >= 108 && tileID <= 124)) {*/
	/* We've found that all "transparent" icons/tiles have 0 (transparent) as color 0 */
	/* The inner loops below load the source byte once into an 'unsigned'
	 * local and keep the loop counter in a register. Indexing the palette
	 * with a plain uint8 expression makes GCC widen to a longword and then
	 * re-mask with AND.L #$000000FF on every lookup (24% of this function
	 * on 68000); sourcing both nibbles from one already-widened value
	 * avoids that, and also avoids reloading s_tileWidth each iteration. */
	if (icon_palette[0] == 0) {

		for (j = 0; j < s_tileHeight; j++) {
			uint8 *w = wptr;
			uint8 *r = rptr;

			for (i = 0; i < s_tileWidth; i++) {
				unsigned b = *r++;
				uint8 left  = lutHi[b];
				uint8 right = lutLo[b];

				if (left != 0) *w = left;
				w++;
				if (right != 0) *w = right;
				w++;
			}
			rptr = r;
			wptr = w + s_tileSpacing;
		}
	} else {

		for (j = 0; j < s_tileHeight; j++) {
			uint8 *w = wptr;
			uint8 *r = rptr;

			for (i = 0; i < s_tileWidth; i++) {
				unsigned b = *r++;
				*w++ = lutHi[b];
				*w++ = lutLo[b];
			}
			rptr = r;
			wptr = w + s_tileSpacing;
		}
	}
}

/**
 * Discard the pre-decoded tile cache.
 */
void GFX_FreeDecodedTiles(void)
{
#ifdef TOS
	GFX_FreePlanarTiles();
#endif
	free(s_tilesDecoded);
	s_tilesDecoded = NULL;
	free(s_tileHasTransparency);
	s_tileHasTransparency = NULL;
	s_tileCount = 0;
}

/**
 * Pre-decode every tile from 2-pixels-per-byte to one byte per pixel,
 * applying each tile's palette. Must be called after g_tilesPixels,
 * g_iconRTBL and g_iconRPAL are all loaded, and after GFX_Init_TilesInfo.
 *
 * Failure is not fatal: GFX_DrawTile falls back to decoding per draw.
 *
 * @param tilesDataLength Size of the decoded SSET chunk, in bytes.
 */
void GFX_Init_DecodedTiles(uint32 tilesDataLength)
{
	uint32 decodedSize;
	uint16 tileID;

	GFX_FreeDecodedTiles();

	if (s_tileMode == 4 || s_tileByteSize == 0) return;
	if (g_tilesPixels == NULL || g_iconRTBL == NULL || g_iconRPAL == NULL) return;

	s_tileCount = (uint16)(tilesDataLength / s_tileByteSize);
	if (s_tileCount == 0) return;

	decodedSize = (uint32)s_tileCount * s_tileByteSize * 2;
	s_tilesDecoded = malloc(decodedSize);
	s_tileHasTransparency = malloc(s_tileCount);
	if (s_tilesDecoded == NULL || s_tileHasTransparency == NULL) {
		Warning("Tile pre-decode disabled: out of memory (%lu bytes)\n",
		        (unsigned long)decodedSize);
		GFX_FreeDecodedTiles();
		return;
	}

	for (tileID = 0; tileID < s_tileCount; tileID++) {
		const uint8 *palette = g_iconRPAL + (g_iconRTBL[tileID] << 4);
		const uint8 *r = g_tilesPixels + ((uint32)tileID * s_tileByteSize);
		uint8 *w = s_tilesDecoded + ((uint32)tileID * s_tileByteSize * 2);
		uint16 i;

		/* A tile is transparent when colour 0 of its palette is 0; that is
		 * the same test GFX_DrawTile applies, kept per tile so the draw
		 * does not have to reach into the palette at all. */
		s_tileHasTransparency[tileID] = (palette[0] == 0) ? 1 : 0;

		for (i = 0; i < s_tileByteSize; i++) {
			unsigned b = *r++;
			*w++ = palette[b >> 4];
			*w++ = palette[b & 0x0F];
		}
	}
}
#endif

#ifdef GFX_TILE_SIZE_STATS
/**
 * Report the tile geometry and what pre-decoding tiles to byte-per-pixel
 * would cost in RAM. See ATARI_TODO_TILE_PREDECODE.md: the tile count is the
 * gate on that idea and can only be measured on the target, since the data
 * lives in the game's PAK files.
 *
 * @param tilesDataLength Size of the decoded SSET chunk, in bytes.
 */
void GFX_Report_TilesInfo(uint32 tilesDataLength)
{
	uint32 tileCount;
	uint32 decodedLength;

	if (s_tileByteSize == 0) {
		Error("TILESTATS: s_tileByteSize is 0, cannot report\n");
		return;
	}

	/* s_tileByteSize is the packed size: 2 pixels per byte. */
	tileCount = tilesDataLength / s_tileByteSize;
	decodedLength = tileCount * (uint32)s_tileByteSize * 2;

	Error("TILESTATS: mode=%u %ux%u bytes (%ux%u px) byteSize=%u spacing=%u\n",
	      (unsigned)s_tileMode, (unsigned)s_tileWidth, (unsigned)s_tileHeight,
	      (unsigned)(s_tileWidth * 2), (unsigned)s_tileHeight,
	      (unsigned)s_tileByteSize, (unsigned)s_tileSpacing);
	Error("TILESTATS: SSET=%lu bytes, tiles=%lu, remainder=%lu\n",
	      (unsigned long)tilesDataLength, (unsigned long)tileCount,
	      (unsigned long)(tilesDataLength % s_tileByteSize));
	Error("TILESTATS: decoded would be %lu bytes, extra %lu bytes (%lu KB)\n",
	      (unsigned long)decodedLength,
	      (unsigned long)(decodedLength - tilesDataLength),
	      (unsigned long)((decodedLength - tilesDataLength + 1023) / 1024));
}
#endif /* GFX_TILE_SIZE_STATS */

/**
 * Initialize sprite information.
 *
 * @param widthSize Value between 0 and 2, indicating the width of the sprite. x8 to get actuel width of sprite
 * @param heightSize Value between 0 and 2, indicating the width of the sprite. x8 to get actuel width of sprite
 */
void GFX_Init_TilesInfo(uint16 widthSize, uint16 heightSize)
{
	/* NOTE : shouldn't it be (heightSize < 3 && widthSize < 3) ??? */
	if (widthSize == heightSize && widthSize < 3) {
		s_tileMode = widthSize & 2;

		s_tileWidth   = widthSize << 2;
		s_tileHeight  = heightSize << 3;
#if !defined(ATARI_ST_ONLY) || defined(GFX_TILE_SIZE_STATS)
		s_tileSpacing = SCREEN_WIDTH - s_tileHeight;
#endif
		s_tileByteSize = s_tileWidth * s_tileHeight;
	} else {
		/* NOTE : is it dead code ? */
		/* default to 8x8 sprites */
		s_tileMode = 4;
		s_tileByteSize = 8*4;

		s_tileWidth   = 4;
		s_tileHeight  = 8;
#if !defined(ATARI_ST_ONLY) || defined(GFX_TILE_SIZE_STATS)
		s_tileSpacing = 312;
#endif
	}
}

/**
 * Put a pixel on the screen.
 * @param x The X-coordinate on the screen.
 * @param y The Y-coordinate on the screen.
 * @param colour The colour of the pixel to put on the screen.
 */
void GFX_PutPixel(uint16 x, uint16 y, uint8 colour)
{
	if (y >= SCREEN_HEIGHT) return;
	if (x >= SCREEN_WIDTH) return;

	*((uint8 *)GFX_Screen_GetActive() + y * SCREEN_WIDTH + x) = colour;
}

/**
 * Copy information from one screenbuffer to the other.
 * @param xSrc The X-coordinate on the source.
 * @param ySrc The Y-coordinate on the source.
 * @param xDst The X-coordinate on the destination.
 * @param yDst The Y-coordinate on the destination.
 * @param width The width.
 * @param height The height.
 * @param screenSrc The ID of the source screen.
 * @param screenDst The ID of the destination screen.
 * @param skipNull Wether to skip pixel colour 0.
 */
void GFX_Screen_Copy2(int16 xSrc, int16 ySrc, int16 xDst, int16 yDst, int16 width, int16 height, Screen screenSrc, Screen screenDst, bool skipNull)
{
	const uint8 *src;
	uint8 *dst;

	if (xSrc >= SCREEN_WIDTH) return;
	if (xSrc < 0) {
		xDst += xSrc;
		width += xSrc;
		xSrc = 0;
	}

	if (ySrc >= SCREEN_HEIGHT) return;
	if (ySrc < 0) {
		yDst += ySrc;
		height += ySrc;
		ySrc = 0;
	}

	if (xDst >= SCREEN_WIDTH) return;
	if (xDst < 0) {
		xSrc += xDst;
		width += xDst;
		xDst = 0;
	}

	if (yDst >= SCREEN_HEIGHT) return;
	if (yDst < 0) {
		ySrc += yDst;
		height += yDst;
		yDst = 0;
	}

	if (SCREEN_WIDTH - xSrc - width < 0) width = SCREEN_WIDTH - xSrc;
	if (SCREEN_HEIGHT - ySrc - height < 0) height = SCREEN_HEIGHT - ySrc;
	if (SCREEN_WIDTH - xDst - width < 0) width = SCREEN_WIDTH - xDst;
	if (SCREEN_HEIGHT - yDst - height < 0) height = SCREEN_HEIGHT - yDst;

	if (xSrc < 0 || xSrc >= SCREEN_WIDTH) return;
	if (xDst < 0 || xDst >= SCREEN_WIDTH) return;
	if (ySrc < 0 || ySrc >= SCREEN_HEIGHT) return;
	if (yDst < 0 || yDst >= SCREEN_HEIGHT) return;
	if (width < 0 || width >= SCREEN_WIDTH) return;
	if (height < 0 || height >= SCREEN_HEIGHT) return;

#if defined(TOS) && !defined(ATARI_ST_ONLY)
	/* Same skip-the-shadow-write experiment as GFX_Screen_Copy(): every
	 * SCREEN_0-destination caller of this function turns out to source
	 * from SCREEN_1 already (skipNull is never true for those calls), so
	 * convert straight from the source buffer to planar and skip the
	 * chunky write + dirty mark entirely. */
	if (GFX_Screen_Resolve(screenDst) == SCREEN_0 && Video_Atari_CursorDirect() && !skipNull) {
		src = (const uint8 *)GFX_Screen_Get_ByIndex(screenSrc) + xSrc + ySrc * SCREEN_WIDTH;
		Video_Atari_PresentChunky(src, SCREEN_WIDTH, xDst, yDst,
		                          (uint16)width, (uint16)height);
		return;
	}
#endif
	src = (const uint8 *)GFX_Screen_Get_ByIndex(screenSrc) + xSrc + ySrc * SCREEN_WIDTH;
	dst = (uint8 *)GFX_Screen_Get_ByIndex(screenDst) + xDst + yDst * SCREEN_WIDTH;

	GFX_Screen_SetDirty(screenDst, xDst, yDst, xDst + width, yDst + height);

	while (height-- != 0) {
		if (skipNull) {
			uint16 i;
			for (i = 0; i < width; i++) {
				if (src[i] != 0) dst[i] = src[i];
			}
		} else {
			memmove(dst, src, width);
		}
		dst += SCREEN_WIDTH;
		src += SCREEN_WIDTH;
	}
}

#ifndef ATARI_ST_ONLY
/**
 * Copy \a height rows of \a width bytes between two screen buffers.
 *
 * This replaces a per-row memmove(). The rows are short (the viewport bands
 * average ~52 bytes), so the generic memmove() spent ~264 cycles per call on
 * argument passing, register saves, an overlap test and alignment probing -
 * about as much as the copy itself. Screen rows are always disjoint and
 * SCREEN_WIDTH is a multiple of 4, so when both pointers start long-aligned
 * every subsequent row stays long-aligned and a plain long-word loop is safe.
 * Anything that does not meet that precondition falls back to memmove().
 */
#ifdef __m68k__
/* Hand-written unrolled DBRA copier: GCC emits a 4-instruction loop that
 * spends half its cycles on loop control, so the C version below runs at
 * 10.0 cyc/byte versus 5.3 for this one. See src/video/atari_copyrows.s. */
extern void GFX_CopyRows_asm(void *dst, const void *src, int32 width, int32 height, int32 stride);
#endif

static void GFX_CopyRows(uint8 *dst, const uint8 *src, uint16 width, int16 height)
{
	/* 68000 faults on word/long access to an odd address, so only take the
	 * fast path when both pointers share long alignment. size_t is wide
	 * enough to hold a pointer on every target OpenDUNE builds for. */
	if ((((size_t)dst | (size_t)src) & 3) != 0) {
		while (height-- != 0) {
			memmove(dst, src, width);
			dst += SCREEN_WIDTH;
			src += SCREEN_WIDTH;
		}
		return;
	}

#ifdef __m68k__
	GFX_CopyRows_asm(dst, src, (int32)width, (int32)height, SCREEN_WIDTH);
#else
	while (height-- != 0) {
		uint32 *d = (uint32 *)dst;
		const uint32 *s = (const uint32 *)src;
		uint16 n = width >> 2;
		uint16 rest = width & 3;

		while (n-- != 0) *d++ = *s++;

		if (rest != 0) {
			uint8 *db = (uint8 *)d;
			const uint8 *sb = (const uint8 *)s;

			while (rest-- != 0) *db++ = *sb++;
		}

		dst += SCREEN_WIDTH;
		src += SCREEN_WIDTH;
	}
#endif
}
#endif

/**
 * Copy information from one screenbuffer to the other.
 * @param xSrc The X-coordinate on the source.
 * @param ySrc The Y-coordinate on the source.
 * @param xDst The X-coordinate on the destination.
 * @param yDst The Y-coordinate on the destination.
 * @param width The width.
 * @param height The height.
 * @param screenSrc The ID of the source screen.
 * @param screenDst The ID of the destination screen.
 */
void GFX_Screen_Copy(int16 xSrc, int16 ySrc, int16 xDst, int16 yDst, int16 width, int16 height, Screen screenSrc, Screen screenDst)
{
#ifndef ATARI_ST_ONLY
	const uint8 *src;
	uint8 *dst;
#endif

	if (xSrc >= SCREEN_WIDTH) return;
	if (xSrc < 0) xSrc = 0;

	if (ySrc >= SCREEN_HEIGHT) return;
	if (ySrc < 0) ySrc = 0;

	if (xDst >= SCREEN_WIDTH) return;
	if (xDst < 0) xDst = 0;

	if ((yDst + height) > SCREEN_HEIGHT) {
		height = SCREEN_HEIGHT - 1 - yDst;
	}
	if (height <= 0) return;

	if (yDst >= SCREEN_HEIGHT) return;
	if (yDst < 0) yDst = 0;

	if (width <= 0 || width > SCREEN_WIDTH) return;

#ifdef ATARI_ST_ONLY
	GFX_RejectChunkyScreen(screenSrc, __func__);
#else
#ifdef TOS
	/* EXPERIMENT: skip the chunky SCREEN_0 shadow write entirely on
	 * ST/STE direct-cursor builds -- convert straight from the source
	 * buffer to planar instead. Anything that still reads SCREEN_0 back
	 * later will see stale/garbage data; that is deliberately left
	 * unaddressed for now to see what breaks. */
	if (GFX_Screen_Resolve(screenDst) == SCREEN_0 && Video_Atari_CursorDirect()) {
		src = (const uint8 *)GFX_Screen_Get_ByIndex(screenSrc) + xSrc + ySrc * SCREEN_WIDTH;
		Video_Atari_PresentChunky(src, SCREEN_WIDTH, xDst, yDst,
		                          (uint16)width, (uint16)height);
		return;
	}
#endif
	src = (const uint8 *)GFX_Screen_Get_ByIndex(screenSrc) + xSrc + ySrc * SCREEN_WIDTH;
	dst = (uint8 *)GFX_Screen_Get_ByIndex(screenDst) + xDst + yDst * SCREEN_WIDTH;

	GFX_Screen_SetDirty(screenDst, xDst, yDst, xDst + width, yDst + height);
	if (width == SCREEN_WIDTH) {
		memmove(dst, src, height * SCREEN_WIDTH);
	} else {
		GFX_CopyRows(dst, src, (uint16)width, height);
	}

#ifdef TOS
	/* Present mode is write-through: the chunky copy above still happens,
	 * so code that reads SCREEN_0 back keeps working, and this converts
	 * the same rectangle to the planar screen right away instead of
	 * leaving it to the per-tick c2p pass. It clears the dirty blocks it
	 * covered itself (it may widen the rectangle first). */
	if (GFX_Screen_Resolve(screenDst) == SCREEN_0) {
		Video_Atari_PresentChunky(dst, SCREEN_WIDTH, xDst, yDst,
		                          (uint16)width, (uint16)height);
	}
#endif
#endif
}

#ifndef ATARI_ST_ONLY
/**
 * Copy a rectangle within a single screen buffer, where source and
 * destination may overlap (e.g. shifting the viewport buffer in place
 * while scrolling). Unlike GFX_Screen_Copy()/GFX_CopyRows(), which assume
 * disjoint rows, this always uses memmove() per row (safe for horizontal
 * overlap) and picks a row iteration order that never overwrites a source
 * row before it has been read (safe for vertical overlap).
 */
void GFX_Screen_CopyOverlap(int16 xSrc, int16 ySrc, int16 xDst, int16 yDst, int16 width, int16 height, Screen screen)
{
	uint8 *base;
	uint8 *src;
	uint8 *dst;

	if (xSrc >= SCREEN_WIDTH) return;
	if (xSrc < 0) xSrc = 0;

	if (ySrc >= SCREEN_HEIGHT) return;
	if (ySrc < 0) ySrc = 0;

	if (xDst >= SCREEN_WIDTH) return;
	if (xDst < 0) xDst = 0;

	if ((yDst + height) > SCREEN_HEIGHT) {
		height = SCREEN_HEIGHT - 1 - yDst;
	}
	if (height <= 0) return;

	if (yDst >= SCREEN_HEIGHT) return;
	if (yDst < 0) yDst = 0;

	if (width <= 0 || width > SCREEN_WIDTH) return;

	base = GFX_Screen_Get_ByIndex(screen);
	src = base + xSrc + ySrc * SCREEN_WIDTH;
	dst = base + xDst + yDst * SCREEN_WIDTH;

	if (yDst > ySrc) {
		/* Destination rows are below source rows: copy bottom row first
		 * so a lower destination row never clobbers a source row that a
		 * higher iteration still needs to read. */
		src += (height - 1) * SCREEN_WIDTH;
		dst += (height - 1) * SCREEN_WIDTH;
		while (height-- != 0) {
			memmove(dst, src, width);
			src -= SCREEN_WIDTH;
			dst -= SCREEN_WIDTH;
		}
	} else {
		while (height-- != 0) {
			memmove(dst, src, width);
			src += SCREEN_WIDTH;
			dst += SCREEN_WIDTH;
		}
	}
}
#endif

GFX_ViewportScrollResult GFX_ScrollViewport(int16 x, int16 y, uint16 width, uint16 height, int16 dx, int16 dy)
{
#ifdef TOS
#ifndef ATARI_ST_ONLY
	if (Video_Atari_CursorDirect())
#endif
		return Video_Atari_ShiftPlanar(x, y, width, height, dx, dy)
		    ? GFX_VIEWPORT_SCROLL_REPAIR_EDGES : GFX_VIEWPORT_SCROLL_REDRAW;
#endif
#ifndef ATARI_ST_ONLY
	GFX_Screen_CopyOverlap(x, y, x + dx, y + dy, width, height, SCREEN_1);
	return GFX_VIEWPORT_SCROLL_COPY_ROWS;
#endif
}

/**
 * Clears the screen.
 */
void GFX_ClearScreen(Screen screenID)
{
#ifdef TOS
	/* EXPERIMENT: skip-write barrier, same convention as GFX_Screen_Copy()/
	 * Copy2(). Presenting straight to planar already makes the clear
	 * visible; leaving the full-screen chunky write AND (crucially) the
	 * full-screen dirty mark in place below would poison every dirty
	 * block for the next old-sweep pass, which (for ST/STE) sources from
	 * SCREEN_1 -- silently repainting the whole screen from SCREEN_1 and
	 * erasing anything drawn straight-to-planar afterward (borders, text)
	 * that SCREEN_1 never mirrored. */
	if (GFX_Screen_Resolve(screenID) == SCREEN_0 && Video_Atari_CursorDirect()) {
		Video_Atari_PresentFill(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, 0);
		return;
	}
#endif
	memset(GFX_Screen_Get_ByIndex(screenID), 0, SCREEN_WIDTH * SCREEN_HEIGHT);
	GFX_Screen_SetDirtySource(DIRTY_SRC_FULL);
	GFX_Screen_SetDirty(screenID, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
}

/**
 * Clears the given memory block.
 * @param index The memory block.
 */
void GFX_ClearBlock(Screen index)
{
#ifdef TOS
	/* EXPERIMENT: skip-write barrier, same convention as GFX_Screen_Copy()/
	 * Copy2(). Presenting straight to planar already makes the clear
	 * visible; leaving the full-screen chunky write AND (crucially) the
	 * full-screen dirty mark in place below would poison every dirty
	 * block for the next old-sweep pass, which (for ST/STE) sources from
	 * SCREEN_1 -- silently repainting the whole screen from SCREEN_1 and
	 * erasing anything drawn straight-to-planar afterward (borders, text)
	 * that SCREEN_1 never mirrored. */
	if (GFX_Screen_Resolve(index) == SCREEN_0 && Video_Atari_CursorDirect()) {
		Video_Atari_PresentFill(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, 0);
		return;
	}
#endif
	memset(GFX_Screen_Get_ByIndex(index), 0, GFX_Screen_GetSize_ByIndex(index));
	GFX_Screen_SetDirtySource(DIRTY_SRC_FULL);
	GFX_Screen_SetDirty(index, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
}

/**
 * Set a new palette for the screen.
 * @param palette The palette in RGB order.
 */
void GFX_SetPalette(uint8 *palette)
{
	int from, to;

	for (from = 0; from < 256; from++) {
		if(palette[from*3] != g_paletteActive[from*3] ||
		   palette[from*3+1] != g_paletteActive[from*3+1] ||
		   palette[from*3+2] != g_paletteActive[from*3+2]) break;
	}
	if (from >= 256) {
		Warning("Useless GFX_SetPalette() call\n");
		return;
	}
	for (to = 255; to > from; to--) {
		if(palette[to*3] != g_paletteActive[to*3] ||
		   palette[to*3+1] != g_paletteActive[to*3+1] ||
		   palette[to*3+2] != g_paletteActive[to*3+2]) break;
	}
#ifdef PALETTE_FADE_DEBUG
	Warning("GFX_SetPalette: from=%d to=%d (direct, non-animated)\n", from, to);
#endif
	Video_SetPalette(palette + 3 * from, from, to - from + 1);

	memcpy(g_paletteActive + 3 * from, palette + 3 * from, (to - from + 1) * 3);
}

/**
 * Get a pixel on the screen.
 * @param x The X-coordinate on the screen.
 * @param y The Y-coordinate on the screen.
 * @return The colour of the pixel.
 */
uint8 GFX_GetPixel(uint16 x, uint16 y)
{
	if (y >= SCREEN_HEIGHT) return 0;
	if (x >= SCREEN_WIDTH) return 0;

	return *((uint8 *)GFX_Screen_GetActive() + y * SCREEN_WIDTH + x);
}

uint16 GFX_GetSize(int16 width, int16 height)
{
	if (width < 1) width = 1;
	if (width > SCREEN_WIDTH) width = SCREEN_WIDTH;
	if (height < 1) height = 1;
	if (height > SCREEN_HEIGHT) height = SCREEN_HEIGHT;

	return width * height;
}

/**
 * Copy information from a buffer to the screen.
 * @param x The X-coordinate on the screen.
 * @param y The Y-coordinate on the screen.
 * @param width The width.
 * @param height The height.
 * @param buffer The buffer to copy from.
 */
void GFX_CopyFromBuffer(int16 left, int16 top, uint16 width, uint16 height, uint8 *buffer)
{
	uint8 *screen;

	if (width == 0) return;
	if (height == 0) return;

	if (left < 0) left = 0;
	if (left >= SCREEN_WIDTH) left = SCREEN_WIDTH - 1;

	if (top < 0) top = 0;
	if (top >= SCREEN_HEIGHT) top = SCREEN_HEIGHT - 1;

	if (width  > SCREEN_WIDTH - left) width  = SCREEN_WIDTH - left;
	if (height > SCREEN_HEIGHT - top) height = SCREEN_HEIGHT - top;

#ifdef TOS
	/* ENHANCEMENT: the planar screen is authoritative on ST/STE -- see
	 * GFX_CopyToBuffer(). Blit the raw planar bytes straight back
	 * instead of going through the (unsynced) SCREEN_0 shadow, and clear
	 * the dirty blocks this covers so a later Video_Tick() sweep never
	 * repaints this rectangle from stale SCREEN_1 content. */
	if (Video_Atari_CursorDirect()) {
		Video_Atari_PresentRestore(left, top, width, height, buffer);
		return;
	}
#endif

	screen = GFX_Screen_Get_ByIndex(SCREEN_0);
	screen += top * SCREEN_WIDTH + left;

	GFX_Screen_SetDirtySource(DIRTY_SRC_MOUSERESTORE);
	GFX_Screen_SetDirty(SCREEN_0, left, top, left + width, top + height);

	while (height-- != 0) {
		memcpy(screen, buffer, width);
		screen += SCREEN_WIDTH;
		buffer += width;
	}
}

/**
 * Copy information from the screen to a buffer.
 * @param x The X-coordinate on the screen.
 * @param y The Y-coordinate on the screen.
 * @param width The width.
 * @param height The height.
 * @param buffer The buffer to copy to.
 */
void GFX_CopyToBuffer(int16 left, int16 top, uint16 width, uint16 height, uint8 *buffer)
{
	uint8 *screen;

	if (width == 0) return;
	if (height == 0) return;

	if (left < 0) left = 0;
	if (left >= SCREEN_WIDTH) left = SCREEN_WIDTH - 1;

	if (top < 0) top = 0;
	if (top >= SCREEN_HEIGHT) top = SCREEN_HEIGHT - 1;

	if (width  > SCREEN_WIDTH - left) width  = SCREEN_WIDTH - left;
	if (height > SCREEN_HEIGHT - top) height = SCREEN_HEIGHT - top;

#ifdef TOS
	/* ENHANCEMENT: on ST/STE the planar screen -- not SCREEN_0 -- is the
	 * only buffer guaranteed to hold what is actually visible, since
	 * direct-to-planar draws (see GUI_DrawSprite()'s toPlanar path) never
	 * touch SCREEN_0. Save the raw planar bytes instead so
	 * GFX_CopyFromBuffer() can restore exactly what was there,
	 * regardless of how it got drawn. */
	if (Video_Atari_CursorDirect()) {
		Video_Atari_PresentSave(left, top, width, height, buffer);
		return;
	}
#endif

	screen = GFX_Screen_Get_ByIndex(SCREEN_0);
	screen += top * SCREEN_WIDTH + left;

	while (height-- != 0) {
		memcpy(buffer, screen, width);
		screen += SCREEN_WIDTH;
		buffer += width;
	}
}
