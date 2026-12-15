#ifndef ATARI_SHAPES_H
#define ATARI_SHAPES_H

#ifdef ATARI_ST_ONLY
typedef struct AtariShape {
	const uint16 *pixels, *masks;
	uint16 width, height, logicalWidth;
	bool opaque;
} AtariShape;

static inline bool AtariShapes_Prepared(uint16 id)
{
	return id >= 24 && id <= 105 && !(id >= 59 && id <= 62);
}

static inline bool AtariShapes_Radar(uint16 id)
{
	return id >= 31 && id <= 58;
}

#ifdef ATARI_WSA_INSTALLER
extern bool AtariShapes_Install(const uint8 *palette, bool mono, bool whiteIsOne);
extern bool AtariBattleSprites_Install(const uint8 *palette, bool mono, bool whiteIsOne);
#else
extern bool AtariShapes_Load(void);
extern void AtariShapes_Free(void);
extern bool AtariShapes_Get(uint16 id, AtariShape *shape);
extern const uint8 *AtariShapes_GetRadar(uint16 id, uint16 *size);
extern bool AtariBattleSprites_Load(void);
extern void AtariBattleSprites_Free(void);
extern const uint8 *AtariBattleSprites_Record(uint16 id);
extern void AtariBattleSprites_Masks(const uint8 *record, uint16 *rows);
extern void AtariBattleSprites_Read(const uint8 *record, uint8 house, bool contrast,
	uint16 flags, uint16 *pixels);
#endif

enum { ATARI_BATTLE_SPRITE_FIRST = 111, ATARI_BATTLE_SPRITE_END = 355 };
static inline bool AtariBattleSprites_Contains(uint16 id)
{
	return id >= ATARI_BATTLE_SPRITE_FIRST && id < ATARI_BATTLE_SPRITE_END;
}
#endif

#endif
