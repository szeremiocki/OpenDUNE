#ifndef ATARI_TILES_H
#define ATARI_TILES_H

#include "types.h"

#define ATARI_TILE_BANK_MAGIC "TLB1"

typedef struct AtariTileBankHeader {
	char magic[4];
	uint32 format, paletteHash, mapHash;
	uint16 tiles, variants, enhanced, reserved;
} AtariTileBankHeader;
assert_compile(sizeof(AtariTileBankHeader) == 24);

static inline const char *AtariTiles_Name(bool mono)
{
	return mono ? "TILES.PMT" : "TILES.PCT";
}

static inline uint32 AtariTiles_PaletteHash(const uint8 *palette)
{
	uint32 hash = 5381;
	for (uint16 i = 0; i < 768; i++) hash = (hash * 33) ^ palette[i];
	return hash;
}

static inline uint32 AtariTiles_MapHash(const uint16 *map, uint32 words)
{
	uint32 hash = 5381;
	for (uint32 i = 0; i < words; i++) hash = (hash * 33) ^ map[i];
	return hash;
}

#ifdef ATARI_WSA_INSTALLER
extern bool GFX_InstallPlanarTiles(const uint8 *palette, bool mono, bool monoWhiteIsOne);
#endif

#endif
