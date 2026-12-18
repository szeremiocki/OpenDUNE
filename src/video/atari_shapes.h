#ifndef ATARI_SHAPES_H
#define ATARI_SHAPES_H

#ifdef ATARI_ST_ONLY
#define ATARI_CURSOR_BANK_NAME "MOUSE.MCB"
#define ATARI_PIECES_BANK_NAME "PIECES.PRB"
#define ATARI_UI_BANK_NAME "UIART.SRB"
enum {
	ATARI_UI_SCROLL_COUNT = 4, ATARI_UI_ARROW_COUNT = 9, ATARI_UI_BUTTON_COUNT = 5,
	ATARI_UI_EMBEDDED_BUTTONS = 4,
	ATARI_UI_COUNT = ATARI_UI_SCROLL_COUNT + ATARI_UI_ARROW_COUNT + ATARI_UI_EMBEDDED_BUTTONS,
	ATARI_UI_TABLE = 4 + 2 * ATARI_UI_COUNT + 2,
	ATARI_CREDITS_WIDTH = 64, ATARI_CREDITS_HEIGHT = 9, ATARI_CREDITS_GLYPH = 8,
	ATARI_CREDITS_GLYPHS = 11,
	ATARI_CREDITS_BYTES = ATARI_CREDITS_WIDTH * ATARI_CREDITS_HEIGHT +
	    ATARI_CREDITS_GLYPHS * ATARI_CREDITS_GLYPH * ATARI_CREDITS_GLYPH
};

static inline void AtariUI_ButtonBankName(const char *source, char name[13])
{
	/* BTTN.ENG -> BTTNE.SRB (neutral, like the common UI bank). */
	name[0] = 'B'; name[1] = 'T'; name[2] = 'T'; name[3] = 'N';
	name[4] = source[5]; name[5] = '.'; name[6] = 'S';
	name[7] = 'R'; name[8] = 'B'; name[9] = '\0';
}
enum { ATARI_PIECES_COUNT = 28, ATARI_PIECES_HEADER = 4 + 4 * ATARI_PIECES_COUNT };
enum {
	ATARI_CURSOR_COUNT = 7,
	ATARI_CURSOR_EDGE = 16,
	ATARI_CURSOR_BANK_HEADER = 4 + 2 * ATARI_CURSOR_COUNT + 2,
	ATARI_CURSOR_BANK_MAX = ATARI_CURSOR_BANK_HEADER +
	    ATARI_CURSOR_COUNT * (4 + ATARI_CURSOR_EDGE * ATARI_CURSOR_EDGE)
};

typedef struct AtariShape {
	const uint16 *pixels, *masks;
	uint16 width, height, logicalWidth;
	bool opaque;
} AtariShape;

enum { ATARI_MENTAT_CONTROL_FIRST = 373, ATARI_MENTAT_CONTROL_COUNT = 14,
       ATARI_MENTAT_PORTRAIT_FIRST = 387, ATARI_MENTAT_PORTRAIT_COUNT = 15 };
extern const uint8 g_atariMentatPositions[6][8];

static inline uint16 AtariMentatSprites_ControlPhase(uint16 slot)
{
	return slot == 2 || slot == 3 || slot == 8 || slot == 9 ? 0 : 8;
}

static inline bool AtariShapes_Prepared(uint16 id)
{
	return id >= 24 && id <= 105 && !(id >= 59 && id <= 62);
}

static inline bool AtariShapes_Radar(uint16 id)
{
	return id >= 31 && id <= 58;
}

#ifdef ATARI_WSA_INSTALLER
extern bool AtariCursor_Install(void);
extern bool AtariPieces_Install(void);
extern bool AtariUI_Install(void);
extern bool AtariUI_InstallButtons(const char *source);
extern bool AtariShapes_Install(const uint8 *palette, bool mono, bool whiteIsOne);
extern bool AtariBattleSprites_Install(const uint8 *palette, bool mono, bool whiteIsOne);
extern bool AtariMentatSprites_Install(const uint8 *game, const uint8 *bene, bool mono, bool whiteIsOne);
#else
extern bool AtariMentatSprites_Load(const char *controls, uint8 house);
extern void AtariMentatSprites_Free(void);
extern bool AtariMentatSprites_Get(uint16 id, AtariShape *shape);
extern bool AtariShapes_Load(void);
extern void AtariShapes_Free(void);
extern bool AtariShapes_Get(uint16 id, AtariShape *shape);
extern const uint8 *AtariShapes_GetRadar(uint16 id, uint16 *size);
extern bool AtariBattleSprites_Load(void);
extern void AtariBattleSprites_Free(void);
extern const uint8 *AtariBattleSprites_Record(uint16 id);
extern const uint8 *AtariBattleSprites_CropRect(const uint8 *record);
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
