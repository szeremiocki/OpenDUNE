/** @file src/gui/gui.c Generic GUI definitions. */

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#ifdef TOS
#include <mint/osbind.h>
#endif
#include "types.h"
#include "../os/common.h"
#include "../os/math.h"
#include "../os/sleep.h"
#include "../os/strings.h"
#include "../os/endian.h"
#include "../os/error.h"

#include "gui.h"
#include "sprite_internal.h"

#include "font.h"
#include "mentat.h"
#include "widget.h"
#include "sidebar.h"
#ifdef TOS
#include "glyph.h"
#include "viewport_key.h"
#endif
#include "../animation.h"
#include "../audio/driver.h"
#include "../audio/sound.h"
#include "../codec/format80.h"
#include "../config.h"
#include "../explosion.h"
#include "../file.h"
#include "../gfx.h"
#include "../house.h"
#include "../ini.h"
#include "../input/input.h"
#include "../input/mouse.h"
#include "../load.h"
#include "../map.h"
#include "../opendune.h"
#include "../pool/pool.h"
#include "../pool/house.h"
#include "../pool/structure.h"
#include "../pool/unit.h"
#include "../sprites.h"
#include "../string.h"
#include "../structure.h"
#include "../table/strings.h"
#include "../tile.h"
#include "../timer.h"
#include "../tools.h"
#include "../unit.h"
#include "../video/video.h"
#ifdef TOS
#include "../video/atari_mono.h"
#include "../video/atari_cps.h"
#include "../video/atari_shapes.h"
#endif
#include "../wsa.h"

MSVC_PACKED_BEGIN
typedef struct ClippingArea {
	/* 0000(2)   */ PACK uint16 left;                       /*!< ?? */
	/* 0002(2)   */ PACK uint16 top;                        /*!< ?? */
	/* 0004(2)   */ PACK uint16 right;                      /*!< ?? */
	/* 0006(2)   */ PACK uint16 bottom;                     /*!< ?? */
} GCC_PACKED ClippingArea;
MSVC_PACKED_END
assert_compile(sizeof(ClippingArea) == 0x08);

MSVC_PACKED_BEGIN
typedef struct StrategicMapData {
	/* 0000(2)   */ PACK int16 index;      /*!< ?? */
	/* 0002(2)   */ PACK int16 arrow;      /*!< ?? */
	/* 0004(2)   */ PACK int16 offsetX;    /*!< ?? */
	/* 0006(2)   */ PACK int16 offsetY;    /*!< ?? */
} GCC_PACKED StrategicMapData;
MSVC_PACKED_END
assert_compile(sizeof(StrategicMapData) == 0x8);

/** Coupling between score and rank name. */
typedef struct RankScore {
	uint16 rankString; /*!< StringID of the name of the rank. */
	uint16 score;      /*!< Score needed to obtain the rank. */
} RankScore;

/** Mapping of scores to rank names. */
static const RankScore _rankScores[] = {
	{271,   25}, /* "Sand Flea" */
	{272,   50}, /* "Sand Snake" */
	{273,  100}, /* "Desert Mongoose" */
	{274,  150}, /* "Sand Warrior" */
	{275,  200}, /* "Dune Trooper" */
	{276,  300}, /* "Squad Leader" */
	{277,  400}, /* "Outpost Commander" */
	{278,  500}, /* "Base Commander" */
	{279,  700}, /* "Warlord" */
	{280, 1000}, /* "Chief Warlord" */
	{281, 1400}, /* "Ruler of Arrakis" */
	{282, 1800}  /* "Emperor" */
};

static uint8 g_colours[16];		/*!< Colors used for drawing chars */
static uint16 s_textFontFlags = -1, s_textStyleFlags = -1;

#ifdef TOS
static uint16 *s_planarTarget;

void GUI_TextState_Get(GUITextState *state)
{
	state->font = g_fontCurrent;
	state->spacing = g_fontCharOffset;
	memcpy(state->colours, g_colours, sizeof(state->colours));
	state->fontFlags = s_textFontFlags;
	state->styleFlags = s_textStyleFlags;
	state->planarTarget = s_planarTarget;
}

void GUI_TextState_Set(const GUITextState *state)
{
	g_fontCurrent = state->font;
	g_fontCharOffset = state->spacing;
	memcpy(g_colours, state->colours, sizeof(g_colours));
	s_textFontFlags = state->fontFlags;
	s_textStyleFlags = state->styleFlags;
	s_planarTarget = state->planarTarget;
}
#endif
static ClippingArea g_clipping = { 0, 0, SCREEN_WIDTH - 1, SCREEN_HEIGHT - 1 };
uint8 *g_palette_998A = NULL;
uint8 g_remap[256];
#ifdef TOS
uint8 g_monoWidgetRemap[256];
#endif
FactoryWindowItem g_factoryWindowItems[25];
uint16 g_factoryWindowOrdered = 0;
uint16 g_factoryWindowBase = 0;
uint16 g_factoryWindowTotal = 0;
uint16 g_factoryWindowSelected = 0;
uint16 g_factoryWindowUpgradeCost = 0;
bool g_factoryWindowConstructionYard = false;
FactoryResult g_factoryWindowResult = FACTORY_RESUME;
bool g_factoryWindowStarport = false;
#ifndef ATARI_ST_ONLY
static uint8 s_factoryWindowGraymapTbl[256];
#endif
static uint8 s_factoryWindowBackgroundColour;
#ifdef TOS
static bool s_factoryScrollPlanarReady;
static uint16 s_factoryScrollBase;
static GUI_PlanarSprite s_creditsCaptionPlanar;
static bool s_factoryPrivatePage, s_factoryReturnPreserved;
#endif
static Widget s_factoryWindowWidgets[13];
#ifdef ATARI_ST_ONLY
static uint16 *s_factoryButtons;
#endif
#ifndef ATARI_ST_ONLY
static uint16 s_factoryWindowWsaBuffer[32000];
#endif
#ifdef TOS
static uint16 s_factoryStatusBackground[12 * 4 * 9];
static bool s_factoryStatusBackgroundReady;
#endif
static uint8 *s_palette1_houseColour;
static uint32 s_tickCreditsAnimation = 0;                   /*!< Next tick when credits animation needs an update. */
#ifndef TOS
static uint32 s_arrowAnimationTimeout = 0;                  /*!< Timeout value for the next palette change in the animation of the arrows. */
static uint16 s_arrowAnimationState = 0;                    /*!< State of the arrow animation. @see _arrowAnimationTimeout */
#endif
static uint16 s_temporaryColourBorderSchema[5][4];          /*!< Temporary storage for the #s_colourBorderSchema. */
uint16 g_productionStringID;                                /*!< Descriptive text of activity of the active structure. */
bool g_textDisplayNeedsUpdate;                              /*!< If set, text display needs to be updated. */
uint32 g_strategicRegionBits;                               /*!< Region bits at the map. */
static uint32 s_ticksPlayed;
bool g_doQuitHOF;
#ifndef TOS
static uint8 s_strategicMapArrowColors[24];
#endif
static bool s_strategicMapFastForward;
static uint8 s_strategicMapTextBgColor;	/*!< Logical parchment colour under the message strip. */

#ifndef ATARI_ST_ONLY
static uint16 s_mouseSpriteLeft;
static uint16 s_mouseSpriteTop;
static uint16 s_mouseSpriteWidth;
static uint16 s_mouseSpriteHeight;
#endif

uint16 g_mouseSpriteHotspotX;
uint16 g_mouseSpriteHotspotY;
uint16 g_mouseWidth;
uint16 g_mouseHeight;

uint16 g_cursorSpriteID;
uint16 g_cursorDefaultSpriteID;

bool g_structureHighHealth;                                 /*!< If false, the repair button will flash. */
bool g_var_37B8;

uint16 g_viewportMessageCounter;                            /*!< Countdown counter for displaying #g_viewportMessageText, bit 0 means 'display the text'. */
const char *g_viewportMessageText;                          /*!< If not \c NULL, message text displayed in the viewport. */
#ifdef TOS
static bool s_viewportMessageDrawn;
#endif

uint16 g_viewportPosition;                                  /*!< Top-left tile of the viewport. */
#ifdef TOS
uint16 g_viewportColumns = VIEWPORT_CLASSIC_COLUMNS;
#endif
uint16 g_minimapPosition;                                   /*!< Top-left tile of the border in the minimap. */
uint16 g_selectionRectanglePosition;                        /*!< Position of the structure selection rectangle. */
uint16 g_selectionPosition;                                 /*!< Current selection position (packed). */
uint16 g_selectionWidth;                                    /*!< Width of the selection. */
uint16 g_selectionHeight;                                   /*!< Height of the selection. */
int16  g_selectionState = 1;                                /*!< State of the selection (\c 1 is valid, \c 0 is not valid, \c <0 valid but missing some slabs. */


/*!< Colours used for the border of widgets. */
static uint16 s_colourBorderSchema[5][4] = {
	{ 26,  29,  29,  29},
	{ 20,  26,  16,  20},
	{ 20,  16,  26,  20},
	{233, 235, 232, 233},
	{233, 232, 235, 233}
};

/** Colours used for the border of widgets in the hall of fame. */
static const uint16 s_HOF_ColourBorderSchema[5][4] = {
	{226, 228, 228, 228},
	{116, 226, 105, 116},
	{116, 105, 226, 116},
	{233, 235, 232, 233},
	{233, 232, 235, 233}
};

assert_compile(lengthof(s_colourBorderSchema) == lengthof(s_temporaryColourBorderSchema));
assert_compile(lengthof(s_colourBorderSchema) == lengthof(s_HOF_ColourBorderSchema));

/**
 * Draw a wired rectangle.
 * @param left The left position of the rectangle.
 * @param top The top position of the rectangle.
 * @param right The right position of the rectangle.
 * @param bottom The bottom position of the rectangle.
 * @param colour The colour of the rectangle.
 */
void GUI_DrawWiredRectangle(uint16 left, uint16 top, uint16 right, uint16 bottom, uint8 colour)
{
	GUI_DrawLine(left, top, right, top, colour);
	GUI_DrawLine(left, bottom, right, bottom, colour);
	GUI_DrawLine(left, top, left, bottom, colour);
	GUI_DrawLine(right, top, right, bottom, colour);

#ifndef TOS
	GFX_Screen_SetDirtySource(DIRTY_SRC_RECT);
	GFX_Screen_SetDirty(SCREEN_ACTIVE, left, top, right+1, bottom+1);
#endif
}

/**
 * Draw a filled rectangle.
 * @param left The left position of the rectangle.
 * @param top The top position of the rectangle.
 * @param right The right position of the rectangle.
 * @param bottom The bottom position of the rectangle.
 * @param colour The colour of the rectangle.
 */
void GUI_DrawFilledRectangle(int16 left, int16 top, int16 right, int16 bottom, uint8 colour)
{
	uint16 x;
	uint16 y;
	uint16 height;
	uint16 width;

	uint8 *screen;

#ifdef TOS
	if (GUI_Sidebar_Active()) {
		GUI_Sidebar_Fill(left, top, right, bottom, colour);
		return;
	}
#endif
	if (left >= SCREEN_WIDTH) return;
	if (left < 0) left = 0;

	if (top >= SCREEN_HEIGHT) return;
	if (top < 0) top = 0;

	if (right >= SCREEN_WIDTH) right = SCREEN_WIDTH - 1;
	if (right < 0) right = 0;

	if (bottom >= SCREEN_HEIGHT) bottom = SCREEN_HEIGHT - 1;
	if (bottom < 0) bottom = 0;

	if (left > right) return;
	if (top > bottom) return;

	width = right - left + 1;
	height = bottom - top + 1;

#ifdef TOS
	/* EXPERIMENT: skip-write style barrier -- on ST/STE direct-cursor
	 * builds, skip the chunky memset entirely and fill the planar screen
	 * straight away instead (a solid colour fill has a direct planar
	 * equivalent, so there is no need to write SCREEN_0 at all here). */
	if (GFX_Screen_IsActive(SCREEN_0) && Video_Atari_CursorDirect()) {
		Video_Atari_PresentFill(left, top, width, height, colour);
		return;
	}
#endif
	screen = GFX_Screen_GetActive();

	screen += left + top * SCREEN_WIDTH;
	for (y = 0; y < height; y++) {
		/* TODO : use memset() */
		for (x = 0; x < width; x++) {
			*screen++ = colour;
		}
		screen += SCREEN_WIDTH - width;
	}

	GFX_Screen_SetDirtySource(DIRTY_SRC_RECT);
	GFX_Screen_SetDirty(SCREEN_ACTIVE, left, top, right + 1, bottom + 1);
}

#ifdef TOS
bool GUI_DrawMonoTextField(uint16 x, uint16 y, uint16 width, uint16 height)
{
	if (!Video_Atari_CursorDirect() || !Video_Atari_Mono() || !GFX_Screen_IsActive(SCREEN_0)) return false;
	if (!Video_Atari_PresentMonoDither(x, y, width, height, GUI_MONO_TEXT_FIELD_COLOUR))
		GUI_Atari_ArtworkError("Cannot display monochrome text background.", NULL);
	return true;
}

static void GUI_BuildMonoBannerBackground(uint16 *background, uint8 colour)
{
	uint32 rows[SCREEN_WIDTH * 2 / sizeof(uint32)];
	uint16 y;

	memset(rows, colour, sizeof(rows));
	Video_Atari_EncodePlanar((const uint8 *)rows, background, SCREEN_WIDTH, 2);
	for (y = 2; y < 24; y += 2)
		memcpy(background + y * (SCREEN_WIDTH / 4), background, SCREEN_WIDTH);
}

/* While set, GUI_DrawChar() composes glyph cells into this planar buffer instead of drawing chunky. */
static uint16 s_planarTargetStride;  /*!< Words per row. */
static uint16 s_planarTargetRows;

/* Pixel rectangle; empty when right <= left or bottom <= top. */
typedef struct PlanarBox {
	uint16 left, top, right, bottom;
} PlanarBox;
static PlanarBox *s_planarTouch; /*!< Set by the banner composer: receives what the text drawn into the target touched. */
static uint16 s_planarGroups;    /*!< Groups the last whole line drawn into the target occupied. */
static bool s_planarLineDone;    /*!< The last line was drawn by the planar line renderer. */

static bool PlanarBox_Empty(const PlanarBox *b) { return b->right <= b->left || b->bottom <= b->top; }

static void PlanarBox_Union(PlanarBox *b, const PlanarBox *o)
{
	if (PlanarBox_Empty(o)) return;
	if (PlanarBox_Empty(b)) { *b = *o; return; }
	if (o->left < b->left) b->left = o->left;
	if (o->top < b->top) b->top = o->top;
	if (o->right > b->right) b->right = o->right;
	if (o->bottom > b->bottom) b->bottom = o->bottom;
}

static void PlanarBox_Intersect(PlanarBox *b, const PlanarBox *o)
{
	if (o->left > b->left) b->left = o->left;
	if (o->top > b->top) b->top = o->top;
	if (o->right < b->right) b->right = o->right;
	if (o->bottom < b->bottom) b->bottom = o->bottom;
}
#endif

static uint32 s_displayTextTimer;
static bool s_displayTextScrolling;
static char s_displayTextLine1[80], s_displayTextLine2[80], s_displayTextLine3[80];

bool GUI_KeepDisplayTextLiteral(const char *str)
{
	assert(str != NULL);
	if (str[0] == '\0' || s_displayTextScrolling ||
	    s_displayTextLine2[0] != '\0' || s_displayTextLine3[0] != '\0' ||
	    strcasecmp(str, s_displayTextLine1) != 0) return false;
	s_displayTextTimer = g_timerGUI + 900;
	return true;
}

/* Both entry points supply a terminated message of at most 79 characters. */
static void GUI_DisplayTextBuffer(const char *buffer, int importance, bool keepAlive)
{
	static uint16 textOffset;        /* Vertical position of text being scrolled. */
	static int16 line1Importance;    /* Importance of the displayed line of text. */
	static int16 line2Importance;    /* Importance of the next line of text. */
	static int16 line3Importance;    /* Importance of the next message. */
	static uint8 fgColour1;          /* Foreground colour current line. */
	static uint8 fgColour2;          /* Foreground colour next line. */
	static uint8 fgColour3;          /* Foreground colour next message. */
#ifdef TOS
	static uint16 bannerPlanar[24 * SCREEN_WIDTH / 4];
	static bool bannerPlanarReady;
	static struct {
		char text[80];
		uint8 colours[16];
		int8 spacing;
		bool valid;
		uint16 groups;
		PlanarBox box;
	} bannerLines[2];
	static const Font *bannerFont;
	static uint16 bannerFontHeight, bannerLeft, bannerPalette;
	static bool bannerBoxValid;      /* bannerBox and screenBox describe what bannerPlanar and the bar hold. */
	static bool bannerInternal;      /* The pending update comes from the scroll logic, not from outside. */
	static PlanarBox bannerBox;      /* Where bannerPlanar differs from the background (buffer pixels). */
	static PlanarBox screenBox;      /* Where the bar on screen differs from the background (screen pixels). */
#endif

	if (importance == -1) { /* Remove all displayed lines. */
		line1Importance = -1;
		line2Importance = -1;
		line3Importance = -1;

		s_displayTextLine1[0] = '\0';
		s_displayTextLine2[0] = '\0';
		s_displayTextLine3[0] = '\0';

		s_displayTextScrolling = false;
		s_displayTextTimer = 0;
#ifdef TOS
		bannerPlanarReady = false;
		bannerBoxValid = false;
#endif
		return;
	}

	if (importance == -2) { /* Remove next line and next message. */
		if (!s_displayTextScrolling) {
			line2Importance = -1;
			s_displayTextLine2[0] = '\0';
		}
		line3Importance = -1;
		s_displayTextLine3[0] = '\0';
	}

	if (!s_displayTextScrolling) {
		if (buffer[0] != '\0') {
			/* Insert a new, distinct message according to its importance. */
			if (strcasecmp(buffer, s_displayTextLine1) != 0 && strcasecmp(buffer, s_displayTextLine2) != 0 && strcasecmp(buffer, s_displayTextLine3) != 0) {
				if (importance >= line2Importance) {
					strncpy(s_displayTextLine3, s_displayTextLine2, sizeof(s_displayTextLine3));
					fgColour3 = fgColour2;
					line3Importance = line2Importance;
					strcpy(s_displayTextLine2, buffer);
					fgColour2 = 12;
					line2Importance = importance;
				} else if (importance >= line3Importance) {
					strcpy(s_displayTextLine3, buffer);
					line3Importance = importance;
					fgColour3 = 12;
				}
			} else if (keepAlive && s_displayTextLine2[0] == '\0' && s_displayTextLine3[0] == '\0') {
				s_displayTextTimer = g_timerGUI + 900;
			}
		} else {
			if (s_displayTextLine1[0] == '\0' && s_displayTextLine2[0] == '\0') return;
		}

		if (line2Importance <= line1Importance && s_displayTextTimer >= g_timerGUI) return;

		s_displayTextScrolling = true;
#ifdef TOS
		bannerPlanarReady = false;
		bannerInternal = bannerInternal || !g_textDisplayNeedsUpdate;
#endif
		textOffset = (g_announcementPhase == 0) ? 0 : 10;
		s_displayTextTimer = 0;
		if (g_announcementPhase != 0) return;
	}

	if (s_displayTextScrolling) {
		uint16 oldWidgetId;
		uint16 height;

		if (buffer[0] != '\0') {
			if (strcasecmp(buffer, s_displayTextLine2) != 0 && importance >= line3Importance) {
				strcpy(s_displayTextLine3, buffer);
				line3Importance = importance;
			}
		}
		if (s_displayTextTimer > g_timerGUI) return;

		oldWidgetId = Widget_SetCurrentWidget(7);

#ifdef TOS
		if (Video_Atari_CursorDirect()) {
			if (g_textDisplayNeedsUpdate || !bannerPlanarReady) {
				static uint16 bannerBackground[24 * SCREEN_WIDTH / 4];
				static uint8 bannerBackgroundPen = 0xFF;
				bool mono = Video_Atari_Mono();
				uint8 pen = mono ? g_curWidgetFGColourNormal : Video_Atari_GetPalettePen(g_curWidgetFGColourNormal);
				uint16 palette = Video_Atari_GetPaletteGeneration();
				uint16 left = g_curWidgetXBase << 3;

				PlanarBox touched = { 0, 0, 0, 0 };
				bool restore = !bannerBoxValid || (g_textDisplayNeedsUpdate && !bannerInternal);
				bool full = !bannerLines[0].valid || !bannerLines[1].valid ||
				            pen != bannerBackgroundPen || palette != bannerPalette ||
				            bannerFont != g_fontNew8p || bannerFontHeight != g_fontNew8p->height ||
				            bannerLeft != left || g_fontNew8p->height > 11;
				uint8 pass;

				if (pen != bannerBackgroundPen || (mono && palette != bannerPalette)) {
					if (mono) GUI_BuildMonoBannerBackground(bannerBackground, pen);
					else Video_Atari_PaintPlanar(bannerBackground, SCREEN_WIDTH / 4,
						    0, 0, SCREEN_WIDTH, 24, NULL, 0, pen, 0, 0);
					bannerBackgroundPen = pen;
				}

				/* Each line is drawn transparently over the bar colour: first the groups the line held
				 * last time are cleared. A line the planar renderer cannot draw falls back to glyph by
				 * glyph drawing, which leaves no record of its extent: redo everything from a clean buffer. */
				for (pass = 0; pass < 2; pass++) {
					bool done;
					uint8 line;

					if (full) {
						memcpy(bannerPlanar, bannerBackground, sizeof(bannerPlanar));
						bannerLines[0].groups = bannerLines[1].groups = 0;
						bannerLines[0].valid = bannerLines[1].valid = false;
					}
					s_planarTarget = bannerPlanar;
					s_planarTargetStride = SCREEN_WIDTH / 4;
					s_planarTargetRows = 24;
					s_planarTouch = &touched;
					done = true;
					for (line = 0; line < 2; line++) {
						const uint16 y = line == 0 ? 2 : 13;
						const char *text = line == 0 ? s_displayTextLine2 : s_displayTextLine1;
						const uint8 colour = line == 0 ? fgColour2 : fgColour1;
						bool retain;

						/* Keep the wrapper's text-state side effects even when retaining its pixels. */
						GUI_DrawText_Wrapper("", left, y, colour, 0, 0x012);
						retain = bannerLines[line].valid && bannerLines[line].spacing == g_fontCharOffset &&
						         memcmp(bannerLines[line].colours, g_colours, sizeof(g_colours)) == 0 &&
						         strcmp(bannerLines[line].text, text) == 0;
						if (retain) {
							PlanarBox_Union(&touched, &bannerLines[line].box);
							continue;
						}
						if (bannerLines[line].groups != 0 && !full) {
							PlanarBox cleared = { left & ~15, y, (left & ~15) + bannerLines[line].groups * 16, y + g_fontNew8p->height };
							if (cleared.bottom > 24) cleared.bottom = 24;
							Video_Atari_CopyPlanar(bannerPlanar, SCREEN_WIDTH / 4, cleared.left, cleared.top,
							    bannerBackground, SCREEN_WIDTH / 4, cleared.left, cleared.top,
							    cleared.right - cleared.left, cleared.bottom - cleared.top);
							PlanarBox_Union(&touched, &cleared);
						}
						memset(&bannerLines[line].box, 0, sizeof(bannerLines[line].box));
						s_planarTouch = &bannerLines[line].box;
						s_planarLineDone = false;
						GUI_DrawText(text, left, y, colour, 0);
						PlanarBox_Union(&touched, &bannerLines[line].box);
						bannerLines[line].groups = s_planarGroups;
						bannerLines[line].valid = s_planarLineDone;
						if (s_planarLineDone) {
							strcpy(bannerLines[line].text, text);
							memcpy(bannerLines[line].colours, g_colours, sizeof(g_colours));
							bannerLines[line].spacing = g_fontCharOffset;
						}
						done = done && s_planarLineDone;
					}
					s_planarTarget = NULL;
					s_planarTouch = NULL;
					if (done || full) break;
					full = true;
					touched.left = touched.top = touched.right = touched.bottom = 0;
				}

				bannerBox = touched;
				bannerFont = g_fontNew8p;
				bannerFontHeight = g_fontNew8p->height;
				bannerLeft = left;
				bannerPalette = palette;
				bannerInternal = false;
				if (full || restore) bannerBoxValid = false;
				g_textDisplayNeedsUpdate = false;
				bannerPlanarReady = true;
			}
		} else
#endif
		if (g_textDisplayNeedsUpdate) {
			Screen oldScreenID = GFX_Screen_SetActive(SCREEN_1);

			GUI_DrawFilledRectangle(0, 0, SCREEN_WIDTH - 1, 23, g_curWidgetFGColourNormal);

			GUI_DrawText_Wrapper("", g_curWidgetXBase << 3, 2, fgColour2, 0, 0x012);
			GUI_DrawText(s_displayTextLine2, g_curWidgetXBase << 3, 2, fgColour2, 0);
			GUI_DrawText_Wrapper("", g_curWidgetXBase << 3, 13, fgColour1, 0, 0x012);
			GUI_DrawText(s_displayTextLine1, g_curWidgetXBase << 3, 13, fgColour1, 0);

			g_textDisplayNeedsUpdate = false;
#ifdef TOS
			bannerPlanarReady = false;
			bannerBoxValid = false;
#endif

			GFX_Screen_SetActive(oldScreenID);
		}

		GUI_Mouse_Hide_InWidget(7);

		if (textOffset + g_curWidgetHeight > 24) {
			height = 24 - textOffset;
		} else {
			height = g_curWidgetHeight;
		}

#ifdef TOS
		if (Video_Atari_CursorDirect()) {
			PlanarBox window = { g_curWidgetXBase << 3, g_curWidgetYBase, (g_curWidgetXBase + g_curWidgetWidth) << 3, g_curWidgetYBase + height };
			PlanarBox now = bannerBox, present = window;

			/* Buffer row r shows at screen row r - textOffset + g_curWidgetYBase. */
			if (!PlanarBox_Empty(&bannerBox)) {
				const int shift = (int)g_curWidgetYBase - (int)textOffset;

				now.top = (uint16)max(0, (int)bannerBox.top + shift);
				now.bottom = (uint16)max(0, (int)bannerBox.bottom + shift);
			}
			PlanarBox_Intersect(&now, &window);
			if (bannerBoxValid) {
				present = screenBox;
				PlanarBox_Union(&present, &now);
				PlanarBox_Intersect(&present, &window);
			}
			if (!PlanarBox_Empty(&present))
				Video_Atari_PresentPlanarWindow(bannerPlanar + (present.top - g_curWidgetYBase + textOffset) * (SCREEN_WIDTH / 4),
				                               present.left, present.top, present.right - present.left, present.bottom - present.top);
			screenBox = now;
			bannerBoxValid = true;
		} else
#endif
		GUI_Screen_Copy(g_curWidgetXBase, textOffset, g_curWidgetXBase, g_curWidgetYBase, g_curWidgetWidth, height, SCREEN_1, SCREEN_0);
		GUI_Mouse_Show_InWidget();

		Widget_SetCurrentWidget(oldWidgetId);

		if (textOffset != 0) {
			if (line3Importance <= line2Importance) {
				s_displayTextTimer = g_timerGUI + 1;
			}
			textOffset -= min(textOffset, g_announcementPhase);
			return;
		}

		/* Finished scrolling, move line 2 to line 1. */
		strncpy(s_displayTextLine1, s_displayTextLine2, sizeof(s_displayTextLine1));
		fgColour1 = fgColour2;
		line1Importance = (line2Importance != 0) ? line2Importance - 1 : 0;

		/* And move line 3 to line 2. */
		strncpy(s_displayTextLine2, s_displayTextLine3, sizeof(s_displayTextLine2));
		line2Importance = line3Importance;
		fgColour2 = fgColour3;
		s_displayTextLine3[0] = '\0';

		line3Importance = -1;
#ifdef TOS
		bannerInternal = bannerInternal || !g_textDisplayNeedsUpdate;
#endif
		g_textDisplayNeedsUpdate = true;
		s_displayTextTimer = g_timerGUI + (line2Importance <= line1Importance ? 900 : 1);
		s_displayTextScrolling = false;
		return;
	}
}

/**
 * Display a text.
 * @param str The text to display. If \c NULL, update the text display (scroll text, and/or remove it on time out).
 * @param importance Importance of the new text. Value \c -1 means remove all text lines, \c -2 means drop all texts in buffer but not yet displayed.
 *                   Otherwise, it is the importance of the message (if supplied). Higher numbers mean displayed sooner.
 * @param ... The args for the text.
 */
void GUI_DisplayText(const char *str, int importance, ...)
{
	char buffer[80];

	buffer[0] = '\0';
	if (str != NULL) {
		va_list ap;

		va_start(ap, importance);
		vsnprintf(buffer, sizeof(buffer), str, ap);
		va_end(ap);
	}
	GUI_DisplayTextBuffer(buffer, importance, false);
}

/* Submit preformatted status text; keep an unchanged, unqueued message alive. */
void GUI_DisplayTextLiteral(const char *str, int importance)
{
	char buffer[80];

	if (str == NULL) {
		GUI_DisplayTextBuffer("", importance, false);
		return;
	}
	strncpy(buffer, str, sizeof(buffer) - 1);
	buffer[sizeof(buffer) - 1] = '\0';
	GUI_DisplayTextBuffer(buffer, importance, true);
}

/* Draws one glyph cell into screen at index x; rows are fc->width + remainingWidth apart. */
#ifdef TOS
/* Merges one line of text at (x, y) into s_planarTarget. */
static uint16 GUI_PlanarTarget_Text(const char *text, uint16 x, uint16 y)
{
	const uint16 available = s_planarTargetStride >> 2, firstGroup = x >> 4;
	uint16 groups;

	if (firstGroup >= available || y >= s_planarTargetRows) return 0;
	groups = GUI_Glyph_Line(g_fontCurrent, g_colours, text, x & 15, min(available - firstGroup, (uint16)GLYPH_MAX_GROUPS),
	                        s_planarTargetRows - y, s_planarTarget + Video_Atari_PlanarOffset(s_planarTargetStride, firstGroup * 16, y),
	                        s_planarTargetStride, NULL, 0);
	if (groups == 0 || groups == GLYPH_LINE_UNSUPPORTED) return groups;
	if (s_planarTouch != NULL) {
		PlanarBox box = { firstGroup * 16, y, (firstGroup + groups) * 16, min(y + g_fontCurrent->height, s_planarTargetRows) };

		PlanarBox_Union(s_planarTouch, &box);
	}
	return groups;
}

#ifndef ATARI_ST_ONLY
static void GUI_RenderGlyph(const FontChar *fc, uint8 *screen, uint16 x, uint16 remainingWidth);

/* Individual-glyph fallback through the same native preparation boundary. */
static void GUI_PlanarTarget_Chunky(const FontChar *fc, uint16 x, uint16 y)
{
	uint8 chunky[32 * 32];
	uint16 width, height;

	if (fc->width > 32 || g_fontCurrent->height > 32 || (x >> 4) * 4 + 4 > s_planarTargetStride) return;
	if (y >= s_planarTargetRows || fc->width == 0 || g_fontCurrent->height == 0) return;
	width = min(fc->width, s_planarTargetStride * 4 - x);
	height = min(g_fontCurrent->height, s_planarTargetRows - y);
	memset(chunky, 0, (size_t)fc->width * g_fontCurrent->height);
	GUI_RenderGlyph(fc, chunky, 0, 0);
	Video_Atari_BlitChunkyTransparent(s_planarTarget + y * s_planarTargetStride,
	    s_planarTargetStride, s_planarTargetStride / 4, chunky, fc->width, width, height, x);
	if (s_planarTouch != NULL) {
		PlanarBox box = { x & ~15, y, (x + fc->width + 15) & ~15, min(y + g_fontCurrent->height, s_planarTargetRows) };

		PlanarBox_Union(s_planarTouch, &box);
	}
}
#endif

/* Draws a whole single-line string into s_planarTarget; false if it must go through GUI_DrawChar(). */
static bool GUI_PlanarTarget_Line(const char *string, uint16 left, uint16 top)
{
	const char *s;
	uint16 x = left;

	if (!GUI_Glyph_Usable(g_fontCurrent) || top + g_fontCurrent->height > SCREEN_HEIGHT) return false;
	for (s = string; *s != '\0'; s++) {
		if (*s == '\n' || *s == '\r') return false;
		x += Font_GetCharWidth((unsigned char)*s);
		if (x > SCREEN_WIDTH) return false;
	}
	s_planarGroups = GUI_PlanarTarget_Text(string, left, top);
	if (s_planarGroups == GLYPH_LINE_UNSUPPORTED) return false;
	s_planarLineDone = true;
	return true;
}
#endif

#ifndef ATARI_ST_ONLY
static void GUI_RenderGlyph(const FontChar *fc, uint8 *screen, uint16 x, uint16 remainingWidth)
{
	uint8 i, j;
	const uint8 *fontData;

	if (g_colours[0] != 0) {
		/* fill unused lines with g_colours[0] */
		for (j = 0; j < fc->unusedLines; j++) {
			for (i = 0; i < fc->width; i++) screen[x++] = g_colours[0];
			x += remainingWidth;
		}
	} else {
		/* unused lines are left untouched (transparent). Row stride is
		 * fc->width + remainingWidth either way (SCREEN_WIDTH normally,
		 * or the tightly packed glyphBuf width when writing to planar). */
		x += fc->unusedLines * (uint16)(fc->width + remainingWidth);
	}

	if (fc->usedLines == 0) return;

	fontData = fc->data;
	for (j = 0; j < fc->usedLines; j++) {
		for (i = 0; i < fc->width; i++) {
			uint8 c = g_colours[*fontData++ & 0xF];
			if (c != 0) screen[x] = c;
			x++;
		}
		x += remainingWidth;
	}

	if (g_colours[0] == 0) return;

	/* fill unused lines with g_colours[0] */
	for (j = fc->unusedLines + fc->usedLines; j < g_fontCurrent->height; j++) {
		for (i = 0; i < fc->width; i++) screen[x++] = g_colours[0];
		x += remainingWidth;
	}
}

#ifdef TOS
/* Use persistent scratch because the display list can retain the glyph. */
static void GUI_TextPlanar_PresentGlyph(const uint8 *src, uint16 width, uint16 height,
                                       uint16 x, uint16 y)
{
	static union { uint32 aligned; uint8 bytes[48 * 32]; } chunky;
	static uint16 pixels[3 * 32 * 4], masks[3 * 32];
	uint16 phase = x & 15, alignedWidth = (phase + width + 15) & ~15;
	uint16 groups = alignedWidth >> 4, row, col;

	assert(width <= 32 && height <= 32);
	if (width == 0 || height == 0) return;
	Video_Atari_DisplayListFlush();
	memset(chunky.bytes, 0, (size_t)alignedWidth * height);
	memset(masks, 0, (size_t)groups * height * sizeof(*masks));
	for (row = 0; row < height; row++) {
		memcpy(chunky.bytes + row * alignedWidth + phase, src + row * width, width);
		for (col = 0; col < width; col++) {
			uint16 bit = phase + col;
			if (src[row * width + col] != 0)
				masks[row * groups + (bit >> 4)] |= 0x8000u >> (bit & 15);
		}
	}
	{
		const AtariDitherSource source = {chunky.bytes, alignedWidth, height, alignedWidth,
			-(int16)phase, 0, 1, 1};
		Video_Atari_PreparePlanar(&source, NULL, pixels);
	}
	Video_Atari_PresentPlanarText(pixels, masks, alignedWidth, height, x & ~15, y);
}
#endif

/**
 * Draw a char on the screen.
 *
 * @param c The char to draw.
 * @param x The most left position where to draw the string.
 * @param y The most top position where to draw the string.
 */
static void GUI_DrawChar(unsigned char c, uint16 x, uint16 y, bool viewportMessage)
{
	uint8 *screen;

	FontChar *fc;

	uint16 remainingWidth;
	uint16 startX = x;
	uint16 startY = y;
#if !defined(TOS) || defined(ATARI_ST_ONLY)
	VARIABLE_NOT_USED(viewportMessage);
#endif
#ifdef TOS
	/* EXPERIMENT: sized generously above any font this codebase actually
	 * loads (6p/8p UI fonts, the larger intro font); guarded by the size
	 * check below regardless, so an unexpectedly large glyph just falls
	 * back to the old direct-SCREEN_0 path instead of overflowing this. */
	uint8 glyphBuf[32 * 32];
	bool toPlanar;
#endif

	if (g_fontCurrent == NULL) return;

	fc = &g_fontCurrent->chars[c];
	if (fc->data == NULL) return;

	if (x >= SCREEN_WIDTH || (x + fc->width) > SCREEN_WIDTH) return;
	if (y >= SCREEN_HEIGHT || (y + g_fontCurrent->height) > SCREEN_HEIGHT) return;

#ifdef TOS
	if (GUI_Sidebar_Active()) {
		GUI_Sidebar_Char(c, x, y, g_colours);
		return;
	}
	if (s_planarTarget != NULL) {
		const char text[2] = { (char)c, '\0' };

		if (GUI_PlanarTarget_Text(text, x, y) == GLYPH_LINE_UNSUPPORTED) GUI_PlanarTarget_Chunky(fc, x, y);
		return;
	}
	toPlanar = GFX_Screen_IsActive(SCREEN_0) && Video_Atari_CursorDirect() &&
	           fc->width <= 32 && g_fontCurrent->height <= 32;

	if (toPlanar) {
		/* Zero marks untouched pixels in the glyph's opacity mask. */
		memset(glyphBuf, 0, (size_t)fc->width * g_fontCurrent->height);
		screen = glyphBuf;
		x = 0;
		remainingWidth = 0;
	} else {
		screen = GFX_Screen_GetActive();
		GFX_Screen_SetDirtySource(DIRTY_SRC_TEXT);
		GFX_Screen_SetDirty(SCREEN_ACTIVE, x, y, x + fc->width, y + g_fontCurrent->height);
		x += y * (uint16)SCREEN_WIDTH;
		remainingWidth = SCREEN_WIDTH - fc->width;
	}
#else
	screen = GFX_Screen_GetActive();
	GFX_Screen_SetDirtySource(DIRTY_SRC_TEXT);
	GFX_Screen_SetDirty(SCREEN_ACTIVE, x, y, x + fc->width, y + g_fontCurrent->height);
	x += y * (uint16)SCREEN_WIDTH;
	remainingWidth = SCREEN_WIDTH - fc->width;
#endif

	GUI_RenderGlyph(fc, screen, x, remainingWidth);

#ifdef TOS
	if (toPlanar) {
#ifdef ATARI_ST_ONLY
		GUI_TextPlanar_PresentGlyph(glyphBuf, fc->width, g_fontCurrent->height, startX, startY);
#else
		if (viewportMessage && g_videoDisplayListActive) {
			GUI_TextPlanar_PresentGlyph(glyphBuf, fc->width, g_fontCurrent->height, startX, startY);
		} else {
			Video_Atari_PresentChunkyTransparent(glyphBuf, fc->width,
			                                     startX, startY, fc->width, g_fontCurrent->height);
		}
#endif
	}
#endif
	return;
}
#else
static void GUI_DrawChar(unsigned char c, uint16 x, uint16 y, bool viewportMessage)
{
	const Font *font = g_fontCurrent;
	VARIABLE_NOT_USED(viewportMessage);
	if (c >= font->count) return;
	const FontChar *fc = &font->chars[c];
	uint16 width = fc->width, height = font->height, phase = x & 15;
	if (!FONT_CHAR_PRESENT(fc) || width == 0 || x + width > SCREEN_WIDTH || y + height > SCREEN_HEIGHT)
		return;
	if (GUI_Sidebar_Active()) {
		GUI_Sidebar_Char(c, x, y, g_colours);
	} else if (s_planarTarget != NULL) {
		uint16 right = s_planarTargetStride * 4;
		if (x + width > right || y >= s_planarTargetRows) return;
		height = min(height, s_planarTargetRows - y);
		GUI_Glyph_DrawOne(font, g_colours, c, phase, height,
		    s_planarTarget + Video_Atari_PlanarOffset(s_planarTargetStride, x & ~15, y),
		    s_planarTargetStride, NULL, 0);
		if (s_planarTouch != NULL) {
			PlanarBox box = {x & ~15, y, (x + width + 15) & ~15, y + height};
			PlanarBox_Union(s_planarTouch, &box);
		}
	} else if (GFX_Screen_IsActive(SCREEN_0) && Video_Atari_CursorDirect()) {
		uint16 groups = (phase + width + 15) >> 4;
		uint16 pixels[groups * height * 4], masks[groups * height];
		memset(pixels, 0, sizeof(pixels));
		memset(masks, 0, sizeof(masks));
		GUI_Glyph_DrawOne(font, g_colours, c, phase, height, pixels, groups * 4, masks, groups);
		Video_Atari_DisplayListFlush();
		Video_Atari_PresentPlanarText(pixels, masks, groups * 16, height, x & ~15, y);
		Video_Atari_DisplayListFlush();
	} else {
		static bool warned;
		if (!warned) {
			warned = true;
			Warning("ST/STE text was requested without a native target\n");
		}
	}
}
#endif

#ifdef TOS
static bool GUI_TextPlanar_Usable(void)
{
	return GFX_Screen_IsActive(SCREEN_0) && Video_Atari_CursorDirect() && !GUI_Sidebar_Active() && s_planarTarget == NULL;
}

static bool GUI_DrawTextPlanarLive(const char *string, uint16 left, uint16 top)
{
#ifndef ATARI_ST_ONLY
	uint16 pixels[GLYPH_MAX_GROUPS * 16 * 4], masks[GLYPH_MAX_GROUPS * 16];
#endif
	const Font *font = g_fontCurrent;
	uint16 height = font->height, first = left & ~15;
	uint16 x = left, right = left, count = 0, groups, drawn;
	const char *s;

	if (g_videoDisplayListActive || !GUI_TextPlanar_Usable() ||
	    !GUI_Glyph_Usable(font) || g_colours[0] != 0 ||
	    height == 0 ||
#ifndef ATARI_ST_ONLY
	    height > 16 ||
#endif
	    top + height > SCREEN_HEIGHT) return false;

	for (s = string; *s != '\0'; s++) {
#ifdef ATARI_ST_ONLY
		if (*s == '\n' || *s == '\r') return false;
		if ((unsigned char)*s >= font->count) continue;
#endif
		const FontChar *fc = &font->chars[(unsigned char)*s];
		int advance = (int)fc->width + g_fontCharOffset;

#ifdef ATARI_ST_ONLY
		if (advance < 0 && !FONT_CHAR_PRESENT(fc)) continue;
#endif
		if (*s == '\n' || *s == '\r' || advance < 0 ||
		    x + advance > SCREEN_WIDTH) return false;
		if (FONT_CHAR_PRESENT(fc) && x + fc->width <= SCREEN_WIDTH) {
			if (++count > GLYPH_MAX_CHARS) return false;
			if (x + fc->width > right) right = x + fc->width;
		}
		x += advance;
	}
	if (right == left) return true;

	groups = (right - first + 15) >> 4;
#ifdef ATARI_ST_ONLY
	uint16 pixels[groups * height * 4], masks[groups * height];
#endif
	memset(pixels, 0, (size_t)groups * height * 4 * sizeof(*pixels));
	memset(masks, 0, (size_t)groups * height * sizeof(*masks));
	drawn = GUI_Glyph_Line(font, g_colours, string, left - first, groups, height,
	                      pixels, groups * 4, masks, groups);
	if (drawn == GLYPH_LINE_UNSUPPORTED) return false;
	/* The display-list guard above guarantees immediate consumption of this scratch. */
	if (drawn != 0) Video_Atari_PresentPlanarText(pixels, masks, groups * 16, height, first, top);
	return true;
}

#endif

/**
 * Draw a string to the screen.
 *
 * @param string The string to draw.
 * @param left The most left position where to draw the string.
 * @param top The most top position where to draw the string.
 * @param fgColour The foreground colour of the text.
 * @param bgColour The background colour of the text.
 */
static void GUI_DrawTextInternal(const char *string, int16 left, int16 top, uint8 fgColour, uint8 bgColour,
                                 const char *viewportKey)
{
	uint8 colours[2];
	uint16 x;
	uint16 y;
	const char *s;

	if (g_fontCurrent == NULL) return;

	if (left < 0) left = 0;
	if (top  < 0) top  = 0;
	if (left > SCREEN_WIDTH) return;
	if (top  > SCREEN_HEIGHT) return;

	colours[0] = bgColour;
	colours[1] = fgColour;

	GUI_InitColors(colours, 0, 1);
	if (*string == '\0') {
#ifdef TOS
		if (s_planarTarget != NULL) {
			s_planarGroups = 0;
			s_planarLineDone = true;
		}
#endif
		return;
	}

#ifdef TOS
	if (GUI_Sidebar_Active()) {
		if (GUI_Sidebar_Text(string, left, top, g_colours)) return;
	} else if (viewportKey != NULL && GUI_TextPlanar_Usable() &&
	           GUI_Glyph_CacheViewportMessage(viewportKey, g_fontCurrent, g_colours, string, left, top)) return;
	if (s_planarTarget != NULL && GUI_PlanarTarget_Line(string, left, top)) return;
	if (GUI_DrawTextPlanarLive(string, left, top)) return;
#endif
	s = string;
	x = left;
	y = top;
	while (*s != '\0') {
		uint16 width;

		if (*s == '\n' || *s == '\r') {
			x = left;
			y += g_fontCurrent->height;

			while (*s == '\n' || *s == '\r') s++;
			if (*s == '\0') break;
		}

		width = Font_GetCharWidth(*s);

		if (x + width > SCREEN_WIDTH) {
			x = left;
			y += g_fontCurrent->height;
		}
		if (y > SCREEN_HEIGHT) break;

#ifdef TOS
		if (bgColour == 0) {
			/* A wrapped line still uses native glyphs when the whole run did not fit. */
			const char glyph[2] = { *s, '\0' };
			if (!GUI_DrawTextPlanarLive(glyph, x, y)) GUI_DrawChar(*s, x, y, viewportKey != NULL);
		} else
#endif
			GUI_DrawChar(*s, x, y, viewportKey != NULL);

		x += width;
		s++;
	}
}

void GUI_DrawText(const char *string, int16 left, int16 top, uint8 fgColour, uint8 bgColour)
{
	GUI_DrawTextInternal(string, left, top, fgColour, bgColour, NULL);
}

/**
 * Draw a string to the screen, and so some magic.
 *
 * @param string The string to draw.
 * @param left The most left position where to draw the string.
 * @param top The most top position where to draw the string.
 * @param fgColour The foreground colour of the text.
 * @param bgColour The background colour of the text.
 * @param flags The flags of the string.
 *
 * flags :
 * 0x0001 : font 6p
 * 0x0002 : font 8p
 * 0x0010 : style ?
 * 0x0020 : style ?
 * 0x0030 : style ?
 * 0x0040 : style ?
 * 0x0100 : align center
 * 0x0200 : align right
 */
static void GUI_DrawTextWrapped(const char *string, int16 left, int16 top, uint8 fgColour, uint8 bgColour,
                                int flags, va_list *args, const char *viewportKey)
{
	char textBuffer[240];
	const char *text = textBuffer;
	uint8 arg12low = flags & 0x0F;	/* font : 1 => 6p, 2 => 8p */
	uint8 arg2mid  = flags & 0xF0;	/* style */

	if ((arg12low != s_textFontFlags && arg12low != 0) || string == NULL) {
		switch (arg12low) {
			case 1:  Font_Select(g_fontNew6p); break;
			case 2:  Font_Select(g_fontNew8p); break;
			default: Font_Select(g_fontNew8p); break;
		}

		s_textFontFlags = arg12low;
	}

	if ((arg2mid != s_textStyleFlags && arg2mid != 0) || string == NULL) {
		uint8 colours[16];
		memset(colours, 0, sizeof(colours));

		switch (arg2mid) {
			case 0x0010:
				colours[2] = 0;
				colours[3] = 0;
				g_fontCharOffset = -2;
				break;

			case 0x0020:
				colours[2] = 12;
				colours[3] = 0;
				g_fontCharOffset = -1;
				break;

			case 0x0030:
				colours[2] = 12;
				colours[3] = 12;
				g_fontCharOffset = -1;
				break;

			case 0x0040:
				colours[2] = 232;
				colours[3] = 0;
				g_fontCharOffset = -1;
				break;
		}

		colours[0] = bgColour;
		colours[1] = fgColour;
		colours[4] = 6;

		GUI_InitColors(colours, 0, lengthof(colours) - 1);

		s_textStyleFlags = arg2mid;
	}

	if (string == NULL) return;

	if (args != NULL && (strchr(string, '%') != NULL || strlen(string) >= sizeof(textBuffer)))
		vsnprintf(textBuffer, sizeof(textBuffer), string, *args);
	else text = string;

	switch (flags & 0x0F00) {
		case 0x100:
			left -= Font_GetStringWidth(text) / 2;
			break;

		case 0x200:
			left -= Font_GetStringWidth(text);
			break;
	}

	GUI_DrawTextInternal(text, left, top, fgColour, bgColour, viewportKey);
}

void GUI_DrawText_Wrapper(const char *string, int16 left, int16 top, uint8 fgColour, uint8 bgColour, int flags, ...)
{
	va_list args;

	va_start(args, flags);
	GUI_DrawTextWrapped(string, left, top, fgColour, bgColour, flags, &args, NULL);
	va_end(args);
}

#ifdef TOS
/* GUI_DrawText_Wrapper() for the viewport message. A cache hit skips the wrapper entirely, which
 * is safe because the caller always passes the same position, flags and colours for a given string. */
void GUI_DrawText_Planar(const char *string, int16 left, int16 top, uint8 fgColour, uint8 bgColour, int flags)
{
	if (string != NULL && GUI_TextPlanar_Usable() && GUI_Glyph_PresentViewportMessage(string)) return;

	GUI_DrawTextWrapped(string, left, top, fgColour, bgColour, flags, NULL, string);
}
#endif


/**
 * Shift the given colour toward the reference color.
 * Increment(or decrement) each component (R, G, B) until
 * they equal thoses of the reference color.
 *
 * @param palette The palette to work on.
 * @param colour The colour to modify.
 * @param reference The colour to use as reference.
 * @return true if the colour now equals the reference.
 */
#ifndef TOS
static bool GUI_Palette_ShiftColour(uint8 *palette, uint16 colour, uint16 reference)
{
	bool ret = false;
	uint16 i;

	colour *= 3;
	reference *= 3;

	for (i = 0; i < 3; i++) {
		if (palette[reference] != palette[colour]) {
			ret = true;
			palette[colour] += (palette[colour] > palette[reference]) ? -1 : 1;
		}
		colour++;
		reference++;
	}

	return ret;
}
#endif /* !TOS */

/**
 * Animate the palette. Only works for some colours or something
 */
void GUI_PaletteAnimate(void)
{
#ifndef TOS
	/* On Atari ST/STE, these small per-tick palette-index color-cycle
	 * animations (repair-button flash, selection-rectangle pulse, windtrap
	 * glow) are disabled entirely: the Amiga port of this game does not
	 * animate these UI colors either. Remapping a logical index would
	 * not recolour existing planar pixels or pre-encoded artwork. */
	static uint32 timerAnimation = 0;
	static uint32 timerSelection = 0;
	static uint32 timerToggle = 0;
	bool shouldSetPalette = false;

	if (timerAnimation < g_timerGUI) {
		/* make the repair button flash */
		static bool animationToggle = false;

		uint16 colour;

		colour = (!g_structureHighHealth && animationToggle) ? 6 : 15;
		if (memcmp(g_palette1 + 3 * 239, g_palette1 + 3 * colour, 3) != 0) {
			memcpy(g_palette1 + 3 * 239, g_palette1 + 3 * colour, 3);
			shouldSetPalette = true;
		}

		animationToggle = !animationToggle;
		timerAnimation = g_timerGUI + 60;
	}

	if (timerSelection < g_timerGUI && g_selectionType != SELECTIONTYPE_MENTAT) {
		/* selection color */
		static uint16 selectionStateColour = 15;

		GUI_Palette_ShiftColour(g_palette1, 255, selectionStateColour);
		GUI_Palette_ShiftColour(g_palette1, 255, selectionStateColour);
		GUI_Palette_ShiftColour(g_palette1, 255, selectionStateColour);

		if (!GUI_Palette_ShiftColour(g_palette1, 255, selectionStateColour)) {
			if (selectionStateColour == 13) {
				selectionStateColour = 15;

				if (g_selectionType == SELECTIONTYPE_PLACE) {
					if (g_selectionState != 0) {
						selectionStateColour = (g_selectionState < 0) ? 5 : 15;
					} else {
						selectionStateColour = 6;
					}
				}
			} else {
				selectionStateColour = 13;
			}
		}

		shouldSetPalette = true;

		timerSelection = g_timerGUI + 3;
	}

	if (timerToggle < g_timerGUI) {
		/* windtrap color */
		static uint16 toggleColour = 12;

		GUI_Palette_ShiftColour(g_palette1, 223, toggleColour);

		if (!GUI_Palette_ShiftColour(g_palette1, 223, toggleColour)) {
			toggleColour = (toggleColour == 12) ? 10 : 12;
		}

		shouldSetPalette = true;

		timerToggle = g_timerGUI + 5;
	}

	if (shouldSetPalette) GFX_SetPalette(g_palette1);
#endif /* !TOS */

	Sound_StartSpeech();
}


/**
 * Sets the activity description to the correct string for the active structure.
 * @see g_productionStringID
 */
void GUI_UpdateProductionStringID(void)
{
	Structure *s = NULL;

	s = Structure_Get_ByPackedTile(g_selectionPosition);

	g_productionStringID = STR_NULL;

	if (s == NULL) return;

	if (!g_table_structureInfo[s->o.type].o.flags.factory) {
		if (s->o.type == STRUCTURE_PALACE) g_productionStringID = STR_LAUNCH + g_table_houseInfo[s->o.houseID].specialWeapon - 1;
		return;
	}

	if (s->o.flags.s.upgrading) {
		g_productionStringID = STR_UPGRADINGD_DONE;
		return;
	}

	if (s->o.linkedID == 0xFF) {
		g_productionStringID = STR_BUILD_IT;
		return;
	}

	if (s->o.flags.s.onHold) {
		g_productionStringID = STR_ON_HOLD;
		return;
	}

	if (s->countDown != 0) {
		g_productionStringID = STR_D_DONE;
		return;
	}

	if (s->o.type == STRUCTURE_CONSTRUCTION_YARD) {
		g_productionStringID = STR_PLACE_IT;
		return;
	}

	g_productionStringID = STR_COMPLETED;
}

static void GUI_Widget_SetProperties(uint16 index, uint16 xpos, uint16 ypos, uint16 width, uint16 height)
{
#ifdef TOS
	if (index == 0) GUI_Widget_InvalidateIdleBattle();
#endif
	g_widgetProperties[index].xBase  = xpos;
	g_widgetProperties[index].yBase  = ypos;
	g_widgetProperties[index].width  = width;
	g_widgetProperties[index].height = height;

	if (g_curWidgetIndex == index) Widget_SetCurrentWidget(index);
}

#ifdef TOS
static void GUI_DrawModalTextLines(char *text, int16 left, int16 top, uint8 colour)
{
	do {
		char *end = strpbrk(text, "\r\n");
		char separator = end != NULL ? *end : '\0';

		if (end != NULL) *end = '\0';
		GUI_DrawText(text, left, top, colour, 0);
		if (end == NULL) break;
		*end = separator;
		/* Match GUI_DrawText's treatment of a run of CR/LF as one break. */
		text = end + strspn(end, "\r\n");
		top += g_fontCurrent->height;
	} while (*text != '\0');
}
#endif

/**
 * Displays a message and waits for a user action.
 * @param str The text to display.
 * @param spriteID The sprite to draw (0xFFFF for none).
 * @param ... The args for the text.
 * @return ??
 */
uint16 GUI_DisplayModalMessage(const char *str, unsigned int spriteID, ...)
{
	static char textBuffer[768];

	va_list ap;
	uint16 oldWidgetId;
	uint16 ret;
	Screen oldScreenID;
	uint8 *screenBackup = NULL;

#ifdef TOS
	Video_Atari_PlacementHide();
	/* Hiding the tile overlay must not re-enable the pointer over the hint. */
	if (GUI_Widget_Viewport_TileCursorActive()) Video_Atari_PlacementCursor(true);
#endif
	va_start(ap, spriteID);
	vsnprintf(textBuffer, sizeof(textBuffer), str, ap);
	va_end(ap);

	GUI_Mouse_Hide_Safe();

	oldScreenID = GFX_Screen_SetActive(SCREEN_0);

	GUI_DrawText_Wrapper(NULL, 0, 0, 0, 0, 0x22);

	oldWidgetId = Widget_SetCurrentWidget(1);

	g_widgetProperties[1].height = g_fontCurrent->height * max(GUI_SplitText(textBuffer, ((g_curWidgetWidth - ((spriteID == 0xFFFF) ? 2 : 7)) << 3) - 6, '\r'), 3) + 18;

	Widget_SetCurrentWidget(1);

	screenBackup = malloc(GFX_GetSize(g_curWidgetWidth * 8, g_curWidgetHeight));

	if (screenBackup != NULL) {
		GFX_CopyToBuffer(g_curWidgetXBase * 8, g_curWidgetYBase, g_curWidgetWidth * 8, g_curWidgetHeight, screenBackup);
	}

	GUI_Widget_DrawBorder(1, 1, 1);

	if (spriteID != 0xFFFF) {
#ifdef ATARI_ST_ONLY
		GUI_DrawClippedPlanarSprite(g_sprites[spriteID], 7, 8, 1, NULL);
#else
		GUI_DrawSprite(SCREEN_ACTIVE, g_sprites[spriteID], spriteID, GUI_SPRITE_COLOUR_EMBEDDED, 7, 8, 1, DRAWSPRITE_FLAG_WIDGETPOS);
#endif
		GUI_Widget_SetProperties(1, g_curWidgetXBase + 5, g_curWidgetYBase + 8, g_curWidgetWidth - 7, g_curWidgetHeight - 16);
	} else {
		GUI_Widget_SetProperties(1, g_curWidgetXBase + 1, g_curWidgetYBase + 8, g_curWidgetWidth - 2, g_curWidgetHeight - 16);
	}

	g_curWidgetFGColourNormal = 0;

#ifdef TOS
	if (Video_Atari_CursorDirect())
		GUI_DrawModalTextLines(textBuffer, g_curWidgetXBase << 3, g_curWidgetYBase, g_curWidgetFGColourBlink);
	else
#endif
		GUI_DrawText(textBuffer, g_curWidgetXBase << 3, g_curWidgetYBase, g_curWidgetFGColourBlink, g_curWidgetFGColourNormal);

	GFX_SetPalette(g_palette1);

	GUI_Mouse_Show_Safe();

	for (g_timerTimeout = 30; g_timerTimeout != 0; sleepIdle()) {
		GUI_PaletteAnimate();
	}

	Input_History_Clear();

	do {
		GUI_PaletteAnimate();

		ret = Input_WaitForValidInput();
		sleepIdle();
	} while (ret == 0 || (ret & 0x800) != 0);

	Input_HandleInput(0x841);

	GUI_Mouse_Hide_Safe();

	if (spriteID != 0xFFFF) {
		GUI_Widget_SetProperties(1, g_curWidgetXBase - 5, g_curWidgetYBase - 8, g_curWidgetWidth + 7, g_curWidgetHeight + 16);
	} else {
		GUI_Widget_SetProperties(1, g_curWidgetXBase - 1, g_curWidgetYBase - 8, g_curWidgetWidth + 2, g_curWidgetHeight + 16);
	}

	if (screenBackup != NULL) {
		GFX_CopyFromBuffer(g_curWidgetXBase * 8, g_curWidgetYBase, g_curWidgetWidth * 8, g_curWidgetHeight, screenBackup);
	}

	Widget_SetCurrentWidget(oldWidgetId);

	if (screenBackup != NULL) {
		free(screenBackup);
	} else {
		g_viewport_forceRedraw = true;
	}

	GFX_Screen_SetActive(oldScreenID);

	GUI_Mouse_Show_Safe();

	return ret;
}

/**
 * Splits the given text in lines of maxwidth width using the given delimiter.
 * @param str The text to split.
 * @param maxwidth The maximum width the text will have.
 * @param delimiter The char used as delimiter.
 * @return The number of lines.
 */
uint16 GUI_SplitText(char *str, uint16 maxwidth, char delimiter)
{
	uint16 lines = 0;

	if (str == NULL) return 0;

	while (*str != '\0') {
		uint16 width = 0;

		lines++;

		while (width < maxwidth && *str != delimiter && *str != '\r' && *str != '\0') width += Font_GetCharWidth(*str++);

		if (width >= maxwidth) {
			while (*str != 0x20 && *str != delimiter && *str != '\r' && *str != '\0') width -= Font_GetCharWidth(*str--);
		}

		if (*str != '\0') *str++ = delimiter;
	}

	return lines;
}

/**
 * Draws a sprite.
 * @param screenID On which screen to draw the sprite.
 * @param sprite The sprite to draw.
 * @param posX position where to draw sprite.
 * @param posY position where to draw sprite.
 * @param windowID The ID of the window where the drawing is done.
 * @param flags The flags.
 * @param ... The extra args, flags dependant.
 *
 * flags :
 * 0x0001 reverse X (void)
 * 0x0002 reverse Y (void)
 * 0x0004 zoom (int zoom_factor_x, int zoomRatioY) UNUSED ?
 * 0x0100 Remap (uint8* remap, int remapCount)
 * 0x0200 blur - SandWorm effect (void)
 * 0x0400 sprite has house colors (set internally, no need to be set by caller)
 * 0x1000 set blur increment value (int) UNUSED ?
 * 0x2000 house colors argument (uint8 houseColors[16])
 * 0x4000 position relative to widget (void)
 * 0x8000 position posX,posY is relative to center of sprite
 *
 * sprite data format :
 * 00: 2 bytes = flags 0x01 = has House colors, 0x02 = NOT Format80 encoded
 * 02: 1 byte  = height
 * 03: 2 bytes = width
 * 05: 1 byte  = height - duplicated (ignored)
 * 06: 2 bytes = sprite data length, including header (ignored)
 * 08: 2 bytes = decoded data length
 * 0A: [16 bytes] = house colors (if flags & 0x01)
 * [1]A: xx bytes = data (depending on flags & 0x02 : 1 = raw, 0 = Format80 encoded)
 */
#ifdef GUI_SPRITE_PREDECODE_STATS
/* One-shot survey for the sprite pre-decode idea: how many distinct
 * sprite x remap-table pairs a real playthrough actually draws, and what
 * decoding them to byte-per-pixel would cost in RAM. Results go to
 * error.log. Build with -DGUI_SPRITE_PREDECODE_STATS_ENABLE. */
#define SPRSTAT_MAX 2048
static struct {
	const uint8 *sprite;
	const uint8 *remap;
	uint32 calls;
	uint32 pixels;
	uint16 decodedLength;
	uint16 spritePal;
} s_sprStat[SPRSTAT_MAX];
static uint16 s_sprStatCount = 0;
static uint32 s_sprStatCalls = 0;
static uint32 s_sprStatOverflow = 0;

static void GUI_Sprite_Stats_Record(const uint8 *sprite, int flags,
                                    const uint8 *remap, int16 w, int16 h,
                                    uint16 decodedLength)
{
	uint16 i;

	/* Only the remap table distinguishes one house from another; the flag
	 * itself is constant across them. */
	if ((flags & DRAWSPRITE_FLAG_REMAP) == 0) remap = NULL;

	s_sprStatCalls++;

	for (i = 0; i < s_sprStatCount; i++) {
		if (s_sprStat[i].sprite == sprite && s_sprStat[i].remap == remap) {
			s_sprStat[i].calls++;
			s_sprStat[i].pixels += (uint32)w * h;
			return;
		}
	}

	if (s_sprStatCount >= SPRSTAT_MAX) { s_sprStatOverflow++; return; }

	s_sprStat[s_sprStatCount].sprite = sprite;
	s_sprStat[s_sprStatCount].remap = remap;
	s_sprStat[s_sprStatCount].calls = 1;
	s_sprStat[s_sprStatCount].pixels = (uint32)w * h;
	s_sprStat[s_sprStatCount].decodedLength = decodedLength;
	s_sprStat[s_sprStatCount].spritePal =
		((flags & DRAWSPRITE_FLAG_SPRITEPAL) != 0) ? 1 : 0;
	s_sprStatCount++;
}

void GUI_Sprite_Stats_Report(void)
{
	uint16 i;
	uint16 distinctSprites = 0;
	uint32 bytesAll = 0, bytesPal = 0;
	uint32 callsPal = 0;
	uint16 pairsPal = 0;

	/* distinct sprite pointers, ignoring the remap dimension */
	for (i = 0; i < s_sprStatCount; i++) {
		uint16 j;
		bool seen = false;

		for (j = 0; j < i; j++) {
			if (s_sprStat[j].sprite == s_sprStat[i].sprite) { seen = true; break; }
		}
		if (!seen) {
			distinctSprites++;
			bytesAll += s_sprStat[i].decodedLength;
		}
		bytesPal += s_sprStat[i].decodedLength;	/* per pair: the pre-decode cost */
		if (s_sprStat[i].spritePal) {
			pairsPal++;
			callsPal += s_sprStat[i].calls;
		}
	}

	Error("SPRSTAT: calls=%lu pairs=%u distinct_sprites=%u overflow=%lu\n",
	      (unsigned long)s_sprStatCalls, (unsigned)s_sprStatCount,
	      (unsigned)distinctSprites, (unsigned long)s_sprStatOverflow);
	Error("SPRSTAT: housecol pairs=%u calls=%lu (%lu%% of calls)\n",
	      (unsigned)pairsPal, (unsigned long)callsPal,
	      (unsigned long)(s_sprStatCalls ? callsPal * 100 / s_sprStatCalls : 0));
	Error("SPRSTAT: decode all sprites once = %lu bytes (%lu KB)\n",
	      (unsigned long)bytesAll, (unsigned long)(bytesAll + 1023) / 1024);
	Error("SPRSTAT: decode per sprite x remap pair = %lu bytes (%lu KB)\n",
	      (unsigned long)bytesPal, (unsigned long)(bytesPal + 1023) / 1024);

	/* the pairs that actually carry the per-pixel palette cost */
	for (i = 0; i < s_sprStatCount; i++) {
		if (s_sprStat[i].spritePal && s_sprStat[i].calls > 20) {
			Error("SPRSTAT:  pair sprite=%p remap=%p calls=%lu px=%lu declen=%u\n",
			      (const void *)s_sprStat[i].sprite, (const void *)s_sprStat[i].remap,
			      (unsigned long)s_sprStat[i].calls,
			      (unsigned long)s_sprStat[i].pixels,
			      (unsigned)s_sprStat[i].decodedLength);
		}
	}
}
#endif /* GUI_SPRITE_PREDECODE_STATS */

#if defined(TOS) && !defined(ATARI_ST_ONLY)
/* Broader TOS builds can stage a credits background and its digits together
 * when the native planar compositor cannot draw them. */
static uint8 *s_spriteBatchBuf = NULL;
static uint16 s_spriteBatchStride = 0;
static int16  s_spriteBatchOriginX = 0;
static int16  s_spriteBatchOriginY = 0;
static int16  s_spriteBatchW = 0;
static int16  s_spriteBatchH = 0;

static void GUI_DrawSprite_BeginOpaqueBatch(uint8 *buffer, int16 originX, int16 originY, int16 width, int16 height)
{
	s_spriteBatchBuf = buffer;
	s_spriteBatchStride = (uint16)width;
	s_spriteBatchOriginX = originX;
	s_spriteBatchOriginY = originY;
	s_spriteBatchW = width;
	s_spriteBatchH = height;
	memset(buffer, 0, (size_t)width * height);
}

static void GUI_DrawSprite_EndBatch(void)
{
	if (s_spriteBatchBuf != NULL) {
		bool presented = Video_Atari_PresentChunky(s_spriteBatchBuf, s_spriteBatchStride,
		                                         s_spriteBatchOriginX, s_spriteBatchOriginY,
		                                         s_spriteBatchStride, s_spriteBatchH);
		if (!presented) Warning("GUI_DrawSprite_EndBatch: presentation failed\n");
	}

	s_spriteBatchBuf = NULL;
}
#endif

#ifndef TOS
void GUI_DrawSprite(Screen screenID, const uint8 *sprite, uint16 spriteID, uint8 colourHouse,
                    int16 posX, int16 posY, uint16 windowID, int flags, ...)
{
	va_list ap;

	VARIABLE_NOT_USED(spriteID);
	VARIABLE_NOT_USED(colourHouse);
	va_start(ap, flags);
	GUI_DrawSpriteInternal(screenID, sprite, posX, posY, windowID, flags, &ap, NULL, 0, 0);
	va_end(ap);
}

void GUI_DrawViewportSprite(uint16 spriteID, uint8 colourHouse, int16 x, int16 y,
    int flags, const GUI_SpriteLayers *layers, struct Unit *unit, ...)
{
	va_list ap;

	VARIABLE_NOT_USED(colourHouse);
	va_start(ap, unit);
	GUI_DrawViewportSpriteChunky(spriteID, x, y, flags, layers, &ap);
	va_end(ap);
}
#endif

#ifndef ATARI_ST_ONLY
void GUI_DrawViewportSpriteChunky(uint16 spriteID, int16 x, int16 y,
    int flags, const GUI_SpriteLayers *layers, va_list *ap)
{
	uint16 i;

	GUI_DrawSpriteInternal(SCREEN_ACTIVE, g_sprites[spriteID], x, y, 2, flags, ap, NULL, 0, 0);
	if (layers == NULL) return;
	for (i = 0; i < layers->count; i++) {
		const GUI_SpriteLayer *layer = &layers->layer[i];
		GUI_DrawSprite(SCREEN_ACTIVE, g_sprites[layer->spriteID], layer->spriteID, layer->colourHouse,
		               x + layer->offsetX, y + layer->offsetY, 2,
		               layer->flags | DRAWSPRITE_FLAG_CENTER | (flags & DRAWSPRITE_FLAG_WIDGETPOS),
		               layer->palette);
	}
}
#endif

#ifdef TOS
void GUI_DrawSpriteToBuffer(uint8 *buffer, uint16 width, uint16 height,
                           const uint8 *sprite, int16 x, int16 y)
{
	assert(buffer != NULL && width > 0 && width <= SCREEN_WIDTH && height > 0 && height <= SCREEN_HEIGHT);
	GUI_DrawSpriteInternal(SCREEN_0, sprite, x, y, 0, 0, NULL, buffer, width, height);
}

/* Keep the cold preparation path shared across cache fills and UI misses. */
static bool __attribute__((noinline)) GUI_EncodePlanarSprite(GUI_PlanarSprite *frame, const uint8 *sprite,
    uint16 stride, uint16 height, int16 x, int16 y, uint16 first,
    const uint8 *remap, uint8 colours[32], uint16 decodedWidth)
{
	size_t cells = (size_t)(stride / 16) * height;
	uint8 *chunky, *src;
	uint16 *pixels, *masks;
	size_t i;

	chunky = calloc((size_t)stride, height);
	pixels = calloc(cells * 5, sizeof(*pixels));
	if (chunky == NULL || pixels == NULL) {
		free(chunky);
		free(pixels);
		return false;
	}
#ifdef ATARI_ST_ONLY
	if (decodedWidth != 0) {
		for (uint16 row = 0; row < height; row++)
			memcpy(chunky + (uint32)row * stride + x, sprite + (uint32)row * decodedWidth, decodedWidth);
	} else
#else
	VARIABLE_NOT_USED(decodedWidth);
#endif
		GUI_DrawSpriteToBuffer(chunky, stride, height, sprite, x, y);
	masks = pixels + cells * 4;
	src = chunky;
	for (i = 0; i < cells; i++) {
		uint16 mask = 0, bit;
		for (bit = 0; bit < 16; bit++, src++) {
			if (*src != 0 && remap != NULL) *src = remap[*src];
			mask = (mask << 1) | (*src != 0);
		}
		*masks++ = mask;
	}
	if (colours != NULL) {
		for (i = 0; i < cells * 16; i++)
			colours[chunky[i] >> 3] |= 1u << (chunky[i] & 7);
	}
	{
		const AtariDitherSource source = {chunky, stride, height, stride, -(int16)first, 0, 1, 1};
		Video_Atari_PreparePlanar(&source, NULL, pixels);
	}
	free(chunky);
	*frame = (GUI_PlanarSprite){pixels, stride, height};
	return true;
}

bool GUI_PreparePlanarSpriteWithColours(GUI_PlanarSprite *frame, uint8 *sprite,
                                      uint16 left, uint16 top, const uint8 *remap, uint8 colours[32])
{
	uint16 width = Sprite_GetWidth(sprite), height = Sprite_GetHeight(sprite);
	uint16 phase = left & 15, stride = (phase + width + 15) & ~15;

	if (width == 0 || height == 0 || left >= SCREEN_WIDTH || top >= SCREEN_HEIGHT ||
	    (left & ~15) + stride > SCREEN_WIDTH || top + height > SCREEN_HEIGHT) return true;
	return GUI_EncodePlanarSprite(frame, sprite, stride, height, phase, 0, phase, remap, colours, 0);
}

#ifdef ATARI_ST_ONLY
void GUI_DrawClippedPlanarSprite(uint8 *sprite, int16 x, int16 y, uint16 windowID, const uint8 *remap)
{
	const WidgetProperties *window = &g_widgetProperties[windowID];
	int16 left = window->xBase * 8, top = window->yBase;
	int16 right = left + window->width * 8, bottom = top + window->height;
	GUI_PlanarSprite frame;
	int16 first, end, row, last, base;

	if (sprite == NULL) return;
	x += left;
	y += top;
	first = max(max(0, left), x);
	end = min(min(SCREEN_WIDTH, right), x + Sprite_GetWidth(sprite));
	row = max(max(0, top), y);
	last = min(min(SCREEN_HEIGHT, bottom), y + Sprite_GetHeight(sprite));
	if (first >= end || row >= last) return;

	base = first & ~15;
	if (!GUI_EncodePlanarSprite(&frame, sprite, ((end + 15) & ~15) - base,
	    last - row, x - base, y - row, first - base, remap, NULL, 0)) {
		Warning("Could not allocate a clipped planar UI sprite\n");
		return;
	}
	Video_Atari_PublishNativeRect(frame.pixels, frame.pixels + (size_t)(frame.width / 4) * frame.height,
	    frame.width, first - base, end - first, frame.height, first, row);
	free(frame.pixels);
}
#endif

bool GUI_PreparePlanarSprite(GUI_PlanarSprite *frame, uint8 *sprite,
                             uint16 left, uint16 top, const uint8 *remap)
{
	return GUI_PreparePlanarSpriteWithColours(frame, sprite, left, top, remap, NULL);
}

#define MINIMAP_ICON_FIRST 31
#define MINIMAP_ICON_COUNT 28

#ifndef ATARI_ST_ONLY
typedef struct MinimapIcon {
	uint8 pixels[9];
	uint8 size;
	uint16 mask;
} MinimapIcon;

static MinimapIcon s_minimapIcons[MINIMAP_ICON_COUNT];

void GUI_FreeMinimapIconCache(void)
{
	memset(s_minimapIcons, 0, sizeof(s_minimapIcons));
	GUI_Widget_Viewport_InvalidateMinimap();
}

void GUI_InitMinimapIconCache(void)
{
	uint16 i;

	GUI_FreeMinimapIconCache();
	if (!Video_Atari_CursorDirect()) return;
	for (i = 0; i < MINIMAP_ICON_COUNT; i++) {
		const uint8 *sprite = g_sprites[MINIMAP_ICON_FIRST + i];
		MinimapIcon *icon = &s_minimapIcons[i];
		uint8 alternate[9];
		uint16 pixel, size;

		if (sprite == NULL) {
			Warning("Minimap icon cache: missing sprite %u\n", MINIMAP_ICON_FIRST + i);
			continue;
		}
		size = sprite[2];
		if ((size != 2 && size != 3) || READ_LE_UINT16(sprite + 3) != size) {
			Warning("Minimap icon cache: unsupported sprite %u\n", MINIMAP_ICON_FIRST + i);
			continue;
		}
		memset(alternate, 0xff, sizeof(alternate));
		GUI_DrawSpriteToBuffer(icon->pixels, size, size, sprite, 0, 0);
		GUI_DrawSpriteToBuffer(alternate, size, size, sprite, 0, 0);
		/* Two backgrounds distinguish transparency from opaque colour 0. */
		for (pixel = 0; pixel < size * size; pixel++) {
			if (icon->pixels[pixel] == alternate[pixel]) icon->mask |= 1u << pixel;
		}
		icon->size = size;
	}
}

const uint8 *GUI_GetMinimapIcon(uint16 spriteID, uint16 *size, uint16 *mask)
{
	const MinimapIcon *icon;

	if (spriteID < MINIMAP_ICON_FIRST || spriteID >= MINIMAP_ICON_FIRST + MINIMAP_ICON_COUNT) return NULL;
	icon = &s_minimapIcons[spriteID - MINIMAP_ICON_FIRST];
	if (icon->size == 0) return NULL;
	*size = icon->size;
	*mask = icon->mask;
	return icon->pixels;
}
#endif

typedef struct ViewportSpriteMask {
	const uint8 *sprite;
	uint16 *rows;
	uint16 width, height;
} ViewportSpriteMask;

static ViewportSpriteMask s_viewportSpriteCache[355];
GUI_SpriteBounds g_viewportSpriteBounds[355][4];
static uint16 *s_viewportSpriteMasks;
static bool s_viewportSpriteReady, s_viewportPlanar;

enum { VIEWPORT_PLANAR_SPRITES = 80,
#ifdef ATARI_ST_ONLY
       VIEWPORT_PLANAR_COMPONENTS = 1,
#else
       VIEWPORT_PLANAR_COMPONENTS = 64,
#endif
};
enum { VIEWPORT_PLANAR_WIDTH = 48, VIEWPORT_PLANAR_HEIGHT = 48,
       VIEWPORT_PLANAR_MASK_WORDS = VIEWPORT_PLANAR_WIDTH / 16 * VIEWPORT_PLANAR_HEIGHT };
enum {
	VIEWPORT_RESIDENT_PROJECTILES = 22,
	VIEWPORT_RESIDENT_SPRITES = 29,
	VIEWPORT_RESIDENT_WITH_UNIT_SMOKE = 32,
	VIEWPORT_RESIDENT_BULLETS = 2,
	VIEWPORT_CPU_PROJECTILE_PHASES = 8
};
typedef struct ViewportPlanarImage {
	uint16 width, height;
	GUI_SpriteBounds bounds;
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_SPRITE_COLUMNS)
	uint8 firstColumn, endColumn, strideColumns;
#endif
	const uint16 *pixels, *masks;
	const Video_Atari_SpriteBlitGeometry *blitGeometry;
	union {
		const Video_Atari_SpriteBlitCode *blitCode;
		const uint16 *cpuBulletCode;
	};
	void (*submit)(const struct ViewportPlanarImage *, int16, int16, int16, int16, int16, int16);
} ViewportPlanarImage;

#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_SPRITE_COLUMNS)
static void GUI_ViewportSetImageColumns(ViewportPlanarImage *image)
{
	image->firstColumn = image->bounds.left >> 4;
	image->endColumn = (image->bounds.right + 15) >> 4;
	image->strideColumns = image->width >> 4;
}
#endif

static void GUI_ViewportSubmitBlitterSprite(const ViewportPlanarImage *, int16, int16,
    int16, int16, int16, int16);
static void GUI_ViewportSubmitCpuSprite(const ViewportPlanarImage *, int16, int16,
    int16, int16, int16, int16);
static void GUI_ViewportSubmitCpuBullet(const ViewportPlanarImage *, int16, int16,
    int16, int16, int16, int16);

typedef struct ViewportPlanarComponent {
	uint32 key;
	uint16 used, width, height;
	uint8 blitPasses;
	uint16 pixels[32 * 32 / 4];
	uint16 masks[2 * 32];
} ViewportPlanarComponent;

typedef struct ViewportPlanarIdentity {
	uint32 main, tail[2];
} ViewportPlanarIdentity;

typedef struct ViewportPlanarSprite {
	ViewportPlanarIdentity key;
	uint16 used;
	uint16 width, height;
	int16 offsetX, offsetY;
	uint16 slotHint; /* Physical slot plus one, unchanged on eviction. */
	int16 boundsOffsetX;
	uint16 boundsWidth;
	int16 boundsOffsetY;
	uint16 boundsHeight;
	Video_Atari_SpriteBlitGeometry blitGeometry[16];
	Video_Atari_SpriteBlitCode blitCode;
	uint16 pixels[VIEWPORT_PLANAR_WIDTH * VIEWPORT_PLANAR_HEIGHT / 4];
	uint16 *masks;
	ViewportPlanarImage image;
} ViewportPlanarSprite;

typedef struct ViewportPlanarSpriteKey {
	ViewportPlanarIdentity key;
	ViewportPlanarSprite *sprite;
} ViewportPlanarSpriteKey;

static ViewportPlanarSprite *s_viewportPlanarSprites;
static ViewportPlanarSpriteKey s_viewportPlanarKeys[VIEWPORT_PLANAR_SPRITES];
static uint16 s_viewportPlanarLastHitPosition = VIEWPORT_PLANAR_SPRITES;
static uint16 *s_viewportPlanarMasks;
static ViewportPlanarComponent *s_viewportPlanarComponents;
static uint16 s_viewportPlanarClock, s_viewportComponentClock;
static ViewportPlanarImage *s_viewportResidentSprites[VIEWPORT_RESIDENT_WITH_UNIT_SMOKE][4];
static void *s_viewportResidentStorage;
static void *s_viewportCpuResidentStorage;
static uint16 *s_viewportCpuBulletStorage;
static bool s_viewportResidentsReady;

void GUI_FreeViewportSpriteCache(void)
{
	uint16 i;

	Video_Atari_DisplayListFlush();
	GUI_Sidebar_Free();
	free(s_creditsCaptionPlanar.pixels);
	s_creditsCaptionPlanar.pixels = NULL;
	for (i = 0; i < UNIT_INDEX_MAX; i++) Unit_InvalidateSpriteAppearance(Unit_Get_ByIndex(i));
	free(s_viewportResidentStorage);
	s_viewportResidentStorage = NULL;
	free(s_viewportCpuResidentStorage);
	s_viewportCpuResidentStorage = NULL;
	free(s_viewportCpuBulletStorage);
	s_viewportCpuBulletStorage = NULL;
	memset(s_viewportResidentSprites, 0, sizeof(s_viewportResidentSprites));
	s_viewportResidentsReady = false;
	free(s_viewportPlanarSprites);
	s_viewportPlanarSprites = NULL;
	memset(s_viewportPlanarKeys, 0, sizeof(s_viewportPlanarKeys));
	s_viewportPlanarLastHitPosition = VIEWPORT_PLANAR_SPRITES;
	free(s_viewportPlanarMasks);
	s_viewportPlanarMasks = NULL;
	s_viewportPlanarClock = 0;
	free(s_viewportPlanarComponents);
	s_viewportPlanarComponents = NULL;
	s_viewportComponentClock = 0;
	free(s_viewportSpriteMasks);
	s_viewportSpriteMasks = NULL;
#ifdef ATARI_ST_ONLY
	AtariBattleSprites_Free();
#endif
	memset(s_viewportSpriteCache, 0, sizeof(s_viewportSpriteCache));
	memset(g_viewportSpriteBounds, 0, sizeof(g_viewportSpriteBounds));
	s_viewportSpriteReady = s_viewportPlanar = false;
}

bool GUI_ViewportSpriteCacheReady(void)
{
	return s_viewportSpriteReady;
}

static void GCC_OPTIMIZE_SIZE GUI_InitViewportResidentSprites(bool reserveOnly);
static void GCC_OPTIMIZE_SIZE GUI_InitViewportCpuResidents(bool bulletsOnly, bool reserveOnly);

void GUI_ReserveViewportEffects(void)
{
	if (!Video_Atari_CursorDirect() || s_viewportResidentsReady) return;

	bool blitter = Video_Atari_ViewportBlitter();
	if (blitter) GUI_InitViewportResidentSprites(true);
	GUI_InitViewportCpuResidents(blitter, true);
}

void GUI_SetViewportPlanar(bool active)
{
	/* Populate the reserved buffers only after the game palette reaches the encoder. */
	if (active && !s_viewportResidentsReady) {
		bool blitter = Video_Atari_ViewportBlitter();
		if (blitter) GUI_InitViewportResidentSprites(false);
		GUI_InitViewportCpuResidents(blitter, false);
		s_viewportResidentsReady = true;
	}
	GFX_Screen_SetViewportPlanar(active);
	s_viewportPlanar = active;
}

static inline ViewportSpriteMask *GUI_ViewportSpriteMaskSlot(uint16 spriteID)
{
	return &s_viewportSpriteCache[spriteID];
}

const uint16 *GUI_ViewportSpriteOpacity(uint16 spriteID, uint16 *width, uint16 *height)
{
	const ViewportSpriteMask *mask = GUI_ViewportSpriteMaskSlot(spriteID);
	*width = mask->width;
	*height = mask->height;
	return mask->rows;
}

static void GUI_DrawSpriteMask(uint8 *buffer, uint16 width, uint16 height,
                               const uint8 *sprite, int16 x, int16 y, int flags, ...)
{
	va_list ap;
	va_start(ap, flags);
	GUI_DrawSpriteInternal(SCREEN_0, sprite, x, y, 0, flags, &ap, buffer, width, height);
	va_end(ap);
}

void GUI_DrawSpriteOpacity(uint8 *buffer, uint16 width, uint16 height,
                           const uint8 *sprite, int16 x, int16 y)
{
	uint8 opaque[256];

	memset(opaque, 1, sizeof(opaque));
	GUI_DrawSpriteMask(buffer, width, height, sprite, x, y, DRAWSPRITE_FLAG_REMAP, opaque, 1);
}

#ifndef ATARI_ST_ONLY
static
#endif
void GCC_OPTIMIZE_SIZE GUI_InitViewportSpriteMasks(void)
{
	uint8 opaque[256], pixels[32 * 32];
	uint32 words = 0;
	uint16 id, mirror;
	uint16 *next;

	if (s_viewportSpriteMasks != NULL) return;
	if (!Video_Atari_CursorDirect()) return;
#ifdef ATARI_ST_ONLY
	if (!AtariBattleSprites_Load()) GUI_Atari_ArtworkError("Cannot load prepared battlefield sprites. See error.log.", NULL);
#endif
	for (id = 6; id <= 354; id = id == 6 ? 111 : id + 1) {
		const uint8 *sprite = g_sprites[id];
		uint16 width, height;
#ifdef ATARI_ST_ONLY
		if (AtariBattleSprites_Contains(id)) {
			const uint8 *record = AtariBattleSprites_Record(id);
			words += ((record[0] + 15) >> 4) * record[1] * 2;
			continue;
		}
#endif
		if (sprite == NULL) continue;
		width = READ_LE_UINT16(sprite + 3);
		height = sprite[2];
		if (width == 0 || width > 32 || height == 0 || height > 32) {
			Error("Unsupported planar viewport sprite %u (%ux%u)\n", id, width, height);
			exit(1);
		}
		words += ((width + 15) >> 4) * height * 2;
	}
	s_viewportSpriteMasks = malloc(words * sizeof(*s_viewportSpriteMasks));
	if (s_viewportSpriteMasks == NULL) {
		Error("Out of memory for mandatory planar viewport sprite masks\n");
		exit(1);
	}
	memset(opaque, 1, sizeof(opaque));
	next = s_viewportSpriteMasks;
	for (id = 6; id <= 354; id = id == 6 ? 111 : id + 1) {
		const uint8 *sprite = g_sprites[id];
		ViewportSpriteMask *entry;
		uint16 stride, line, x;
#ifdef ATARI_ST_ONLY
		const uint8 *record = AtariBattleSprites_Record(id);
		if (record != NULL) sprite = record;
#endif
		if (sprite == NULL) continue;
		entry = GUI_ViewportSpriteMaskSlot(id);
		entry->sprite = sprite;
		entry->width = READ_LE_UINT16(sprite + 3);
		entry->height = sprite[2];
#ifdef ATARI_ST_ONLY
		if (record != NULL) {
			entry->width = record[0];
			entry->height = record[1];
			AtariBattleSprites_Masks(record, next);
		}
#endif
		entry->rows = next;
		stride = (entry->width + 15) >> 4;
#ifdef ATARI_ST_ONLY
		if (record != NULL) {
			const uint8 *opaqueBounds = AtariBattleSprites_Bounds(record);
			GUI_SpriteBounds *bounds = g_viewportSpriteBounds[id];
			if (opaqueBounds[2] != 0) {
				bounds[0] = (GUI_SpriteBounds){opaqueBounds[0], opaqueBounds[1],
				    opaqueBounds[2], opaqueBounds[3]};
				bounds[DRAWSPRITE_FLAG_RTL] = (GUI_SpriteBounds){
				    entry->width - bounds[0].right, bounds[0].top,
				    entry->width - bounds[0].left, bounds[0].bottom};
				for (mirror = 0; mirror < 2; mirror++) {
					bounds[mirror | DRAWSPRITE_FLAG_BOTTOMUP] = (GUI_SpriteBounds){
					    bounds[mirror].left, entry->height - bounds[mirror].bottom,
					    bounds[mirror].right, entry->height - bounds[mirror].top};
				}
			}
			next += 2 * stride * entry->height;
			continue;
		}
#endif
		for (mirror = 0; mirror < 2; mirror++) {
			GUI_SpriteBounds *bounds = &g_viewportSpriteBounds[id][mirror];
			GUI_SpriteBounds *flipped = &g_viewportSpriteBounds[id][mirror | DRAWSPRITE_FLAG_BOTTOMUP];

			bounds->left = entry->width;
			bounds->top = entry->height;
			bounds->right = bounds->bottom = 0;
			memset(pixels, 0, sizeof(pixels));
			/* Remap every drawn pixel to 1: a real colour-0 pixel must not
			 * become a transparency hole after house/highlight remapping. */
			GUI_DrawSpriteMask(pixels, entry->width, entry->height, sprite, 0, 0,
			                   DRAWSPRITE_FLAG_REMAP | (mirror ? DRAWSPRITE_FLAG_RTL : 0), opaque, 1);
			memset(next, 0, (size_t)stride * entry->height * sizeof(*next));
			for (line = 0; line < entry->height; line++) {
				for (x = 0; x < entry->width; x++) {
					uint16 *word = &next[line * stride + (x >> 4)];
					uint16 bit = 0x8000u >> (x & 15);
					if (pixels[line * entry->width + x] != 0) {
						*word |= bit;
						bounds->left = min(bounds->left, x);
						bounds->top = min(bounds->top, line);
						bounds->right = max(bounds->right, x + 1);
						bounds->bottom = max(bounds->bottom, line + 1);
					}
				}
			}
			if (bounds->right == 0) memset(bounds, 0, sizeof(*bounds));
			*flipped = *bounds;
			if (bounds->right != 0) {
				flipped->top = entry->height - bounds->bottom;
				flipped->bottom = entry->height - bounds->top;
			}
			next += stride * entry->height;
		}
	}
}

void GCC_OPTIMIZE_SIZE GUI_InitViewportSpriteCache(void)
{
	uint16 id;

#ifdef ATARI_ST_ONLY
	if (s_viewportSpriteReady) return;
#else
	GUI_FreeViewportSpriteCache();
#endif
	if (!Video_Atari_CursorDirect()) return;
	GUI_InitViewportSpriteMasks();
	s_viewportPlanarSprites = calloc(VIEWPORT_PLANAR_SPRITES, sizeof(*s_viewportPlanarSprites));
	s_viewportPlanarMasks = calloc(VIEWPORT_PLANAR_SPRITES * VIEWPORT_PLANAR_MASK_WORDS *
	    (Video_Atari_ViewportBlitter() ? 4 : 1), sizeof(*s_viewportPlanarMasks));
	s_viewportPlanarComponents = calloc(VIEWPORT_PLANAR_COMPONENTS, sizeof(*s_viewportPlanarComponents));
	if (s_viewportPlanarSprites == NULL || s_viewportPlanarMasks == NULL || s_viewportPlanarComponents == NULL) {
		Error("Out of memory for mandatory planar viewport sprite images\n");
		exit(1);
	} else {
		uint16 maskWords = VIEWPORT_PLANAR_MASK_WORDS * (Video_Atari_ViewportBlitter() ? 4 : 1);
		for (id = 0; id < VIEWPORT_PLANAR_SPRITES; id++) {
			s_viewportPlanarSprites[id].masks = s_viewportPlanarMasks + id * maskWords;
			s_viewportPlanarSprites[id].slotHint = id + 1;
			s_viewportPlanarKeys[id].sprite = &s_viewportPlanarSprites[id];
		}
	}
	s_viewportSpriteReady = true;
}

static void GUI_ViewportDecodeLayer(uint8 *chunky, uint16 width, uint16 height,
                                    const uint8 *sprite, int16 x, int16 y, int flags,
                                    const uint8 *palette)
{
	if (READ_LE_UINT16(sprite) & 1) {
		if (palette == NULL) palette = sprite + 10;
		GUI_DrawSpriteMask(chunky, width, height, sprite, x, y,
		                   DRAWSPRITE_FLAG_PAL | (flags & 3), palette);
	} else {
		GUI_DrawSpriteMask(chunky, width, height, sprite, x, y, flags & 3);
	}
}

static uint16 GUI_ViewportResidentSpriteID(uint16 slot)
{
	assert(slot < VIEWPORT_RESIDENT_WITH_UNIT_SMOKE);
	if (slot < VIEWPORT_RESIDENT_PROJECTILES)
		return slot < 2 ? 174 + slot : 258 + slot - 2;
	if (slot < 24) return 153 + slot - 22;
	if (slot < 27) return 156 + slot - 24;
	if (slot < VIEWPORT_RESIDENT_SPRITES) return 183 + slot - 27;
	return 180 + slot - VIEWPORT_RESIDENT_SPRITES;
}

static void GUI_ViewportEncodePlanar(const uint8 *chunky, uint16 *pixels,
	uint16 stride, uint16 sourceWidth, uint16 height, int flags, bool unitContrast)
{
	const AtariDitherSource source = {chunky, stride, height, stride,
		(flags & DRAWSPRITE_FLAG_RTL) ? sourceWidth - 1 : 0,
		(flags & DRAWSPRITE_FLAG_BOTTOMUP) ? height - 1 : 0,
		(flags & DRAWSPRITE_FLAG_RTL) ? -1 : 1,
		(flags & DRAWSPRITE_FLAG_BOTTOMUP) ? -1 : 1};
	if (unitContrast) Video_Atari_PrepareUnitPlanar(&source, pixels);
	else Video_Atari_PreparePlanar(&source, NULL, pixels);
}

static void GUI_ViewportPrepareLayer(const ViewportSpriteMask *mask, uint16 id, uint8 house,
	int flags, const uint8 *palette, bool contrast, uint16 *pixels)
{
#ifdef ATARI_ST_ONLY
	if (AtariBattleSprites_Contains(id)) {
		AtariBattleSprites_Read(mask->sprite, house, contrast, flags, pixels);
		return;
	}
#else
	VARIABLE_NOT_USED(id);
	VARIABLE_NOT_USED(house);
#endif
	union { uint32 aligned; uint8 bytes[32 * 32]; } scratch;
	uint16 stride = (mask->width + 15) & ~15;
	memset(scratch.bytes, 0, stride * mask->height);
	GUI_ViewportDecodeLayer(scratch.bytes, stride, mask->height, mask->sprite, 0, 0, flags, palette);
	GUI_ViewportEncodePlanar(scratch.bytes, pixels, stride, mask->width, mask->height, flags, contrast);
}

static void GCC_OPTIMIZE_SIZE GUI_InitViewportResidentSprites(bool reserveOnly)
{
	uint32 bytes = 0;
	uint16 slot, flags;
	uint8 *next;

	assert(s_viewportSpriteReady);
	for (slot = VIEWPORT_RESIDENT_BULLETS; slot < VIEWPORT_RESIDENT_SPRITES; slot++) {
		uint16 id = GUI_ViewportResidentSpriteID(slot);
		const ViewportSpriteMask *mask = GUI_ViewportSpriteMaskSlot(id);
		uint8 flips = slot < VIEWPORT_RESIDENT_PROJECTILES ? GUI_Widget_Viewport_ProjectileFlipMask(id) : 1;
		uint16 stride = (mask->width + 15) & ~15;
		bool plan[2] = {false, false};
		if (mask->sprite == NULL) continue;
#ifdef ATARI_ST_ONLY
		if (mask->sprite[2] & 1) {
#else
		if (READ_LE_UINT16(mask->sprite) & 1) {
#endif
			Error("Unexpected local palette for resident sprite %u\n", id);
			exit(1);
		}
		bytes += sizeof(Video_Atari_SpriteBlitCode);
		for (flags = 0; flags < 4; flags++) {
			const GUI_SpriteBounds *bounds = GUI_ViewportSpriteBounds(id, flags);
			uint16 mirror = flags & 1;
			if (!(flips & (1u << flags))) continue;
			bytes += sizeof(ViewportPlanarImage) + stride * mask->height;
			if (bounds->left == bounds->right) continue;
			if (!plan[mirror]) {
				if (!mirror || !plan[0] ||
				    bounds->left != GUI_ViewportSpriteBounds(id, 0)->left)
					bytes += sizeof(Video_Atari_SpriteBlitGeometry) * 16;
				plan[mirror] = true;
			}
		}
	}
	if (bytes == 0) return;
	if (s_viewportResidentStorage == NULL) {
		s_viewportResidentStorage = malloc(bytes);
		if (s_viewportResidentStorage == NULL) {
			Error("Out of memory for resident planar sprites (%lu bytes)\n", (unsigned long)bytes);
			exit(1);
		}
	}
	if (reserveOnly) return;
	next = s_viewportResidentStorage;
	for (slot = VIEWPORT_RESIDENT_BULLETS; slot < VIEWPORT_RESIDENT_SPRITES; slot++) {
		uint16 id = GUI_ViewportResidentSpriteID(slot);
		const ViewportSpriteMask *mask = GUI_ViewportSpriteMaskSlot(id);
		uint8 flips = slot < VIEWPORT_RESIDENT_PROJECTILES ? GUI_Widget_Viewport_ProjectileFlipMask(id) : 1;
		uint16 stride = (mask->width + 15) & ~15, groups = stride >> 4;
		Video_Atari_SpriteBlitGeometry *plans[2] = {NULL, NULL};
		Video_Atari_SpriteBlitCode *code;
		uint16 compact[2 * 32];
		bool compiled = false;
		if (mask->sprite == NULL) continue;
		code = (Video_Atari_SpriteBlitCode *)next;
		next += sizeof(*code);
		for (flags = 0; flags < 4; flags++) {
			const GUI_SpriteBounds *bounds = GUI_ViewportSpriteBounds(id, flags);
			uint16 mirror = flags & 1, row, word;
			const uint16 *rows = mask->rows + mirror * groups * mask->height;
			ViewportPlanarImage *image;
			uint16 *pixels, *masks;
			uint8 passes;
			if (!(flips & (1u << flags))) continue;
			image = (ViewportPlanarImage *)next;
			next += sizeof(*image);
			pixels = (uint16 *)next;
			next += stride * mask->height / 2;
			masks = (uint16 *)next;
			next += stride * mask->height / 2;
			if (bounds->left != bounds->right && plans[mirror] == NULL) {
				if (mirror && plans[0] != NULL &&
				    bounds->left == GUI_ViewportSpriteBounds(id, 0)->left) {
					plans[mirror] = plans[0];
				} else {
					plans[mirror] = (Video_Atari_SpriteBlitGeometry *)next;
					next += sizeof(*plans[mirror]) * 16;
					Video_Atari_BuildSpriteBlitGeometry(plans[mirror], stride,
					    bounds->left, bounds->right - bounds->left);
				}
			}
			GUI_ViewportPrepareLayer(mask, id, GUI_SPRITE_COLOUR_EMBEDDED, flags, NULL, false, pixels);
			for (row = 0; row < mask->height; row++) {
				uint16 sourceRow = (flags & DRAWSPRITE_FLAG_BOTTOMUP) ?
				    mask->height - 1 - row : row;
				for (word = 0; word < groups; word++)
					compact[row * groups + word] = rows[sourceRow * groups + word];
			}
			passes = Video_Atari_BuildSpriteBlitRecipe(pixels, compact, groups * mask->height);
			if (!compiled) {
				Video_Atari_CompileSpriteBlitCode(code, passes);
				compiled = true;
			} else if (passes != code->passes) {
				Error("Inconsistent resident sprite plane recipe %u/%u\n", id, flags);
				exit(1);
			}
			Video_Atari_ExpandSpriteMasks(pixels, masks, compact, stride, mask->height);
			image->width = stride;
			image->height = mask->height;
			image->bounds = *bounds;
			image->pixels = pixels;
			image->masks = masks;
			image->blitGeometry = plans[mirror];
			image->blitCode = code;
			image->submit = GUI_ViewportSubmitBlitterSprite;
			s_viewportResidentSprites[slot][flags] = image;
		}
	}
	assert(next == (uint8 *)s_viewportResidentStorage + bytes);
}

static const GUI_SpriteBounds *GUI_ViewportCpuRocketBounds(uint16 id, int flags)
{
	const GUI_SpriteBounds *bounds;
	if (!GUI_ViewportIsResidentRocket(id)) return NULL;
	bounds = GUI_ViewportSpriteBounds(id, flags);
	return bounds->left < bounds->right && bounds->top < bounds->bottom ? bounds : NULL;
}

static void GUI_CompileViewportCpuBullets(void)
{
	uint16 slot, phase, words = 0, *code;
	bool mono = Video_Atari_Mono();

	for (slot = 0; slot < VIEWPORT_RESIDENT_BULLETS; slot++) {
		const ViewportPlanarImage *images = s_viewportResidentSprites[slot][0];
		if (images == NULL) continue;
		for (phase = 0; phase < VIEWPORT_CPU_PROJECTILE_PHASES; phase++) {
			const ViewportPlanarImage *image = &images[phase];
			words += Video_Atari_CompileCpuBullet(NULL, image->pixels, image->masks,
			    image->width, image->height, mono);
		}
	}
	if (words == 0) return;
	code = s_viewportCpuBulletStorage = malloc((size_t)words * sizeof(*code));
	if (code == NULL) {
		Error("Out of memory for compiled CPU bullets (%u words)\n", words);
		exit(1);
	}
	for (slot = 0; slot < VIEWPORT_RESIDENT_BULLETS; slot++) {
		ViewportPlanarImage *images = s_viewportResidentSprites[slot][0];
		if (images == NULL) continue;
		for (phase = 0; phase < VIEWPORT_CPU_PROJECTILE_PHASES; phase++) {
			ViewportPlanarImage *image = &images[phase];
			image->cpuBulletCode = code;
			image->submit = GUI_ViewportSubmitCpuBullet;
			code += Video_Atari_CompileCpuBullet(code, image->pixels, image->masks,
			    image->width, image->height, mono);
		}
	}
	assert(code == s_viewportCpuBulletStorage + words);
	Debug("Compiled CPU bullets: %u words\n", words);
}

static void GCC_OPTIMIZE_SIZE GUI_InitViewportCpuResidents(bool bulletsOnly, bool reserveOnly)
{
	enum { phases = VIEWPORT_CPU_PROJECTILE_PHASES * 2 };
	uint32 bytes = 0;
	uint16 slots = bulletsOnly ? VIEWPORT_RESIDENT_BULLETS : VIEWPORT_RESIDENT_WITH_UNIT_SMOKE;
	uint16 slot, flags, phase, count = 0;
	ViewportPlanarImage *image;
	uint16 *next;

	assert(s_viewportSpriteReady);
	for (slot = 0; slot < slots; slot++) {
		if (slot >= VIEWPORT_RESIDENT_PROJECTILES && slot < VIEWPORT_RESIDENT_SPRITES) continue;
		uint16 id = GUI_ViewportResidentSpriteID(slot);
		const ViewportSpriteMask *mask = GUI_ViewportSpriteMaskSlot(id);
		uint8 flips = slot < VIEWPORT_RESIDENT_PROJECTILES ? GUI_Widget_Viewport_ProjectileFlipMask(id) : 1;
		uint16 phaseStep = slot < VIEWPORT_RESIDENT_PROJECTILES ? 2 : 1;
		if (mask->sprite == NULL) continue;
		for (flags = 0; flags < 4; flags++) {
			const GUI_SpriteBounds *crop = GUI_ViewportCpuRocketBounds(id, flags);
			uint16 width = crop != NULL ? crop->right - crop->left + 1 : mask->width;
			uint16 height = crop != NULL ? crop->bottom - crop->top + 1 : mask->height;
			if (!(flips & (1u << flags))) continue;
			count += phases / phaseStep;
			for (phase = 0; phase < phases; phase += phaseStep)
				bytes += (uint32)((width + phase + 15) >> 4) * height * 10;
		}
	}
	bytes += (uint32)count * sizeof(*image);
	if (bytes != 0) {
		if (s_viewportCpuResidentStorage == NULL) {
			s_viewportCpuResidentStorage = malloc(bytes);
			if (s_viewportCpuResidentStorage == NULL) {
				Error("Out of memory for resident CPU effects (%lu bytes)\n", (unsigned long)bytes);
				exit(1);
			}
		}
		if (reserveOnly) return;
		image = s_viewportCpuResidentStorage;
		next = (uint16 *)(image + count);
		for (slot = 0; slot < slots; slot++) {
			if (slot >= VIEWPORT_RESIDENT_PROJECTILES && slot < VIEWPORT_RESIDENT_SPRITES) continue;
			uint16 id = GUI_ViewportResidentSpriteID(slot);
			const ViewportSpriteMask *mask = GUI_ViewportSpriteMaskSlot(id);
			uint16 stride = (mask->width + 15) & ~15, groups = stride >> 4;
			uint8 flips = slot < VIEWPORT_RESIDENT_PROJECTILES ? GUI_Widget_Viewport_ProjectileFlipMask(id) : 1;
			uint16 phaseStep = slot < VIEWPORT_RESIDENT_PROJECTILES ? 2 : 1;
			uint16 pixels[32 * 32 / 4], compact[2 * 32];
			if (mask->sprite == NULL) continue;
			for (flags = 0; flags < 4; flags++) {
				const GUI_SpriteBounds *bounds = GUI_ViewportSpriteBounds(id, flags);
				const GUI_SpriteBounds *crop = GUI_ViewportCpuRocketBounds(id, flags);
				uint16 span = crop != NULL ? crop->right - crop->left + 1 : mask->width;
				uint16 height = crop != NULL ? crop->bottom - crop->top + 1 : mask->height;
				const uint16 *rows = mask->rows + (flags & 1) * groups * mask->height;
				uint16 row;
				if (!(flips & (1u << flags))) continue;
				GUI_ViewportPrepareLayer(mask, id, GUI_SPRITE_COLOUR_EMBEDDED, flags, NULL, false, pixels);
				for (row = 0; row < mask->height; row++) {
					uint16 src = (flags & DRAWSPRITE_FLAG_BOTTOMUP) ? mask->height - 1 - row : row;
					memcpy(compact + row * groups, rows + src * groups, groups * sizeof(*compact));
				}
				s_viewportResidentSprites[slot][flags] = image;
				for (phase = 0; phase < phases; phase += phaseStep, image++) {
					uint16 width = (span + phase + 15) & ~15;
					uint16 words = (width >> 4) * height;
					uint16 *dst = next, *opacity = dst + words * 4;
					next += words * 5;
					memset(dst, 0, words * 5 * sizeof(*dst));
					*image = (ViewportPlanarImage){
						.width = width, .height = height, .bounds = *bounds,
						.pixels = dst, .masks = opacity, .submit = GUI_ViewportSubmitCpuSprite
					};
					if (crop != NULL) {
						/* Crop after encoding to preserve the original dither origin. */
						Video_Atari_ComposePlanarSpriteClipped(dst, opacity, width, height,
						    pixels, compact, stride, mask->height, (int16)phase - crop->left, -(int16)crop->top);
						image->bounds = (GUI_SpriteBounds){.left = phase, .top = 0,
						    .right = phase + span - 1, .bottom = height - 1};
					} else {
						Video_Atari_ComposePlanarSprite(dst, opacity, width, height,
						    pixels, compact, stride, mask->height, phase, 0);
						image->bounds.left += phase;
						image->bounds.right += phase;
					}
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_SPRITE_COLUMNS)
					GUI_ViewportSetImageColumns(image);
#endif
				}
			}
		}
		assert((uint8 *)next == (uint8 *)s_viewportCpuResidentStorage + bytes);
	}
	if (reserveOnly) return;
	Debug("Resident CPU effects: %u variants, %lu bytes\n", count, (unsigned long)bytes);
	GUI_CompileViewportCpuBullets();
}

static const ViewportPlanarImage *GUI_ViewportResidentSprite(uint16 spriteID, int flags, uint16 phase)
{
	const ViewportPlanarImage *images;
	uint16 slot;
	if (GUI_ViewportIsResidentRocket(spriteID))
		slot = spriteID - 258 + 2;
	else if (GUI_ViewportIsResidentBullet(spriteID))
		slot = spriteID - 174;
	else switch (spriteID) {
		case 180: case 181: case 182: slot = spriteID - 180 + VIEWPORT_RESIDENT_SPRITES; break;
		case 153: case 154: slot = spriteID - 153 + 22; break;
		case 156: case 157: case 158: slot = spriteID - 156 + 24; break;
		case 183: case 184: slot = spriteID - 183 + 27; break;
		default: return NULL;
	}
	images = s_viewportResidentSprites[slot][flags & 3];
	/* Packed CPU projectile phases: odd positions reuse the preceding even phase.
	 * BLiTTER residents other than CPU bullets always pass phase zero. */
	if (slot < VIEWPORT_RESIDENT_PROJECTILES) phase >>= 1;
	return images != NULL ? images + phase : NULL;
}

static bool GUI_ViewportComposeResidentSmoke(ViewportPlanarSprite *entry, uint16 stride, uint16 height,
    uint16 spriteID, int flags, int16 x, int16 y)
{
	uint16 phase = (uint16)x & 15;
	const ViewportPlanarImage *smoke = GUI_ViewportResidentSprite(spriteID, flags, phase);

	if (smoke == NULL) return false;
	Video_Atari_ComposePlanarSpriteClipped(entry->pixels, entry->masks, stride, height,
	    smoke->pixels, smoke->masks, smoke->width, smoke->height, x - phase, y);
	return true;
}

static ViewportPlanarComponent *GUI_ViewportPlanarComponent(ViewportSpriteMask *mask,
                                                           uint16 spriteID, uint8 colourHouse,
                                                           int flags, const uint8 *palette, bool unitContrast)
{
	uint32 key = 0x80000000UL | spriteID |
	    ((uint32)(colourHouse == GUI_SPRITE_COLOUR_EMBEDDED ? 6 : colourHouse) << 9) |
	    ((uint32)(flags & 3) << 12) | ((uint32)unitContrast << 14);
	ViewportPlanarComponent *entry = NULL;
	uint16 i;

	assert(spriteID != 0);
	if (++s_viewportComponentClock == 0) {
		s_viewportComponentClock = 1;
		for (i = 0; i < VIEWPORT_PLANAR_COMPONENTS; i++) s_viewportPlanarComponents[i].used = 0;
	}
	for (i = 0; i < VIEWPORT_PLANAR_COMPONENTS; i++) {
		ViewportPlanarComponent *candidate = &s_viewportPlanarComponents[i];
		if (candidate->key == key) {
			entry = candidate;
			break;
		}
	}
	if (entry == NULL) {
		ViewportPlanarComponent *victim = NULL;
		uint8 housePalette[16];
		uint16 stride = (mask->width + 15) & ~15;
		uint16 groups = stride >> 4, row;
		const uint16 *rows = mask->rows + ((flags & DRAWSPRITE_FLAG_RTL) ? groups * mask->height : 0);

		for (i = 0; i < VIEWPORT_PLANAR_COMPONENTS; i++) {
			ViewportPlanarComponent *candidate = &s_viewportPlanarComponents[i];
			if (victim == NULL || (victim->key != 0 &&
			    (candidate->key == 0 || candidate->used < victim->used))) victim = candidate;
		}
		entry = victim;
		if (palette == NULL && colourHouse != GUI_SPRITE_COLOUR_EMBEDDED
#ifdef ATARI_ST_ONLY
		    && !AtariBattleSprites_Contains(spriteID)
#endif
		    ) {
			if (!GUI_GetSpriteHousePalette(spriteID, colourHouse, housePalette)) {
				Error("Missing house palette for planar sprite %u\n", spriteID);
				exit(1);
			}
			palette = housePalette;
		}
		GUI_ViewportPrepareLayer(mask, spriteID, colourHouse, flags, palette, unitContrast, entry->pixels);
		for (row = 0; row < mask->height; row++) {
			uint16 sourceRow = (flags & DRAWSPRITE_FLAG_BOTTOMUP) ? mask->height - 1 - row : row;
			uint16 group;
			for (group = 0; group < groups; group++) {
				entry->masks[row * groups + group] = rows[sourceRow * groups + group];
			}
		}
		entry->width = stride;
		entry->height = mask->height;
		entry->blitPasses = Video_Atari_BuildSpriteBlitRecipe(entry->pixels, entry->masks,
		    groups * mask->height);
		entry->key = key;
	}
	entry->used = s_viewportComponentClock;
	return entry;
}

/* Validated nonzero IDs make zero an absent layer or an unused composite. */
static void GUI_ViewportBuildCompositeKey(ViewportCompositeKey *out,
                                          uint16 spriteID, uint8 colourHouse, int flags,
                                          int16 x, bool blitter,
                                          const GUI_SpriteLayers *layers)
{
	uint16 phase = blitter ? 0 : (uint16)x & 15;
	uint16 count = layers != NULL ? layers->count : 0;
	bool selected = count != 0 && layers->layer[count - 1].spriteID == 6;

	uint32 main = spriteID |
	    ((uint32)(colourHouse == GUI_SPRITE_COLOUR_EMBEDDED ? 6 : colourHouse) << 9) |
	    ((uint32)(flags & 3) << 12) |
	    ((uint32)phase << 15) | ((uint32)((flags & DRAWSPRITE_FLAG_CENTER) != 0) << 19) |
	    ((uint32)selected << 20);
	if (selected) {
		const GUI_SpriteLayer *selection = &layers->layer[count - 1];
		assert(selection->colourHouse == GUI_SPRITE_COLOUR_EMBEDDED &&
		       selection->flags == 0 && selection->offsetX == 0 && selection->offsetY == 0);
		VARIABLE_NOT_USED(selection);
	}
	count -= selected;
	if (count == 0) {
		out->main = main;
		return;
	}

	uint32 layer[2] = {0, 0};
	uint16 i;

	for (i = 0; i < count; i++) {
		const GUI_SpriteLayer *src = &layers->layer[i];
		uint32 colour = src->colourHouse == GUI_SPRITE_COLOUR_EMBEDDED ? 6 : src->colourHouse;

		assert(src->spriteID != 6);
		layer[i] = (uint32)src->spriteID | (colour << 9) |
		    ((uint32)(src->flags & 3) << 12) |
		    ((uint32)(src->offsetX & 63) << 14) | ((uint32)(src->offsetY & 63) << 20);
	}
	/* 20 body bits, selection, then two ordered 26-bit variable layers. */
	out->tail[0] = (layer[0] >> 11) | (layer[1] << 15);
	out->tail[1] = layer[1] >> 17;
	out->main = main | (layer[0] << 21);
}

static void GUI_ViewportBuildCompositeKeyBlitter(ViewportCompositeKey *key,
                                                uint16 spriteID, uint8 colourHouse, int flags,
                                                const GUI_SpriteLayers *layers)
{
	if (key->main == 0) {
		GUI_ViewportBuildCompositeKey(key, spriteID, colourHouse, flags, 0, true, layers);
	} else {
		key->main &= ~0x00078000UL;
	}
}

static void GUI_ViewportBuildCompositeKeyCPU(ViewportCompositeKey *key,
                                            uint16 spriteID, uint8 colourHouse, int flags,
                                            int16 x, const GUI_SpriteLayers *layers)
{
	if (key->main == 0) {
		GUI_ViewportBuildCompositeKey(key, spriteID, colourHouse, flags, x, false, layers);
	} else {
		key->main = (key->main & ~0x00078000UL) | ((uint32)((uint16)x & 15) << 15);
	}
}

static inline int GUI_ViewportCompareLayerKeys(
    const uint32 candidate[2], const uint32 requested[2])
{
	uint16 i;

	for (i = 0; i < 2; i++) {
		if (candidate[i] < requested[i]) return -1;
		if (candidate[i] > requested[i]) return 1;
	}
	return 0;
}

static inline ViewportPlanarSprite *GUI_ViewportHintedPlanarSprite(const ViewportCompositeKey *key)
{
	uint16 slot = key->slotHint - 1;
	ViewportPlanarSprite *entry;

	if (slot >= VIEWPORT_PLANAR_SPRITES) return NULL;
	entry = &s_viewportPlanarSprites[slot];
	if (entry->key.main != key->main ||
	    ((key->main & 0xffe00000UL) &&
	     (entry->key.tail[0] != key->tail[0] || entry->key.tail[1] != key->tail[1]))) return NULL;
	return entry;
}

static ViewportPlanarSprite *GUI_ViewportFindPlanarSprite(uint32 key,
                                                        const uint32 layerKeys[2],
                                                        uint16 *position)
{
	uint16 low = 0, high = VIEWPORT_PLANAR_SPRITES;

	if (s_viewportPlanarLastHitPosition < VIEWPORT_PLANAR_SPRITES) {
		const ViewportPlanarSpriteKey *candidate = &s_viewportPlanarKeys[s_viewportPlanarLastHitPosition];
		if (candidate->key.main == key && ((key & 0xffe00000UL) == 0 ||
		    (candidate->key.tail[0] == layerKeys[0] && candidate->key.tail[1] == layerKeys[1]))) {
			*position = s_viewportPlanarLastHitPosition;
			return candidate->sprite;
		}
	}
	while (low < high) {
		uint16 slot = (uint16)(low + high) >> 1;
		const ViewportPlanarSpriteKey *candidate = &s_viewportPlanarKeys[slot];

		if (candidate->key.main < key) goto higher;
		if (candidate->key.main > key) goto lower;
		if (key & 0xffe00000UL) {
			int order = GUI_ViewportCompareLayerKeys(candidate->key.tail, layerKeys);
			if (order < 0) goto higher;
			if (order > 0) goto lower;
		}
		*position = slot;
		s_viewportPlanarLastHitPosition = slot;
		return candidate->sprite;
higher:
		low = slot + 1;
		continue;
lower:
		high = slot;
	}
	*position = low;
	return NULL;
}

static void GUI_ViewportIndexPlanarSprite(ViewportPlanarSprite *entry, uint16 position)
{
	uint16 i;
	ViewportPlanarSpriteKey *destination;

	/* Every slot has a directory record, including the zero-key prefix. */
	for (i = 0; i < VIEWPORT_PLANAR_SPRITES; i++)
		if (s_viewportPlanarKeys[i].sprite == entry) break;
	assert(i < VIEWPORT_PLANAR_SPRITES);
	assert(position <= VIEWPORT_PLANAR_SPRITES);
	if (s_viewportPlanarLastHitPosition == i)
		s_viewportPlanarLastHitPosition = VIEWPORT_PLANAR_SPRITES;
	else if (s_viewportPlanarLastHitPosition < VIEWPORT_PLANAR_SPRITES &&
	         s_viewportPlanarLastHitPosition > i)
		s_viewportPlanarLastHitPosition--;
	memmove(&s_viewportPlanarKeys[i], &s_viewportPlanarKeys[i + 1],
	    (VIEWPORT_PLANAR_SPRITES - 1 - i) * sizeof(*s_viewportPlanarKeys));
	if (i < position) position--;
	assert(position < VIEWPORT_PLANAR_SPRITES);
	memmove(&s_viewportPlanarKeys[position + 1], &s_viewportPlanarKeys[position],
	    (VIEWPORT_PLANAR_SPRITES - 1 - position) * sizeof(*s_viewportPlanarKeys));
	destination = &s_viewportPlanarKeys[position];
	destination->key = entry->key;
	destination->sprite = entry;
	if (s_viewportPlanarLastHitPosition < VIEWPORT_PLANAR_SPRITES &&
	    s_viewportPlanarLastHitPosition >= position)
		s_viewportPlanarLastHitPosition++;
}

static void GUI_ViewportSetPlanarImage(ViewportPlanarSprite *entry)
{
	ViewportPlanarImage *image = &entry->image;
	image->width = entry->width;
	image->height = entry->height;
	image->bounds.left = entry->boundsOffsetX - entry->offsetX;
	image->bounds.top = entry->boundsOffsetY - entry->offsetY;
	image->bounds.right = image->bounds.left + entry->boundsWidth;
	image->bounds.bottom = image->bounds.top + entry->boundsHeight;
	image->pixels = entry->pixels;
	image->masks = entry->masks;
	image->blitGeometry = entry->blitGeometry;
	image->blitCode = &entry->blitCode;
	image->submit = Video_Atari_ViewportBlitter() ?
	    GUI_ViewportSubmitBlitterSprite : GUI_ViewportSubmitCpuSprite;
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_SPRITE_COLUMNS)
	if (image->submit == GUI_ViewportSubmitCpuSprite) GUI_ViewportSetImageColumns(image);
#endif
}

static void GUI_ViewportSubmitBlitterSprite(const ViewportPlanarImage *entry, int16 left, int16 top,
    int16 x, int16 y, int16 right, int16 bottom)
{
	uint16 offset = (y - top) * (entry->width >> 2);

	Video_Atari_PresentPlanarSpriteUnshifted(entry->pixels + offset, entry->masks + offset,
	    entry->width, x - left, right - x, bottom - y, x, y,
	    x - left == entry->bounds.left && right - left == entry->bounds.right ?
	        &entry->blitGeometry[x & 15] : NULL, entry->blitCode);
}

static void GUI_ViewportSubmitCpuSprite(const ViewportPlanarImage *entry, int16 left, int16 top,
    int16 x, int16 y, int16 right, int16 bottom)
{
	uint16 stride = entry->width >> 2;
	uint16 first = x & ~15, end = (right + 15) & ~15;
	uint16 offset = (y - top) * (stride >> 2) + ((first - left) >> 4);

	Video_Atari_PresentCachedCpuSprite(
	    entry->pixels + Video_Atari_PlanarOffset(stride, first - left, y - top),
	    entry->masks + offset, end - first, bottom - y, first, y, entry->width);
}

static void GUI_ViewportSubmitCpuBullet(const ViewportPlanarImage *entry, int16 left, int16 top,
    int16 x, int16 y, int16 right, int16 bottom)
{
	if (left >= 0 && top >= 40 && left + entry->width <= VIEWPORT_PIXEL_WIDTH && top + entry->height <= 200 &&
	    x == left + entry->bounds.left && right == left + entry->bounds.right &&
	    y == top + entry->bounds.top && bottom == top + entry->bounds.bottom &&
	    Video_Atari_TryPresentCpuBullet(entry->cpuBulletCode, left, top, entry->width, entry->height))
		return;
	GUI_ViewportSubmitCpuSprite(entry, left, top, x, y, right, bottom);
}

static void GUI_ViewportSubmitVisible(const ViewportPlanarImage *entry, int16 left, int16 top,
    int16 x, int16 y, int16 right, int16 bottom)
{
	if (!VIEWPORT_WIDE || right <= VIEWPORT_RADAR_X || bottom <= VIEWPORT_RADAR_Y) {
		entry->submit(entry, left, top, x, y, right, bottom);
		return;
	}
	if (y < VIEWPORT_RADAR_Y)
		entry->submit(entry, left, top, x, y, right, VIEWPORT_RADAR_Y);
	if (x < VIEWPORT_RADAR_X)
		entry->submit(entry, left, top, x, max(y, VIEWPORT_RADAR_Y), VIEWPORT_RADAR_X, bottom);
}

#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_SPRITE_COLUMNS)
static void GUI_ViewportSubmitCpuColumns(const ViewportPlanarImage *entry, int16 origin, int16 top,
    uint16 first, uint16 end, uint16 y, uint16 bottom)
{
	if (VIEWPORT_WIDE && end > VIEWPORT_RADAR_X / 16 && bottom > VIEWPORT_RADAR_Y) {
		if (y < VIEWPORT_RADAR_Y)
			GUI_ViewportSubmitCpuColumns(entry, origin, top, first, end, y, VIEWPORT_RADAR_Y);
		y = max(y, VIEWPORT_RADAR_Y);
		end = VIEWPORT_RADAR_X / 16;
		if (first >= end) return;
	}
	uint16 offset = (y - top) * entry->strideColumns + (first - origin);
	Video_Atari_PresentCpuSpriteColumns(entry->pixels + offset * 4, entry->masks + offset,
	    end - first, bottom - y, first, y, entry->strideColumns);
}

#endif

static void GUI_ViewportPlanarSpriteRepair(const ViewportPlanarImage *entry,
                                         int16 left, int16 top, const uint32 damage[10]
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_SPRITE_COLUMNS)
                                         , bool nativeColumns
#endif
                                         )
{
	int16 start = 0, right = 0;
	int16 firstLine = max(40, top + entry->bounds.top), bottom = min(200, top + entry->bounds.bottom);
	uint16 first, end, firstRow, endRow, row;
	uint32 rows[10], columns;

	if (firstLine >= bottom) return;
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_SPRITE_COLUMNS)
	if (nativeColumns) {
		int16 firstColumn = max(0, left + entry->firstColumn);
		int16 endColumn = min(g_viewportColumns, left + entry->endColumn);
		if (firstColumn >= endColumn) return;
		first = firstColumn;
		end = endColumn;
	} else
#endif
	{
		start = max(0, left + entry->bounds.left);
		right = min(VIEWPORT_PIXEL_WIDTH, left + entry->bounds.right);
		if (start >= right) return;
		first = start >> 4;
		end = (right + 15) >> 4;
	}
	firstRow = (firstLine - 40) >> 4;
	endRow = (bottom - 40 + 15) >> 4;
	columns = VIEWPORT_COLUMNS_BETWEEN(first, end);
	for (row = firstRow; row < endRow; row++) {
		rows[row] = damage[row] & columns;
	}
	for (row = firstRow; row < endRow; row++) {
		uint32 pending = rows[row] >> first;
		uint16 col = first;
		while (pending != 0) {
			uint16 run, next;
			uint32 mask;
			int16 y, endY, x, endX;

			while ((pending & 1) == 0) { pending >>= 1; col++; }
			run = col;
			do { pending >>= 1; col++; } while ((pending & 1) != 0);
			mask = VIEWPORT_COLUMNS_BETWEEN(run, col);
			/* Consume matching columns in later rows to combine launches,
			 * without modifying the live foreground damage mask. */
			for (next = row + 1; next < endRow && (rows[next] & mask) == mask; next++)
				rows[next] &= ~mask;
			y = max(firstLine, 40 + (row << 4));
			endY = min(bottom, 40 + (next << 4));
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_SPRITE_COLUMNS)
			if (nativeColumns) {
				GUI_ViewportSubmitCpuColumns(entry, left, top, run, col, y, endY);
				continue;
			}
#endif
			x = run << 4;
			endX = col << 4;
#ifndef ATARI_ST_ONLY
			GUI_Widget_Viewport_RepairTiles(x, y, endX, endY);
#endif
			GFX_Screen_SetDirtySource(DIRTY_SRC_SPRITE);
			x = max(x, start);
			endX = min(endX, right);
			GUI_ViewportSubmitVisible(entry, left, top, x, y, endX, endY);
#ifdef VIEWPORT_DEBUG_DAMAGE
			GUI_Widget_Viewport_DebugRect(x, y, endX, endY);
#endif
		}
	}
}

static void GUI_ViewportPresentPlanarSprite(const ViewportPlanarImage *entry,
                                          int16 left, int16 top, uint16 highlight)
{
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_SPRITE_COLUMNS)
	if (entry->submit == GUI_ViewportSubmitCpuSprite && !Video_Atari_Mono()) {
		int16 origin = left / 16;
		int16 first = max(0, origin + entry->firstColumn);
		int16 end = min(g_viewportColumns, origin + entry->endColumn);
		int16 y = max(40, top + entry->bounds.top);
		int16 bottom = min(200, top + entry->bounds.bottom);
		const uint32 *repair;

		assert((left & 15) == 0);
		if (entry->bounds.left == entry->bounds.right || first >= end || y >= bottom ||
		    !GUI_Widget_Viewport_ShouldDrawSpriteColumns(first, end, y, bottom)) return;
		repair = GUI_Widget_Viewport_SpriteRepairMask();
		Video_Atari_SetSpriteHighlight(highlight);
		if (repair != NULL) GUI_ViewportPlanarSpriteRepair(entry, origin, top, repair, true);
		else {
			GUI_ViewportSubmitCpuColumns(entry, origin, top, first, end, y, bottom);
		}
		Video_Atari_SetSpriteHighlight(0);
		return;
	}
#endif
	int16 boundsLeft = left + entry->bounds.left, boundsTop = top + entry->bounds.top;
	int16 boundsRight = left + entry->bounds.right, boundsBottom = top + entry->bounds.bottom;
	int16 firstRow = max(40, boundsTop), bottom = min(200, boundsBottom);
	const uint32 *repair;
	int16 start = max(0, boundsLeft), right = min(VIEWPORT_PIXEL_WIDTH, boundsRight);

	if (entry->bounds.left == entry->bounds.right ||
	    !GUI_Widget_Viewport_ShouldDrawSprite(boundsLeft, boundsTop, boundsRight, boundsBottom)) return;
	repair = GUI_Widget_Viewport_SpriteRepairMask();
	Video_Atari_SetSpriteHighlight(highlight);
	if (repair != NULL) {
		GUI_ViewportPlanarSpriteRepair(entry, left, top, repair
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_SPRITE_COLUMNS)
		    , false
#endif
		    );
	} else if (start < right && firstRow < bottom) {
#ifndef ATARI_ST_ONLY
		GUI_Widget_Viewport_RepairTiles(start & ~15, firstRow, (right + 15) & ~15, bottom);
#endif
		GFX_Screen_SetDirtySource(DIRTY_SRC_SPRITE);
		GUI_ViewportSubmitVisible(entry, left, top, start, firstRow, right, bottom);
	}
	Video_Atari_SetSpriteHighlight(0);
}

void GUI_ViewportPlanarSprite(const uint8 *sprite, uint16 spriteID, uint8 colourHouse,
                                    int16 x, int16 y, int flags, va_list *ap,
                                    const GUI_SpriteLayers *layers, ViewportCompositeKey *key)
{
	ViewportSpriteMask *mask;
	ViewportPlanarSprite *entry = NULL;
	const ViewportPlanarImage *image;
	const uint8 *palette = NULL;
	uint16 i, position, count = layers != NULL ? layers->count : 0;
	ViewportCompositeKey temporary;
	int16 centreX = 0, centreY = 0;
	uint16 highlight = 0;
	bool blitter = Video_Atari_ViewportBlitter();
	bool outline = layers != NULL && Video_Atari_UnitOutlineEnabled();

	assert(s_viewportPlanar && s_viewportPlanarSprites != NULL && s_viewportPlanarComponents != NULL);
	assert(spriteID != 0 && spriteID <= 354);
	mask = GUI_ViewportSpriteMaskSlot(spriteID);
	assert(mask->sprite != NULL);
#ifdef ATARI_ST_ONLY
	assert(AtariBattleSprites_Contains(spriteID) || mask->sprite == sprite);
#else
	assert(mask->sprite == sprite);
#endif
	assert((flags & ~(DRAWSPRITE_FLAG_RTL | DRAWSPRITE_FLAG_BOTTOMUP | DRAWSPRITE_FLAG_PAL |
	                 DRAWSPRITE_FLAG_REMAP | DRAWSPRITE_FLAG_SPRITEPAL |
	                 DRAWSPRITE_FLAG_CENTER | DRAWSPRITE_FLAG_WIDGETPOS |
	                 DRAWSPRITE_FLAG_PAL_DEFERRED)) == 0);
	assert(!(flags & DRAWSPRITE_FLAG_PAL_DEFERRED) || (flags & DRAWSPRITE_FLAG_PAL));
	assert((flags & DRAWSPRITE_FLAG_PAL) ?
	       colourHouse < HOUSE_MAX &&
#ifdef ATARI_ST_ONLY
	       (AtariBattleSprites_Contains(spriteID) ? mask->sprite[2] & 1 : mask->sprite[0] & 1) != 0 :
#else
	       (mask->sprite[0] & 1) != 0 :
#endif
	       colourHouse == GUI_SPRITE_COLOUR_EMBEDDED);
	VARIABLE_NOT_USED(sprite);
	if (flags & DRAWSPRITE_FLAG_WIDGETPOS) {
		x += g_widgetProperties[2].xBase << 3;
		y += g_widgetProperties[2].yBase;
	}
	if (flags & DRAWSPRITE_FLAG_CENTER) {
		centreX = mask->width / 2;
		centreY = mask->height / 2;
		x -= centreX;
		y -= centreY;
	}
	if (flags & DRAWSPRITE_FLAG_PAL) {
		palette = va_arg(*ap, uint8 *);
		if (flags & DRAWSPRITE_FLAG_PAL_DEFERRED) palette = NULL;
	}
	if (flags & DRAWSPRITE_FLAG_REMAP) {
		const uint8 *remap = va_arg(*ap, uint8 *);
		int16 remapCount = (int16)va_arg(*ap, int);
		assert(remapCount == 0 || (remapCount == 1 && remap == g_paletteMapping2));
		VARIABLE_NOT_USED(remap);
		/* The viewport highlight is a bitplane recipe applied at blit time, so
		 * it shares the normal cache entry and needs no palette remap. */
		if (remapCount != 0) highlight = g_blinkEffect;
	}
#ifndef NDEBUG
	for (i = 0; i < count; i++) {
		const GUI_SpriteLayer *layer = &layers->layer[i];
		assert(layer->spriteID != 0 && layer->spriteID <= 354 && GUI_ViewportSpriteMaskSlot(layer->spriteID)->sprite != NULL);
		assert((layer->flags & ~(DRAWSPRITE_FLAG_RTL | DRAWSPRITE_FLAG_BOTTOMUP | DRAWSPRITE_FLAG_PAL |
		                        DRAWSPRITE_FLAG_PAL_DEFERRED)) == 0);
		assert(!(layer->flags & DRAWSPRITE_FLAG_PAL_DEFERRED) || (layer->flags & DRAWSPRITE_FLAG_PAL));
		assert(layer->offsetX >= -32 && layer->offsetX <= 31 && layer->offsetY >= -32 && layer->offsetY <= 31);
		assert((layer->flags & DRAWSPRITE_FLAG_PAL) ?
		       layer->colourHouse < HOUSE_MAX &&
#ifdef ATARI_ST_ONLY
		       (AtariBattleSprites_Contains(layer->spriteID) ? GUI_ViewportSpriteMaskSlot(layer->spriteID)->sprite[2] & 1 :
		           g_sprites[layer->spriteID][0] & 1) != 0 :
#else
		       (g_sprites[layer->spriteID][0] & 1) != 0 :
#endif
		       layer->colourHouse == GUI_SPRITE_COLOUR_EMBEDDED);
	}
#endif
	if (count == 0 && !outline && colourHouse == GUI_SPRITE_COLOUR_EMBEDDED &&
	    !(flags & DRAWSPRITE_FLAG_PAL)) {
		bool shifted = !blitter || GUI_ViewportIsResidentBullet(spriteID);
		const GUI_SpriteBounds *crop = blitter ? NULL : GUI_ViewportCpuRocketBounds(spriteID, flags);
		uint16 opaqueLeft = crop != NULL ? crop->left : 0;
		int16 left = x + opaqueLeft;
		if (shifted) left -= GUI_ViewportCpuProjectileSnap(spriteID, x, opaqueLeft);
		uint16 phase = shifted ? (uint16)left & 15 : 0;
		image = GUI_ViewportResidentSprite(spriteID, flags, phase);
		if (image != NULL) {
			x = left - phase;
			if (crop != NULL) y += crop->top;
			goto present;
		}
	}
	/* The cache key, fill alignment and final placement share this origin. */
	if (!blitter) x -= (uint16)x & 1;
	if (key == NULL) {
		ViewportCompositeKey_Clear(&temporary);
		key = &temporary;
	}
	if (blitter) {
		GUI_ViewportBuildCompositeKeyBlitter(key, spriteID, colourHouse, flags, layers);
	} else {
		GUI_ViewportBuildCompositeKeyCPU(key, spriteID, colourHouse, flags, x, layers);
	}
	if (outline) key->main |= 0x00004000UL; /* Unused bit between flip and phase. */
	if (++s_viewportPlanarClock == 0) {
		s_viewportPlanarClock = 1;
		for (i = 0; i < VIEWPORT_PLANAR_SPRITES; i++) s_viewportPlanarSprites[i].used = 0;
	}
	entry = GUI_ViewportHintedPlanarSprite(key);
	if (entry != NULL) goto use_entry;

	entry = GUI_ViewportFindPlanarSprite(key->main, key->tail, &position);
	if (entry == NULL) {
		ViewportPlanarSprite *victim = NULL;
		ViewportSpriteMask *masks[4];
		int16 left[4], top[4], minX = 0, minY = 0;
		int16 maxX = mask->width, maxY = mask->height;
		int16 boundsLeft = 0, boundsTop = 0, boundsRight = 0, boundsBottom = 0;
		uint16 stride, height, groups;
		bool visible = false, outlinePending = outline;
#ifdef ATARI_ST_ONLY
		const bool cropped = false;
#else
		bool cropped = false;
#endif
		const bool copyComponent = count == 0 && blitter;
		const bool mono = Video_Atari_Mono();
		masks[0] = mask;
		left[0] = top[0] = 0;
		for (i = 0; i < count; i++) {
			const GUI_SpriteLayer *layer = &layers->layer[i];
			ViewportSpriteMask *m = GUI_ViewportSpriteMaskSlot(layer->spriteID);
			assert(m->sprite != NULL);
			masks[i + 1] = m;
			left[i + 1] = centreX + layer->offsetX - m->width / 2;
			top[i + 1] = centreY + layer->offsetY - m->height / 2;
			minX = min(minX, left[i + 1]);
			minY = min(minY, top[i + 1]);
			maxX = max(maxX, left[i + 1] + m->width);
			maxY = max(maxY, top[i + 1] + m->height);
		}
		for (i = 0; i <= count; i++) {
			const GUI_SpriteBounds *bounds = GUI_ViewportSpriteBounds(
			    i == 0 ? spriteID : layers->layer[i - 1].spriteID,
			    i == 0 ? flags : layers->layer[i - 1].flags);
			int16 l, t, r, b;

			if (bounds->left == bounds->right || bounds->top == bounds->bottom) continue;
			l = left[i] + bounds->left;
			t = top[i] + bounds->top;
			r = left[i] + bounds->right;
			b = top[i] + bounds->bottom;
			boundsLeft = visible ? min(boundsLeft, l) : l;
			boundsTop = visible ? min(boundsTop, t) : t;
			boundsRight = visible ? max(boundsRight, r) : r;
			boundsBottom = visible ? max(boundsBottom, b) : b;
			visible = true;
		}
		if (!visible) return;
		if (!blitter) minX -= (uint16)(x + minX) & 15;
		stride = (maxX - minX + 15) & ~15;
		height = maxY - minY;
#ifndef ATARI_ST_ONLY
		if (stride > VIEWPORT_PLANAR_WIDTH || height > VIEWPORT_PLANAR_HEIGHT) {
			minX = boundsLeft;
			minY = boundsTop;
			maxX = boundsRight;
			maxY = boundsBottom;
			if (!blitter) minX -= (uint16)(x + minX) & 15;
			stride = (maxX - minX + 15) & ~15;
			height = maxY - minY;
			cropped = true;
		}
#endif
		if (stride > VIEWPORT_PLANAR_WIDTH || height > VIEWPORT_PLANAR_HEIGHT) {
			Error("Planar composite %u exceeds %ux%u cache canvas (%ux%u)\n",
			    spriteID, VIEWPORT_PLANAR_WIDTH, VIEWPORT_PLANAR_HEIGHT, stride, height);
			exit(1);
		}
		if (x + boundsLeft >= VIEWPORT_PIXEL_WIDTH || x + boundsRight <= 0 || y + boundsTop >= 200 || y + boundsBottom <= 40) return;
		groups = stride >> 4;
		for (i = 0; i < VIEWPORT_PLANAR_SPRITES; i++) {
			ViewportPlanarSprite *candidate = &s_viewportPlanarSprites[i];
			if (victim == NULL || (victim->key.main != 0 &&
			    (candidate->key.main == 0 || candidate->used < victim->used))) victim = candidate;
		}
		if (victim->key.main != 0) Video_Atari_DisplayListFlush();
		entry = victim;
		for (i = 0; i <= count; i++) {
			ViewportSpriteMask *m = masks[i];
			uint16 layerID = i == 0 ? spriteID : layers->layer[i - 1].spriteID;
			int layerFlags = i == 0 ? flags : layers->layer[i - 1].flags;
			bool smoke = i != 0 && layerID >= 180 && layerID <= 182;
			bool harvest = i != 0 && layerID >= 223 && layerID <= 237;
			const uint8 *layerPalette = i == 0 ? palette :
			    ((layerFlags & DRAWSPRITE_FLAG_PAL) && !(layerFlags & DRAWSPRITE_FLAG_PAL_DEFERRED) ?
			    layers->layer[i - 1].palette : NULL);
			/* Outline the combined body and effects, but not the selection marker. */
			if (outlinePending && i != 0 && layerID == 6) {
				Video_Atari_OutlineUnit(entry->pixels, entry->masks, stride, height);
				outlinePending = false;
			}
			if (!blitter && smoke &&
			    layers->layer[i - 1].colourHouse == GUI_SPRITE_COLOUR_EMBEDDED &&
			    !(layerFlags & DRAWSPRITE_FLAG_PAL) &&
			    GUI_ViewportComposeResidentSmoke(entry, stride, height, layerID, layerFlags,
			        left[i] - minX, top[i] - minY)) continue;
			ViewportPlanarComponent *component = GUI_ViewportPlanarComponent(m, layerID,
			    i == 0 ? colourHouse : layers->layer[i - 1].colourHouse,
			    layerFlags, layerPalette, outlinePending && !smoke && !harvest);
			if (copyComponent && !cropped) {
				assert(stride == component->width && height == component->height);
				memcpy(entry->pixels, component->pixels, stride * height / 2);
				memcpy(entry->masks, component->masks, groups * height * sizeof(*entry->masks));
				Video_Atari_CompileSpriteBlitCode(&entry->blitCode, component->blitPasses);
			} else if (i == 0 && mono) {
				Video_Atari_CopyMonoSpriteBase(entry->pixels, entry->masks, stride, height,
				    component->pixels, component->masks, component->width, component->height,
				    left[i] - minX, top[i] - minY);
			} else if (cropped) {
				if (i == 0) {
					memset(entry->pixels, 0, stride * height / 2);
					memset(entry->masks, 0, groups * height * sizeof(*entry->masks));
				}
				Video_Atari_ComposePlanarSpriteClipped(entry->pixels, entry->masks, stride, height,
				    component->pixels, component->masks, component->width, component->height,
				    left[i] - minX, top[i] - minY);
			} else if (i == 0) {
				Video_Atari_CopyPlanarSpriteBase(entry->pixels, entry->masks, stride, height,
				    component->pixels, component->masks, component->width, component->height,
				    left[i] - minX, top[i] - minY);
			} else {
				Video_Atari_ComposePlanarSprite(entry->pixels, entry->masks, stride, height,
				    component->pixels, component->masks, component->width, component->height,
				    left[i] - minX, top[i] - minY);
			}
		}
		if (outlinePending) Video_Atari_OutlineUnit(entry->pixels, entry->masks, stride, height);
		if (blitter) {
			uint16 word = groups * height;
			if (count != 0 || cropped) {
				uint8 passes = Video_Atari_BuildSpriteBlitRecipe(entry->pixels, entry->masks, word);
				Video_Atari_CompileSpriteBlitCode(&entry->blitCode, passes);
			}
			Video_Atari_ExpandSpriteMasks(entry->pixels, entry->masks, entry->masks, stride, height);
			Video_Atari_BuildSpriteBlitGeometry(entry->blitGeometry, stride,
			    boundsLeft - minX, boundsRight - boundsLeft);
		}
		entry->width = stride;
		entry->height = height;
		entry->offsetX = minX;
		entry->offsetY = minY;
		entry->boundsOffsetX = boundsLeft;
		entry->boundsWidth = boundsRight - boundsLeft;
		entry->boundsOffsetY = boundsTop;
		entry->boundsHeight = boundsBottom - boundsTop;
		GUI_ViewportSetPlanarImage(entry);
		if (key->main & 0xffe00000UL) memcpy(entry->key.tail, key->tail, sizeof(key->tail));
		else memset(entry->key.tail, 0, sizeof(entry->key.tail));
		entry->key.main = key->main;
		GUI_ViewportIndexPlanarSprite(entry, position);
	}
	if (key != &temporary) key->slotHint = entry->slotHint;
use_entry:
	entry->used = s_viewportPlanarClock;
	image = &entry->image;
	x += entry->offsetX;
	y += entry->offsetY;
present:
	GUI_ViewportPresentPlanarSprite(image, x, y, highlight);
}
#endif

void GUI_DrawSpriteInternal(Screen screenID, const uint8 *sprite, int16 posX, int16 posY,
                                  uint16 windowID, int flags, va_list *ap,
                                  uint8 *target, uint16 targetWidth, uint16 targetHeight)
{
	/* variables for blur/sandworm effect */
	static const uint8 blurOffsets[8] = {1, 3, 2, 5, 4, 3, 2, 1};
	static uint16 s_blurIndex  = 0;	/* index into previous table */
	uint16 blurOffset = 1;
	uint16 blurRandomValueIncr = 0x8B55;
	uint16 blurRandomValue     = 0x51EC;

	int16  top;
	int16  bottom;
	uint16 width;
	uint16 spriteFlags;
	int16  spriteHeight;	/* number of sprite rows to draw */
	int16  tmpRowCountToDraw;
	int16  pixelCountPerRow;	/* count of pixel to draw per row */
	int16  spriteWidthZoomed;	/* spriteWidth * zoomRatioX */
	int16  spriteWidth;	/* original sprite Width */
	int16  pixelSkipStart;	/* pixel count to skip at start of row */
	int16  pixelSkipEnd;	/* pixel count to skip at end of row */
	uint8 *remap = NULL;
	int16  remapCount = 0;
	int16  distY;
	uint16 zoomRatioX = 0;	/* 8.8 fixed point, ie 0x0100 = 1x */
	uint16 zoomRatioY = 0x100;	/* 8.8 fixed point, ie 0x0100 = 1x */
	uint16 Ycounter = 0;	/* 8.8 fixed point, ie 0x0100 = 1 */
	const uint8 *spriteSave = NULL;
	int16  distX;
	const uint8 *palette = NULL;
#if !defined(ATARI_ST_ONLY) || defined(GUI_SPRITE_PREDECODE_STATS)
	uint16 spriteDecodedLength;
#endif
#ifndef ATARI_ST_ONLY
	uint8 spriteBuffer[SPRITE_DECODE_BUFFER_SIZE];	/* Format80 scratch; stock credits need up to 19841 bytes. */
#endif
	uint16 rowStride = SCREEN_WIDTH;	/* per-row pointer advance; overridden below when writing into a tightly packed scratch buffer */
#if defined(TOS) && !defined(ATARI_ST_ONLY)
	/* Private scratch rendering for direct planar UI sprites.
	 * Battlefield presentation uses the mandatory cached renderer.
	 * DRAWSPRITE_FLAG_BLUR is excluded: that mode
	 * reads already-drawn neighbouring pixels back out of the destination
	 * buffer (the sandworm blur effect), which only makes sense against
	 * the real screen, not a freshly zeroed private one.
	 * DRAWSPRITE_FLAG_NO_PLANAR_DIRECT is an explicit caller opt-out for
	 * callers that need the legacy chunky write path. Private buffer
	 * rendering bypasses planar presentation independently of this flag. */
	union {
		uint32 aligned;
		uint8 bytes[96 * 48];
	} spriteScratchStorage;
	uint8 *spriteScratch = spriteScratchStorage.bytes;
	bool toPlanar = false;
	bool batched = false;
	int16 screenX = 0, screenY = 0;
	int16 spriteHeightDraw = 0;
#endif

	uint8 *buf = NULL;
	uint8 *b = NULL;
	uint8 spritePalRemap[16];	/* sprite palette composed with the house remap */
#ifdef GUI_SPRITE_PREDECODE_STATS
	const uint8 *spriteOrigin;
#endif
	int16  count;
	int16  buf_incr;

	if (sprite == NULL) return;

#ifdef TOS
	assert((flags & DRAWSPRITE_FLAG_PAL_DEFERRED) == 0);
#endif
#ifdef GUI_SPRITE_PREDECODE_STATS
	spriteOrigin = sprite;
#endif

	/* read additional arguments according to the flags */

	if ((flags & DRAWSPRITE_FLAG_PAL) != 0) palette = va_arg(*ap, uint8*);

	/* Remap */
	if ((flags & DRAWSPRITE_FLAG_REMAP) != 0) {
		remap = va_arg(*ap, uint8*);
		remapCount = (int16)va_arg(*ap, int);
		if (remapCount == 0) flags &= ~DRAWSPRITE_FLAG_REMAP;
	}

	if ((flags & DRAWSPRITE_FLAG_BLUR) != 0) {
		s_blurIndex = (s_blurIndex + 1) % 8;
		blurOffset = blurOffsets[s_blurIndex];
		blurRandomValue = 0x0;
		blurRandomValueIncr = 0x100;
	}

	if ((flags & DRAWSPRITE_FLAG_BLURINCR) != 0) blurRandomValueIncr = (uint16)va_arg(*ap, int);

	if ((flags & DRAWSPRITE_FLAG_ZOOM) != 0) {
		zoomRatioX = (uint16)va_arg(*ap, int);
		zoomRatioY = (uint16)va_arg(*ap, int);
	}

	if (target != NULL) {
		buf = target;
		rowStride = targetWidth;
		width = targetWidth;
		top = 0;
		bottom = targetHeight;
	} else {
		width = g_widgetProperties[windowID].width << 3;
		top = g_widgetProperties[windowID].yBase;
		bottom = top + g_widgetProperties[windowID].height;

		if ((flags & DRAWSPRITE_FLAG_WIDGETPOS) != 0) {
			posY += g_widgetProperties[windowID].yBase;
		} else {
			posX -= g_widgetProperties[windowID].xBase << 3;
		}
	}

	spriteFlags = READ_LE_UINT16(sprite);
	sprite += 2;

	if ((spriteFlags & 0x1) != 0) flags |= DRAWSPRITE_FLAG_SPRITEPAL;

	spriteHeight = *sprite++;
	spriteWidth = READ_LE_UINT16(sprite);
	sprite += 5;
#if !defined(ATARI_ST_ONLY) || defined(GUI_SPRITE_PREDECODE_STATS)
	spriteDecodedLength = READ_LE_UINT16(sprite);
#endif
	sprite += 2;

	spriteWidthZoomed = spriteWidth;

	if ((flags & DRAWSPRITE_FLAG_ZOOM) != 0) {
		spriteHeight = (int16)(((int32)spriteHeight * (int32)zoomRatioY) >> 8);
		if (spriteHeight == 0) return;
		spriteWidthZoomed = (int16)(((int32)spriteWidthZoomed * (int32)zoomRatioX) >> 8);
		if (spriteWidthZoomed == 0) return;
	}

	if ((flags & DRAWSPRITE_FLAG_CENTER) != 0) {
		posX -= spriteWidthZoomed / 2;	/* posX relative to center */
		posY -= spriteHeight / 2;		/* posY relative to center */
	}

	pixelCountPerRow = spriteWidthZoomed;

	if ((spriteFlags & 0x1) != 0) {
		if ((flags & DRAWSPRITE_FLAG_PAL) == 0) palette = sprite;
		sprite += 16;
	}

#ifdef ATARI_ST_ONLY
	assert((spriteFlags & 0x2) != 0);
#else
	if ((spriteFlags & 0x2) == 0) {
		Format80_Decode(spriteBuffer, sprite, spriteDecodedLength);

		sprite = spriteBuffer;
	}
#endif

	if ((flags & DRAWSPRITE_FLAG_BOTTOMUP) == 0) {
		/* distance between top of window and top of sprite */
		distY = posY - top;
	} else {
		/* distance between bottom of window and bottom of sprite */
		distY = bottom - posY - spriteHeight;
	}

	if (distY < 0) {
		/* means the sprite begins outside the window,
		 * need to skip a few rows before drawing */
		spriteHeight += distY;
		if (spriteHeight <= 0) return;

		distY = -distY;

		while (distY > 0) {
			/* skip a row */
			spriteSave = sprite;
			count = spriteWidth;

			assert((flags & 0xFF) < 4);	/* means DRAWSPRITE_FLAG_ZOOM is forbidden */
			/* so (flags & 0xFD) equals (flags & DRAWSPRITE_FLAG_RTL) */

			while (count > 0) {
#if 1
					if (*sprite++ == 0) count -= *sprite++;
					else count--;
#else
				while (count != 0) {
					count--;
					if (*sprite++ == 0) break;
				}
				if (sprite[-1] != 0 && count == 0) break;

				count -= *sprite++ - 1;
#endif
			}

			/*buf += count * (((flags & 0xFF) == 0 || (flags & 0xFF) == 2) ? -1 : 1);*/
#if 0
			if ((flags & 0xFD) == 0) buf -= count;	/* 0xFD = 1111 1101b */
			else buf += count;
#else
			if ((flags & DRAWSPRITE_FLAG_RTL) != 0) buf += count;
			else buf -= count;
#endif

			Ycounter += zoomRatioY;
			if ((Ycounter & 0xFF00) != 0) {
				distY -= Ycounter >> 8;
				Ycounter &= 0xFF;	/* keep only fractional part */
			}
		}

		if (distY < 0) {
			sprite = spriteSave;

			Ycounter += (-distY) << 8;
		}

		if ((flags & DRAWSPRITE_FLAG_BOTTOMUP) == 0) posY = top;
	}

	if ((flags & DRAWSPRITE_FLAG_BOTTOMUP) == 0) {
		tmpRowCountToDraw = bottom - posY;	/* rows to draw */
	} else {
		tmpRowCountToDraw = posY + spriteHeight - top;	/* rows to draw */
	}

	if (tmpRowCountToDraw <= 0) return;	/* no row to draw */

	if (tmpRowCountToDraw < spriteHeight) {
		/* there are a few rows to skip at the end */
		spriteHeight = tmpRowCountToDraw;
		if ((flags & DRAWSPRITE_FLAG_BOTTOMUP) != 0) posY = top;
	}

	pixelSkipStart = 0;
	if (posX < 0) {
		/* skip pixels outside window */
		pixelCountPerRow += posX;
		pixelSkipStart = -posX;	/* pixel count to skip at row start */
		if (pixelSkipStart >= spriteWidthZoomed) return;	/* no pixel to draw */
		posX = 0;
	}

	pixelSkipEnd = 0;
	distX = width - posX;	/* distance between left of sprite and right of window */
	if (distX <= 0) return;	/* no pixel to draw */

	if (distX < pixelCountPerRow) {
		pixelCountPerRow = distX;
		pixelSkipEnd = spriteWidthZoomed - pixelSkipStart - pixelCountPerRow;	/* pixel count to skip at row end */
	}

	/* move pointer to 1st pixel of 1st row to draw */
#if defined(TOS) && !defined(ATARI_ST_ONLY)
	/* Check the actual write target, not merely the active screen:
	 * callers such as GUI_FactoryWindow_PrepareScrollList() explicitly
	 * target SCREEN_1 without ever switching the active screen away from
	 * SCREEN_0, so GFX_Screen_IsActive(SCREEN_0) would be true even though
	 * this draw has nothing to do with SCREEN_0 -- wrongly hijacking a
	 * SCREEN_1 draw into a stray write straight onto the visible planar
	 * screen (seen as leftover sidebar/build-window graphics bleeding
	 * into other screens, e.g. the CONST. YARD build panel). */
	toPlanar = target == NULL && GFX_Screen_Resolve(screenID) == SCREEN_0 && Video_Atari_CursorDirect() &&
	           (flags & (DRAWSPRITE_FLAG_BLUR | DRAWSPRITE_FLAG_NO_PLANAR_DIRECT)) == 0 &&
	           pixelCountPerRow > 0 && spriteHeight > 0 &&
	           (uint32)pixelCountPerRow * (uint32)spriteHeight <= sizeof(spriteScratchStorage.bytes);

	if (toPlanar) {
		screenX = (g_widgetProperties[windowID].xBase << 3) + posX;
		screenY = posY;
		spriteHeightDraw = spriteHeight;

		if (s_spriteBatchBuf != NULL &&
		    screenX >= s_spriteBatchOriginX && screenY >= s_spriteBatchOriginY &&
		    screenX + pixelCountPerRow <= s_spriteBatchOriginX + s_spriteBatchW &&
		    screenY + spriteHeight <= s_spriteBatchOriginY + s_spriteBatchH) {
			/* Batch mode active and this
			 * draw fits inside the batch rect: composite into the caller's
			 * shared buffer instead of the private per-call scratch buffer,
			 * and let the caller's EndBatch() do the one and only present. */
			rowStride = s_spriteBatchStride;
			buf = s_spriteBatchBuf + (uint32)(screenY - s_spriteBatchOriginY) * rowStride + (screenX - s_spriteBatchOriginX);
			batched = true;
		} else
		{
			/* Write into a small private scratch buffer instead of SCREEN_0,
			 * for the same reason as GUI_DrawChar(): SCREEN_0 is no longer
			 * reliably maintained, so a zeroed private buffer is needed to
			 * make "untouched byte" reliably mean "transparent" for
			 * Video_Atari_PresentChunkyTransparent() below. */
			memset(spriteScratch, 0, (size_t)pixelCountPerRow * spriteHeight);
			rowStride = pixelCountPerRow;
			buf = spriteScratch;
		}
		if ((flags & DRAWSPRITE_FLAG_BOTTOMUP) != 0) {
			buf += (uint32)(spriteHeightDraw - 1) * rowStride;
		}
	} else
#endif
	{
		if (target == NULL)
			buf = (uint8 *)GFX_Screen_Get_ByIndex(screenID) + (g_widgetProperties[windowID].xBase << 3);
		buf += posY * rowStride + posX;
		if ((flags & DRAWSPRITE_FLAG_BOTTOMUP) != 0) {
			buf += (spriteHeight - 1) * rowStride;
		}
	}

	if ((flags & DRAWSPRITE_FLAG_RTL) != 0) {
		/* XCHG pixelSkipStart, pixelSkipEnd */
		uint16 tmp = pixelSkipStart;
		pixelSkipStart = pixelSkipEnd;
		pixelSkipEnd = tmp;
		buf += pixelCountPerRow - 1;
		buf_incr = -1;
	} else {
		buf_incr = 1;
	}

	b = buf;

	if ((flags & DRAWSPRITE_FLAG_ZOOM) != 0) {
		pixelSkipEnd = 0;
		pixelSkipStart = (pixelSkipStart << 8) / zoomRatioX;
	}

	assert((flags & 0xFF) < 4);

	/* ENHANCEMENT -- Compose the sprite palette with the house remap table.
	 *
	 * The REMAP|SPRITEPAL path cost 108.10 cycles per opaque pixel, its two
	 * dependent lookups (MOVE.B (A3,D2.L) 16, AND.L 16, MOVE.B (A2,D2.L) 20)
	 * converting a stored index into a screen colour. That conversion is
	 * constant for a given sprite and remap table, and the stored index is
	 * only 0..15 because a sprite palette is 16 bytes, so the whole of
	 * rm[pal[v]] collapses into one 16-byte table built once per call. The
	 * draw then takes the SPRITEPAL path, measured at 52.09 cycles/pixel.
	 *
	 * This deliberately leaves the RLE stream untouched. Pre-decoding
	 * sprites to byte-per-pixel was considered and rejected: `0` introduces
	 * a run of transparent pixels, unit sprites are small and sparse (64
	 * pixels in 50 bytes is typical), and flattening them would replace
	 * per-run skipping with a per-pixel test. The same mistake measured a
	 * real regression in GFX_DrawTile's transparent loop.
	 *
	 * 16 entries is cheap against the opaque pixels per call this path
	 * averages, and it cannot corrupt the stream because only the lookup
	 * changes, never the data. */
	if ((flags & (DRAWSPRITE_FLAG_REMAP | DRAWSPRITE_FLAG_SPRITEPAL))
	     == (DRAWSPRITE_FLAG_REMAP | DRAWSPRITE_FLAG_SPRITEPAL)
	    && (flags & DRAWSPRITE_FLAG_BLUR) == 0
	    && palette != NULL && remap != NULL) {
		int16 i;

		for (i = 0; i < 16; i++) {
			unsigned t = palette[i];
			int16 r;

			for (r = 0; r < remapCount; r++) t = remap[t];
			spritePalRemap[i] = (uint8)t;
		}
		palette = spritePalRemap;
		flags &= ~DRAWSPRITE_FLAG_REMAP;
	}

#ifdef GUI_SPRITE_PREDECODE_STATS
	GUI_Sprite_Stats_Record(spriteOrigin, flags, remap, spriteWidth, spriteHeight,
	                        spriteDecodedLength);
#endif

	if (target == NULL) {
		GFX_Screen_SetDirtySource(DIRTY_SRC_SPRITE);
#if defined(TOS) && !defined(ATARI_ST_ONLY)
		if (!toPlanar)
#endif
		GFX_Screen_SetDirty(screenID,
		                   (g_widgetProperties[windowID].xBase << 3) + posX,
		                   posY,
		                   (g_widgetProperties[windowID].xBase << 3) + posX + pixelCountPerRow,
		                   posY + spriteHeight);
	}

	do {
		/* drawing loop */
		if ((Ycounter & 0xFF00) == 0) {
			while (true) {
				Ycounter += zoomRatioY;

				if ((Ycounter & 0xFF00) != 0) break;
				count = spriteWidth;

				while (count > 0) {
#if 1
					if (*sprite++ == 0) count -= *sprite++;
					else count--;
#else
					while (count != 0) {
						count--;
						if (*sprite++ == 0) break;
					}
					if (sprite[-1] != 0 && count == 0) break;

					count -= *sprite++ - 1;
#endif
				}

#if 0
				if ((flags & 0xFD) == 0) buf -= count;
				else buf += count;
#else
				if ((flags & DRAWSPRITE_FLAG_RTL) != 0) buf += count;
				else buf -= count;
#endif
			}
			spriteSave = sprite;
		}

		count = pixelSkipStart;

		while (count > 0) {
#if 1
			if (*sprite++ == 0) count -= *sprite++;
			else count--;
#else
			while (count != 0) {
				count--;
				if (*sprite++ == 0) break;
			}
			if (sprite[-1] != 0 && count == 0) break;

			count -= *sprite++ - 1;
#endif
		}

#if 0
		if ((flags & 0xFD) == 0) buf -= count;
		else buf += count;
#else
		if ((flags & DRAWSPRITE_FLAG_RTL) != 0) buf += count;
		else buf -= count;
#endif

		if (spriteWidth != 0) {
			count += pixelCountPerRow;

			assert((flags & 0xF00) < 0x800);
			switch (flags & 0xF00) {
				case 0:
					/* ENHANCEMENT -- This is by far the hottest sprite loop
					 * (35% of GUI_DrawSprite, 5% of all cycles in an m68000
					 * profile). GUI_DrawSprite is a large va_arg function and
					 * the compiler spills buf_incr to the stack, so the 68000
					 * reloaded the increment from (A7,d16) - an 18 cycle
					 * access - for every single opaque pixel. Hoisting the
					 * pointer and count into locals and specialising on the
					 * fixed direction lets both stay in registers. */
					if ((flags & DRAWSPRITE_FLAG_RTL) != 0) {
						uint8 *d = buf;
						int16 n = count;

						while (n > 0) {
							uint8 v = *sprite++;
							if (v == 0) {
								v = *sprite++; /* run length encoding of transparent pixels */
								d -= v;
								n -= v;
							} else {
								*d-- = v;
								n--;
							}
						}
						buf = d;
						count = n;
					} else {
						/* ENHANCEMENT -- Bound the loop by a pointer rather
						 * than a separate counter. GCC emitted 7 instructions
						 * (~60 cycles) per opaque pixel for the counter form:
						 * it kept a redundant TST.W after a SUBQ that had
						 * already set the flags, and used a BLE.W with a
						 * 16-bit displacement for a branch of a few bytes.
						 * Comparing against `end` folds the loop test into a
						 * single compare-and-branch.
						 *
						 * This must stay inline: the profile shows only ~9.2
						 * opaque pixels per execution, so an out-of-line
						 * helper cannot amortise even a minimal ~200 cycle
						 * call sequence. */
						const uint8 *s = sprite;
						uint8 *d = buf;
						uint8 *end = buf + count;

						/* Written as a rotated do/while so the loop-closing
						 * test is a single backward conditional branch. The
						 * equivalent while() form made GCC emit a forward
						 * Bcc.W out of the loop plus an unconditional BRA
						 * back, 22 cycles of branching per pixel. */
						if (d < end) {
							do {
								uint8 v = *s++;
								/* Opaque is the common case (~88% of bytes),
								 * so it is written first to keep it the
								 * fall-through path. */
								if (v != 0) {
									*d++ = v;
								} else {
									/* run length encoding of transparent pixels */
									d += *s++;
								}
							} while (d < end);
						}
						sprite = s;
						buf = d;
						count = (int16)(end - d);
					}
					break;

				case (DRAWSPRITE_FLAG_REMAP):	/* remap */
					while (count > 0) {
						uint8 v = *sprite++;
						if (v == 0) {
							v = *sprite++; /* run length encoding of transparent pixels */
							if ((flags & DRAWSPRITE_FLAG_RTL) != 0) buf -= v;
							else buf += v;
							count -= v;
						} else {
							int16 i;
							for(i = 0; i < remapCount; i++) v = remap[v];
							*buf = v;
							buf += buf_incr;
							count--;
						}
					}
					break;

				case (DRAWSPRITE_FLAG_BLUR):	/* blur/Sandworm effect */
					while (count > 0) {
						uint8 v = *sprite++;
						if (v == 0) {
							v = *sprite++; /* run length encoding of transparent pixels */
							if ((flags & DRAWSPRITE_FLAG_RTL) != 0) buf -= v;
							else buf += v;
							count -= v;
						} else {
							blurRandomValue += blurRandomValueIncr;

							if ((blurRandomValue & 0xFF00) == 0) {
								*buf = v;
							} else {
								blurRandomValue &= 0xFF;
								*buf = buf[blurOffset];
							}
							buf += buf_incr;
							count--;
						}
					}
					break;

				case (DRAWSPRITE_FLAG_REMAP | DRAWSPRITE_FLAG_BLUR):
				case (DRAWSPRITE_FLAG_REMAP | DRAWSPRITE_FLAG_BLUR | DRAWSPRITE_FLAG_SPRITEPAL):
					/* remap + blur ? (+ has house colors) */
					while (count > 0) {
						uint8 v = *sprite++;
						if (v == 0) {
							v = *sprite++; /* run length encoding of transparent pixels */
							if ((flags & DRAWSPRITE_FLAG_RTL) != 0) buf -= v;
							else buf += v;
							count -= v;
						} else {
							int16 i;
							v = *buf;
							for(i = 0; i < remapCount; i++) v = remap[v];
							*buf = v;
							buf += buf_incr;
							count--;
						}
					}
					break;

				case (DRAWSPRITE_FLAG_SPRITEPAL):	/* sprite has palette */
					while (count > 0) {
						uint8 v = *sprite++;
						if (v == 0) {
							v = *sprite++; /* run length encoding of transparent pixels */
							if ((flags & DRAWSPRITE_FLAG_RTL) != 0) buf -= v;
							else buf += v;
							count -= v;
						} else {
							*buf = palette[v];
							buf += buf_incr;
							count--;
						}
					}
					break;

				case (DRAWSPRITE_FLAG_REMAP | DRAWSPRITE_FLAG_SPRITEPAL):
					/* remap +  sprite has palette */
					/* ENHANCEMENT -- 176 cycles per opaque pixel on m68000,
					 * the most expensive sprite path and the one that grows
					 * late-game (house-coloured units). Four separate costs
					 * were measured in the profile, all removable:
					 *  - `v` is a uint8 promoted to int for the array index,
					 *    so GCC emitted AND.L #$ff twice (1.8M cycles each)
					 *    to re-zero-extend a value already known to be a byte
					 *  - remapCount is 1 in every observed call, yet the
					 *    generic for() paid TST/BLE/SUBA/ADDQ/CMP/BNE per
					 *    pixel (4.5M cycles) to run its body exactly once
					 *  - palette and buf_incr were re-read from the stack
					 *    every pixel (3.8M cycles); this function is a large
					 *    va_arg routine, so the register allocator spills
					 * Holding the pixel and the intermediate lookup in
					 * `unsigned` rather than `uint8` is what removes the
					 * masking: GCC then knows the upper bits are already
					 * clear and drops both AND.L instructions. */
					{
						const uint8 *s = sprite;
						const uint8 *pal = palette;
						const uint8 *rm = remap;
						uint8 *d = buf;
						int16 n = count;
						int16 incr = buf_incr;

						if (remapCount == 1) {
							unsigned t;

							while (n > 0) {
								unsigned v = *s++;
								if (v == 0) {
									v = *s++; /* run length encoding of transparent pixels */
									d += (int16)(incr * (int16)v);
									n -= v;
								} else {
									t = pal[v];
									*d = rm[t];
									d += incr;
									n--;
								}
							}
						} else {
							while (n > 0) {
								unsigned v = *s++;
								if (v == 0) {
									v = *s++; /* run length encoding of transparent pixels */
									d += (int16)(incr * (int16)v);
									n -= v;
								} else {
									int16 i;
									unsigned t = pal[v];
									for (i = 0; i < remapCount; i++) t = rm[t];
									*d = (uint8)t;
									d += incr;
									n--;
								}
							}
						}
						sprite = s;
						buf = d;
						count = n;
					}
					break;

				case (DRAWSPRITE_FLAG_BLUR | DRAWSPRITE_FLAG_SPRITEPAL):
					/* blur/sandworm effect + sprite has palette */
					while (count > 0) {
						uint8 v = *sprite++;
						if (v == 0) {
							v = *sprite++; /* run length encoding of transparent pixels */
							if ((flags & DRAWSPRITE_FLAG_RTL) != 0) buf -= v;
							else buf += v;
							count -= v;
						} else {
							blurRandomValue += blurRandomValueIncr;

							if ((blurRandomValue & 0xFF00) == 0) {
								*buf = palette[v];
							} else {
								blurRandomValue &= 0x00FF;
								*buf = buf[blurOffset];
							}
							buf += buf_incr;
							count--;
						}
					}
					break;
			}

			count += pixelSkipEnd;
			if (count != 0) {
				while (count > 0) {
#if 1
					if (*sprite++ == 0) count -= *sprite++;
					else count--;
#else
					while (count != 0) {
						count--;
						if (*sprite++ == 0) break;
					}
					if (sprite[-1] != 0 && count == 0) break;

					count -= *sprite++ - 1;
#endif
				}

#if 0
				if ((flags & 0xFD) == 0) buf -= count;
				else buf += count;
#else
				if ((flags & DRAWSPRITE_FLAG_RTL) != 0) buf += count;
				else buf -= count;
#endif
			}
		}

		if ((flags & DRAWSPRITE_FLAG_BOTTOMUP) != 0)	b -= rowStride;
		else b += rowStride;
		buf = b;

		Ycounter -= 0x100;
		if ((Ycounter & 0xFF00) != 0) sprite = spriteSave;
	} while (--spriteHeight > 0);
#if defined(TOS) && !defined(ATARI_ST_ONLY)
	if (batched) return;
	if (toPlanar) {
		Video_Atari_PresentChunkyTransparent(spriteScratch, rowStride,
		                                     screenX, screenY, rowStride, spriteHeightDraw);
	}
#endif
}

/**
 * Updates the score.
 * @param score The base score.
 * @param harvestedAllied Pointer to the total amount of spice harvested by allies.
 * @param harvestedEnemy Pointer to the total amount of spice harvested by enemies.
 * @param houseID The houseID of the player.
 */
static uint16 Update_Score(int16 score, uint16 *harvestedAllied, uint16 *harvestedEnemy, uint8 houseID)
{
	PoolFindStruct find;
	uint16 targetTime;
	uint16 sumHarvestedAllied = 0;
	uint16 sumHarvestedEnnemy = 0;
	uint32 tmp;

	if (score < 0) score = 0;

	find.houseID = houseID;
	find.type    = 0xFFFF;
	find.index   = 0xFFFF;

	while (true) {
		Structure *s;

		s = Structure_Find(&find);
		if (s == NULL) break;
		if (s->o.type == STRUCTURE_SLAB_1x1 || s->o.type == STRUCTURE_SLAB_2x2 || s->o.type == STRUCTURE_WALL) continue;

		score += g_table_structureInfo[s->o.type].o.buildCredits / 100;
	}

	g_validateStrictIfZero++;

	find.houseID = HOUSE_INVALID;
	find.type    = UNIT_HARVESTER;
	find.index   = 0xFFFF;

	while (true) {
		Unit *u;

		u = Unit_Find(&find);
		if (u == NULL) break;

		if (House_AreAllied(Unit_GetHouseID(u), g_playerHouseID)) {
			sumHarvestedAllied += u->amount * 7;
		} else {
			sumHarvestedEnnemy += u->amount * 7;
		}
	}

	g_validateStrictIfZero--;

	tmp = *harvestedEnemy + sumHarvestedEnnemy;
	*harvestedEnemy = (tmp > 65000) ? 65000 : (tmp & 0xFFFF);

	tmp = *harvestedAllied + sumHarvestedAllied;
	*harvestedAllied = (tmp > 65000) ? 65000 : (tmp & 0xFFFF);

	score += House_Get_ByIndex(houseID)->credits / 100;

	if (score < 0) score = 0;

	targetTime = g_campaignID * 45;

	if (s_ticksPlayed < targetTime) {
		score += targetTime - s_ticksPlayed;
	}

	return score;
}

/**
 * Draws a string on a filled rectangle.
 * @param string The string to draw.
 * @param top The most top position where to draw the string.
 */
static void GUI_DrawTextOnFilledRectangle(const char *string, uint16 top)
{
	uint16 halfWidth;

	GUI_DrawText_Wrapper(NULL, 0, 0, 0, 0, 0x121);

	halfWidth = (Font_GetStringWidth(string) / 2) + 4;

	GUI_DrawFilledRectangle(SCREEN_WIDTH / 2 - halfWidth, top, SCREEN_WIDTH / 2 + halfWidth, top + 6, 116);
	GUI_DrawText_Wrapper(string, SCREEN_WIDTH / 2, top, 0xF, 0, 0x121);
}

static uint16 GCC_OPTIMIZE_SIZE GUI_HallOfFame_GetRank(uint16 score)
{
	uint8 i;

	for (i = 0; i < lengthof(_rankScores); i++) {
		if (_rankScores[i].score > score) break;
	}

	return min(i, lengthof(_rankScores) - 1);
}

#ifdef TOS
static bool GUI_Screen_FadeInInternal(uint16 xSrc, uint16 ySrc, uint16 xDst, uint16 yDst,
    uint16 width, uint16 height, Screen screenSrc, Screen screenDst,
    void *planarWSA, const uint16 *planarPage, uint16 cellUnits);

static void GCC_OPTIMIZE_SIZE GUI_EndStats_RevealPlanarRank(const char *rank)
{
	enum { X = 80, Y = 49, WIDTH = 160, HEIGHT = 12, STRIDE = SCREEN_WIDTH / 4 };
	uint16 pixels[STRIDE * HEIGHT] = {0};
	GUITextState text;
	uint16 stride = s_planarTargetStride, rows = s_planarTargetRows;
	uint16 *live = Video_Atari_LiveBegin(X, Y, WIDTH, HEIGHT);

	Video_Atari_CopyPlanar(pixels, STRIDE, X, 0, live, STRIDE, 0, 0, WIDTH, HEIGHT);
	Video_Atari_LiveEnd(X, Y, WIDTH, HEIGHT);

	GUI_TextState_Get(&text);
	s_planarTarget = pixels;
	s_planarTargetStride = STRIDE;
	s_planarTargetRows = HEIGHT;
	GUI_DrawText_Wrapper(rank, SCREEN_WIDTH / 2, 0, 6, 0, 0x122);
	GUI_TextState_Set(&text);
	s_planarTargetStride = stride;
	s_planarTargetRows = rows;

	if (!GUI_Screen_FadeInInternal(X / 8, 0, X / 8, Y, WIDTH / 8, HEIGHT,
	        SCREEN_0, SCREEN_0, NULL, pixels, 1))
		GUI_Atari_ArtworkError("Cannot display the planar mission rank.", NULL);
}
#endif

static void GCC_OPTIMIZE_SIZE GUI_HallOfFame_DrawRank(uint16 score, bool fadeIn)
{
	const char *rank = String_Get_ByIndex(_rankScores[GUI_HallOfFame_GetRank(score)].rankString);
#ifdef TOS
	if (fadeIn && GFX_Screen_IsActive(SCREEN_0) && Video_Atari_CursorDirect()) {
		GUI_EndStats_RevealPlanarRank(rank);
		return;
	}
#endif
	GUI_DrawText_Wrapper(rank, SCREEN_WIDTH / 2, 49, 6, 0, 0x122);

	if (!fadeIn) return;

	GUI_Screen_FadeIn(10, 49, 10, 49, 20, 12, SCREEN_1, SCREEN_0);
}

static bool GCC_OPTIMIZE_SIZE GUI_HallOfFame_PulseEnabled(void)
{
#ifdef TOS
	return !Video_Atari_CursorDirect();
#else
	return true;
#endif
}

#ifdef TOS
static void GUI_CopyPlanarTrim(uint16 *page, bool mono, uint16 sx, uint16 sy,
    uint16 dx, uint16 dy, uint16 width, uint16 height);
#endif

static void GCC_OPTIMIZE_SIZE GUI_HallOfFame_DrawBackground(uint16 score, bool hallOfFame, Screen target)
{
	Screen oldScreenID;
	uint16 leftSrc, rightSrc;

	oldScreenID = GFX_Screen_SetActive(target);
	leftSrc = g_playerHouseID <= HOUSE_ORDOS ? 1 + g_playerHouseID * 7 : 1;
	rightSrc = g_playerHouseID <= HOUSE_ORDOS ? leftSrc : 8;
#ifdef TOS
	if (target == SCREEN_0) {
		bool mono = Video_Atari_Mono();
		uint16 *page = Video_Atari_LiveBegin(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
		bool loaded = AtariCPS_Load("FAME.CPS", 0, page, NULL, NULL);
		if (loaded) {
			/* All offsets preserve the installed dither phase in both modes. */
			GUI_CopyPlanarTrim(page, mono, leftSrc, 136, 0, 8, 7, 56);
			GUI_CopyPlanarTrim(page, mono, rightSrc, 136, 33, 8, 7, 56);
		}
		Video_Atari_LiveEnd(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
		if (!loaded) GUI_Atari_ArtworkError("Missing or unusable artwork: ", "FAME.CPS");
	} else
#endif
	{
		Sprites_LoadImage("FAME.CPS", SCREEN_1, g_palette_998A);
		GUI_Screen_Copy(leftSrc, 136, 0, 8, 7, 56, SCREEN_1, SCREEN_1);
		GUI_Screen_Copy(rightSrc, 136, 33, 8, 7, 56, SCREEN_1, SCREEN_1);
	}

	GUI_DrawFilledRectangle(8, 136, 175, 191, 116);

	if (hallOfFame) {
		GUI_DrawFilledRectangle(8, 80, 311, 191, 116);
		if (score != 0xFFFF) GUI_HallOfFame_DrawRank(score, false);
#ifdef TOS
	} else if (target == SCREEN_0) {
		bool mono = Video_Atari_Mono();
		uint16 *page = Video_Atari_LiveBegin(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
		GUI_CopyPlanarTrim(page, mono, 1, 80, 1, 116, 38, 36);
		if (g_scenarioID != 1) GUI_CopyPlanarTrim(page, mono, 1, 80, 1, 152, 38, 36);
		Video_Atari_LiveEnd(0, 80, SCREEN_WIDTH, 108);
#endif
	} else {
		GFX_Screen_Copy2(8, 80, 8, 116, 304, 36, SCREEN_1, SCREEN_1, false);
		if (g_scenarioID != 1) GFX_Screen_Copy2(8, 80, 8, 152, 304, 36, SCREEN_1, SCREEN_1, false);
	}

	if (score != 0xFFFF) {
		char buffer[64];
		snprintf(buffer, sizeof(buffer), String_Get_ByIndex(STR_TIME_DH_DM), s_ticksPlayed / 60, s_ticksPlayed % 60);

		if (s_ticksPlayed < 60) {
			char *hours = strchr(buffer, '0');
			while (*hours != ' ') memmove(hours, hours + 1, strlen(hours));
		}

		/* "Score: %d" */
		GUI_DrawText_Wrapper(String_Get_ByIndex(STR_SCORE_D), 72, 15, 15, 0, 0x22, score);
		GUI_DrawText_Wrapper(buffer, 248, 15, 15, 0, 0x222);
		/* "You have attained the rank of" */
		GUI_DrawText_Wrapper(String_Get_ByIndex(STR_YOU_HAVE_ATTAINED_THE_RANK_OF), SCREEN_WIDTH / 2, 38, 15, 0, 0x122);
	} else {
		/* "Hall of Fame" */
		GUI_DrawText_Wrapper(String_Get_ByIndex(STR_HALL_OF_FAME2), SCREEN_WIDTH / 2, 15, 15, 0, 0x122);
	}

	if (GUI_HallOfFame_PulseEnabled()) {
		uint16 colour = g_playerHouseID == HOUSE_HARKONNEN ? 149 : g_playerHouseID == HOUSE_ORDOS ? 181 : 165;
		uint16 channel = g_playerHouseID == HOUSE_HARKONNEN ? 0 : g_playerHouseID == HOUSE_ORDOS ? 1 : 2;

		s_palette1_houseColour = g_palette1 + 255 * 3;
		memcpy(s_palette1_houseColour, g_palette1 + colour * 3, 3);
		s_palette1_houseColour += channel;

		if (!hallOfFame) GUI_HallOfFame_Tick();
	}

	GFX_Screen_SetActive(oldScreenID);
}

static void GCC_OPTIMIZE_SIZE GUI_EndStats_Sleep(uint16 delay)
{
	for (g_timerTimeout = delay; g_timerTimeout != 0; sleepIdle()) {
		GUI_HallOfFame_Tick();
	}
}

/**
 * Shows the stats at end of scenario.
 * @param killedAllied The amount of destroyed allied units.
 * @param killedEnemy The amount of destroyed enemy units.
 * @param destroyedAllied The amount of destroyed allied structures.
 * @param destroyedEnemy The amount of destroyed enemy structures.
 * @param harvestedAllied The amount of spice harvested by allies.
 * @param harvestedEnemy The amount of spice harvested by enemies.
 * @param score The base score.
 * @param houseID The houseID of the player.
 */
void GCC_OPTIMIZE_SIZE GUI_EndStats_Show(uint16 killedAllied, uint16 killedEnemy, uint16 destroyedAllied, uint16 destroyedEnemy, uint16 harvestedAllied, uint16 harvestedEnemy, int16 score, uint8 houseID)
{
	Screen target = SCREEN_1;
	Screen oldScreenID;
	uint16 statsBoxCount;
	uint16 textLeft;	/* text left position */
	uint16 statsBarWidth;	/* available width to draw the score bars */
	struct { uint16 value; uint16 increment; } scores[3][2];
	uint16 i;

	s_ticksPlayed = ((g_timerGame - g_tickScenarioStart) / 3600) + 1;

	score = Update_Score(score, &harvestedAllied, &harvestedEnemy, houseID);

	/* 1st scenario doesn't have the "Building destroyed" stats */
	statsBoxCount = (g_scenarioID == 1) ? 2 : 3;

	GUI_Mouse_Hide_Safe();

	GUI_ChangeSelectionType(SELECTIONTYPE_MENTAT);

#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		if (!Video_Atari_PresentEnter())
			GUI_Atari_ArtworkError("Cannot prepare the planar mission statistics.", NULL);
		if (!Video_Atari_Mono()) GUI_SetPaletteAnimated(g_palette2, 15);
		Video_Atari_PresentPalette(g_palette1);
		target = SCREEN_0;
	}
#endif
	oldScreenID = GFX_Screen_SetActive(target);

	GUI_HallOfFame_DrawBackground(score, false, target);

	GUI_DrawTextOnFilledRectangle(String_Get_ByIndex(STR_SPICE_HARVESTED_BY), 83);
	GUI_DrawTextOnFilledRectangle(String_Get_ByIndex(STR_UNITS_DESTROYED_BY), 119);
	if (g_scenarioID != 1) GUI_DrawTextOnFilledRectangle(String_Get_ByIndex(STR_BUILDINGS_DESTROYED_BY), 155);

	textLeft = 19 + max(Font_GetStringWidth(String_Get_ByIndex(STR_YOU)), Font_GetStringWidth(String_Get_ByIndex(STR_ENEMY)));
	statsBarWidth = 261 - textLeft;

	for (i = 0; i < statsBoxCount; i++) {
		GUI_DrawText_Wrapper(String_Get_ByIndex(STR_YOU), textLeft - 4,  92 + (i * 36), 0xF, 0, 0x221);
		GUI_DrawText_Wrapper(String_Get_ByIndex(STR_ENEMY), textLeft - 4, 101 + (i * 36), 0xF, 0, 0x221);
	}

	Music_Play(17 + Tools_RandomLCG_Range(0, 5));

#ifdef TOS
	if (target == SCREEN_0) {
		GUI_SetPaletteAnimated(g_palette1, 15);
		Video_Atari_PresentLeave();
	} else
#endif
		GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, SCREEN_HEIGHT, SCREEN_1, SCREEN_0);

	Input_History_Clear();

	scores[0][0].value = harvestedAllied;
	scores[0][1].value = harvestedEnemy;
	scores[1][0].value = killedEnemy;
	scores[1][1].value = killedAllied;
	scores[2][0].value = destroyedEnemy;
	scores[2][1].value = destroyedAllied;

	for (i = 0; i < statsBoxCount; i++) {
		uint16 scoreIncrement;

		/* You */
		if (scores[i][0].value > 65000) scores[i][0].value = 65000;
		/* Enemy */
		if (scores[i][1].value > 65000) scores[i][1].value = 65000;

		scoreIncrement = 1 + (max(scores[i][0].value, scores[i][1].value) / statsBarWidth);

		scores[i][0].increment = scoreIncrement;
		scores[i][1].increment = scoreIncrement;
	}

	GUI_EndStats_Sleep(45);
	GUI_HallOfFame_DrawRank(score, true);
	GUI_EndStats_Sleep(45);

	for (i = 0; i < statsBoxCount; i++) {
		uint16 j;

		GUI_HallOfFame_Tick();

		for (j = 0; j < 2; j++) {	/* 0 : You, 1 : Enemy */
			uint8 colour;
			uint16 posX;
			uint16 posY;
			uint16 score;

			GUI_HallOfFame_Tick();

			colour = (j == 0) ? 255 : 209;
#ifdef TOS
			if (j == 0 && !GUI_HallOfFame_PulseEnabled()) {
				/* Use existing bright inks instead of changing a global palette slot. */
				if (Video_Atari_Mono()) colour = 15;
				else if (g_playerHouseID == HOUSE_HARKONNEN) colour = 144;
				else if (g_playerHouseID == HOUSE_ORDOS) colour = 176;
				else colour = 168;
			}
#endif
			posX = textLeft;
			posY = 93 + (i * 36) + (j * 9);

			for (score = 0; score < scores[i][j].value; score += scores[i][j].increment) {
				GUI_DrawFilledRectangle(271, posY, 303, posY + 5, 226);
				GUI_DrawText_Wrapper("%u", 287, posY - 1, 0x14, 0, 0x121, score);

				GUI_HallOfFame_Tick();

				g_timerTimeout = 1;

				GUI_DrawLine(posX, posY, posX, posY + 5, colour);

				posX++;

				GUI_DrawLine(posX, posY + 1, posX, posY + 6, 12);	/* shadow */

				if (target == SCREEN_1)
					GFX_Screen_Copy2(textLeft, posY, textLeft, posY, 304, 7, SCREEN_1, SCREEN_0, false);

				Driver_Sound_Play(52, 0xFF);

				GUI_EndStats_Sleep(g_timerTimeout);
			}

			GUI_DrawFilledRectangle(271, posY, 303, posY + 5, 226);
			GUI_DrawText_Wrapper("%u", 287, posY - 1, 0xF, 0, 0x121, scores[i][j].value);

			if (target == SCREEN_1)
				GFX_Screen_Copy2(textLeft, posY, textLeft, posY, 304, 7, SCREEN_1, SCREEN_0, false);

			Driver_Sound_Play(38, 0xFF);

			GUI_EndStats_Sleep(12);
		}

		GUI_EndStats_Sleep(60);
	}

	GUI_Mouse_Show_Safe();

	Input_History_Clear();

	for (;; sleepIdle()) {
		GUI_HallOfFame_Tick();
		if (Input_Keyboard_NextKey() != 0) break;
	}

	Input_History_Clear();

	GUI_HallOfFame_Show(score);

	if (GUI_HallOfFame_PulseEnabled()) memset(g_palette1 + 255 * 3, 0, 3);

	GFX_Screen_SetActive(oldScreenID);

	Driver_Music_FadeOut();
}

#ifdef TOS
static void GUI_PresentHouseQuestion(const char *source, HouseType houseID)
{
	enum { STRIDE = SCREEN_WIDTH / 4, COMMON_WIDTH = 208, BANNER_WIDTH = 312, ROWS = 24 };
	uint16 *page = (uint16 *)Video_Atari_BorrowModalScratch();
	bool shown;

	if (page == NULL) GUI_Atari_ArtworkError("House confirmation staging page unavailable.", NULL);
	if (!AtariCPS_Load(source, 0, page, NULL, NULL)) {
		Video_Atari_ReleaseModalScratch();
		GUI_Atari_ArtworkError("Missing or unusable artwork: ", source);
	}

	/* Copy a whole final group in scratch; publish only the original 312 pixels. */
	Video_Atari_CopyPlanar(page, STRIDE, COMMON_WIDTH, 0,
	    page, STRIDE, 0, ROWS * (houseID + 1), SCREEN_WIDTH - COMMON_WIDTH, ROWS);
	shown = Video_Atari_PresentPlanarRect(page, STRIDE * sizeof(*page), 0, 0, BANNER_WIDTH, ROWS);
	Video_Atari_ReleaseModalScratch();
	if (!shown) GUI_Atari_ArtworkError("Cannot display house confirmation artwork.", NULL);
}
#endif

/**
 * Show pick house screen.
 */
uint8 GUI_PickHouse(void)
{
	Screen oldScreenID;
	Widget *w = NULL;
	uint8 palette[3 * 256];
	uint16 i;
	HouseType houseID;

	houseID = HOUSE_MERCENARY;

	memset(palette, 0, 256 * 3);

	Driver_Voice_Play(NULL, 0xFF);

	Voice_LoadVoices(5);

	for (;; sleepIdle()) {
		uint16 yes_no;

		for (i = 0; i < 3; i++) {
			static const uint8 l_houses[3][3] = {
				/* x, y, shortcut */
				{ 16, 56, 31 }, /* A */
				{ 112, 56, 25 }, /* O */
				{ 208, 56, 36 }, /* H */
			};
			Widget *w2;

			w2 = GUI_Widget_Allocate(i + 1, l_houses[i][2], l_houses[i][0], l_houses[i][1], 0xFFFF, 0);

			memset(&w2->flags, 0, sizeof(w2->flags));
			w2->flags.loseSelect = true;
			w2->flags.buttonFilterLeft = 1;
			w2->flags.buttonFilterRight = 1;
			w2->width  = 96;
			w2->height = 104;

			w = GUI_Widget_Link(w, w2);
		}

		{
			const char *source = File_Exists("HERALD.CPS") ? "HERALD.CPS" : String_GenerateFilename("HERALD");

#ifdef TOS
			if (Video_Atari_CursorDirect()) {
				GUI_Mouse_Hide_Safe();
				GUI_Atari_PresentArtwork(source, 15);
			}
#ifndef ATARI_ST_ONLY
			else
#endif
#endif
#ifndef ATARI_ST_ONLY
			{
				Sprites_LoadImage(source, SCREEN_1, NULL);
				GUI_Mouse_Hide_Safe();
				GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, SCREEN_HEIGHT, SCREEN_1, SCREEN_0);
				GUI_SetPaletteAnimated(g_palette1, 15);
			}
#endif
		}
		GUI_Mouse_Show_Safe();

		for (houseID = HOUSE_INVALID; houseID == HOUSE_INVALID; sleepIdle()) {
			uint16 key = GUI_Widget_HandleEvents(w);

			GUI_PaletteAnimate();

			if ((key & 0x800) != 0) key = 0;

			switch (key) {
				case 0x8001: houseID = HOUSE_ATREIDES; break;
				case 0x8002: houseID = HOUSE_ORDOS; break;
				case 0x8003: houseID = HOUSE_HARKONNEN; break;
				default: break;
			}
		}

		GUI_Mouse_Hide_Safe();

		if (g_enableVoices != 0) {
#ifdef ATARI_ST_ONLY
			Voice_PreloadFeedback(houseID + 62, houseID);
#endif
			Sound_Output_Feedback(houseID + 62);

			while (Sound_StartSpeech()) sleepIdle();
#ifdef ATARI_ST_ONLY
			Voice_UnloadVoices();
#endif
		}

		while (w != NULL) {
			Widget *next = w->next;

			free(w);

			w = next;
		}

		GUI_SetPaletteAnimated(palette, 15);

		if (g_debugSkipDialogs || g_debugScenario) {
			Debug("Skipping House selection confirmation.\n");
			break;
		}

#ifdef ATARI_ST_ONLY
		Sprites_Init();
		/* The confirmation is narrated by the Mercenary Mentat. */
		if (!Sprites_LoadMentat(HOUSE_MERCENARY))
			GUI_Atari_ArtworkError("Cannot load house confirmation sprites. See error.log.", NULL);
#endif
		w = GUI_Widget_Link(w, GUI_Widget_Allocate(1, GUI_Widget_GetShortcut(String_Get_ByIndex(STR_YES)[0]), 168, 168, 373, 0));
		w = GUI_Widget_Link(w, GUI_Widget_Allocate(2, GUI_Widget_GetShortcut(String_Get_ByIndex(STR_NO)[0]), 240, 168, 375, 0));

		g_playerHouseID = HOUSE_MERCENARY;

		oldScreenID = GFX_Screen_SetActive(SCREEN_0);

		GUI_Mouse_Show_Safe();

		strncpy(g_readBuffer, String_Get_ByIndex(STR_HOUSE_HARKONNENFROM_THE_DARK_WORLD_OF_GIEDI_PRIME_THE_SAVAGE_HOUSE_HARKONNEN_HAS_SPREAD_ACROSS_THE_UNIVERSE_A_CRUEL_PEOPLE_THE_HARKONNEN_ARE_RUTHLESS_TOWARDS_BOTH_FRIEND_AND_FOE_IN_THEIR_FANATICAL_PURSUIT_OF_POWER + houseID * 40), g_readBufferSize);
#ifdef ATARI_ST_ONLY
		void *houseWSA = GUI_Mentat_ShowHouseNarration(g_readBuffer, House_GetWSAHouseFilename(houseID));
#else
		GUI_Mentat_Show(g_readBuffer, House_GetWSAHouseFilename(houseID), NULL);
#endif

		GUI_Mouse_Hide_Safe();

		{
			const char *source = File_Exists("MISC.CPS") ? "MISC.CPS" : String_GenerateFilename("MISC");
#ifdef TOS
			if (Video_Atari_CursorDirect()) GUI_PresentHouseQuestion(source, houseID);
#ifndef ATARI_ST_ONLY
			else
#endif
#endif
#ifndef ATARI_ST_ONLY
			{
				Sprites_LoadImage(source, SCREEN_1, g_palette1);
				GUI_Screen_Copy(0, 0, 0, 0, 26, 24, SCREEN_1, SCREEN_0);
				GUI_Screen_Copy(0, 24 * (houseID + 1), 26, 0, 13, 24, SCREEN_1, SCREEN_0);
			}
#endif
		}

		GUI_Widget_DrawAll(w);

		GUI_Mouse_Show_Safe();

#ifdef ATARI_ST_ONLY
		yes_no = GUI_Mentat_ChooseHouse(houseWSA, w);
#else
#ifdef TOS
		GUI_Mentat_PreparePlanarFrames();
#endif
		for (;; sleepIdle()) {
			yes_no = GUI_Mentat_Loop(House_GetWSAHouseFilename(houseID), NULL, NULL, true, w);

			if ((yes_no & 0x8000) != 0) break;
		}
#ifdef TOS
		GUI_Mentat_FreePlanarFrames();
#endif
#endif

		if (yes_no == 0x8001) {
			Driver_Music_FadeOut();
		} else {
			GUI_SetPaletteAnimated(palette, 15);
		}

		while (w != NULL) {
			Widget *next = w->next;

			free(w);

			w = next;
		}

#ifdef ATARI_ST_ONLY
		Sprites_UnloadMentat();
#endif
		Load_Palette_Mercenaries();
#ifndef ATARI_ST_ONLY
		Sprites_LoadTiles();
#endif

		GFX_Screen_SetActive(oldScreenID);

		while (Driver_Voice_IsPlaying()) sleepIdle();

		if (yes_no == 0x8001) break;
	}

	Music_Play(0);

	GUI_Palette_CreateRemap(houseID);

	Input_History_Clear();

	GUI_Mouse_Show_Safe();

	GUI_SetPaletteAnimated(palette, 15);

	return houseID;
}

/**
 * Creates a palette mapping: colour -> colour + reference * intensity.
 *
 * @param palette The palette to create the mapping for.
 * @param colours The resulting mapping.
 * @param reference The colour to use as reference.
 * @param intensity The intensity to use.
 */
void GUI_Palette_CreateMapping(const uint8 *palette, uint8 *colours, uint8 reference, uint8 intensity)
{
	uint16 index;

	if (palette == NULL || colours == NULL) return;

	colours[0] = 0;

	for (index = 1; index < 256; index++) {
		uint16 i;
		uint8 red   = palette[3 * index + 0] - (((palette[3 * index + 0] - palette[3 * reference + 0]) * (intensity / 2)) >> 7);
		uint8 blue  = palette[3 * index + 1] - (((palette[3 * index + 1] - palette[3 * reference + 1]) * (intensity / 2)) >> 7);
		uint8 green = palette[3 * index + 2] - (((palette[3 * index + 2] - palette[3 * reference + 2]) * (intensity / 2)) >> 7);
		uint8 colour = reference;
		uint16 sumMin = 0xFFFF;

		for (i = 1; i < 256; i++) {
			uint16 sum = 0;

			sum += (palette[3 * i + 0] - red)   * (palette[3 * i + 0] - red);
			sum += (palette[3 * i + 1] - blue)  * (palette[3 * i + 1] - blue);
			sum += (palette[3 * i + 2] - green) * (palette[3 * i + 2] - green);

			if (sum > sumMin) continue;
			if ((i != reference) && (i == index)) continue;

			sumMin = sum;
			colour = i & 0xFF;
		}

		colours[index] = colour;
	}
}

/**
 * Draw a border.
 *
 * @param left Left position of the border.
 * @param top Top position of the border.
 * @param width Width of the border.
 * @param height Height of the border.
 * @param colourSchemaIndex Index of the colourSchema used.
 * @param fill True if you want the border to be filled.
 */
void GUI_DrawBorder(uint16 left, uint16 top, uint16 width, uint16 height, uint16 colourSchemaIndex, bool fill)
{
	uint16 *colourSchema;

	/* ENHANCEMENT -- On ST/STE, GUI_DrawFilledRectangle()/GUI_DrawLine()
	 * below already present straight to planar and need no dirty mark of
	 * their own. This explicit mark predates that conversion; left as-is
	 * it becomes a stale dirty rect that nothing ever clears, later
	 * reprocessed by the old c2p sweep from SCREEN_1 and overwriting the
	 * just-drawn planar content (e.g. a menu box border+text). Skip it
	 * for the direct-planar case, same as those two functions do. */
	if (!fill && !(GFX_Screen_IsActive(SCREEN_0) && Video_Atari_CursorDirect())
#ifdef TOS
	    && !GUI_Sidebar_Active()
#endif
	) {
		GFX_Screen_SetDirtySource(DIRTY_SRC_RECT);
		GFX_Screen_SetDirty(SCREEN_ACTIVE, left, top, left + width, top + height);
	}

	width  -= 1;
	height -= 1;

	colourSchema = s_colourBorderSchema[colourSchemaIndex];

	if (fill) GUI_DrawFilledRectangle(left, top, left + width, top + height, colourSchema[0] & 0xFF);

	GUI_DrawLine(left, top + height, left + width, top + height, colourSchema[1] & 0xFF);
	GUI_DrawLine(left + width, top, left + width, top + height, colourSchema[1] & 0xFF);
	GUI_DrawLine(left, top, left + width, top, colourSchema[2] & 0xFF);
	GUI_DrawLine(left, top, left, top + height, colourSchema[2] & 0xFF);

#ifdef TOS
	if (GUI_Sidebar_Active()) {
		GUI_Sidebar_Fill(left, top + height, left, top + height, colourSchema[3] & 0xFF);
		GUI_Sidebar_Fill(left + width, top, left + width, top, colourSchema[3] & 0xFF);
		return;
	}
	if (GFX_Screen_IsActive(SCREEN_0) && Video_Atari_CursorDirect()) {
		Video_Atari_PresentFill(left, top + height, 1, 1, colourSchema[3] & 0xFF);
		Video_Atari_PresentFill(left + width, top, 1, 1, colourSchema[3] & 0xFF);
		return;
	}
#endif
	GFX_PutPixel(left, top + height, colourSchema[3] & 0xFF);
	GFX_PutPixel(left + width, top, colourSchema[3] & 0xFF);
}

/**
 * GUI_DrawBorder() with fill, writing whole planar groups without reading when drawing into the sidebar.
 * Only for callers that guarantee that whatever lies in the 16-pixel groups beside the rectangle
 * repeats unchanged on every row of the rectangle.
 */
void GUI_DrawBorderRepeating(uint16 left, uint16 top, uint16 width, uint16 height, uint16 colourSchemaIndex)
{
#ifdef TOS
	if (GUI_Sidebar_Active()) {
		const uint16 *schema = s_colourBorderSchema[colourSchemaIndex];
		const uint8 colours[4] = { schema[0] & 0xFF, schema[1] & 0xFF, schema[2] & 0xFF, schema[3] & 0xFF };
		if (GUI_Sidebar_Border(left, top, width, height, colours, true)) return;
	}
#endif
	GUI_DrawBorder(left, top, width, height, colourSchemaIndex, true);
}

/**
 * Display a hint to the user. Only show each hint exactly once.
 *
 * @param stringID The string of the hint to show.
 * @param spriteID The sprite to show with the hint.
 * @return Zero or the return value of GUI_DisplayModalMessage.
 */
uint16 GUI_DisplayHint(uint16 stringID, uint16 spriteID)
{
	uint32 *hintsShown;
	uint32 mask;
	uint16 hint;

	if (g_debugGame || stringID == STR_NULL || !g_gameConfig.hints || g_selectionType == SELECTIONTYPE_MENTAT) return 0;

	hint = stringID - STR_YOU_MUST_BUILD_A_WINDTRAP_TO_PROVIDE_POWER_TO_YOUR_BASE_WITHOUT_POWER_YOUR_STRUCTURES_WILL_DECAY;

	assert(hint < 64);

	if (hint < 32) {
		mask = (1 << hint);
		hintsShown = &g_hintsShown1;
	} else {
		mask = (1 << (hint - 32));
		hintsShown = &g_hintsShown2;
	}

	if ((*hintsShown & mask) != 0) return 0;
	*hintsShown |= mask;

#ifdef TOS
	/* A hint waits for input; the gameplay page must already be visible. */
	GUI_FactoryWindow_FinishReturn();
#endif
	return GUI_DisplayModalMessage(String_Get_ByIndex(stringID), spriteID);
}

void GUI_DrawProgressbar(uint16 current, uint16 max)
{
	static uint16 l_info[11] = { 293, 52, 24, 7, 1, 0, 0, 0, 4, 5, 8 };

	uint16 width;
	uint16 height;
	uint16 colour;

	l_info[7] = max;
	l_info[6] = current;

	if (current > max) current = max;
	if (max < 1) max = 1;

	width  = l_info[2];
	height = l_info[3];

	/* 0 = Horizontal, 1 = Vertial */
	if (l_info[5] == 0) {
		width = current * width / max;
		if (width < 1) width = 1;
	} else {
		height = current * height / max;
		if (height < 1) height = 1;
	}

	colour = l_info[8];
	if (current <= max / 2) colour = l_info[9];
	if (current <= max / 4) colour = l_info[10];

	if (current != 0 && width  == 0) width = 1;
	if (current != 0 && height == 0) height = 1;

	if (height != 0) {
		GUI_DrawBorder(l_info[0] - 1, l_info[1] - 1, l_info[2] + 2, l_info[3] + 2, 1, true);
	}

	if (width != 0) {
		GUI_DrawFilledRectangle(l_info[0], l_info[1] + l_info[3] - height, l_info[0] + width - 1, l_info[1] + l_info[3] - 1, (uint8)colour);
	}
}

static void GUI_DrawCreditsCaption(void)
{
#ifdef TOS
	if (Video_Atari_Mono()) {
		/* Apply ink before the whole chrome is remapped to the player's house. */
		GUI_DrawSprite(SCREEN_1, g_sprites[11], 11, GUI_SPRITE_COLOUR_EMBEDDED,
		    192, 0, 0, DRAWSPRITE_FLAG_REMAP, g_monoWidgetRemap, 1);
		return;
	}
#endif
	GUI_DrawSprite(SCREEN_1, g_sprites[11], 11, GUI_SPRITE_COLOUR_EMBEDDED, 192, 0, 0, 0);
}

#ifdef TOS
static bool GUI_PrepareCreditsCaption(void)
{
	static uint16 generation;
	static uint8 house;
	uint16 current = Video_Atari_GetPaletteGeneration();
	const uint8 *remap = Video_Atari_Mono() ? g_monoWidgetRemap : g_remap;

	if (s_creditsCaptionPlanar.pixels != NULL && current == generation && house == g_playerHouseID) return true;
	free(s_creditsCaptionPlanar.pixels);
	s_creditsCaptionPlanar.pixels = NULL;
	if (!GUI_PreparePlanarSprite(&s_creditsCaptionPlanar, g_sprites[11], 192, 0, remap) ||
	    s_creditsCaptionPlanar.pixels == NULL) return false;
	generation = current;
	house = g_playerHouseID;
	return true;
}

static void GUI_PresentCreditsCaption(void)
{
	const GUI_PlanarSprite *frame = &s_creditsCaptionPlanar;
	Video_Atari_PresentPlanarText(frame->pixels, frame->pixels + (size_t)(frame->width / 4) * frame->height,
	    frame->width, frame->height, 192, 0);
}

void GUI_Atari_ArtworkError(const char *message, const char *source)
{
	char name[13];
	const char *filename = source != NULL && AtariCPS_Name(source, Video_Atari_Mono(), name) ? name : source;

	Error("%s%s%s\n", message, filename != NULL ? filename : "",
	    filename != NULL ? ". Run INSTALL.TOS for this video mode." : "");
	PrepareEnd();
	Cconws("\r\n");
	Cconws(message);
	if (filename != NULL) {
		Cconws(filename);
		Cconws("\r\nRun INSTALL.TOS for this video mode.");
	}
	Cconws("\r\n");
	exit(EXIT_FAILURE);
}

void GUI_Atari_PresentArtwork(const char *source, int16 fadeTicks)
{
	uint16 *page;
	bool loaded;

	if (!Video_Atari_PresentEnter())
		GUI_Atari_ArtworkError("Cannot prepare the planar artwork display.", NULL);
	/* Keep ST-Low dark while filling the live page. ST-High has no fade. */
	if (!Video_Atari_Mono()) GUI_SetPaletteAnimated(g_palette2, 0);
	Video_Atari_PresentPalette(g_palette1);
	page = Video_Atari_LiveBegin(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
	loaded = AtariCPS_Load(source, 0, page, NULL, NULL);
	Video_Atari_LiveEnd(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
	if (!loaded) GUI_Atari_ArtworkError("Missing or unusable artwork: ", source);
	GUI_SetPaletteAnimated(g_palette1, fadeTicks);
	Video_Atari_PresentLeave();
}

static void GUI_ScreenChromePresent(bool classicStrip)
{
	bool mono = Video_Atari_Mono(), loaded, shown;
	uint16 house = mono ? 0 : g_playerHouseID;
	uint16 *page;

	if (house > HOUSE_ORDOS || (!mono && g_remap[0x90] != 0x90 + house * 16))
		GUI_Atari_ArtworkError("Invalid battlefield house palette.", NULL);
	page = (uint16 *)Video_Atari_BorrowModalScratch();
	if (page == NULL) GUI_Atari_ArtworkError("Battlefield staging page unavailable.", NULL);
	loaded = AtariCPS_Load("SCREEN.CPS", house, page, mono ? NULL : g_remap, NULL);
	shown = false;
	if (loaded) {
		if (classicStrip) {
			enum { LEFT = VIEWPORT_CLASSIC_COLUMNS * 16, TOP = 40, STRIDE = SCREEN_WIDTH / 2 };
			/* Restore the sidebar and divider without touching the retained radar. */
			shown = Video_Atari_PresentPlanarSubRect(page + TOP * (STRIDE / 2), STRIDE,
			    LEFT, LEFT, TOP, SCREEN_WIDTH - LEFT, VIEWPORT_RADAR_Y - TOP) &&
			    Video_Atari_PresentPlanarSubRect(page + VIEWPORT_RADAR_Y * (STRIDE / 2), STRIDE,
			    LEFT, LEFT, VIEWPORT_RADAR_Y, VIEWPORT_RADAR_X - LEFT, SCREEN_HEIGHT - VIEWPORT_RADAR_Y);
		} else {
			GUI_Widget_Viewport_CaptureMinimapRim(page);
			shown = Video_Atari_PresentPlanarRect(page, SCREEN_WIDTH / 2, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
		}
	}
	Video_Atari_ReleaseModalScratch();
	if (!loaded) GUI_Atari_ArtworkError("Missing or unusable artwork: ", "SCREEN.CPS");
	if (!shown) GUI_Atari_ArtworkError("Cannot display battlefield artwork.", NULL);
}

void GUI_RedrawViewportLayout(void)
{
	if (!VIEWPORT_WIDE) GUI_ScreenChromePresent(true);
	GUI_Sidebar_Invalidate();
	GUI_Widget_Viewport_MinimapLayoutChanged();
	g_viewport_forceRedraw = true;
}
#endif

/**
 * Draw the interface (borders etc etc) and radar on the screen.
 * @param screenID The screen to draw the radar on. if SCREEN_0, SCREEN_1 is used as back buffer
 */
static void GUI_DrawInterfaceAndRadarInternal(Screen screenID, bool deferActionPanel)
{
	PoolFindStruct find;
	Screen oldScreenID;
	Widget *w;
	bool directViewport = false;
#ifdef TOS
	directViewport = Video_Atari_CursorDirect();
	assert(!directViewport || screenID == SCREEN_0);
	if (directViewport) GUI_Sidebar_Invalidate();
#else
	VARIABLE_NOT_USED(deferActionPanel);
#endif

	oldScreenID = GFX_Screen_SetActive(!directViewport && screenID == SCREEN_0 ? SCREEN_1 : screenID);

	g_viewport_forceRedraw = true;

#ifdef TOS
	if (directViewport) {
		GUI_Mouse_Hide_Safe();
		if (VIEWPORT_WIDE) {
			Map_ClampWideViewport();
		}
		GUI_ScreenChromePresent(false);
		if (!GUI_PrepareCreditsCaption()) GUI_Atari_ArtworkError("Cannot prepare the battlefield credits label.", NULL);
	}
#endif
	if (!directViewport) {
		Sprites_LoadImage("SCREEN.CPS", SCREEN_1, NULL);
		GUI_DrawCreditsCaption();
		GUI_Palette_RemapScreen(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, SCREEN_1, g_remap);
	}

	g_textDisplayNeedsUpdate = true;

	if (!directViewport) {
		GUI_Widget_Viewport_RedrawMap(SCREEN_ACTIVE);
		GUI_DrawScreen(SCREEN_ACTIVE);
		GUI_Widget_ActionPanel_Draw(true);
	}

	w = GUI_Widget_Get_ByIndex(g_widgetLinkedListHead, 1);
	GUI_Widget_Draw(w);

	w = GUI_Widget_Get_ByIndex(g_widgetLinkedListHead, 2);
	GUI_Widget_Draw(w);

	find.houseID = HOUSE_INVALID;
	find.index   = 0xFFFF;
	find.type    = 0xFFFF;

	while (true) {
		Structure *s;

		s = Structure_Find(&find);
		if (s == NULL) break;
		if (s->o.type == STRUCTURE_SLAB_1x1 || s->o.type == STRUCTURE_SLAB_2x2 || s->o.type == STRUCTURE_WALL) continue;

		Structure_UpdateMap(s);
	}

	find.houseID = HOUSE_INVALID;
	find.index   = 0xFFFF;
	find.type    = 0xFFFF;

	while (true) {
		Unit *u;

		u = Unit_Find(&find);
		if (u == NULL) break;

		Unit_UpdateMap(1, u);
	}

	if (screenID == SCREEN_0) {
		GFX_Screen_SetActive(SCREEN_0);

		if (!directViewport) {
			GUI_Mouse_Hide_Safe();
			GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, SCREEN_HEIGHT, SCREEN_1, SCREEN_0);
		}
#ifdef TOS
		if (directViewport) GUI_PresentCreditsCaption();
#endif
		GUI_DrawCredits(g_playerHouseID, (g_playerCredits == 0xFFFF) ? 2 : 1);
		GUI_SetPaletteAnimated(g_palette1, 15);

#ifdef TOS
		if (directViewport) {
			GUI_Widget_Viewport_ShowMinimap();
			if (!deferActionPanel) {
				GUI_Widget_ActionPanel_Draw(true);
				GUI_DrawScreen(SCREEN_0);
			}
		}
#endif
		GUI_Mouse_Show_Safe();
	}

	GFX_Screen_SetActive(oldScreenID);

	GUI_DrawCredits(g_playerHouseID, 2);

	Input_History_Clear();
}

void GUI_DrawInterfaceAndRadar(Screen screenID)
{
	GUI_DrawInterfaceAndRadarInternal(screenID, false);
}

#ifdef TOS
enum {
	CREDITS_CACHE_WIDTH = 64,
	CREDITS_CACHE_HEIGHT = 9,
	CREDITS_CACHE_GLYPH_SIZE = 8,
#ifndef ATARI_ST_ONLY
	CREDITS_CACHE_PADDING = 8,
	CREDITS_CACHE_BUFFER_HEIGHT = 24,
#endif
	CREDITS_CELL_COLOUR = 81,
	CREDITS_STROKE_COLOUR = 31
};

#ifdef ATARI_ST_ONLY
#define s_creditsBackground (Sprites_GetCreditsArt())
#define s_creditsGlyphs (*(const uint8 (*)[ATARI_CREDITS_GLYPHS][ATARI_CREDITS_GLYPH * ATARI_CREDITS_GLYPH]) \
    (Sprites_GetCreditsArt() + ATARI_CREDITS_WIDTH * ATARI_CREDITS_HEIGHT))
#else
static uint32 s_creditsBackground[CREDITS_CACHE_WIDTH * CREDITS_CACHE_HEIGHT / sizeof(uint32)];
static uint32 s_creditsGlyphs[11][CREDITS_CACHE_GLYPH_SIZE * CREDITS_CACHE_GLYPH_SIZE / sizeof(uint32)];
#endif
static bool s_creditsCacheReady = false;
static uint16 s_creditsPlanarBackground[CREDITS_CACHE_WIDTH * CREDITS_CACHE_HEIGHT / 4];
static uint16 s_creditsPlanarGlyphs[6][11][CREDITS_CACHE_GLYPH_SIZE][8];
static uint16 s_creditsPlanarMasks[6][2];
static uint16 s_creditsMonoBlack;
static uint16 s_creditsPlanarPaletteGeneration;
static bool s_creditsPlanarReady = false;
static uint16 s_creditsPlanarDisplay[CREDITS_CACHE_WIDTH * CREDITS_CACHE_HEIGHT / 4];
static bool s_creditsPlanarDisplayReady;
static uint16 s_creditsPlanarDisplayX, s_creditsPlanarDisplayY;

void GCC_OPTIMIZE_SIZE GUI_InitCreditsCache(void)
{
#ifndef ATARI_ST_ONLY
	uint16 i;
#endif

	s_creditsCacheReady = false;
	s_creditsPlanarReady = false;
	s_creditsPlanarDisplayReady = false;
	if (!Video_Atari_CursorDirect()) return;

#ifndef ATARI_ST_ONLY
	if (g_sprites == NULL || g_sprites[12] == NULL ||
	    READ_LE_UINT16(g_sprites[12] + 3) < CREDITS_CACHE_WIDTH ||
	    g_sprites[12][2] < CREDITS_CACHE_HEIGHT) {
		Warning("Credits cache: missing or undersized background sprite\n");
		return;
	}
	for (i = 0; i < lengthof(s_creditsGlyphs); i++) {
		const uint8 *sprite = g_sprites[13 + i];

		if (sprite == NULL || READ_LE_UINT16(sprite + 3) != CREDITS_CACHE_GLYPH_SIZE ||
		    sprite[2] != CREDITS_CACHE_GLYPH_SIZE) {
			Warning("Credits cache: missing or unsupported glyph %u\n", i);
			return;
		}
	}

	memset(s_creditsBackground, 0, sizeof(s_creditsBackground));
	GUI_DrawSpriteToBuffer((uint8 *)s_creditsBackground, CREDITS_CACHE_WIDTH, CREDITS_CACHE_HEIGHT,
	                       g_sprites[12], 0, 0);
	memset(s_creditsGlyphs, 0, sizeof(s_creditsGlyphs));
	for (i = 0; i < lengthof(s_creditsGlyphs); i++) {
		GUI_DrawSpriteToBuffer((uint8 *)s_creditsGlyphs[i], CREDITS_CACHE_GLYPH_SIZE, CREDITS_CACHE_GLYPH_SIZE,
		                       g_sprites[13 + i], 0, 0);
	}
	for (i = 0; i < sizeof(s_creditsBackground); i++) {
		if (((const uint8 *)s_creditsBackground)[i] == 0) {
			Warning("Credits cache: background contains transparent pixels\n");
			return;
		}
	}
	for (i = 0; i < sizeof(s_creditsGlyphs); i++) {
		if (((const uint8 *)s_creditsGlyphs)[i] == 0) {
			Warning("Credits cache: glyphs contain transparent pixels\n");
			return;
		}
	}
#endif
	s_creditsCacheReady = true;
}

#ifndef ATARI_ST_ONLY
static void GUI_DrawCreditsGlyph(uint8 *buffer, uint16 glyph, uint16 x, int16 y)
{
	const uint8 *src;
	uint8 *dst;
	uint16 line;

	assert(glyph < lengthof(s_creditsGlyphs));
	assert(x + CREDITS_CACHE_GLYPH_SIZE <= CREDITS_CACHE_WIDTH);
	assert(y >= 0 && y + CREDITS_CACHE_GLYPH_SIZE <= CREDITS_CACHE_BUFFER_HEIGHT);
	src = (const uint8 *)s_creditsGlyphs[glyph];
	dst = buffer + (uint32)y * CREDITS_CACHE_WIDTH + x;
	for (line = 0; line < CREDITS_CACHE_GLYPH_SIZE; line++) {
		memcpy(dst, src, CREDITS_CACHE_GLYPH_SIZE);
		src += CREDITS_CACHE_GLYPH_SIZE;
		dst += CREDITS_CACHE_WIDTH;
	}
}
#endif

static void GCC_OPTIMIZE_SIZE GUI_BuildCreditsPlanarCache(uint16 paletteGeneration)
{
	uint32 chunkyWords[16 * CREDITS_CACHE_GLYPH_SIZE / sizeof(uint32)] = {0};
	uint8 *chunky = (uint8 *)chunkyWords;
	uint16 pixels[CREDITS_CACHE_GLYPH_SIZE * 4];
	uint16 masks[CREDITS_CACHE_GLYPH_SIZE], glyph, position, line;
	const bool mono = Video_Atari_Mono();

	if (mono) {
		uint32 field[CREDITS_CACHE_WIDTH * CREDITS_CACHE_HEIGHT / sizeof(uint32)];
		uint8 *dst = (uint8 *)field;
		const uint8 *src = (const uint8 *)s_creditsBackground;
		uint16 i, black[4];

		for (i = 0; i < sizeof(field); i++)
			dst[i] = src[i] == CREDITS_CELL_COLOUR ? GUI_MONO_TEXT_FIELD_COLOUR : src[i];
		Video_Atari_EncodePlanar(dst, s_creditsPlanarBackground, CREDITS_CACHE_WIDTH, CREDITS_CACHE_HEIGHT);
		Video_Atari_MonoPenWords(0, 0, 0, black);
		s_creditsMonoBlack = black[0];
		memset(pixels, 0xff, sizeof(pixels));
	} else {
		for (line = 0; line < CREDITS_CACHE_GLYPH_SIZE; line++) masks[line] = 0xff00;
		Video_Atari_EncodePlanar((const uint8 *)s_creditsBackground, s_creditsPlanarBackground,
		                         CREDITS_CACHE_WIDTH, CREDITS_CACHE_HEIGHT);
	}
	for (glyph = 0; glyph < lengthof(s_creditsGlyphs); glyph++) {
		for (line = 0; line < CREDITS_CACHE_GLYPH_SIZE; line++) {
			const uint8 *src = (const uint8 *)s_creditsGlyphs[glyph] + line * 8;
			if (mono) {
				uint16 x, stroke = 0;
				for (x = 0; x < 8; x++)
					if (src[x] == CREDITS_STROKE_COLOUR) stroke |= 0x8000u >> x;
				masks[line] = stroke;
			} else {
				memcpy(chunky + line * 16, src, 8);
			}
		}
		if (!mono) Video_Atari_EncodePlanar(chunky, pixels, 16, CREDITS_CACHE_GLYPH_SIZE);
		for (position = 0; position < 6; position++) {
			uint16 shift = (position * 10 + 4) & 15;

			s_creditsPlanarMasks[position][0] = 0xff00u >> shift;
			s_creditsPlanarMasks[position][1] = shift > 8 ? (uint16)(0xff00u << (16 - shift)) : 0;
			Video_Atari_ShiftPlanarGroup(pixels, masks, CREDITS_CACHE_GLYPH_SIZE,
			    shift, &s_creditsPlanarGlyphs[position][glyph][0][0]);
		}
	}
	s_creditsPlanarPaletteGeneration = paletteGeneration;
	s_creditsPlanarReady = true;
	s_creditsPlanarDisplayReady = false;
}

static void GUI_DrawCreditsPlanarRows(uint16 *buffer, uint16 position, uint16 glyph,
                                     uint16 sourceRow, uint16 top, uint16 height)
{
	uint16 group = (position * 10 + 4) >> 4;
	uint16 groups;
	uint32 offset;
	const uint16 *src;

	assert(position < 6 && glyph < lengthof(s_creditsGlyphs));
	assert(sourceRow + height <= CREDITS_CACHE_GLYPH_SIZE && top + height <= CREDITS_CACHE_HEIGHT);
	groups = s_creditsPlanarMasks[position][1] == 0 ? 1 : 2;
	offset = Video_Atari_PlanarOffset(CREDITS_CACHE_WIDTH / 4, group * 16, top);
	src = s_creditsPlanarGlyphs[position][glyph][sourceRow];
	if (Video_Atari_Mono()) {
		const uint16 *field = s_creditsPlanarBackground + offset;
		uint16 *dst = buffer + offset;
		uint16 cell[2][4], row, g, word;

		for (g = 0; g < groups; g++)
			Video_Atari_MonoMaskWords(s_creditsPlanarMasks[position][g], cell[g]);
		/* Read the field at the destination row so its dither never rolls. */
		for (row = 0; row < height; row++, src += 8, field += CREDITS_CACHE_WIDTH / 4, dst += CREDITS_CACHE_WIDTH / 4) {
			for (g = 0; g < groups; g++) {
				for (word = 0; word < 4; word++) {
					uint16 i = g * 2 + (word / 2) * (CREDITS_CACHE_WIDTH / 8) + (word & 1);
					uint16 ink = src[g * 2 + (word / 2) * 4 + (word & 1)];
					dst[i] = (dst[i] & ~cell[g][word]) | (field[i] & cell[g][word] & ~ink) | (s_creditsMonoBlack & ink);
				}
			}
		}
		return;
	}
	Video_Atari_MergePlanarRows(buffer + offset, CREDITS_CACHE_WIDTH / 4, src, 8,
	    s_creditsPlanarMasks[position], 0, groups, height);
}

static uint16 GUI_ComposeCreditsPlanar(const char *oldText, const char *newText,
                                      int16 offset, bool force)
{
	static char lastOld[6], lastNew[6];
	static int16 lastOffset;
	uint16 position, groups = 0;

	force = force || !s_creditsPlanarDisplayReady;
	if (force) {
		memcpy(s_creditsPlanarDisplay, s_creditsPlanarBackground, sizeof(s_creditsPlanarDisplay));
		groups = 0xf;
	}
	for (position = 0; position < 6; position++) {
		uint16 group = (position * 10 + 4) >> 4;
		uint16 glyph;

		if (!force && oldText[position] == lastOld[position] &&
		    newText[position] == lastNew[position] &&
		    (oldText[position] == newText[position] || offset == lastOffset)) continue;
		glyph = oldText[position] == ' ' ? 0 : oldText[position] - '0' + 1;
		groups |= 1u << group;
		if (s_creditsPlanarMasks[position][1] != 0) groups |= 1u << (group + 1);
		if (oldText[position] != newText[position]) {
			uint16 firstRow = (offset + 7) & 7;
			uint16 lowerRows = CREDITS_CACHE_GLYPH_SIZE - firstRow;

			GUI_DrawCreditsPlanarRows(s_creditsPlanarDisplay, position, glyph, firstRow, 0, lowerRows);
			glyph = newText[position] == ' ' ? 0 : newText[position] - '0' + 1;
			GUI_DrawCreditsPlanarRows(s_creditsPlanarDisplay, position, glyph, 0, lowerRows,
			                         CREDITS_CACHE_HEIGHT - lowerRows);
		} else {
			/* Opaque glyphs replace rows 1..8; remove any old scrolling pixels in row 0. */
			if (!force && lastOld[position] != lastNew[position]) {
				uint32 start = Video_Atari_PlanarOffset(CREDITS_CACHE_WIDTH / 4, group * 16, 0);
				Video_Atari_MergePlanarRows(s_creditsPlanarDisplay + start, CREDITS_CACHE_WIDTH / 4,
				    s_creditsPlanarBackground + start, CREDITS_CACHE_WIDTH / 4,
				    s_creditsPlanarMasks[position], 0, min(2, CREDITS_CACHE_WIDTH / 16 - group), 1);
			}
			GUI_DrawCreditsPlanarRows(s_creditsPlanarDisplay, position, glyph, 0, 1, CREDITS_CACHE_GLYPH_SIZE);
		}
		lastOld[position] = oldText[position];
		lastNew[position] = newText[position];
	}
	lastOffset = offset;
	s_creditsPlanarDisplayReady = true;
	return groups;
}

static bool GUI_PresentCreditsPlanar(uint16 groups, uint16 x, uint16 y)
{
	uint16 first = 0;

	if (groups == 0) return false;
	while (groups != 0) {
		uint16 end;
		while ((groups & (1u << first)) == 0) first++;
		end = first;
		do {
			groups &= ~(1u << end);
			end++;
		} while ((groups & (1u << end)) != 0);
		if (!Video_Atari_PresentRestoreStrided(x + first * 16, y, (end - first) * 16,
		                                     CREDITS_CACHE_HEIGHT,
		                                     (const uint8 *)(s_creditsPlanarDisplay +
		                                         Video_Atari_PlanarOffset(CREDITS_CACHE_WIDTH / 4, first * 16, 0)),
		                                     CREDITS_CACHE_WIDTH / 2)) {
			s_creditsPlanarDisplayReady = false;
			Warning("Credits planar presentation failed\n");
			return false;
		}
		first = end;
	}
	return true;
}

static void GUI_CreditsSoundPublished(uint16 credits, uint16 mode)
{
	static uint16 lastCredits;
	static bool valid;

	if (valid && mode == 0 && credits != lastCredits) {
		Driver_Sound_PlayCredits(credits > lastCredits);
	}
	lastCredits = credits;
	valid = true;
}

static void GUI_FormatCredits(uint16 value, char buffer[7])
{
	static const uint16 places[] = {10000, 1000, 100, 10, 1};
	bool leading = true;
	uint16 i;

	buffer[0] = ' ';
	buffer[6] = '\0';
	for (i = 0; i < lengthof(places); i++) {
		uint16 digit = 0;

		while (value >= places[i]) {
			value -= places[i];
			digit++;
		}
		if (digit != 0 || i == lengthof(places) - 1) leading = false;
		buffer[i + 1] = leading ? ' ' : '0' + digit;
	}
}
#endif

typedef struct GUI_CreditsDisplay {
	uint16 creditsOld;
	uint16 creditsNew;
	int16 offset;
} GUI_CreditsDisplay;

static bool GUI_UpdateCreditsAnimation(uint8 houseID, uint16 mode, GUI_CreditsDisplay *display)
{
	static uint16 creditsAnimation = 0;           /* How many credits are shown in current animation of credits. */
	static int16  creditsAnimationOffset = 0;     /* Offset of the credits for the animation of credits. */
	static GUI_CreditsDisplay lastDisplay;
	static bool displayValid;
	House *h;
	int16 creditsDiff;

	if (s_tickCreditsAnimation > g_timerGUI && mode == 0) return false;
	s_tickCreditsAnimation = g_timerGUI + 1;

	h = House_Get_ByIndex(houseID);

	if (mode == 2) {
		g_playerCredits = h->credits;
		creditsAnimation = h->credits;
	}

	if (mode == 0 && h->credits == creditsAnimation && creditsAnimationOffset == 0) return false;

	creditsDiff = h->credits - creditsAnimation;
	if (creditsDiff != 0) {
		int16 diff = creditsDiff / 4;
		if (diff == 0)   diff = (creditsDiff < 0) ? -1 : 1;
		if (diff > 128)  diff = 128;
		if (diff < -128) diff = -128;
		creditsAnimationOffset += diff;
	} else {
		creditsAnimationOffset = 0;
	}

	if (creditsDiff != 0 && (creditsAnimationOffset < -7 || creditsAnimationOffset > 7)) {
#ifdef TOS
		if (!Video_Atari_CursorDirect())
#endif
		Driver_Sound_Play(creditsDiff > 0 ? 52 : 53, 0xFF);
	}

	if (creditsAnimationOffset < 0 && creditsAnimation == 0) creditsAnimationOffset = 0;

	creditsAnimation += creditsAnimationOffset / 8;

	if (creditsAnimationOffset > 0) creditsAnimationOffset &= 7;
	if (creditsAnimationOffset < 0) creditsAnimationOffset = -((-creditsAnimationOffset) & 7);

	g_playerCredits = creditsAnimation;
	if (creditsAnimationOffset < 0 && g_playerCredits > 0) g_playerCredits--;

	display->creditsOld = creditsAnimation;
	display->creditsNew = creditsAnimation;
	display->offset = creditsAnimationOffset;
	if (g_creditsPhase == 0) {
		display->creditsOld = g_playerCredits;
		display->creditsNew = g_playerCredits;
		display->offset = 0;
	} else {
		/* Truncate towards zero so decreasing counts use the same two-row steps. */
		if (g_creditsPhase == 2) display->offset = (display->offset / 2) * 2;
		if (display->offset < 0 && display->creditsOld > 0) display->creditsOld--;
		if (display->offset > 0) display->creditsNew++;
	}

	if (mode == 0 && !(creditsAnimation == h->credits && creditsAnimationOffset == 0) &&
	    displayValid && display->creditsOld == lastDisplay.creditsOld &&
	    display->creditsNew == lastDisplay.creditsNew && display->offset == lastDisplay.offset) {
		return false;
	}
	lastDisplay = *display;
	displayValid = true;
	return true;
}

/**
 * Draw the credits on the screen, and animate it when the value is changing.
 * @param houseID The house to display the credits from.
 * @param mode The mode of displaying. 0 = animate, 1 = force draw, 2 = reset.
 */
void GUI_DrawCredits(uint8 houseID, uint16 mode)
{
	GUI_CreditsDisplay display;
	char charCreditsOld[7];
	char charCreditsNew[7];
	const char *creditsNewText;
	uint16 creditsNew, creditsOld;
	int16 displayOffset;
#ifndef ATARI_ST_ONLY
	Screen oldScreenID = SCREEN_ACTIVE, drawScreenID;
	uint16 oldWidgetId = 0, windowID;
	int i;
	int16 offset;
	bool direct = false;
#ifdef TOS
	bool cached;
	/* Cached glyphs extend beyond the visible slice, without clipping.
	 * Only the nine rows starting at the top padding are presented. */
	uint32 creditsBatchWords[CREDITS_CACHE_WIDTH * CREDITS_CACHE_BUFFER_HEIGHT / sizeof(uint32)];
	uint8 *creditsBatchBuf = (uint8 *)creditsBatchWords;
	uint8 *creditsBatchData;
#endif
#endif
#ifdef TOS
	bool cacheFits, planar;
#endif

	if (!GUI_UpdateCreditsAnimation(houseID, mode, &display)) return;
	creditsOld = display.creditsOld;
	creditsNew = display.creditsNew;
	displayOffset = display.offset;
#ifdef TOS
	cacheFits = g_widgetProperties[5].width * 8 == CREDITS_CACHE_WIDTH &&
	            g_widgetProperties[5].height == CREDITS_CACHE_HEIGHT;
	planar = cacheFits && (g_widgetProperties[5].xBase & 1) == 0 &&
	         g_widgetProperties[5].xBase * 8 + CREDITS_CACHE_WIDTH <= SCREEN_WIDTH &&
	         g_widgetProperties[5].yBase + CREDITS_CACHE_HEIGHT <= SCREEN_HEIGHT;
#ifdef ATARI_ST_ONLY
	if (!planar) {
		static bool warned;

		if (!warned) {
			Warning("Credits counter: unsupported planar widget geometry\n");
			warned = true;
		}
		s_creditsPlanarDisplayReady = false;
		return;
	}
	/* GUI_InitCreditsCache() reports incompatible artwork at load time. */
	if (!s_creditsCacheReady) return;
#else
	direct = Video_Atari_CursorDirect();
	cached = direct && s_creditsCacheReady && cacheFits;
	planar = planar && cached;
#endif
	GUI_FormatCredits(creditsOld, charCreditsOld);
	if (creditsNew == creditsOld) {
		creditsNewText = charCreditsOld;
	} else {
		GUI_FormatCredits(creditsNew, charCreditsNew);
		creditsNewText = charCreditsNew;
	}
#else
	snprintf(charCreditsOld, sizeof(charCreditsOld), "%6hu", creditsOld);
	snprintf(charCreditsNew, sizeof(charCreditsNew), "%6hu", creditsNew);
	creditsNewText = charCreditsNew;
#endif

#ifdef TOS
	/* Publish at widget 5 without touching widget 4's shared SCREEN_1 workspace. */
	if (planar) {
		uint16 x = g_widgetProperties[5].xBase << 3;
		uint16 y = g_widgetProperties[5].yBase;
		uint16 paletteGeneration;
		uint16 groups;

		GUI_Mouse_Hide_InWidget(5);
		paletteGeneration = Video_Atari_GetPaletteGeneration();
		if (!s_creditsPlanarReady || paletteGeneration != s_creditsPlanarPaletteGeneration) {
			GUI_BuildCreditsPlanarCache(paletteGeneration);
		}
		groups = GUI_ComposeCreditsPlanar(charCreditsOld, creditsNewText, displayOffset,
		    mode != 0 || x != s_creditsPlanarDisplayX || y != s_creditsPlanarDisplayY);

		s_creditsPlanarDisplayX = x;
		s_creditsPlanarDisplayY = y;
		if (GUI_PresentCreditsPlanar(groups, x, y)) {
			GUI_CreditsSoundPublished(display.offset < 0 ? creditsNew : creditsOld, mode);
		}
		GUI_Mouse_Show_InWidget();
		return;
	}
#endif

#ifndef ATARI_ST_ONLY
	offset = displayOffset < 0 ? -7 : 1;
	windowID = direct ? 5 : 4;
	drawScreenID = direct ? SCREEN_0 : SCREEN_ACTIVE;
	if (direct) {
		GUI_Mouse_Hide_InWidget(5);
#ifdef TOS
		creditsBatchData = creditsBatchBuf + (cached ? CREDITS_CACHE_PADDING * CREDITS_CACHE_WIDTH : 0);
		GUI_DrawSprite_BeginOpaqueBatch(creditsBatchData,
		                                g_widgetProperties[windowID].xBase << 3,
		                                g_widgetProperties[windowID].yBase,
		                                g_widgetProperties[windowID].width << 3,
		                                g_widgetProperties[windowID].height);
#endif
	} else {
		oldScreenID = GFX_Screen_SetActive(SCREEN_1);
		oldWidgetId = Widget_SetCurrentWidget(4);
	}

#ifdef TOS
	s_creditsPlanarDisplayReady = false;
	if (cached) {
		memcpy(creditsBatchData, s_creditsBackground, sizeof(s_creditsBackground));
	} else
#endif
	{
		GUI_DrawSprite(drawScreenID, g_sprites[12], 12, GUI_SPRITE_COLOUR_EMBEDDED, 0, 0, windowID, DRAWSPRITE_FLAG_WIDGETPOS);
	}

	for (i = 0; i < 6; i++) {
		uint16 left = i * 10 + 4;
		uint16 spriteID;

		spriteID = (charCreditsOld[i] == ' ') ? 13 : charCreditsOld[i] - 34;

#ifdef TOS
		if (cached) {
			if (charCreditsOld[i] != creditsNewText[i]) {
				GUI_DrawCreditsGlyph(creditsBatchBuf, spriteID - 13, left,
				                     CREDITS_CACHE_PADDING + offset - displayOffset);
				if (displayOffset != 0) {
					spriteID = (creditsNewText[i] == ' ') ? 13 : creditsNewText[i] - 34;
					GUI_DrawCreditsGlyph(creditsBatchBuf, spriteID - 13, left,
					                     CREDITS_CACHE_PADDING + offset + 8 - displayOffset);
				}
			} else {
				GUI_DrawCreditsGlyph(creditsBatchBuf, spriteID - 13, left, CREDITS_CACHE_PADDING + 1);
			}
			continue;
		}
#endif
		if (charCreditsOld[i] != creditsNewText[i]) {
			GUI_DrawSprite(drawScreenID, g_sprites[spriteID], spriteID, GUI_SPRITE_COLOUR_EMBEDDED, left, offset - displayOffset, windowID, DRAWSPRITE_FLAG_WIDGETPOS);
			if (displayOffset == 0) continue;

			spriteID = (creditsNewText[i] == ' ') ? 13 : creditsNewText[i] - 34;

			GUI_DrawSprite(drawScreenID, g_sprites[spriteID], spriteID, GUI_SPRITE_COLOUR_EMBEDDED, left, offset + 8 - displayOffset, windowID, DRAWSPRITE_FLAG_WIDGETPOS);
		} else {
			GUI_DrawSprite(drawScreenID, g_sprites[spriteID], spriteID, GUI_SPRITE_COLOUR_EMBEDDED, left, 1, windowID, DRAWSPRITE_FLAG_WIDGETPOS);
		}
	}

	if (direct) {
#ifdef TOS
		GUI_DrawSprite_EndBatch();
		GUI_CreditsSoundPublished(display.offset < 0 ? creditsNew : creditsOld, mode);
#endif
		GUI_Mouse_Show_InWidget();
		return;
	}

	if (!GFX_Screen_IsActive(oldScreenID)) {
		GUI_Mouse_Hide_InWidget(5);
		GUI_Screen_Copy(g_curWidgetXBase, g_curWidgetYBase, g_curWidgetXBase, g_curWidgetYBase - 40, g_curWidgetWidth, g_curWidgetHeight, SCREEN_ACTIVE, oldScreenID);
		GUI_Mouse_Show_InWidget();
	}

	GFX_Screen_SetActive(oldScreenID);

	Widget_SetCurrentWidget(oldWidgetId);
#endif
}

/**
 * Change the selection type.
 * @param selectionType The new selection type.
 */
void GUI_ChangeSelectionType(uint16 selectionType)
{
	Screen oldScreenID;
	Screen target = SCREEN_1;


	if (selectionType == SELECTIONTYPE_UNIT && g_unitSelected == NULL) {
		selectionType = SELECTIONTYPE_STRUCTURE;
	}

	if (selectionType == SELECTIONTYPE_STRUCTURE && g_unitSelected != NULL) {
		Unit_InvalidateSpriteAppearance(g_unitSelected);
		g_unitSelected = NULL;
	}

#ifdef TOS
	if (Video_Atari_CursorDirect()) target = SCREEN_0;
#endif
	oldScreenID = GFX_Screen_SetActive(target);

	if (g_selectionType != selectionType) {
		uint16 oldSelectionType = g_selectionType;
		bool redrawAllWidgets = true;
		bool skipIntroWidgetDraw = false;

#ifdef TOS
		bool deferActionPanel = false;
		/* Don't flash the headers before the logos, but keep their visibility:
		 * the first battlefield redraw uses it before updating widget flags. */
		skipIntroWidgetDraw = target == SCREEN_0 && selectionType == SELECTIONTYPE_INTRO;
		/* Unit/target share the base widgets; the panel redraw handles their differences. */
		GUI_Widget_InvalidateIdleBattle();
		redrawAllWidgets = !s_factoryReturnPreserved && !(Video_Atari_CursorDirect()
			&& ((oldSelectionType == SELECTIONTYPE_UNIT && selectionType == SELECTIONTYPE_TARGET)
				|| (oldSelectionType == SELECTIONTYPE_TARGET && selectionType == SELECTIONTYPE_UNIT)));
		Video_Atari_PlacementHide();
		/* Panel writes can sync the pointer before the viewport prepares its target frame. */
		if (!redrawAllWidgets && GUI_Widget_Viewport_TileCursorActive()) Video_Atari_PlacementCursor(true);
#endif
		Timer_SetTimer(TIMER_GAME, false);

		g_selectionType = selectionType;
		g_selectionTypeNew = selectionType;
		g_var_37B8 = true;

		switch (oldSelectionType) {
			case SELECTIONTYPE_PLACE:
				Map_SetSelection(g_structureActivePosition);
				/* Fall-through */
			case SELECTIONTYPE_TARGET:
			case SELECTIONTYPE_STRUCTURE:
				g_cursorDefaultSpriteID = 0;
				GUI_DisplayText(NULL, -1);
				break;

			case SELECTIONTYPE_UNIT:
				if (g_unitSelected != NULL && selectionType != SELECTIONTYPE_TARGET && selectionType != SELECTIONTYPE_UNIT) {
					Unit_PrepareSpriteChange(g_unitSelected, UNIT_SPRITE_SELECTION);
					Unit_UpdateMap(UNIT_UPDATE_MAP_REPAINT, g_unitSelected);
					g_unitSelected = NULL;
				}
				break;

			default:
				break;
		}

		if (g_table_selectionType[oldSelectionType].variable_04 && g_table_selectionType[selectionType].variable_06
#ifdef TOS
		    && !s_factoryReturnPreserved
#endif
		) {
			g_viewport_forceRedraw = true;
			g_viewport_fadein = Config_ViewportFadeEnabled();

#ifdef TOS
			/* The structure transition resets widget visibility below. Paint
			 * the native sidebar only after that reset. */
			deferActionPanel = target == SCREEN_0 && selectionType == SELECTIONTYPE_STRUCTURE;
			GUI_DrawInterfaceAndRadarInternal(SCREEN_0, deferActionPanel);
#else
			GUI_DrawInterfaceAndRadar(SCREEN_0);
#endif
		}

		Widget_SetCurrentWidget(g_table_selectionType[selectionType].defaultWidget);

		if (g_curWidgetIndex != 0) {
			GUI_Widget_DrawBorder(g_curWidgetIndex, 0, false);
		}

		if (selectionType != SELECTIONTYPE_MENTAT
#ifdef TOS
		    && !s_factoryReturnPreserved
#endif
		) {
			Widget *w = g_widgetLinkedListHead;

			while (w != NULL) {
				const int8 *s = g_table_selectionType[selectionType].visibleWidgets;
				bool wasInvisible = w->flags.invisible;
#ifdef TOS
				/* GUI_Widget_DrawAll below repaints everything; drawing here as well would double the work. */
				bool redrawWidget = !redrawAllWidgets && w->state.selected;
#else
				bool redrawWidget = redrawAllWidgets || w->state.selected;
#endif

				w->state.selected = false;
				w->flags.invisible = true;

				for (; *s != -1; s++) {
					if (*s == w->index) {
						w->flags.invisible = false;
						break;
					}
				}

#ifdef TOS
				if (!skipIntroWidgetDraw && !redrawAllWidgets &&
				    (redrawWidget || wasInvisible != w->flags.invisible)) GUI_Widget_Draw(w);
#else
				if (redrawWidget || wasInvisible != w->flags.invisible) GUI_Widget_Draw(w);
#endif
				w = GUI_Widget_GetNext(w);
			}

			if (redrawAllWidgets && !skipIntroWidgetDraw) GUI_Widget_DrawAll(g_widgetLinkedListHead);
		}
		if (selectionType != SELECTIONTYPE_MENTAT) g_textDisplayNeedsUpdate = true;

		switch (g_selectionType) {
			case SELECTIONTYPE_MENTAT:
				if (oldSelectionType != SELECTIONTYPE_INTRO) {
					g_cursorSpriteID = 0;

					Sprites_SetMouseSprite(0, 0, g_sprites[0]);
				}

				Widget_SetCurrentWidget(g_table_selectionType[selectionType].defaultWidget);
				break;

			case SELECTIONTYPE_TARGET:
				g_structureActivePosition = g_selectionPosition;
				GUI_Widget_ActionPanel_Draw(true);

				g_cursorDefaultSpriteID = 5;

				Timer_SetTimer(TIMER_GAME, true);
				break;

			case SELECTIONTYPE_PLACE:
				Unit_Select(NULL);
				GUI_Widget_ActionPanel_Draw(true);

				Map_SetSelectionSize(g_table_structureInfo[g_structureActiveType].layout);

				Timer_SetTimer(TIMER_GAME, true);
				break;

			case SELECTIONTYPE_UNIT:
				GUI_Widget_ActionPanel_Draw(true);

				Timer_SetTimer(TIMER_GAME, true);
				break;

			case SELECTIONTYPE_STRUCTURE:
#ifdef TOS
				if (!s_factoryReturnPreserved)
#endif
					GUI_Widget_ActionPanel_Draw(true);

#ifdef TOS
				if (deferActionPanel) {
					GUI_DrawScreen(SCREEN_0);
					GUI_Widget_MarkWindowPainted(g_widgetLinkedListHead);
				}
#endif
				Timer_SetTimer(TIMER_GAME, true);
				break;

			default: break;
		}
	}

	GFX_Screen_SetActive(oldScreenID);
}

/**
 * Sets the colours to be used when drawing chars.
 * @param colours The colours to use.
 * @param min The index of the first colour to set.
 * @param max The index of the last colour to set.
 */
void GUI_InitColors(const uint8 *colours, uint8 first, uint8 last)
{
	uint8 i;

	first &= 0xF;
	last &= 0xF;

	if (last < first || colours == NULL) return;

	for (i = first; i < last + 1; i++) g_colours[i] = *colours++;
}

/**
 * Get how the given point must be clipped.
 * @param x The X-coordinate of the point.
 * @param y The Y-coordinate of the point.
 * @return A bitset.
 */
static uint16 GetNeededClipping(int16 x, int16 y)
{
	uint16 flags = 0;

	if (y < g_clipping.top)    flags |= 0x1;
	if (y > g_clipping.bottom) flags |= 0x2;
	if (x < g_clipping.left)   flags |= 0x4;
	if (x > g_clipping.right)  flags |= 0x8;

	return flags;
}

/**
 * Applies top clipping to a line.
 * @param x1 Pointer to the X-coordinate of the begin of the line.
 * @param y1 Pointer to the Y-coordinate of the begin of the line.
 * @param x2 The X-coordinate of the end of the line.
 * @param y2 The Y-coordinate of the end of the line.
 */
static void ClipTop(int16 *x1, int16 *y1, int16 x2, int16 y2)
{
	*x1 += (x2 - *x1) * (g_clipping.top - *y1) / (y2 - *y1);
	*y1 = g_clipping.top;
}

/**
 * Applies bottom clipping to a line.
 * @param x1 Pointer to the X-coordinate of the begin of the line.
 * @param y1 Pointer to the Y-coordinate of the begin of the line.
 * @param x2 The X-coordinate of the end of the line.
 * @param y2 The Y-coordinate of the end of the line.
 */
static void ClipBottom(int16 *x1, int16 *y1, int16 x2, int16 y2)
{
	*x1 += (x2 - *x1) * (*y1 - g_clipping.bottom) / (*y1 - y2);
	*y1 = g_clipping.bottom;
}

/**
 * Applies left clipping to a line.
 * @param x1 Pointer to the X-coordinate of the begin of the line.
 * @param y1 Pointer to the Y-coordinate of the begin of the line.
 * @param x2 The X-coordinate of the end of the line.
 * @param y2 The Y-coordinate of the end of the line.
 */
static void ClipLeft(int16 *x1, int16 *y1, int16 x2, int16 y2)
{
	*y1 += (y2 - *y1) * (g_clipping.left - *x1) / (x2 - *x1);
	*x1 = g_clipping.left;
}

/**
 * Applies right clipping to a line.
 * @param x1 Pointer to the X-coordinate of the begin of the line.
 * @param y1 Pointer to the Y-coordinate of the begin of the line.
 * @param x2 The X-coordinate of the end of the line.
 * @param y2 The Y-coordinate of the end of the line.
 */
static void ClipRight(int16 *x1, int16 *y1, int16 x2, int16 y2)
{
	*y1 += (y2 - *y1) * (*x1 - g_clipping.right) / (*x1 - x2);
	*x1 = g_clipping.right;
}

/**
 * Draws a line from (x1, y1) to (x2, y2) using given colour.
 * @param x1 The X-coordinate of the begin of the line.
 * @param y1 The Y-coordinate of the begin of the line.
 * @param x2 The X-coordinate of the end of the line.
 * @param y2 The Y-coordinate of the end of the line.
 * @param colour The colour to use to draw the line.
 */
void GUI_DrawLine(int16 x1, int16 y1, int16 x2, int16 y2, uint8 colour)
{
	uint8 *screen;
	int16 increment = 1;

	if (x1 < g_clipping.left || x1 > g_clipping.right || y1 < g_clipping.top || y1 > g_clipping.bottom || x2 < g_clipping.left || x2 > g_clipping.right || y2 < g_clipping.top || y2 > g_clipping.bottom) {
		while (true) {
			uint16 clip1 = GetNeededClipping(x1, y1);
			uint16 clip2 = GetNeededClipping(x2, y2);

			if (clip1 == 0 && clip2 == 0) break;
			if ((clip1 & clip2) != 0) return;

			switch (clip1) {
				case 1: case 9:  ClipTop(&x1, &y1, x2, y2); break;
				case 2: case 6:  ClipBottom(&x1, &y1, x2, y2); break;
				case 4: case 5:  ClipLeft(&x1, &y1, x2, y2); break;
				case 8: case 10: ClipRight(&x1, &y1, x2, y2); break;
				default:
					switch (clip2) {
						case 1: case 9:  ClipTop(&x2, &y2, x1, y1); break;
						case 2: case 6:  ClipBottom(&x2, &y2, x1, y1); break;
						case 4: case 5:  ClipLeft(&x2, &y2, x1, y1); break;
						case 8: case 10: ClipRight(&x2, &y2, x1, y1); break;
						default: break;
					}
			}
		}
	}

#ifdef TOS
	if (GUI_Sidebar_Active()) {
		assert(x1 == x2 || y1 == y2);
		GUI_Sidebar_Fill(min(x1, x2), min(y1, y2), max(x1, x2), max(y1, y2), colour);
		return;
	}
#endif
	y2 -= y1;

	if (y2 == 0) {
		if (x1 >= x2) {
			int16 x = x1;
			x1 = x2;
			x2 = x;
		}

		x2 -= x1 - 1;

#ifdef TOS
		/* EXPERIMENT: skip-write style barrier -- horizontal segment has
		 * a direct planar fill equivalent, so skip the chunky memset
		 * entirely on ST/STE direct-cursor builds (this is the fast path
		 * GUI_DrawBorder's top/bottom edges always take). */
		if (GFX_Screen_IsActive(SCREEN_0) && Video_Atari_CursorDirect()) {
			Video_Atari_PresentFill(x1, y1, (uint16)x2, 1, colour);
			return;
		}
#endif

		screen = (uint8 *)GFX_Screen_GetActive() + y1 * SCREEN_WIDTH + x1;

		memset(screen, colour, x2);
		return;
	}

	if (y2 < 0) {
		int16 x = x1;
		x1 = x2;
		x2 = x;
		y2 = -y2;
		y1 -= y2;
	}

	x2 -= x1;
	if (x2 == 0) {
#ifdef TOS
		/* EXPERIMENT: same skip-write barrier as the horizontal case above,
		 * for vertical segments (GUI_DrawBorder's left/right edges). */
		if (GFX_Screen_IsActive(SCREEN_0) && Video_Atari_CursorDirect()) {
			Video_Atari_PresentFill(x1, y1, 1, (uint16)y2, colour);
			return;
		}
#endif

		screen = (uint8 *)GFX_Screen_GetActive() + y1 * SCREEN_WIDTH + x1;

		while (y2-- != 0) {
			*screen = colour;
			screen += SCREEN_WIDTH;
		}

		return;
	}

	screen = (uint8 *)GFX_Screen_GetActive() + y1 * SCREEN_WIDTH;

	if (x2 < 0) {
		x2 = -x2;
		increment = -1;
	}

	if (x2 < y2) {
		int16 full = y2;
		int16 half = y2 / 2;
		screen += x1;
		while (true) {
			*screen = colour;
			if (y2-- == 0) return;
			screen += SCREEN_WIDTH;
			half -= x2;
			if (half < 0) {
				half += full;
				screen += increment;
			}
		}
	} else {
		int16 full = x2;
		int16 half = x2 / 2;
		screen += x1;
		while (true) {
			*screen = colour;
			if (x2-- == 0) return;
			screen += increment;
			half -= y2;
			if (half < 0) {
				half += full;
				screen += SCREEN_WIDTH;
			}
		}
	}
}

/**
 * Sets the clipping area.
 * @param left The left clipping.
 * @param top The top clipping.
 * @param right The right clipping.
 * @param bottom The bottom clipping.
 */
void GUI_SetClippingArea(uint16 left, uint16 top, uint16 right, uint16 bottom)
{
	g_clipping.left   = left;
	g_clipping.top    = top;
	g_clipping.right  = right;
	g_clipping.bottom = bottom;
}

/**
 * Wrapper around GFX_Screen_Copy. Protects against wrong input values.
 * @param xSrc The X-coordinate on the source divided by 8.
 * @param ySrc The Y-coordinate on the source.
 * @param xDst The X-coordinate on the destination divided by 8.
 * @param yDst The Y-coordinate on the destination.
 * @param width The width divided by 8.
 * @param height The height.
 * @param screenSrc The ID of the source screen.
 * @param screenDst The ID of the destination screen.
 */
void GUI_Screen_Copy(int16 xSrc, int16 ySrc, int16 xDst, int16 yDst, int16 width, int16 height, Screen screenSrc, Screen screenDst)
{
	if (width  > SCREEN_WIDTH / 8) width  = SCREEN_WIDTH / 8;
	if (height > SCREEN_HEIGHT)    height = SCREEN_HEIGHT;

	if (xSrc < 0) {
		xDst -= xSrc;
		width += xSrc;
		xSrc = 0;
	}

	if (xSrc >= SCREEN_WIDTH / 8 || xDst >= SCREEN_WIDTH / 8) return;

	if (xDst < 0) {
		xSrc -= xDst;
		width += xDst;
		xDst = 0;
	}

	if (ySrc < 0) {
		yDst -= ySrc;
		height += ySrc;
		ySrc = 0;
	}

	if (yDst < 0) {
		ySrc -= yDst;
		height += yDst;
		yDst = 0;
	}

	GFX_Screen_Copy(xSrc * 8, ySrc, xDst * 8, yDst, width * 8, height, screenSrc, screenDst);
}

#ifdef ATARI_ST_ONLY
static void GUI_FactoryWindow_DrawButton(Widget *w)
{
	const WidgetInfo *wi = &g_table_factoryWidgetInfo[w->index - 46];
	uint16 index = wi->spriteID - ATARI_FACTORY_BUTTON_FIRST + (w->state.selected || w->state.hover2);
	uint16 stride, phase = w->offsetX & 15;
	const uint16 *pixels = AtariCPS_FactoryButton(s_factoryButtons, index, &stride);

	assert(pixels != NULL && w->parentID == 0);
	Video_Atari_PublishNativeRect(pixels, pixels + stride / 4 * ATARI_FACTORY_BUTTON_HEIGHT,
	    stride, phase, w->width, ATARI_FACTORY_BUTTON_HEIGHT, w->offsetX, w->offsetY);
}
#endif

static uint32 GCC_OPTIMIZE_SIZE GUI_FactoryWindow_CreateWidgets(void)
{
	uint16 i;
	uint16 count = 0;
	WidgetInfo *wi = g_table_factoryWidgetInfo;
	Widget *w = s_factoryWindowWidgets;

	memset(w, 0, 13 * sizeof(Widget));

	for (i = 0; i < 13; i++, wi++) {
		if ((i == 8 || i == 9 || i == 10 || i == 12) && !g_factoryWindowStarport) continue;
		if (i == 11 && g_factoryWindowStarport) continue;
		if (i == 7 && g_factoryWindowUpgradeCost == 0) continue;

		count++;

		w->index     = i + 46;
		memset(&w->state, 0, sizeof(w->state));
		w->offsetX   = wi->offsetX;
		w->offsetY   = wi->offsetY;
		w->flags.requiresClick = (wi->flags & 0x0001) ? true : false;
		w->flags.notused1 = (wi->flags & 0x0002) ? true : false;
		w->flags.clickAsHover = (wi->flags & 0x0004) ? true : false;
		w->flags.invisible = (wi->flags & 0x0008) ? true : false;
		w->flags.greyWhenInvisible = (wi->flags & 0x0010) ? true : false;
		w->flags.noClickCascade = (wi->flags & 0x0020) ? true : false;
		w->flags.loseSelect = (wi->flags & 0x0040) ? true : false;
		w->flags.notused2 = (wi->flags & 0x0080) ? true : false;
		w->flags.buttonFilterLeft = (wi->flags >> 8) & 0x0f;
		w->flags.buttonFilterRight = (wi->flags >> 12) & 0x0f;
		w->shortcut  = (wi->shortcut < 0) ? abs(wi->shortcut) : GUI_Widget_GetShortcut(*String_Get_ByIndex(wi->shortcut));
		w->clickProc = wi->clickProc;
		w->width     = wi->width;
		w->height    = wi->height;

		if (wi->spriteID < 0) {
			w->drawModeNormal   = DRAW_MODE_NONE;
			w->drawModeSelected = DRAW_MODE_NONE;
			w->drawModeDown     = DRAW_MODE_NONE;
		} else {
#ifdef ATARI_ST_ONLY
			w->drawModeNormal   = DRAW_MODE_CUSTOM_PROC;
			w->drawModeSelected = DRAW_MODE_CUSTOM_PROC;
			w->drawModeDown     = DRAW_MODE_CUSTOM_PROC;
			w->drawParameterNormal.proc   = GUI_FactoryWindow_DrawButton;
			w->drawParameterSelected.proc = GUI_FactoryWindow_DrawButton;
			w->drawParameterDown.proc     = GUI_FactoryWindow_DrawButton;
#else
			w->drawModeNormal   = DRAW_MODE_SPRITE_HOUSE_INK;
			w->drawModeSelected = DRAW_MODE_SPRITE_HOUSE_INK;
			w->drawModeDown     = DRAW_MODE_SPRITE_HOUSE_INK;
			w->drawParameterNormal.sprite   = g_sprites[wi->spriteID];
			w->drawParameterSelected.sprite = g_sprites[wi->spriteID + 1];
			w->drawParameterDown.sprite     = g_sprites[wi->spriteID + 1];
#endif
		}

		if (i != 0) {
			g_widgetInvoiceTail = GUI_Widget_Link(g_widgetInvoiceTail, w);
		} else {
			g_widgetInvoiceTail = w;
		}

		w++;
	}

	GUI_Widget_DrawAll(g_widgetInvoiceTail);

	return count * sizeof(Widget);
}

#ifndef ATARI_ST_ONLY
static uint32 GCC_OPTIMIZE_SIZE GUI_FactoryWindow_LoadGraymapTbl(void)
{
	uint8 fileID;

	fileID = File_Open("GRAYRMAP.TBL", FILE_MODE_READ);
	File_Read(fileID, s_factoryWindowGraymapTbl, 256);
	File_Close(fileID);

	return 256;
}
#endif

static uint16 GCC_OPTIMIZE_SIZE GUI_FactoryWindow_CalculateStarportPrice(uint16 credits)
{
	credits = (credits / 10) * 4 + (credits / 10) * (Tools_RandomLCG_Range(0, 6) + Tools_RandomLCG_Range(0, 6));

	return min(credits, 999);
}

static int GCC_OPTIMIZE_SIZE GUI_FactoryWindow_Sorter(const void *a, const void *b)
{
	const FactoryWindowItem *pa = a;
	const FactoryWindowItem *pb = b;

	return pb->sortPriority - pa->sortPriority;
}

static void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_InitItems(void)
{
	g_factoryWindowTotal = 0;
	g_factoryWindowSelected = 0;
	g_factoryWindowBase = 0;

	memset(g_factoryWindowItems, 0, 25 * sizeof(FactoryWindowItem));

	if (g_factoryWindowStarport) {
		uint16 seconds = (g_timerGame - g_tickScenarioStart) / 60;
		uint16 seed = (seconds / 60) + g_scenarioID + g_playerHouseID;
		seed *= seed;

		Tools_RandomLCG_Seed(seed);
	}

	if (!g_factoryWindowConstructionYard) {
		uint16 i;

		for (i = 0; i < UNIT_MAX; i++) {
			ObjectInfo *oi = &g_table_unitInfo[i].o;

			if (oi->available == 0) continue;

			g_factoryWindowItems[g_factoryWindowTotal].objectInfo = oi;
			g_factoryWindowItems[g_factoryWindowTotal].objectType = i;

			if (g_factoryWindowStarport) {
				g_factoryWindowItems[g_factoryWindowTotal].credits = GUI_FactoryWindow_CalculateStarportPrice(oi->buildCredits);
			} else {
				g_factoryWindowItems[g_factoryWindowTotal].credits = oi->buildCredits;
			}

			g_factoryWindowItems[g_factoryWindowTotal].sortPriority = oi->sortPriority;

			g_factoryWindowTotal++;
		}
	} else {
		uint16 i;

		for (i = 0; i < STRUCTURE_MAX; i++) {
			ObjectInfo *oi = &g_table_structureInfo[i].o;

			if (oi->available == 0) continue;

			g_factoryWindowItems[g_factoryWindowTotal].objectInfo    = oi;
			g_factoryWindowItems[g_factoryWindowTotal].objectType    = i;
			g_factoryWindowItems[g_factoryWindowTotal].credits       = oi->buildCredits;
			g_factoryWindowItems[g_factoryWindowTotal].sortPriority  = oi->sortPriority;

			if (i == 0 || i == 1) g_factoryWindowItems[g_factoryWindowTotal].sortPriority = 0x64;

			g_factoryWindowTotal++;
		}
	}

	if (g_factoryWindowTotal == 0) {
		GUI_DisplayModalMessage("ERROR: No items in construction list!", 0xFFFF);
		PrepareEnd();
		exit(0);
	}

	qsort(g_factoryWindowItems, g_factoryWindowTotal, sizeof(FactoryWindowItem), GUI_FactoryWindow_Sorter);
}

static const uint8 s_factoryTrimX8[HOUSE_MAX] = { 0, 0, 16, 0, 0, 0 };
static const uint8 s_factoryTrimY[HOUSE_MAX] = { 8, 152, 48, 0, 0, 0 };

#ifdef TOS
enum { FACTORY_ROW_WORDS = SCREEN_WIDTH / 4 };

static void GUI_FactoryBackgroundTrim(uint16 *page)
{
	uint16 top, row;
	uint16 x8 = s_factoryTrimX8[g_playerHouseID], y = s_factoryTrimY[g_playerHouseID];
	bool mono = Video_Atari_Mono();

	/* Match the legacy row order even when source and destination overlap.
	 * Source and destination origins have matching dither phase. */
	for (top = 8; top <= 152; top += 144) {
		for (row = 0; row < 40; row++) {
			uint16 *dst = page + (top + row) * FACTORY_ROW_WORDS;
			const uint16 *src = page + (y + row) * FACTORY_ROW_WORDS + (mono ? x8 : x8 * 2);
			if (mono) {
				memmove(dst, src, 7 * sizeof(*dst));
				memmove(dst + FACTORY_ROW_WORDS / 2, src + FACTORY_ROW_WORDS / 2, 7 * sizeof(*dst));
			} else {
				uint16 plane;
				memmove(dst, src, 12 * sizeof(*dst));
				for (plane = 12; plane < 16; plane++)
					dst[plane] = (dst[plane] & 0x00FFu) | (src[plane] & 0xFF00u);
			}
		}
	}
}

static void GUI_FactoryBackgroundPresent(void)
{
	uint8 caption[64 * 12];
	uint16 planar[64 * 12 / 4];
	const AtariDitherSource source = {caption, 64, 12, 64, 192, 2, 1, 1};

#ifdef ATARI_ST_ONLY
	uint16 *page = Video_Atari_LiveBegin(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
	bool loaded = AtariCPS_Load("CHOAM.CPS", 0, page, g_remap, &s_factoryWindowBackgroundColour);

	if (loaded) GUI_FactoryBackgroundTrim(page);
	Video_Atari_LiveEnd(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
	if (!loaded) GUI_Atari_ArtworkError("Missing or unusable artwork: ", "CHOAM.CPS");
#else
	if (!AtariCPS_Load("CHOAM.CPS", 0, s_factoryWindowWsaBuffer, g_remap, &s_factoryWindowBackgroundColour))
		GUI_Atari_ArtworkError("Missing or unusable artwork: ", "CHOAM.CPS");
	GUI_FactoryBackgroundTrim(s_factoryWindowWsaBuffer);
	if (!Video_Atari_PresentPlanarRect(s_factoryWindowWsaBuffer, SCREEN_WIDTH / 2, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT))
		GUI_Atari_ArtworkError("Cannot display Factory artwork.", NULL);
#endif
	/* Keep the stock caption cutout for the localized Factory sprite. */
	memset(caption, 0x73, sizeof(caption));
	Video_Atari_PreparePlanar(&source, NULL, planar);
	if (!Video_Atari_PresentPlanarSubRect(planar, 32, 8, 200, 2, 56, 12))
		GUI_Atari_ArtworkError("Cannot display the Factory caption backing.", NULL);
}
#endif

#ifdef TOS
enum {
	FACTORY_SCROLL_X = 72, FACTORY_SCROLL_WIDTH = 32, FACTORY_SCROLL_HEIGHT = 136,
	FACTORY_SCROLL_PHASE = FACTORY_SCROLL_X & 15, FACTORY_SCROLL_PADDED = 48,
	FACTORY_SCROLL_STRIDE = FACTORY_SCROLL_PADDED / 4
};

#ifdef ATARI_ST_ONLY
static void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_BlitPreparedIcon(uint16 *dst, uint16 stride,
	uint16 rows, const ObjectInfo *oi)
{
	static const uint16 cross[16] = {
		0xc003, 0xe007, 0x700e, 0x381c, 0x1c38, 0x0e70, 0x07e0, 0x03c0,
		0x03c0, 0x07e0, 0x0e70, 0x1c38, 0x381c, 0x700e, 0xe007, 0xc003
	};
	AtariShape icon;
	if (!AtariShapes_Get(oi->spriteID, &icon))
		GUI_Atari_ArtworkError("Cannot load prepared Factory portrait.", NULL);
	Video_Atari_BlitPlanarSprite(dst, stride, FACTORY_SCROLL_PADDED / 16,
	    icon.pixels, icon.masks, icon.width, min(icon.height, rows), FACTORY_SCROLL_PHASE);
	if (oi->available != -1 || rows <= 4) return;
	Video_Atari_PaintPlanar(dst, stride, 16, 4, 16, min(16, rows - 4),
	    cross, 1, Video_Atari_Mono() ? 0 : 2, 0, 0);
}
#else
static void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_PreparePlanarIcon(GUI_PlanarSprite *frame, const ObjectInfo *oi, uint16 x, uint16 y)
{
	const uint8 *remap = oi->available == -1 ? s_factoryWindowGraymapTbl : NULL;

	if (!GUI_PreparePlanarSprite(frame, g_sprites[oi->spriteID], x, y, remap) ||
	    frame->pixels == NULL)
		GUI_Atari_ArtworkError("Cannot prepare a Factory icon.", NULL);
}
#endif
#endif

static void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_DrawInitialIcons(Screen screen)
{
#ifdef TOS
	if (screen == SCREEN_0) GUI_Mouse_Hide_Safe();
#endif
	for (int16 i = 0; i < 4; i++) {
		const FactoryWindowItem *item = GUI_FactoryWindow_GetItem(i);
		const ObjectInfo *oi;
		uint16 y = 24 + i * 32;

		if (item == NULL) continue;
		oi = item->objectInfo;
#ifdef TOS
		if (screen == SCREEN_0) {
#ifdef ATARI_ST_ONLY
			uint16 left = FACTORY_SCROLL_X & ~15;
			uint16 *dst = Video_Atari_LiveBegin(left, y, FACTORY_SCROLL_PADDED, 24);
			GUI_FactoryWindow_BlitPreparedIcon(dst, SCREEN_WIDTH / 4, 24, oi);
			Video_Atari_LiveEnd(left, y, FACTORY_SCROLL_PADDED, 24);
#else
			GUI_PlanarSprite frame = {0};
			uint16 left = FACTORY_SCROLL_X & ~15;
			uint16 *dst;

			GUI_FactoryWindow_PreparePlanarIcon(&frame, oi, FACTORY_SCROLL_X, y);
			dst = Video_Atari_LiveBegin(left, y, frame.width, frame.height);
			Video_Atari_BlitPlanarSprite(dst, SCREEN_WIDTH / 4, frame.width / 16, frame.pixels,
			    frame.pixels + (uint32)(frame.width / 4) * frame.height, frame.width, frame.height, 0);
			Video_Atari_LiveEnd(left, y, frame.width, frame.height);
			free(frame.pixels);
#endif
			continue;
		}
#endif
#ifndef ATARI_ST_ONLY
		if (oi->available == -1) {
			GUI_DrawSprite(screen, g_sprites[oi->spriteID], oi->spriteID, GUI_SPRITE_COLOUR_EMBEDDED, 72, y, 0, DRAWSPRITE_FLAG_REMAP, s_factoryWindowGraymapTbl, 1);
		} else {
			GUI_DrawSprite(screen, g_sprites[oi->spriteID], oi->spriteID, GUI_SPRITE_COLOUR_EMBEDDED, 72, y, 0, 0);
		}
#endif
	}
#ifdef TOS
	if (screen == SCREEN_0) GUI_Mouse_Show_Safe();
#endif
}

static void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_Init(void)
{
	Screen oldScreenID;
	Screen drawScreen = SCREEN_1;
	int16 i;

#ifdef TOS
	if (Video_Atari_CursorDirect()) drawScreen = SCREEN_0;
#endif
	oldScreenID = GFX_Screen_SetActive(drawScreen);

#ifdef TOS
	if (drawScreen == SCREEN_0) {
		GUI_Mouse_Hide_Safe();
		GUI_FactoryBackgroundPresent();
		if (!GUI_PrepareCreditsCaption()) GUI_Atari_ArtworkError("Cannot prepare the Factory credits label.", NULL);
		GUI_PresentCreditsCaption();
		GUI_Mouse_Show_Safe();
	}
#endif
	if (drawScreen == SCREEN_1) {
		Sprites_LoadImage("CHOAM.CPS", SCREEN_1, NULL);
		GUI_DrawCreditsCaption();

		GUI_Palette_RemapScreen(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, SCREEN_1, g_remap);

		GUI_Screen_Copy(s_factoryTrimX8[g_playerHouseID], s_factoryTrimY[g_playerHouseID], 0, 8, 7, 40, SCREEN_1, SCREEN_1);
		GUI_Screen_Copy(s_factoryTrimX8[g_playerHouseID], s_factoryTrimY[g_playerHouseID], 0, 152, 7, 40, SCREEN_1, SCREEN_1);
	}

	GUI_FactoryWindow_CreateWidgets();
#ifndef ATARI_ST_ONLY
	GUI_FactoryWindow_LoadGraymapTbl();
#endif
	GUI_FactoryWindow_InitItems();

	for (i = g_factoryWindowTotal; i < 4; i++) GUI_Widget_MakeInvisible(GUI_Widget_Get_ByIndex(g_widgetInvoiceTail, i + 46));

	GUI_FactoryWindow_DrawInitialIcons(drawScreen);

	g_factoryWindowBase = 0;
	g_factoryWindowSelected = 0;

#ifndef ATARI_ST_ONLY
#ifdef TOS
	if (!Video_Atari_CursorDirect())
#endif
	{
		void *wsa;
		const ObjectInfo *oi = g_factoryWindowItems[0].objectInfo;
		wsa = WSA_LoadFile(oi->wsa, s_factoryWindowWsaBuffer, sizeof(s_factoryWindowWsaBuffer), false, false);
		WSA_DisplayFrame(wsa, 0, 128, 48, SCREEN_1);
		WSA_Unload(wsa);
	}
#endif

	if (drawScreen == SCREEN_1) {
		GUI_Mouse_Hide_Safe();
		GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, SCREEN_HEIGHT, SCREEN_1, SCREEN_0);
		GUI_Mouse_Show_Safe();

		s_factoryWindowBackgroundColour = GFX_GetPixel(72, 23);
		GUI_DrawFilledRectangle(64, 0, 112, SCREEN_HEIGHT - 1, s_factoryWindowBackgroundColour);
	}

	GUI_FactoryWindow_PrepareScrollList();

	GFX_Screen_SetActive(SCREEN_0);

	GUI_FactoryWindow_DrawDetails();

	GUI_DrawCredits(g_playerHouseID, 1);

	GFX_Screen_SetActive(oldScreenID);
}

#ifdef TOS
typedef struct FactoryPageKey {
	uint16 upgradeCost;
	uint8 house, structureType;
	bool constructionYard;
	int8 available[max(UNIT_MAX, STRUCTURE_MAX)];
} FactoryPageKey;

static FactoryPageKey s_factoryPageKey;

static bool GCC_OPTIMIZE_SIZE GUI_FactoryWindow_MatchPage(FactoryPageKey *key, uint8 structureType)
{
	uint16 count = g_factoryWindowConstructionYard ? STRUCTURE_MAX : UNIT_MAX;

	key->upgradeCost = g_factoryWindowUpgradeCost;
	key->house = g_playerHouseID;
	key->structureType = structureType;
	key->constructionYard = g_factoryWindowConstructionYard;
	for (uint16 i = 0; i < count; i++)
		key->available[i] = key->constructionYard ?
		    g_table_structureInfo[i].o.available : g_table_unitInfo[i].o.available;

	return key->upgradeCost == s_factoryPageKey.upgradeCost &&
	    key->house == s_factoryPageKey.house && key->structureType == s_factoryPageKey.structureType &&
	    key->constructionYard == s_factoryPageKey.constructionYard &&
	    memcmp(key->available, s_factoryPageKey.available, count) == 0;
}

static void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_ResumePage(void)
{
	for (uint16 i = 0; i < g_factoryWindowTotal; i++) g_factoryWindowItems[i].amount = 0;

	for (Widget *w = g_widgetInvoiceTail; w != NULL; w = GUI_Widget_GetNext(w)) {
		bool active = w->state.selected || w->state.hover1 || w->state.hover2;
		memset(&w->state, 0, sizeof(w->state));
		if (active) GUI_Widget_Draw(w);
	}
	GUI_DrawCredits(g_playerHouseID, 1);
}
#endif

/** Display the production window for a structure of the given type. */
FactoryResult GCC_OPTIMIZE_SIZE GUI_DisplayFactoryWindow(uint8 structureType, uint16 upgradeCost)
{
	const bool isStarPort = structureType == STRUCTURE_STARPORT;
	Screen oldScreenID;
	uint8 backup[3];
#ifdef TOS
	FactoryPageKey key = {0};
	bool reused = false;
	uint16 paletteGeneration;
#endif

	oldScreenID = GFX_Screen_SetActive(SCREEN_0);

	memcpy(backup, g_palette1 + 255 * 3, 3);

	g_factoryWindowConstructionYard = structureType == STRUCTURE_CONSTRUCTION_YARD;
	g_factoryWindowStarport = isStarPort;
	g_factoryWindowUpgradeCost = upgradeCost;
	g_factoryWindowOrdered = 0;

#ifdef ATARI_ST_ONLY
	const char *buttonSource = String_GenerateFilename("CHOAM");
	if (!File_Exists(buttonSource)) buttonSource = ATARI_FACTORY_BUTTON_FALLBACK;
	s_factoryButtons = AtariCPS_LoadFactoryButtons(buttonSource, g_playerHouseID);
	if (s_factoryButtons == NULL) GUI_Atari_ArtworkError("Missing or unusable Factory buttons: ", buttonSource);
#endif

#ifdef TOS
	s_factoryReturnPreserved = false;
	if (!isStarPort && GUI_FactoryWindow_MatchPage(&key, structureType))
		s_factoryPrivatePage = Video_Atari_BeginRetainedModalPage(ATARI_MODAL_FACTORY, &reused);
	else
		s_factoryPrivatePage = Video_Atari_BeginModalPage();
	paletteGeneration = Video_Atari_GetPaletteGeneration();

	if (reused) {
		GUI_FactoryWindow_ResumePage();
	} else
#endif
	{
		GUI_FactoryWindow_Init();
		GUI_FactoryWindow_UpdateSelection(true);
	}

#ifdef TOS
	if (s_factoryPrivatePage) {
		GUI_Widget_MarkWindowPainted(g_widgetInvoiceTail);
		Video_Atari_ShowModalPage(false);
	}
#endif
	for (g_factoryWindowResult = FACTORY_CONTINUE; g_factoryWindowResult == FACTORY_CONTINUE; sleepIdle()) {
		uint16 event;

		GUI_DrawCredits(g_playerHouseID, 0);

		GUI_FactoryWindow_UpdateSelection(false);

		event = GUI_Widget_HandleEvents(g_widgetInvoiceTail);

		if (event == 0x6E) GUI_Production_ResumeGame_Click(NULL);

		GUI_PaletteAnimate();
	}

	GUI_DrawCredits(g_playerHouseID, 1);

	GFX_Screen_SetActive(oldScreenID);

#ifdef TOS
	if (s_factoryPrivatePage) {
		if (!isStarPort && paletteGeneration == Video_Atari_GetPaletteGeneration()) {
			s_factoryPageKey = key;
			Video_Atari_RetainModalPage(ATARI_MODAL_FACTORY);
		}
		s_factoryPrivatePage = false;
		s_factoryReturnPreserved = g_factoryWindowResult == FACTORY_RESUME ||
		    g_factoryWindowResult == FACTORY_BUY;
		if (!s_factoryReturnPreserved) Video_Atari_EndModalPage();
		s_creditsPlanarDisplayReady = false;
	} else
#endif
	{
		GUI_FactoryWindow_B495_0F30();
		memcpy(g_palette1 + 255 * 3, backup, 3);
		GFX_SetPalette(g_palette1);
	}

	/* Visible credits have to be reset, as it might not be the real value */
	g_playerCredits = 0xFFFF;

#ifdef ATARI_ST_ONLY
	free(s_factoryButtons);
	s_factoryButtons = NULL;
#endif
	return g_factoryWindowResult;
}

void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_RestoreSelection(void)
{
#ifdef TOS
	if (s_factoryReturnPreserved) Video_Atari_PrepareModalReturn();
	else
#endif
		GFX_SetPalette(g_palette1);
	GUI_ChangeSelectionType(SELECTIONTYPE_STRUCTURE);
}

#ifdef TOS
void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_FinishReturn(void)
{
	if (!s_factoryReturnPreserved) return;
	s_factoryReturnPreserved = false;

	GUI_Widget_ActionPanel_Draw(false);
	GUI_DrawCredits(g_playerHouseID, 2);
	Video_Atari_EndModalPage();
	GUI_Widget_MarkWindowPainted(g_widgetLinkedListHead);
}
#endif

char *GUI_String_Get_ByIndex(int16 stringID)
{
	extern char g_savegameDesc[5][51];

	switch (stringID) {
		case -5: case -4: case -3: case -2: case -1: {
			char *s = g_savegameDesc[abs((int16)stringID + 1)];
			if (*s == '\0') return NULL;
			return s;
		}

		case -10:
			stringID = (g_gameConfig.music != 0) ? STR_ON : STR_OFF;
			break;

		case -11:
			stringID = (g_gameConfig.sounds != 0) ? STR_ON : STR_OFF;
			break;

		case -12: {
			static const uint16 gameSpeedStrings[] = {
				STR_SLOWEST,
				STR_SLOW,
				STR_NORMAL,
				STR_FAST,
				STR_FASTEST
			};

			stringID = gameSpeedStrings[g_gameConfig.gameSpeed];
		} break;

		case -13:
			stringID = (g_gameConfig.hints != 0) ? STR_ON : STR_OFF;
			break;

		case -14:
			stringID = (g_gameConfig.autoScroll != 0) ? STR_ON : STR_OFF;
			break;

		default: break;
	}

	return String_Get_ByIndex(stringID);
}

static void GCC_OPTIMIZE_SIZE GUI_StrategicMap_AnimateArrows(void)
{
#ifndef TOS
	if (s_arrowAnimationTimeout >= g_timerGUI) return;
	s_arrowAnimationTimeout = g_timerGUI + 7;

	s_arrowAnimationState = (s_arrowAnimationState + 1) % 4;

	memcpy(g_palette1 + 251 * 3, s_strategicMapArrowColors + s_arrowAnimationState * 3, 4 * 3);

	GFX_SetPalette(g_palette1);
#endif
}

static void GCC_OPTIMIZE_SIZE GUI_StrategicMap_BuildArrowRemap(uint8 remap[256])
{
	GUI_Palette_CreateRemap(g_playerHouseID);
	memcpy(remap, g_remap, 256);
#ifdef TOS
	/* Use the first phase's existing house ramp without changing the palette. */
	for (uint16 i = 0; i < 4; i++) remap[251 + i] = remap[144 + i];
#endif
}

#ifdef TOS
static void GCC_OPTIMIZE_SIZE GUI_StrategicMap_ShowPlanarRect(const uint16 *page, uint16 x, uint16 y, uint16 width, uint16 height)
{
	if (!Video_Atari_PresentPlanarSubRect(page + y * (SCREEN_WIDTH / 4),
	        SCREEN_WIDTH / 2, x, x, y, width, height))
		GUI_Atari_ArtworkError("Cannot display strategic map artwork.", NULL);
}

static void GCC_OPTIMIZE_SIZE GUI_StrategicMap_CapturePlanarFrame(uint16 *page)
{
	enum { STRIDE = SCREEN_WIDTH / 4, TOP = 24, BOTTOM = 144 };
	const uint16 *live = Video_Atari_LiveBegin(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
	bool mono = Video_Atari_Mono();

	/* DUNERGN has no bezel, but pieces and arrows can extend outside its pane. */
	memcpy(page, live, TOP * STRIDE * sizeof(*page));
	memcpy(page + BOTTOM * STRIDE, live + BOTTOM * STRIDE,
	    (SCREEN_HEIGHT - BOTTOM) * STRIDE * sizeof(*page));
	for (uint16 y = TOP; y < BOTTOM; y++) {
		uint16 *dst = page + y * STRIDE;
		const uint16 *src = live + y * STRIDE;

		if (mono) {
			dst[0] = src[0];
			dst[39] = src[39];
			dst[40] = src[40];
			dst[79] = src[79];
		} else {
			for (uint16 p = 0; p < 4; p++) {
				dst[p] = (src[p] & 0xFF00) | (dst[p] & 0x00FF);
				dst[76 + p] = (src[76 + p] & 0x00FF) | (dst[76 + p] & 0xFF00);
			}
		}
	}
}

/* A NULL page targets the visible page (with the mouse already hidden). */
static void GCC_OPTIMIZE_SIZE GUI_StrategicMap_DrawPlanarSprite(uint16 *page, uint8 *sprite,
    uint16 x, uint16 y, const uint8 *remap, bool piece)
{
	GUI_PlanarSprite frame = {0};
	uint16 left = x & ~15;
	uint16 *dst;
	bool ok;

#ifdef ATARI_ST_ONLY
	if (piece) {
		uint16 phase = x & 15, width = sprite[0], height = sprite[1];
		uint16 stride = (phase + width + 15) & ~15;
		ok = (uint32)left + stride <= SCREEN_WIDTH && (uint32)y + height <= SCREEN_HEIGHT &&
		    GUI_EncodePlanarSprite(&frame, sprite + 4, stride, height, phase, 0, phase, remap, NULL, width);
	} else
#else
	VARIABLE_NOT_USED(piece);
#endif
		ok = GUI_PreparePlanarSprite(&frame, sprite, x, y, remap);
	if (!ok || frame.pixels == NULL)
		GUI_Atari_ArtworkError("Cannot prepare a strategic map sprite.", NULL);
	dst = page != NULL ? page + Video_Atari_PlanarOffset(SCREEN_WIDTH / 4, left, y) :
	    Video_Atari_LiveBegin(left, y, frame.width, frame.height);
	Video_Atari_BlitPlanarSprite(dst, SCREEN_WIDTH / 4, frame.width / 16, frame.pixels,
	    frame.pixels + (uint32)(frame.width / 4) * frame.height, frame.width, frame.height, 0);
	if (page == NULL) Video_Atari_LiveEnd(left, y, frame.width, frame.height);
	free(frame.pixels);
}

static void GCC_OPTIMIZE_SIZE GUI_StrategicMap_FlashPlanar(uint16 *page, uint16 selected, const StrategicMapData *data,
    uint8 *sprite, uint16 x, uint16 y, uint16 width, uint16 height, const uint8 *arrowRemap)
{
	uint16 left, span, stride;
	uint16 *original;

	if (width == 0 || height == 0 || (uint32)x + width > SCREEN_WIDTH ||
	    (uint32)y + height > SCREEN_HEIGHT)
		GUI_Atari_ArtworkError("Invalid strategic map selection bounds.", NULL);
	left = x & ~15;
	span = ((x + width + 15) & ~15) - left;
	stride = span / 4;
	original = malloc((uint32)stride * height * sizeof(*original));
	if (original == NULL) GUI_Atari_ArtworkError("Cannot save the strategic map selection.", NULL);
	/* Keep only the selected rectangle for the unhighlighted frames. */
	Video_Atari_CopyPlanar(original, stride, 0, 0, page, SCREEN_WIDTH / 4, left, y, span, height);
	GUI_StrategicMap_DrawPlanarSprite(page, sprite, x, y, g_remap, true);
	for (uint16 i = 0; i < 20; i++) {
		if (data[i].index == selected)
			GUI_StrategicMap_DrawPlanarSprite(page, g_sprites[505 + data[i].arrow],
			    data[i].offsetX, data[i].offsetY, arrowRemap, false);
	}
	for (uint16 i = 0; i < 4; i++) {
		GUI_Mouse_Hide_Safe();
		if ((i & 1) == 0) GUI_StrategicMap_ShowPlanarRect(page, x, y, width, height);
		else if (!Video_Atari_PresentPlanarSubRect(original, stride * 2, x - left, x, y, width, height))
			GUI_Atari_ArtworkError("Cannot restore the strategic map selection.", NULL);
		GUI_Mouse_Show_Safe();
		for (g_timerTimeout = 20; g_timerTimeout != 0; sleepIdle()) {}
	}
	free(original);
}
#endif

static void GCC_OPTIMIZE_SIZE GUI_StrategicMap_AnimateSelected(uint16 selected, StrategicMapData *data, uint16 *page)
{
	uint8 arrowRemap[256];
	char key[4];
	char buffer[81];
	long coords[2];
	int16 x;
	int16 y;
	uint8 *sprite;
	uint16 width;
	uint16 height;
	uint16 i;
#ifndef TOS
	VARIABLE_NOT_USED(page);
#endif

	GUI_StrategicMap_BuildArrowRemap(arrowRemap);

	for (i = 0; i < 20; i++) {
		GUI_StrategicMap_AnimateArrows();

		if (data[i].index == 0 || data[i].index == selected) continue;

		GUI_Mouse_Hide_Safe();
#ifdef TOS
		if (page != NULL)
			GUI_StrategicMap_ShowPlanarRect(page, data[i].offsetX, data[i].offsetY, 16, 16);
		else
#endif
			GFX_Screen_Copy2(i * 16, 0, data[i].offsetX, data[i].offsetY, 16, 16, SCREEN_1, SCREEN_0, false);
		GUI_Mouse_Show_Safe();
	}

	sprintf(key, "%d", selected);

	if (Ini_GetString("PIECES", key, NULL, buffer, sizeof(buffer) - 1, g_fileRegionINI) == NULL ||
	    String_ParseDecimalList(buffer, coords, lengthof(coords), -32768L, 32767L) != lengthof(coords)) {
		Warning("Invalid strategic map PIECES entry: %s\n", key);
		return;
	}
	x = coords[0];
	y = coords[1];

#ifdef ATARI_ST_ONLY
	sprite = Sprites_GetStrategicPiece(selected);
	if (sprite == NULL) GUI_Atari_ArtworkError("Missing selected strategic map piece.", NULL);
	width = sprite[0];
	height = sprite[1];
#else
	sprite = g_sprites[477 + selected];
	width = Sprite_GetWidth(sprite);
	height = Sprite_GetHeight(sprite);
#endif

	x += 8;
	y += 24;

#ifdef ATARI_ST_ONLY
	GUI_StrategicMap_FlashPlanar(page, selected, data, sprite, x, y, width, height, arrowRemap);
#else
#ifdef TOS
	if (page != NULL) {
		GUI_StrategicMap_FlashPlanar(page, selected, data, sprite, x, y, width, height, arrowRemap);
		return;
	}
#endif

	GUI_Mouse_Hide_Safe();
	/* Sample the region sprite from SCREEN_1, not SCREEN_0: SCREEN_0's
	 * chunky buffer is deliberately left unmaintained by the TOS
	 * direct-to-planar bypass (see the "EXPERIMENT" comment in
	 * GFX_Screen_Copy()), so it holds stale/garbage data here. SCREEN_1
	 * still holds the exact chunky pixels GUI_StrategicMap_DrawRegion()
	 * drew at this same (x, y) position, unmodified since -- use the
	 * overlap-safe same-buffer copy since (x, y) can legitimately land
	 * close to the (16, 16) destination for regions near the top-left
	 * of the viewport. */
	GFX_Screen_CopyOverlap(x, y, 16, 16, width, height, SCREEN_1);
	GUI_Mouse_Show_Safe();

	GFX_Screen_Copy2(16, 16, 176, 16, width, height, SCREEN_1, SCREEN_1, false);

	GUI_DrawSprite(SCREEN_1, sprite, GUI_SPRITE_ID_UNKNOWN, GUI_SPRITE_COLOUR_EMBEDDED, 16, 16, 0, DRAWSPRITE_FLAG_REMAP, g_remap, 1);

	for (i = 0; i < 20; i++) {
		GUI_StrategicMap_AnimateArrows();

		if (data[i].index != selected) continue;

		GUI_DrawSprite(SCREEN_1, g_sprites[505 + data[i].arrow], 505 + data[i].arrow, GUI_SPRITE_COLOUR_EMBEDDED, data[i].offsetX + 16 - x, data[i].offsetY + 16 - y, 0, DRAWSPRITE_FLAG_REMAP, arrowRemap, 1);
	}

	for (i = 0; i < 4; i++) {
		GUI_Mouse_Hide_Safe();
		GFX_Screen_Copy2((i % 2 == 0) ? 16 : 176, 16, x, y, width, height, SCREEN_1, SCREEN_0, false);
		GUI_Mouse_Show_Safe();

		for (g_timerTimeout = 20; g_timerTimeout != 0; sleepIdle()) {
			GUI_StrategicMap_AnimateArrows();
		}
	}
#endif
}

/**
 * Return if a region has already been done.
 * @param region Region to obtain.
 * @return True if and only if the region has already been done.
 */
static bool GCC_OPTIMIZE_SIZE GUI_StrategicMap_IsRegionDone(uint16 region)
{
	return (g_strategicRegionBits & (1 << region)) != 0;
}

/**
 * Set or reset if a region of the strategic map is already done.
 * @param region Region to change.
 * @param set Region must be set or reset.
 */
static void GCC_OPTIMIZE_SIZE GUI_StrategicMap_SetRegionDone(uint16 region, bool set)
{
	if (set) {
		g_strategicRegionBits |= (1 << region);
	} else {
		g_strategicRegionBits &= ~(1 << region);
	}
}

static int16 GCC_OPTIMIZE_SIZE GUI_StrategicMap_ClickedRegion(void)
{
	uint16 key;

	GUI_StrategicMap_AnimateArrows();

	if (Input_Keyboard_NextKey() == 0) return 0;

	key = Input_WaitForValidInput();
	if (key != 0xC6 && key != 0xC7) return 0;

	return Sprites_CPS_RegionAt(g_mouseClickX, g_mouseClickY);
}

static bool GCC_OPTIMIZE_SIZE GUI_StrategicMap_FastForwardToggleWithESC(void)
{
	if (Input_Keyboard_NextKey() == 0) return s_strategicMapFastForward;

	if (Input_WaitForValidInput() != 0x1B) return s_strategicMapFastForward;

	s_strategicMapFastForward = !s_strategicMapFastForward;

	Input_History_Clear();

	return s_strategicMapFastForward;
}

enum {
	STRATEGIC_TEXT_X = 64, STRATEGIC_TEXT_Y = 165, STRATEGIC_TEXT_WIDTH = 192,
	STRATEGIC_TEXT_FIRST = 172, STRATEGIC_TEXT_LAST = 185, STRATEGIC_TEXT_HEIGHT = 14,
	STRATEGIC_TEXT_ROWS = STRATEGIC_TEXT_LAST - STRATEGIC_TEXT_FIRST + STRATEGIC_TEXT_HEIGHT
};

#ifdef TOS
static void GCC_OPTIMIZE_SIZE GUI_StrategicMap_PreparePlanarText(uint16 *strip, const char *string)
{
	enum { STRIDE = STRATEGIC_TEXT_WIDTH / 4 };
	uint16 *oldTarget = s_planarTarget;
	uint16 oldStride = s_planarTargetStride, oldRows = s_planarTargetRows;
	PlanarBox *oldTouch = s_planarTouch;

	if (Video_Atari_Mono()) {
		uint16 fill[2][4];
		Video_Atari_MonoColourWords(s_strategicMapTextBgColor, 0, fill[0]);
		Video_Atari_MonoColourWords(s_strategicMapTextBgColor, 1, fill[1]);
		for (uint16 y = 0; y < STRATEGIC_TEXT_ROWS; y++) {
			uint16 *row = strip + y * STRIDE;
			for (uint16 x = 0; x < STRIDE / 2; x++) {
				row[x] = fill[y & 1][0];
				row[STRIDE / 2 + x] = fill[y & 1][2];
			}
		}
	} else {
		Video_Atari_PaintPlanar(strip, STRIDE, 0, 0, STRATEGIC_TEXT_WIDTH, STRATEGIC_TEXT_ROWS,
		    NULL, 0, Video_Atari_GetPalettePen(s_strategicMapTextBgColor), 0, 0);
	}

	s_planarTarget = strip;
	s_planarTargetStride = STRIDE;
	s_planarTargetRows = STRATEGIC_TEXT_ROWS;
	s_planarTouch = NULL;
	GUI_DrawText_Wrapper(string, 0, 3, 12, 0, 0x12);
	s_planarTarget = oldTarget;
	s_planarTargetStride = oldStride;
	s_planarTargetRows = oldRows;
	s_planarTouch = oldTouch;
}
#endif

static void GCC_OPTIMIZE_SIZE GUI_StrategicMap_DrawText(const char *string)
{
	static uint32 l_timerNext = 0;
	Screen oldScreenID = SCREEN_ACTIVE;
	uint16 y;
#ifdef TOS
	enum { STRIDE = STRATEGIC_TEXT_WIDTH / 4 };
	uint16 strip[STRATEGIC_TEXT_ROWS * STRIDE];
	bool native = Video_Atari_CursorDirect();

	if (native) GUI_StrategicMap_PreparePlanarText(strip, string);
	else
#endif
	{
		oldScreenID = GFX_Screen_SetActive(SCREEN_1);
		GUI_DrawFilledRectangle(STRATEGIC_TEXT_X, STRATEGIC_TEXT_FIRST,
		    STRATEGIC_TEXT_X + STRATEGIC_TEXT_WIDTH - 1, STRATEGIC_TEXT_FIRST + STRATEGIC_TEXT_ROWS - 1,
		    s_strategicMapTextBgColor);
		GUI_DrawText_Wrapper(string, STRATEGIC_TEXT_X, STRATEGIC_TEXT_FIRST + 3, 12, 0, 0x12);
	}

	while (g_timerGUI + 90 < l_timerNext) sleepIdle();

	for (y = STRATEGIC_TEXT_LAST; y > STRATEGIC_TEXT_FIRST; y--) {
#ifdef TOS
		if (native) {
			if (!Video_Atari_PresentPlanarSubRect(strip + (y - STRATEGIC_TEXT_FIRST) * STRIDE,
			        STRIDE * sizeof(*strip), 0, STRATEGIC_TEXT_X, STRATEGIC_TEXT_Y,
			        STRATEGIC_TEXT_WIDTH, STRATEGIC_TEXT_HEIGHT))
				GUI_Atari_ArtworkError("Cannot display the strategic map message.", NULL);
		} else
#endif
			GUI_Screen_Copy(STRATEGIC_TEXT_X / 8, y, STRATEGIC_TEXT_X / 8, STRATEGIC_TEXT_Y,
			    STRATEGIC_TEXT_WIDTH / 8, STRATEGIC_TEXT_HEIGHT, SCREEN_1, SCREEN_0);

		for (g_timerTimeout = 3; g_timerTimeout != 0; sleepIdle()) {
			if (GUI_StrategicMap_FastForwardToggleWithESC()) break;
		}
	}

	l_timerNext = g_timerGUI + 90;

	if (oldScreenID != SCREEN_ACTIVE) GFX_Screen_SetActive(oldScreenID);
}

static uint16 GCC_OPTIMIZE_SIZE GUI_StrategicMap_ScenarioSelection(uint16 campaignID, uint16 *page)
{
	uint8 arrowRemap[256];
	uint16 count;
	char key[6];
	bool loop;
	bool hasRegions = false;
	char category[16];
	StrategicMapData data[20];
	uint16 scenarioID;
	uint16 region;
	uint16 i;

	GUI_StrategicMap_BuildArrowRemap(arrowRemap);

	snprintf(category, sizeof(category), "GROUP%hu", campaignID);

	memset(data, 0, 20 * sizeof(StrategicMapData));

	for (i = 0; i < 20; i++) {
		char buffer[81];
		long fields[4];

		sprintf(key, "REG%hu", (uint16)(i + 1));

		if (Ini_GetString(category, key, NULL, buffer, sizeof(buffer) - 1, g_fileRegionINI) == NULL) break;

		if (String_ParseDecimalList(buffer, fields, lengthof(fields), -32768L, 32767L) != lengthof(fields)) {
			Warning("Invalid strategic map %s entry: %s\n", category, key);
			continue;
		}
		data[i].index = fields[0];
		data[i].arrow = fields[1];
		data[i].offsetX = fields[2];
		data[i].offsetY = fields[3];

		if (!GUI_StrategicMap_IsRegionDone(data[i].index)) hasRegions = true;

		if (page == NULL) {
			GFX_Screen_Copy2(data[i].offsetX, data[i].offsetY, i * 16, 152, 16, 16, SCREEN_1, SCREEN_1, false);
			GFX_Screen_Copy2(data[i].offsetX, data[i].offsetY, i * 16, 0, 16, 16, SCREEN_1, SCREEN_1, false);
			GUI_DrawSprite(SCREEN_1, g_sprites[505 + data[i].arrow], 505 + data[i].arrow, GUI_SPRITE_COLOUR_EMBEDDED, i * 16, 152, 0, DRAWSPRITE_FLAG_REMAP, arrowRemap, 1);
		}
	}

	count = i;

	if (!hasRegions) {
		/* This campaign has no available regions left; reset all regions for this campaign */
		for (i = 0; i < count; i++) {
			GUI_StrategicMap_SetRegionDone(data[i].index, false);
		}
	} else {
		/* Mark all regions that are already done as not-selectable */
		for (i = 0; i < count; i++) {
			if (GUI_StrategicMap_IsRegionDone(data[i].index)) data[i].index = 0;
		}
	}

	GUI_Mouse_Hide_Safe();

	for (i = 0; i < count; i++) {
		if (data[i].index == 0) continue;

#ifdef TOS
		if (page != NULL) {
			GUI_StrategicMap_DrawPlanarSprite(NULL, g_sprites[505 + data[i].arrow],
			    data[i].offsetX, data[i].offsetY, arrowRemap, false);
			continue;
		}
#endif
		GFX_Screen_Copy2(i * 16, 152, data[i].offsetX, data[i].offsetY, 16, 16, SCREEN_1, SCREEN_0, false);
	}

	GUI_Mouse_Show_Safe();
	Input_History_Clear();

	for (loop = true; loop; sleepIdle()) {
		region = GUI_StrategicMap_ClickedRegion();

		if (region == 0) continue;

		for (i = 0; i < count; i++) {
			GUI_StrategicMap_AnimateArrows();

			if (data[i].index == region) {
				loop = false;
				scenarioID = i;
				break;
			}
		}
	}

	GUI_StrategicMap_SetRegionDone(region, true);

	GUI_StrategicMap_DrawText("");

	GUI_StrategicMap_AnimateSelected(region, data, page);

	scenarioID += (campaignID - 1) * 3 + 2;

	if (campaignID > 7) scenarioID--;
	if (campaignID > 8) scenarioID--;

	return scenarioID;
}

static void GCC_OPTIMIZE_SIZE GUI_StrategicMap_ReadHouseRegions(uint8 houseID, uint16 campaignID)
{
	char key[4];
	char buffer[100];
	char groupText[16];
	char *s = buffer;

	strncpy(key, g_table_houseInfo[houseID].name, 3);
	key[3] = '\0';

	snprintf(groupText, sizeof(groupText), "GROUP%d", campaignID);

	if (Ini_GetString(groupText, key, NULL, buffer, sizeof(buffer) - 1, g_fileRegionINI) == NULL) return;

	while (*s != '\0') {
		uint16 region = atoi(s);

		if (region != 0 && region <= g_regions[0]) g_regions[region] = houseID;

		while (*s != '\0') {
			if (*s++ == ',') break;
		}
	}
}

static void GCC_OPTIMIZE_SIZE GUI_StrategicMap_DrawRegion(uint8 houseId, uint16 region, bool progressive, uint16 *page)
{
	char key[4];
	char buffer[81];
	long coords[2];
	int16 x;
	int16 y;
	uint8 *sprite;

	GUI_Palette_CreateRemap(houseId);

	sprintf(key, "%hu", region);

	if (Ini_GetString("PIECES", key, NULL, buffer, sizeof(buffer), g_fileRegionINI) == NULL ||
	    String_ParseDecimalList(buffer, coords, lengthof(coords), -32768L, 32767L) != lengthof(coords)) {
		Warning("Invalid strategic map PIECES entry: %s\n", key);
		return;
	}
	x = coords[0];
	y = coords[1];

#ifdef ATARI_ST_ONLY
	sprite = Sprites_GetStrategicPiece(region);
	if (sprite == NULL) GUI_Atari_ArtworkError("Missing strategic map piece.", NULL);
#else
	sprite = g_sprites[477 + region];
#endif

#ifdef TOS
#ifndef ATARI_ST_ONLY
	if (page != NULL) {
#else
	{
#endif
		uint16 left = (x + 8) & ~7, top = y + 24;
#ifdef ATARI_ST_ONLY
		uint16 width = ((x + 8 + sprite[0] + 7) & ~7) - left;
		uint16 height = sprite[1];
#else
		uint16 width = ((x + 8 + Sprite_GetWidth(sprite) + 7) & ~7) - left;
		uint16 height = Sprite_GetHeight(sprite);
#endif

		GUI_StrategicMap_DrawPlanarSprite(page, sprite, x + 8, top, g_remap, true);
		if (progressive) {
			GUI_StrategicMap_FastForwardToggleWithESC();
			/* Include the last scanline of odd-height pieces without writing below the pane. */
			if ((height & 1) && top + height >= 144) top--;
			if (!GUI_Screen_DissolvePlanarPage(page, left, top, width, (height + 1) & ~1, 8))
				GUI_Atari_ArtworkError("Cannot display a strategic map region.", NULL);
		}
		return;
	}
#else
	VARIABLE_NOT_USED(page);
#endif

#ifndef ATARI_ST_ONLY
	GUI_DrawSprite(SCREEN_1, sprite, GUI_SPRITE_ID_UNKNOWN, GUI_SPRITE_COLOUR_EMBEDDED, x + 8, y + 24, 0, DRAWSPRITE_FLAG_REMAP, g_remap, 1);

	if (!progressive) return;

	GUI_Screen_FadeIn2(x + 8, y + 24, Sprite_GetWidth(sprite), Sprite_GetHeight(sprite), SCREEN_1, SCREEN_0, GUI_StrategicMap_FastForwardToggleWithESC() ? 0 : 1, false);
#endif
}

static void GCC_OPTIMIZE_SIZE GUI_StrategicMap_PrepareRegions(uint16 campaignID, uint16 *page)
{
	uint16 i;

	for (i = 0; i < campaignID; i++) {
		GUI_StrategicMap_ReadHouseRegions(HOUSE_HARKONNEN, i + 1);
		GUI_StrategicMap_ReadHouseRegions(HOUSE_ATREIDES, i + 1);
		GUI_StrategicMap_ReadHouseRegions(HOUSE_ORDOS, i + 1);
		GUI_StrategicMap_ReadHouseRegions(HOUSE_SARDAUKAR, i + 1);
	}

	for (i = 0; i < g_regions[0]; i++) {
		if (g_regions[i + 1] == 0xFFFF) continue;

		GUI_StrategicMap_DrawRegion((uint8)g_regions[i + 1], i + 1, false, page);
	}
}

static void GCC_OPTIMIZE_SIZE GUI_StrategicMap_ShowProgression(uint16 campaignID, uint16 *page)
{
	char key[10];
	char category[10];
	char buf[100];
	uint16 i;

	snprintf(category, sizeof(category), "GROUP%hu", campaignID);

	for (i = 0; i < 6; i++) {
		uint8 houseID = (g_playerHouseID + i) % 6;
		const char *s = buf;

		strncpy(key, g_table_houseInfo[houseID].name, 3);
		key[3] = '\0';

		if (Ini_GetString(category, key, NULL, buf, 99, g_fileRegionINI) == NULL) continue;

		while (*s != '\0') {
			uint16 region = atoi(s);

			if (region != 0) {
				char buffer[81];

				sprintf(key, "%sTXT%d", g_languageSuffixes[g_config.language], region);

				if (Ini_GetString(category, key, NULL, buffer, sizeof(buffer), g_fileRegionINI) != NULL) {
					GUI_StrategicMap_DrawText(buffer);
				}

				GUI_StrategicMap_DrawRegion(houseID, region, true, page);
			}

			while (*s != '\0') {
				if (*s++ == ',') break;
			}
		}
	}

	GUI_StrategicMap_DrawText("");
}

static bool GCC_OPTIMIZE_SIZE GUI_StrategicMap_ComposeBackground(Screen screen, uint8 *palette)
{
	uint16 x, y;
	Screen oldScreenID;

	if (Sprites_LoadImage("MAPMACH.CPS", screen, palette) != SCREEN_WIDTH * SCREEN_HEIGHT / 8000) {
		Warning("Strategic map: cannot load MAPMACH.CPS\n");
		s_strategicMapTextBgColor = 12;
		return false;
	}
	oldScreenID = GFX_Screen_SetActive(screen);

	switch (g_playerHouseID) {
		case HOUSE_HARKONNEN:
			x = 0;
			y = 152;
			break;

		default:
			x = 33;
			y = 152;
			break;

		case HOUSE_ORDOS:
			x = 1;
			y = 24;
			break;
	}

	GUI_Screen_Copy(x, y, 0, 152, 7, 40, screen, screen);
	GUI_Screen_Copy(x, y, 33, 152, 7, 40, screen, screen);

	switch (g_config.language) {
		case LANGUAGE_GERMAN:
			GUI_Screen_Copy(1, 120, 1, 0, 38, 24, screen, screen);
			break;

		case LANGUAGE_FRENCH:
			GUI_Screen_Copy(1, 96, 1, 0, 38, 24, screen, screen);
			break;

		default: break;
	}

#ifdef TOS
	if (Video_Atari_Mono())
		GUI_Palette_RemapScreen(8, 0, 304, 24, screen, g_monoWidgetRemap);
#endif
	s_strategicMapTextBgColor = g_remap[GFX_GetPixel(64, 165)];
	GUI_Palette_RemapScreen(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, screen, g_remap);

	GUI_DrawFilledRectangle(8, 24, 311, 143, 12);
	GFX_Screen_SetActive(oldScreenID);
	return true;
}

#ifdef TOS
/* Each map-art row is 80 words. In mono, eight logical pixels occupy
 * one word on each physical line; in colour they occupy half a word per plane. */
static void GUI_CopyPlanarTrim(uint16 *page, bool mono, uint16 sx, uint16 sy,
    uint16 dx, uint16 dy, uint16 width, uint16 height)
{
	enum { STRIDE = SCREEN_WIDTH / 4 };
	if (sx == dx && sy == dy) return;
	/* Rectangles must be identical or disjoint. X and width are in eights. */
	for (uint16 y = 0; y < height; y++) {
		const uint16 *src = page + (sy + y) * STRIDE;
		uint16 *dst = page + (dy + y) * STRIDE;
		if (mono) {
			memcpy(dst + dx, src + sx, width * sizeof(*dst));
			memcpy(dst + dx + STRIDE / 2, src + sx + STRIDE / 2, width * sizeof(*dst));
		} else {
			for (uint16 x = 0; x < width; x++) {
				uint16 s = sx + x, d = dx + x;
				uint16 srcShift = (s & 1) ? 0 : 8, dstShift = (d & 1) ? 0 : 8;
				uint16 mask = 0xFFu << dstShift;
				for (uint16 p = 0; p < 4; p++) {
					uint16 *out = dst + (d >> 1) * 4 + p;
					uint16 bits = (src[(s >> 1) * 4 + p] >> srcShift) & 0xFF;
					*out = (*out & ~mask) | (bits << dstShift);
				}
			}
		}
	}
}

static void GCC_OPTIMIZE_SIZE GUI_StrategicMap_ClearPanel(uint16 *page, bool mono)
{
	enum { STRIDE = SCREEN_WIDTH / 4 };
	if (!mono) {
		Video_Atari_PaintPlanar(page, STRIDE, 8, 24, 304, 120, NULL, 0,
		    Video_Atari_GetPalettePen(12), 8, 24);
	} else {
		uint16 fill[2][4];
		Video_Atari_MonoColourWords(12, 0, fill[0]);
		Video_Atari_MonoColourWords(12, 1, fill[1]);
		for (uint16 y = 24; y < 144; y++) {
			uint16 *row = page + y * STRIDE;
			for (uint16 x = 1; x < 39; x++) {
				row[x] = fill[y & 1][0];
				row[STRIDE / 2 + x] = fill[y & 1][2];
			}
		}
	}
}

static void GCC_OPTIMIZE_SIZE GUI_StrategicMap_PresentBackground(void)
{
	uint16 *page = (uint16 *)Video_Atari_BorrowModalScratch();
	bool mono = Video_Atari_Mono(), presented;
	bool presentMode = Video_Atari_PresentEnter();
	uint8 parchment, monoRemap[256];
	const uint8 *remap = g_remap;
	uint16 sx = 33, sy = 152;

	if (page == NULL) GUI_Atari_ArtworkError("Strategic map staging page unavailable.", NULL);
	/* Use the final mapping while the hardware palette is still black. */
	Video_Atari_PresentPalette(g_palette1);
	if (mono) {
		/* Stock MAPMACH's house ink is confined to the three title strips. */
		for (uint16 i = 0; i < 256; i++) monoRemap[i] = g_remap[g_monoWidgetRemap[i]];
		remap = monoRemap;
	}
	if (!AtariCPS_Load("MAPMACH.CPS", 0, page, remap, &parchment)) {
		Video_Atari_ReleaseModalScratch();
		GUI_Atari_ArtworkError("Missing or unusable artwork: ", "MAPMACH.CPS");
	}
	s_strategicMapTextBgColor = g_remap[parchment];

	if (g_playerHouseID == HOUSE_HARKONNEN) sx = 0;
	if (g_playerHouseID == HOUSE_ORDOS) { sx = 1; sy = 24; }
	GUI_CopyPlanarTrim(page, mono, sx, sy, 0, 152, 7, 40);
	GUI_CopyPlanarTrim(page, mono, sx, sy, 33, 152, 7, 40);
	if (g_config.language == LANGUAGE_FRENCH)
		GUI_CopyPlanarTrim(page, mono, 1, 96, 1, 0, 38, 24);
	else if (g_config.language == LANGUAGE_GERMAN)
		GUI_CopyPlanarTrim(page, mono, 1, 120, 1, 0, 38, 24);
	GUI_StrategicMap_ClearPanel(page, mono);

	presented = Video_Atari_PresentPlanarRect(page, SCREEN_WIDTH / 2, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
	Video_Atari_ReleaseModalScratch();
	if (!presented) GUI_Atari_ArtworkError("Cannot display strategic map artwork.", NULL);
	GUI_SetPaletteAnimated(g_palette1, 15);
	if (presentMode) Video_Atari_PresentLeave();
}

static bool GUI_Screen_FadeInPlanarPage(const uint16 *page, uint16 x, uint16 y, uint16 width, uint16 height);
#endif

static void GCC_OPTIMIZE_SIZE GUI_StrategicMap_Reveal(const char *source, uint16 text, bool canSkip)
{
#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		uint16 *page = (uint16 *)Video_Atari_BorrowModalScratch();
		bool shown;

		if (page == NULL) GUI_Atari_ArtworkError("Strategic map staging page unavailable.", NULL);
		if (!AtariCPS_Load(source, 0, page, NULL, NULL)) {
			Video_Atari_ReleaseModalScratch();
			GUI_Atari_ArtworkError("Missing or unusable artwork: ", source);
		}
		GUI_StrategicMap_DrawText(String_Get_ByIndex(text));
		if (canSkip && GUI_StrategicMap_FastForwardToggleWithESC()) {
			GUI_Mouse_Hide_InRegion(8, 24, 312, 144);
			shown = Video_Atari_PresentPlanarSubRect(page + 24 * (SCREEN_WIDTH / 4),
			    SCREEN_WIDTH / 2, 8, 8, 24, 304, 120);
			GUI_Mouse_Show_InRegion();
		} else {
			shown = GUI_Screen_FadeInPlanarPage(page, 1, 24, 38, 120);
		}
		Video_Atari_ReleaseModalScratch();
		if (!shown) GUI_Atari_ArtworkError("Cannot display strategic map artwork.", NULL);
		return;
	}
#endif
	Sprites_LoadImage(source, SCREEN_1, g_palette_998A);
	GUI_StrategicMap_DrawText(String_Get_ByIndex(text));
	GUI_Screen_FadeIn2(8, 24, 304, 120, SCREEN_1, SCREEN_0,
	    canSkip && !GUI_StrategicMap_FastForwardToggleWithESC() ? 1 : 0, false);
}

uint16 GCC_OPTIMIZE_SIZE GUI_StrategicMap_Show(uint16 campaignID, bool win)
{
	uint16 scenarioID;
	uint16 previousCampaignID;
	uint16 *page = NULL;
	Screen oldScreenID;
#ifdef ATARI_ST_ONLY
	Screen background = SCREEN_0;
#else
	Screen background = SCREEN_2;
#endif
	uint8 palette[3 * 256];
#ifndef TOS
	uint8 loc316[12];
#endif

	if (campaignID == 0) return 1;

#ifdef ATARI_ST_ONLY
	FILE_TRACE_BEGIN("strategic-map");
	if (!Sprites_LoadStrategicPieces())
		GUI_Atari_ArtworkError("Cannot load prepared strategic map pieces. Run INSTALL again.", NULL);
#endif
	Timer_Sleep(10);
	Music_Play(0x1D);

	memset(palette, 0, 256 * 3);

	previousCampaignID = campaignID - (win ? 1 : 0);
#ifdef TOS
	if (Video_Atari_CursorDirect()) background = SCREEN_0;
#endif
	oldScreenID = GFX_Screen_SetActive(background);

	GUI_SetPaletteAnimated(palette, 15);

	Mouse_SetRegion(8, 24, 311, 143);
	GUI_Mouse_SetPosition(160, 84);

#ifndef TOS
	memcpy(loc316, g_palette1 + 251 * 3, 12);
	memcpy(s_strategicMapArrowColors, g_palette1 + (144 + (g_playerHouseID * 16)) * 3, 4 * 3);
	memcpy(s_strategicMapArrowColors + 4 * 3, s_strategicMapArrowColors, 4 * 3);
#endif

	GUI_Mouse_Hide_Safe();
#ifdef TOS
	if (background == SCREEN_0) GUI_StrategicMap_PresentBackground();
	else
#endif
	{
		bool composed = GUI_StrategicMap_ComposeBackground(background, g_palette_998A);
		GUI_SetPaletteAnimated(g_palette1, 15);
		if (composed)
			GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, SCREEN_HEIGHT, background, SCREEN_0);
		else
			GUI_ClearScreen(SCREEN_0);
	}
	GUI_Mouse_Show_Safe();

	s_strategicMapFastForward = false;

	if (win && campaignID == 1) {
		GUI_StrategicMap_Reveal("PLANET.CPS", STR_THREE_HOUSES_HAVE_COME_TO_DUNE, false);

		Input_History_Clear();

		Sprites_CPS_LoadRegionClick();

		for (g_timerTimeout = 120; g_timerTimeout != 0; sleepIdle()) {
			if (GUI_StrategicMap_FastForwardToggleWithESC()) break;
		}

		GUI_StrategicMap_Reveal("DUNEMAP.CPS", STR_TO_TAKE_CONTROL_OF_THE_LAND, true);

		for (g_timerTimeout = 60; g_timerTimeout != 0; sleepIdle()) {
			if (GUI_StrategicMap_FastForwardToggleWithESC()) break;
		}

		GUI_StrategicMap_DrawText(String_Get_ByIndex(STR_THAT_HAS_BECOME_DIVIDED));
	} else {
		Sprites_CPS_LoadRegionClick();
	}

#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		page = (uint16 *)Video_Atari_BorrowModalScratch();
		if (page == NULL) GUI_Atari_ArtworkError("Strategic map staging page unavailable.", NULL);
		if (!AtariCPS_Load("DUNERGN.CPS", 0, page, NULL, NULL)) {
			Video_Atari_ReleaseModalScratch();
			GUI_Atari_ArtworkError("Missing or unusable artwork: ", "DUNERGN.CPS");
		}
		GUI_StrategicMap_CapturePlanarFrame(page);
		GUI_StrategicMap_PrepareRegions(previousCampaignID, page);
		if (GUI_StrategicMap_FastForwardToggleWithESC())
			GUI_StrategicMap_ShowPlanarRect(page, 8, 24, 304, 120);
		else if (!GUI_Screen_DissolvePlanarPage(page, 8, 24, 304, 120, 8))
			GUI_Atari_ArtworkError("Cannot display strategic map artwork.", NULL);
	} else
#endif
	{
		GFX_Screen_SetActive(SCREEN_1);
		Sprites_LoadImage("DUNERGN.CPS", SCREEN_1, g_palette_998A);
		GUI_StrategicMap_PrepareRegions(previousCampaignID, NULL);
		if (GUI_StrategicMap_FastForwardToggleWithESC())
			GUI_Screen_Copy(1, 24, 1, 24, 38, 120, SCREEN_1, SCREEN_0);
		else
			GUI_Screen_FadeIn2(8, 24, 304, 120, SCREEN_1, SCREEN_0, 0, false);
	}

#ifndef TOS
	/* On non-TOS backends SCREEN_0 is the real composited/displayed buffer,
	 * so the preceding GUI_Screen_Copy()/GUI_Screen_FadeIn2() calls (which
	 * only ever write INTO SCREEN_0) need to be mirrored back into SCREEN_1
	 * before further SCREEN_1-based drawing continues. On TOS, SCREEN_0 is
	 * deliberately left unmaintained (direct-to-planar bypass) -- SCREEN_1
	 * was never touched by the calls above and remains the authoritative,
	 * up-to-date map image, so pulling stale/garbage SCREEN_0 data back
	 * into it would corrupt it instead. */
	GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, SCREEN_HEIGHT, SCREEN_0, SCREEN_1);
#endif /* TOS */

	if (campaignID != previousCampaignID) GUI_StrategicMap_ShowProgression(campaignID, page);

	GUI_Mouse_Show_Safe();

	if (*g_regions >= campaignID) {
		GUI_StrategicMap_DrawText(String_Get_ByIndex(STR_SELECT_YOUR_NEXT_REGION));

		scenarioID = GUI_StrategicMap_ScenarioSelection(campaignID, page);
	} else {
		scenarioID = 0;
	}

#ifdef TOS
	if (page != NULL) Video_Atari_ReleaseModalScratch();
	Sprites_CPS_FreeRegionClick();
#endif
	Driver_Music_FadeOut();

	GFX_Screen_SetActive(oldScreenID);

	Mouse_SetRegion(0, 0, SCREEN_WIDTH - 1, SCREEN_HEIGHT - 1);

	Input_History_Clear();

#ifndef TOS
	memcpy(g_palette1 + 251 * 3, loc316, 12);
#endif

	GUI_SetPaletteAnimated(palette, 15);

	GUI_Mouse_Hide_Safe();
	GUI_ClearScreen(SCREEN_0);
	GUI_Mouse_Show_Safe();

	GFX_SetPalette(g_palette1);

#ifdef ATARI_ST_ONLY
	Sprites_UnloadStrategicPieces();
	FILE_TRACE_END();
#endif
	return scenarioID;
}

/**
 * Draw a string to the screen using a fixed width for each char.
 *
 * @param string The string to draw.
 * @param left The most left position where to draw the string.
 * @param top The most top position where to draw the string.
 * @param fgColour The foreground colour of the text.
 * @param bgColour The background colour of the text.
 * @param charWidth The width of a char.
 */
void GUI_DrawText_Monospace(char *string, uint16 left, uint16 top, uint8 fgColour, uint8 bgColour, uint16 charWidth)
{
	char s[2] = " ";

	while (*string != '\0') {
		*s = *string++;
		GUI_DrawText(s, left, top, fgColour, bgColour);
		left += charWidth;
	}
}

void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_B495_0F30(void)
{
	GUI_Mouse_Hide_Safe();
	uint16 y = g_factoryWindowSelected * 32 + 24;
	GUI_DrawWiredRectangle(71, y - 1, 104, y + 24, s_factoryWindowBackgroundColour);
	GUI_Mouse_Show_Safe();
}

FactoryWindowItem *GUI_FactoryWindow_GetItem(int16 offset)
{
	offset += g_factoryWindowBase;

	if (offset < 0 || offset >= g_factoryWindowTotal) return NULL;

	return &g_factoryWindowItems[offset];
}

#ifndef ATARI_ST_ONLY
static void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_DrawFootprint(const FactoryWindowItem *item, Screen screen)
{
	const StructureInfo *si = &g_table_structureInfo[item->objectType];
	uint8 *sprite = g_sprites[24];
	uint16 width = Sprite_GetWidth(sprite) + 1;
	uint16 i, j;

	GUI_DrawSprite(screen, g_sprites[64], 64, GUI_SPRITE_COLOUR_EMBEDDED, 288, 136, 0, 0);
	for (j = 0; j < g_table_structure_layoutSize[si->layout].height; j++) {
		for (i = 0; i < g_table_structure_layoutSize[si->layout].width; i++)
			GUI_DrawSprite(screen, sprite, GUI_SPRITE_ID_UNKNOWN, GUI_SPRITE_COLOUR_EMBEDDED,
			    289 + i * width, 137 + j * width, 0, 0);
	}
}
#endif

#ifdef TOS
static void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_DrawPlanarFootprint(const FactoryWindowItem *item)
{
	enum { LEFT = 288, TOP = 136, STRIDE = SCREEN_WIDTH / 4 };
	const StructureInfo *si = &g_table_structureInfo[item->objectType];
	const XYSize *layout = &g_table_structure_layoutSize[si->layout];
#ifdef ATARI_ST_ONLY
	AtariShape grid, cell;
	uint16 pitch, width, height;
#else
	uint8 *gridSprite = g_sprites[64], *cellSprite = g_sprites[24];
	uint16 pitch = Sprite_GetWidth(cellSprite) + 1;
	uint16 width = (max(Sprite_GetWidth(gridSprite), layout->width * pitch) + 15) & ~15;
	uint16 height = max(Sprite_GetHeight(gridSprite), 1 + (layout->height - 1) * pitch + Sprite_GetHeight(cellSprite));
	GUI_PlanarSprite grid = {0}, cell = {0};
#endif
	const uint16 *gridMasks, *cellMasks;
	uint16 *dst;

#ifdef ATARI_ST_ONLY
	if (!AtariShapes_Get(64, &grid) || !AtariShapes_Get(24, &cell)) {
		GUI_Atari_ArtworkError("Cannot load the prepared Construction Yard footprint.", NULL);
		return;
	}
	pitch = cell.logicalWidth + 1;
	width = (max(grid.logicalWidth, layout->width * pitch) + 15) & ~15;
	height = max(grid.height, 1 + (layout->height - 1) * pitch + cell.height);
	if (LEFT + width > SCREEN_WIDTH || TOP + height > SCREEN_HEIGHT) {
		GUI_Atari_ArtworkError("Prepared Construction Yard footprint is too large.", NULL);
		return;
	}
	gridMasks = grid.masks;
	cellMasks = cell.masks;
#else
	if (LEFT + width > SCREEN_WIDTH || TOP + height > SCREEN_HEIGHT ||
	    !GUI_PreparePlanarSprite(&grid, gridSprite, LEFT, TOP, NULL) || grid.pixels == NULL ||
	    !GUI_PreparePlanarSprite(&cell, cellSprite, 0, 0, NULL) || cell.pixels == NULL) {
		free(grid.pixels);
		free(cell.pixels);
		GUI_Atari_ArtworkError("Cannot prepare the Construction Yard footprint.", NULL);
		return;
	}
	gridMasks = grid.pixels + (size_t)(grid.width / 4) * grid.height;
	cellMasks = cell.pixels + (size_t)(cell.width / 4) * cell.height;
#endif

	dst = Video_Atari_LiveBegin(LEFT, TOP, width, height);
	Video_Atari_BlitPlanarSprite(dst, STRIDE, width / 16, grid.pixels,
	    gridMasks, grid.width, grid.height, 0);
	for (uint16 j = 0; j < layout->height; j++) {
		uint16 *row = dst + (1 + j * pitch) * STRIDE;
		for (uint16 i = 0; i < layout->width; i++)
			Video_Atari_BlitPlanarSprite(row, STRIDE, width / 16, cell.pixels,
			    cellMasks, cell.width, cell.height, 1 + i * pitch);
	}
	Video_Atari_LiveEnd(LEFT, TOP, width, height);
#ifndef ATARI_ST_ONLY
	free(cell.pixels);
	free(grid.pixels);
#endif
}
#endif

static void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_DrawUnavailable(void)
{
	if (g_factoryWindowStarport) {
		GUI_DrawText_Wrapper(String_Get_ByIndex(STR_OUT_OF_STOCK), 220, 99, 6, 0, 0x132);
		return;
	}
	GUI_DrawText_Wrapper(String_Get_ByIndex(STR_NEED_STRUCTURE_UPGRADE), 220, 94, 6, 0, 0x132);
	if (g_factoryWindowUpgradeCost != 0)
		GUI_DrawText_Wrapper(String_Get_ByIndex(STR_UPGRADE_COST_D), 220, 104, 6, 0, 0x132, g_factoryWindowUpgradeCost);
	else
		GUI_DrawText_Wrapper(String_Get_ByIndex(STR_REPAIR_STRUCTURE_FIRST), 220, 104, 6, 0, 0x132);
}

static int16 GCC_OPTIMIZE_SIZE GUI_FactoryWindow_StockNoticeRow(const FactoryWindowItem *item)
{
	uint16 type = item->objectType;

	if (item->objectInfo->available <= item->amount) return 169;
	if (g_starPortEnforceUnitLimit && g_table_unitInfo[type].movementType != MOVEMENT_WINGER &&
	    g_table_unitInfo[type].movementType != MOVEMENT_SLITHER &&
	    g_playerHouse->unitCount >= g_playerHouse->unitCountMax) return 178;
	return 160;
}

#ifdef TOS
static void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_DrawStockNotice(int16 row)
{
	if (row == 169)
		GUI_DrawText_Wrapper(String_Get_ByIndex(STR_OUT_OF_STOCK), 220, 99, 6, 0, 0x132);
	else if (row == 178)
		GUI_DrawText_Wrapper(String_Get_ByIndex(STR_UNABLE_TO_CREATE_MORE), 220, 99, 6, 0, 0x132);
}

static void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_DrawPlanarDetails(const FactoryWindowItem *item)
{
	const ObjectInfo *oi = item->objectInfo;

	s_factoryStatusBackgroundReady = false;
	GUI_Mouse_Hide_Safe();
	if (!WSA_PresentInstalledPreview(oi->wsa, 128, 48, 184, 112))
		Video_Atari_PresentFill(128, 48, 184, 112, 0);
	if (g_factoryWindowConstructionYard) GUI_FactoryWindow_DrawPlanarFootprint(item);
	if (oi->available == -1) {
		GUI_FactoryWindow_DrawUnavailable();
	} else if (g_factoryWindowStarport) {
		s_factoryStatusBackgroundReady = Video_Atari_PresentSave(128, 99, 184, 9,
		    (uint8 *)s_factoryStatusBackground);
		GUI_FactoryWindow_DrawStockNotice(GUI_FactoryWindow_StockNoticeRow(item));
	}
	GUI_Mouse_Show_Safe();
}
#endif

void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_DrawDetails(void)
{
	Screen oldScreenID;
	FactoryWindowItem *item = GUI_FactoryWindow_GetItem(g_factoryWindowSelected);
#ifndef ATARI_ST_ONLY
	ObjectInfo *oi = item->objectInfo;
	void *wsa;
#endif

#ifdef TOS
#ifndef ATARI_ST_ONLY
	if (Video_Atari_CursorDirect())
#endif
	{
		oldScreenID = GFX_Screen_SetActive(SCREEN_0);
		GUI_FactoryWindow_DrawPlanarDetails(item);
		GUI_FactoryWindow_DrawCaption(NULL);
		GFX_Screen_SetActive(oldScreenID);
#ifndef ATARI_ST_ONLY
		return;
#endif
	}
#endif
#ifndef ATARI_ST_ONLY
	oldScreenID = GFX_Screen_SetActive(SCREEN_1);

	wsa = WSA_LoadFile(oi->wsa, s_factoryWindowWsaBuffer, sizeof(s_factoryWindowWsaBuffer), false, false);
	WSA_DisplayFrame(wsa, 0, 128, 48, SCREEN_1);
	WSA_Unload(wsa);

	if (g_factoryWindowConstructionYard) GUI_FactoryWindow_DrawFootprint(item, SCREEN_1);

	if (oi->available == -1) {
		GUI_Palette_RemapScreen(128, 48, 184, 112, SCREEN_1, s_factoryWindowGraymapTbl);
		GUI_FactoryWindow_DrawUnavailable();
	} else {
		if (g_factoryWindowStarport) {
			GUI_Screen_Copy(16, 99, 16, 160, 23, 9, SCREEN_1, SCREEN_1);
			GUI_Screen_Copy(16, 99, 16, 169, 23, 9, SCREEN_1, SCREEN_1);
			GUI_DrawText_Wrapper(String_Get_ByIndex(STR_OUT_OF_STOCK), 220, 169, 6, 0, 0x132);
			GUI_Screen_Copy(16, 99, 16, 178, 23, 9, SCREEN_1, SCREEN_1);
			GUI_DrawText_Wrapper(String_Get_ByIndex(STR_UNABLE_TO_CREATE_MORE), 220, 178, 6, 0, 0x132);

			GUI_FactoryWindow_UpdateDetails(item);
		}
	}

	GUI_Mouse_Hide_Safe();
	GUI_Screen_Copy(16, 48, 16, 48, 23, 112, SCREEN_1, oldScreenID);
	GUI_Mouse_Show_Safe();

	GFX_Screen_SetActive(oldScreenID);

	GUI_FactoryWindow_DrawCaption(NULL);
#endif
}

#ifdef TOS
static void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_DrawMonoCaptionBackground(void)
{
	enum { LEFT = 128, TOP = 21, WIDTH = 182, HEIGHT = 14, STRIDE = 192 / 4 };
	uint16 pixels[HEIGHT][STRIDE];
	uint16 fill[2][4];
	uint16 y, x;

	/* Use the artwork's luma pattern, not the coarse solid-fill pen. */
	Video_Atari_MonoColourWords(GUI_MONO_TEXT_FIELD_COLOUR, 0, fill[0]);
	Video_Atari_MonoColourWords(GUI_MONO_TEXT_FIELD_COLOUR, 1, fill[1]);
	for (y = 0; y < HEIGHT; y++) {
		for (x = 0; x < STRIDE / 2; x++) {
			pixels[y][x] = fill[y & 1][0];
			pixels[y][STRIDE / 2 + x] = fill[y & 1][2];
		}
	}
	if (!Video_Atari_PresentPlanarRect(pixels[0], STRIDE * sizeof(uint16), LEFT, TOP, WIDTH, HEIGHT))
		GUI_Atari_ArtworkError("Cannot display the Factory item caption background.", NULL);
}
#endif

void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_DrawCaption(const char *caption)
{
	Screen oldScreenID;
	bool planar = false;

#ifdef TOS
	planar = Video_Atari_CursorDirect();
#endif
	if (planar && !GFX_Screen_IsActive(SCREEN_0)) return;
	oldScreenID = GFX_Screen_SetActive(planar ? SCREEN_0 : SCREEN_1);
	if (planar) GUI_Mouse_Hide_Safe();

	/* Match the visible bounds of the legacy caption copy. */
#ifdef TOS
	if (planar && Video_Atari_Mono()) GUI_FactoryWindow_DrawMonoCaptionBackground();
	else
#endif
		GUI_DrawFilledRectangle(128, 21, planar ? 309 : 310, planar ? 34 : 35, 116);

	if (caption != NULL && *caption != '\0') {
		GUI_DrawText_Wrapper(caption, 128, 23, 12, 0, 0x12);
	} else {
		FactoryWindowItem *item = GUI_FactoryWindow_GetItem(g_factoryWindowSelected);
		ObjectInfo *oi = item->objectInfo;
		uint16 width;

		GUI_DrawText_Wrapper(String_Get_ByIndex(oi->stringID_full), 128, 23, 12, 0, 0x12);

		width = Font_GetStringWidth(String_Get_ByIndex(STR_COST_999));
		GUI_DrawText_Wrapper(String_Get_ByIndex(STR_COST_3D), 310 - width, 23, 12, 0, 0x12, item->credits);

		if (g_factoryWindowStarport) {
			width += Font_GetStringWidth(String_Get_ByIndex(STR_QTY_99)) + 2;
			GUI_DrawText_Wrapper(String_Get_ByIndex(STR_QTY_2D), 310 - width, 23, 12, 0, 0x12, item->amount);
		}
	}

	if (!planar) {
		GUI_Mouse_Hide_Safe();
		if (oldScreenID == SCREEN_0) GFX_Screen_Copy2(128, 21, 128, 21, 182, 14, SCREEN_1, oldScreenID, false);
	}
	GUI_Mouse_Show_Safe();

	GFX_Screen_SetActive(oldScreenID);
}

void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_UpdateDetails(const FactoryWindowItem *item)
{
	int16 y;

	if (item->objectInfo->available == -1) return;
	y = GUI_FactoryWindow_StockNoticeRow(item);

#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		if (!GFX_Screen_IsActive(SCREEN_0)) return;
		GUI_Mouse_Hide_Safe();
		if (s_factoryStatusBackgroundReady &&
		    Video_Atari_PresentPlanarRect(s_factoryStatusBackground, 96, 128, 99, 184, 9)) {
			GUI_FactoryWindow_DrawStockNotice(y);
		} else {
			GUI_FactoryWindow_DrawPlanarDetails(item);
		}
		GUI_Mouse_Show_Safe();
		return;
	}
#endif
	GUI_Mouse_Hide_Safe();
	GUI_Screen_Copy(16, y, 16, 99, 23, 9, SCREEN_1, SCREEN_ACTIVE);
	GUI_Mouse_Show_Safe();
}

/**
 * Update the selection in the factory window.
 * If \a selectionChanged, it draws the rectangle around the new entry.
 * In addition, the palette colour of the rectangle is slowly changed back and
 * forth between white and the house colour by palette changes, thus giving it
 * the appearance of glowing. On TOS the outline stays white to avoid
 * recurring palette remapping and planar cursor-cache rebuilds.
 * @param selectionChanged User has selected a new thing to build.
 */
void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_UpdateSelection(bool selectionChanged)
{
#ifndef TOS
	static uint32 paletteChangeTimer;
	static int8 paletteColour;
	static int8 paletteChange;
#else
	if (!selectionChanged) return;
	if (s_factoryPrivatePage) {
		Video_Atari_DrawFactoryOutline(g_factoryWindowSelected * 32 + 24);
		return;
	}
#endif

	if (selectionChanged) {
		uint16 y;

		memset(g_palette1 + 255 * 3, 0x3F, 3);

#ifndef TOS
		paletteChangeTimer = 0;
		paletteColour = 0;
		paletteChange = 8;
#endif

		y = g_factoryWindowSelected * 32 + 24;

		GUI_Mouse_Hide_Safe();
		GUI_DrawWiredRectangle(71, y - 1, 104, y + 24, 255);
//		GUI_DrawWiredRectangle(72, y, 103, y + 23, 255);
		GUI_Mouse_Show_Safe();
	}
#ifndef TOS
	else {
		if (paletteChangeTimer > g_timerGUI) return;
	}

	paletteChangeTimer = g_timerGUI + 3;
	paletteColour += paletteChange;

	if (paletteColour < 0 || paletteColour > 63) {
		paletteChange = -paletteChange;
		paletteColour += paletteChange;
		return;
	}

	switch (g_playerHouseID) {
		case HOUSE_HARKONNEN:
			*(g_palette1 + 255 * 3 + 1) = paletteColour;
			*(g_palette1 + 255 * 3 + 2) = paletteColour;
			break;

		case HOUSE_ATREIDES:
			*(g_palette1 + 255 * 3 + 0) = paletteColour;
			*(g_palette1 + 255 * 3 + 1) = paletteColour;
			break;

		case HOUSE_ORDOS:
			*(g_palette1 + 255 * 3 + 0) = paletteColour;
			*(g_palette1 + 255 * 3 + 2) = paletteColour;
			break;

		default: break;
	}
#endif

	GFX_SetPalette(g_palette1);
}

/**
 * Fade in parts of the screen from one screenbuffer to the other screenbuffer.
 * @param xSrc The X-position to start in the source screenbuffer divided by 8.
 * @param ySrc The Y-position to start in the source screenbuffer.
 * @param xDst The X-position to start in the destination screenbuffer divided by 8.
 * @param yDst The Y-position to start in the destination screenbuffer.
 * @param width The width of the screen to copy divided by 8.
 * @param height The height of the screen to copy.
 * @param screenSrc The ID of the source screen.
 * @param screenDst The ID of the destination screen.
 */
static bool GUI_Screen_FadeInInternal(uint16 xSrc, uint16 ySrc, uint16 xDst, uint16 yDst,
                                      uint16 width, uint16 height, Screen screenSrc, Screen screenDst,
                                      void *planarWSA, const uint16 *planarPage, uint16 cellUnits)
{
	uint16 offsetsY[100];
	uint16 offsetsX[40];
	int x, y;
#ifndef TOS
	VARIABLE_NOT_USED(planarWSA);
	VARIABLE_NOT_USED(planarPage);
#endif

	if (screenDst == SCREEN_0) {
		GUI_Mouse_Hide_InRegion(xDst << 3, yDst, (xDst + width) << 3, yDst + height);
	}

	height /= 2;
	width /= cellUnits;

	for (x = 0; x < width;  x++) offsetsX[x] = x;
	for (y = 0; y < height; y++) offsetsY[y] = y;

	for (x = 0; x < width; x++) {
		uint16 index;
		uint16 temp;

		index = Tools_RandomLCG_Range(0, width - 1);

		temp = offsetsX[index];
		offsetsX[index] = offsetsX[x];
		offsetsX[x] = temp;
	}

	for (y = 0; y < height; y++) {
		uint16 index;
		uint16 temp;

		index = Tools_RandomLCG_Range(0, height - 1);

		temp = offsetsY[index];
		offsetsY[index] = offsetsY[y];
		offsetsY[y] = temp;
	}

	for (y = 0; y < height; y++) {
		uint16 y2 = y;
		for (x = 0; x < width; x++) {
			uint16 offsetX, offsetY;

			offsetX = offsetsX[x] * cellUnits;
			offsetY = offsetsY[y2];

#ifdef TOS
			if (planarWSA != NULL) {
				if (!WSA_PresentPlanarRegion(planarWSA, xDst << 3, yDst,
				        offsetX * 8, offsetY * 2, 8, 2)) {
					Warning("Planar WSA: dissolve publication failed\n");
					if (screenDst == SCREEN_0) GUI_Mouse_Show_InRegion();
					return false;
				}
			} else if (planarPage != NULL) {
				uint16 dstX = (xDst + offsetX) * 8, dstY = yDst + offsetY * 2;
				if (!Video_Atari_PresentPlanarSubRect(
				        planarPage + (ySrc + offsetY * 2) * (SCREEN_WIDTH / 4),
				        SCREEN_WIDTH / 2, (xSrc + offsetX) * 8, dstX, dstY, cellUnits * 8, 2)) {
					if (screenDst == SCREEN_0) GUI_Mouse_Show_InRegion();
					return false;
				}
			} else
#endif
			GUI_Screen_Copy(xSrc + offsetX, ySrc + offsetY * 2, xDst + offsetX, yDst + offsetY * 2, 1, 2, screenSrc, screenDst);

			y2++;
			if (y2 == height) y2 = 0;
		}

		/* XXX -- This delays the system so you can in fact see the animation */
		if ((y % 2) == 0) Timer_Sleep(1);
	}

	if (screenDst == SCREEN_0) {
		GUI_Mouse_Show_InRegion();
	}
	return true;
}

void GUI_Screen_FadeIn(uint16 xSrc, uint16 ySrc, uint16 xDst, uint16 yDst, uint16 width, uint16 height, Screen screenSrc, Screen screenDst)
{
	GUI_Screen_FadeInInternal(xSrc, ySrc, xDst, yDst, width, height, screenSrc, screenDst, NULL, NULL, 1);
}

#ifdef TOS
bool GUI_Screen_FadeInPlanar(void *wsa, uint16 xDst, uint16 yDst, uint16 width, uint16 height)
{
	if (wsa == NULL ||
#ifndef ATARI_ST_ONLY
	    WSA_GetFrameFormat(wsa) != WSA_FRAME_PLANAR ||
#endif
	    width == 0 || width > 40 || height == 0 || height > 200 ||
	    (uint32)xDst + width > 40 || (uint32)yDst + height > 200) {
		Warning("Planar WSA: invalid dissolve window\n");
		return false;
	}
	return GUI_Screen_FadeInInternal(0, 0, xDst, yDst, width, height, SCREEN_1, SCREEN_0, wsa, NULL, 1);
}

/* Coordinates and dimensions are logical pixels. */
bool GUI_Screen_DissolvePlanarPage(const uint16 *page, uint16 x, uint16 y, uint16 width, uint16 height, uint16 cellWidth)
{
	if (page == NULL || (cellWidth != 8 && cellWidth != 16) || width == 0 ||
	    (x % cellWidth) != 0 || (width % cellWidth) != 0 ||
	    height == 0 || (height & 1) || (uint32)x + width > SCREEN_WIDTH ||
	    (uint32)y + height > SCREEN_HEIGHT) return false;
	return GUI_Screen_FadeInInternal(x / 8, y, x / 8, y, width / 8, height,
	    SCREEN_0, SCREEN_0, NULL, page, cellWidth / 8);
}

static bool GUI_Screen_FadeInPlanarPage(const uint16 *page, uint16 x, uint16 y, uint16 width, uint16 height)
{
	return GUI_Screen_FadeInInternal(x, y, x, y, width, height, SCREEN_0, SCREEN_0, NULL, page, 1);
}
#endif

void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_PrepareScrollList(void)
{
#ifndef ATARI_ST_ONLY
	Screen oldScreenID;
	int16 i;
#endif

#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		/* Navigation moves the list base before playing the old strip. */
		s_factoryScrollBase = g_factoryWindowBase;
		s_factoryScrollPlanarReady = false;
		return;
	}
#endif
#ifndef ATARI_ST_ONLY
	oldScreenID = GFX_Screen_SetActive(SCREEN_1);
	/* The scroll source is rebuilt, never sampled from the visible screen. */
	GUI_DrawFilledRectangle(72, 0, 103, SCREEN_HEIGHT - 1, s_factoryWindowBackgroundColour);

	for (i = -1; i <= 4; i++) {
		FactoryWindowItem *item = GUI_FactoryWindow_GetItem(i);
		ObjectInfo *oi;
		uint16 y = (i + 1) * 32 + 8;

		if (item == NULL) continue;
		oi = item->objectInfo;

		if (oi->available == -1) {
			GUI_DrawSprite(SCREEN_1, g_sprites[oi->spriteID], oi->spriteID, GUI_SPRITE_COLOUR_EMBEDDED, 72, y, 0, DRAWSPRITE_FLAG_REMAP, s_factoryWindowGraymapTbl, 1);
		} else {
			GUI_DrawSprite(SCREEN_1, g_sprites[oi->spriteID], oi->spriteID, GUI_SPRITE_COLOUR_EMBEDDED, 72, y, 0, 0);
		}
	}

	GFX_Screen_SetActive(oldScreenID);
#endif
}

#ifdef TOS
static void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_BuildPlanarScroll(uint16 *pixels)
{
	uint16 background[FACTORY_SCROLL_PADDED];

	/* Encode both row phases once so that mono uses the logical palette too. */
	memset(background, s_factoryWindowBackgroundColour, sizeof(background));
	Video_Atari_EncodePlanarStrided((const uint8 *)background, FACTORY_SCROLL_PADDED, pixels, FACTORY_SCROLL_PADDED, 2);
	for (uint16 y = 2; y < SCREEN_HEIGHT; y += 2)
		memcpy(pixels + y * FACTORY_SCROLL_STRIDE, pixels, 2 * FACTORY_SCROLL_STRIDE * sizeof(*pixels));

	for (int16 i = -1; i <= 4; i++) {
		int16 index = (int16)s_factoryScrollBase + i;
		uint16 y = (i + 1) * 32 + 8;

		if (index < 0 || index >= g_factoryWindowTotal) continue;
#ifdef ATARI_ST_ONLY
		GUI_FactoryWindow_BlitPreparedIcon(pixels + y * FACTORY_SCROLL_STRIDE,
		    FACTORY_SCROLL_STRIDE, SCREEN_HEIGHT - y, g_factoryWindowItems[index].objectInfo);
#else
		GUI_PlanarSprite frame = {0};
		GUI_FactoryWindow_PreparePlanarIcon(&frame, g_factoryWindowItems[index].objectInfo,
		    FACTORY_SCROLL_PHASE, y);
		Video_Atari_BlitPlanarSprite(pixels + y * FACTORY_SCROLL_STRIDE, FACTORY_SCROLL_STRIDE,
		    FACTORY_SCROLL_PADDED / 16, frame.pixels, frame.pixels + (uint32)(frame.width / 4) * frame.height,
		    frame.width, min(frame.height, SCREEN_HEIGHT - y), 0);
		free(frame.pixels);
#endif
	}
}
#endif

void GCC_OPTIMIZE_SIZE GUI_FactoryWindow_PresentScrollFrame(uint16 sourceY)
{
#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		static uint16 pixels[SCREEN_HEIGHT * FACTORY_SCROLL_STRIDE];
		static uint16 paletteGeneration;
		uint16 palette = Video_Atari_GetPaletteGeneration();

		assert(sourceY <= SCREEN_HEIGHT - FACTORY_SCROLL_HEIGHT);
		if (!s_factoryScrollPlanarReady || palette != paletteGeneration) {
			GUI_FactoryWindow_BuildPlanarScroll(pixels);
			paletteGeneration = palette;
			s_factoryScrollPlanarReady = true;
		}
		if (!Video_Atari_PresentPlanarSubRect(pixels + sourceY * FACTORY_SCROLL_STRIDE,
		        FACTORY_SCROLL_STRIDE * sizeof(*pixels), FACTORY_SCROLL_PHASE, FACTORY_SCROLL_X, 16,
		        FACTORY_SCROLL_WIDTH, FACTORY_SCROLL_HEIGHT))
			GUI_Atari_ArtworkError("Cannot display the Factory scroll list.", NULL);
		return;
	}
#endif
	GFX_Screen_Copy2(72, sourceY, 72, 16, 32, 136, SCREEN_1, SCREEN_0, false);
}

/**
 * Fade in parts of the screen from one screenbuffer to the other screenbuffer.
 * @param x The X-position in the source and destination screenbuffers.
 * @param y The Y-position in the source and destination screenbuffers.
 * @param width The width of the screen to copy.
 * @param height The height of the screen to copy.
 * @param screenSrc The ID of the source screen.
 * @param screenDst The ID of the destination screen.
 * @param delay The delay.
 * @param skipNull Wether to copy pixels with colour 0.
 */
void GUI_Screen_FadeIn2(int16 x, int16 y, int16 width, int16 height, Screen screenSrc, Screen screenDst, uint16 delay, bool skipNull)
{
#ifdef TOS
	GUI_Screen_FadeIn(x>>3, y, x>>3, y, width>>3, height, screenSrc, screenDst);
	return;
#endif
	Screen oldScreenID;
	uint16 i;
	uint16 j;

	uint16 columns[SCREEN_WIDTH];
	uint16 rows[SCREEN_HEIGHT];

	assert(width <= SCREEN_WIDTH);
	assert(height <= SCREEN_HEIGHT);

	if (screenDst == 0) {
		GUI_Mouse_Hide_InRegion(x, y, x + width, y + height);
	}

	for (i = 0; i < width; i++)  columns[i] = i;
	for (i = 0; i < height; i++) rows[i] = i;

	for (i = 0; i < width; i++) {
		uint16 tmp;

		j = Tools_RandomLCG_Range(0, width - 1);

		tmp = columns[j];
		columns[j] = columns[i];
		columns[i] = tmp;
	}

	for (i = 0; i < height; i++) {
		uint16 tmp;

		j = Tools_RandomLCG_Range(0, height - 1);

		tmp = rows[j];
		rows[j] = rows[i];
		rows[i] = tmp;
	}

	oldScreenID = GFX_Screen_SetActive(screenDst);

	for (j = 0; j < height; j++) {
		uint16 j2 = j;

		for (i = 0; i < width; i++) {
			uint8 colour;
			uint16 curX = x + columns[i];
			uint16 curY = y + rows[j2];

			if (++j2 >= height) j2 = 0;

			GFX_Screen_SetActive(screenSrc);

			colour = GFX_GetPixel(curX, curY);

			GFX_Screen_SetActive(screenDst);

			if (skipNull && colour == 0) continue;

			GFX_PutPixel(curX, curY, colour);
		}
		GFX_Screen_SetDirtySource(DIRTY_SRC_SPRITE);
		GFX_Screen_SetDirty(screenDst, x, y, x + width, y + height);

		Timer_Sleep(delay);
	}

	if (screenDst == 0) {
		GUI_Mouse_Show_InRegion();
	}

	GFX_Screen_SetActive(oldScreenID);
}

/**
 * Show the mouse on the screen. Copy the screen behind the mouse in a safe
 *  buffer.
 */
#ifdef ATARI_ST_ONLY
__attribute__((noinline))
#endif
void GUI_Mouse_Show(void)
{
	int left, top;

	if (g_mouseDisabled == 1) return;
	if (g_mouseHiddenDepth == 0 || --g_mouseHiddenDepth != 0) return;

	left = g_mouseX - g_mouseSpriteHotspotX;
	top  = g_mouseY - g_mouseSpriteHotspotY;

#ifdef ATARI_ST_ONLY
	if (g_mouseSpriteIconIndex == 0xffff) return;
	if (!Video_Atari_CursorUseIcon(g_mouseSpriteIconIndex, (int16)left, (int16)top))
		GUI_Atari_ArtworkError("Cannot display the prepared cursor.", NULL);
#else
	s_mouseSpriteLeft = (left < 0) ? 0 : (left >> 3);
	s_mouseSpriteTop = (top < 0) ? 0 : top;

	s_mouseSpriteWidth = g_mouseWidth;
	if ((left >> 3) + g_mouseWidth >= SCREEN_WIDTH / 8) s_mouseSpriteWidth -= (left >> 3) + g_mouseWidth - SCREEN_WIDTH / 8;

	s_mouseSpriteHeight = g_mouseHeight;
	if (top + g_mouseHeight >= SCREEN_HEIGHT) s_mouseSpriteHeight -= top + g_mouseHeight - SCREEN_HEIGHT;

#ifdef TOS
	/* Cached planar cursors save/restore their background in the video
	 * driver. Try them before making a chunky backup for the fallback.
	 * CursorUseIcon handles edge clipping using the raw hotspot position. */
	if (Video_Atari_CursorDirect() && g_mouseSpriteIconIndex != 0xffff) {
		if (Video_Atari_CursorUseIcon(g_mouseSpriteIconIndex, (int16)left, (int16)top)) return;
	}
#endif

#ifdef TOS
	if (g_mouseSpriteBuffer != NULL && Video_Atari_CursorDirect()
	 && s_mouseSpriteWidth != 0 && s_mouseSpriteHeight != 0
	 && s_mouseSpriteWidth * 8 <= SCREEN_WIDTH && s_mouseSpriteHeight <= SCREEN_HEIGHT) {
		uint16 boxLeft = s_mouseSpriteLeft * 8;
		uint16 boxWidth = s_mouseSpriteWidth * 8;
		uint16 boxHeight = s_mouseSpriteHeight;
		uint8 *box;

		if (boxWidth > VIDEO_ATARI_CURSOR_MAX_WIDTH) boxWidth = VIDEO_ATARI_CURSOR_MAX_WIDTH;
		if (boxHeight > VIDEO_ATARI_CURSOR_MAX_HEIGHT) boxHeight = VIDEO_ATARI_CURSOR_MAX_HEIGHT;

		/* Allocate before Prepare updates its cache key, so allocation
		 * failure cannot leave an unbuilt cursor marked as cached. */
		box = (uint8 *)calloc((size_t)boxWidth, boxHeight);
		if (box == NULL) {
			Warning("Unable to allocate cursor scratch buffer\n");
			Video_Atari_CursorHide();
			return;
		}
		if (Video_Atari_CursorPrepare(g_mouseSprite, boxLeft, s_mouseSpriteTop,
		                              boxWidth, boxHeight,
		                              (int16)(left - boxLeft),
		                              (int16)(top - s_mouseSpriteTop))) {
			GUI_DrawSpriteToBuffer(box, boxWidth, boxHeight, g_mouseSprite,
			                       (int16)(left - boxLeft), (int16)(top - s_mouseSpriteTop));
			Video_Atari_CursorBuild(box, boxWidth);
		}
		free(box);
		return;
	}
#endif /* TOS */

	if (g_mouseSpriteBuffer != NULL) {
		GFX_CopyToBuffer(s_mouseSpriteLeft * 8, s_mouseSpriteTop, s_mouseSpriteWidth * 8, s_mouseSpriteHeight, g_mouseSpriteBuffer);
	}

	GUI_DrawSprite(SCREEN_0, g_mouseSprite, GUI_SPRITE_ID_UNKNOWN, GUI_SPRITE_COLOUR_EMBEDDED, left, top, 0,
#ifdef TOS
	               DRAWSPRITE_FLAG_NO_PLANAR_DIRECT
#else
	               0
#endif
	              );
#endif
}

/**
 * Hide the mouse from the screen. Do this by copying the mouse buffer back to
 *  the screen.
 */
void GUI_Mouse_Hide(void)
{
	if (g_mouseDisabled == 1) return;

#ifdef ATARI_ST_ONLY
	if (g_mouseHiddenDepth == 0) Video_Atari_CursorHide();
#else
	if (g_mouseHiddenDepth == 0 && s_mouseSpriteWidth != 0) {
#ifdef TOS
		/* the cursor never made it into SCREEN_0, see GUI_Mouse_Show() */
		if (g_mouseSpriteBuffer != NULL && Video_Atari_CursorDirect()) {
			Video_Atari_CursorHide();
			s_mouseSpriteWidth = 0;
			g_mouseHiddenDepth++;
			return;
		}
#endif /* TOS */
		if (g_mouseSpriteBuffer != NULL) {
			GFX_CopyFromBuffer(s_mouseSpriteLeft * 8, s_mouseSpriteTop, s_mouseSpriteWidth * 8, s_mouseSpriteHeight, g_mouseSpriteBuffer);
		}

		s_mouseSpriteWidth = 0;
	}
#endif

	g_mouseHiddenDepth++;
}

/**
 * The safe version of GUI_Mouse_Hide(). It waits for a mouselock before doing
 *  anything.
 */
void GUI_Mouse_Hide_Safe(void)
{
	while (g_mouseLock != 0) sleepIdle();
	if (g_mouseDisabled == 1) return;
	g_mouseLock++;

	GUI_Mouse_Hide();

	g_mouseLock--;
}

/**
 * The safe version of GUI_Mouse_Show(). It waits for a mouselock before doing
 *  anything.
 */
void GUI_Mouse_Show_Safe(void)
{
	while (g_mouseLock != 0) sleepIdle();
	if (g_mouseDisabled == 1) return;
	g_mouseLock++;

	GUI_Mouse_Show();

	g_mouseLock--;
}

/**
 * Show the mouse if needed. Should be used in combination with
 *  #GUI_Mouse_Hide_InRegion().
 */
void GUI_Mouse_Show_InRegion(void)
{
	uint8 counter;

	while (g_mouseLock != 0) sleepIdle();
	g_mouseLock++;

	counter = g_regionFlags & 0xFF;
	if (counter == 0 || --counter != 0) {
		g_regionFlags = (g_regionFlags & 0xFF00) | (counter & 0xFF);
		g_mouseLock--;
		return;
	}

	if ((g_regionFlags & 0x4000) != 0) {
		GUI_Mouse_Show();
	}

	g_regionFlags = 0;
	g_mouseLock--;
}

/**
 * Hide the mouse when it is inside the specified region. Works with
 *  #GUI_Mouse_Show_InRegion(), which only calls #GUI_Mouse_Show() when
 *  mouse was really hidden.
 */
void GUI_Mouse_Hide_InRegion(uint16 left, uint16 top, uint16 right, uint16 bottom)
{
	int minx, miny;
	int maxx, maxy;

	minx = left - ((g_mouseWidth - 1) << 3) + g_mouseSpriteHotspotX;
	if (minx < 0) minx = 0;

	miny = top - g_mouseHeight + g_mouseSpriteHotspotY;
	if (miny < 0) miny = 0;

	maxx = right + g_mouseSpriteHotspotX;
	if (maxx > SCREEN_WIDTH - 1) maxx = SCREEN_WIDTH - 1;

	maxy = bottom + g_mouseSpriteHotspotY;
	if (maxy > SCREEN_HEIGHT - 1) maxy = SCREEN_HEIGHT - 1;

	while (g_mouseLock != 0) sleepIdle();
	g_mouseLock++;

	if (g_regionFlags == 0) {
		g_regionMinX = minx;
		g_regionMinY = miny;
		g_regionMaxX = maxx;
		g_regionMaxY = maxy;
	}

	if (minx > g_regionMinX) g_regionMinX = minx;
	if (miny > g_regionMinY) g_regionMinY = miny;
	if (maxx < g_regionMaxX) g_regionMaxX = maxx;
	if (maxy < g_regionMaxY) g_regionMaxY = maxy;

	if ((g_regionFlags & 0x4000) == 0 &&
	     g_mouseX >= g_regionMinX &&
	     g_mouseX <= g_regionMaxX &&
	     g_mouseY >= g_regionMinY &&
	     g_mouseY <= g_regionMaxY) {
		GUI_Mouse_Hide();

		g_regionFlags |= 0x4000;
	}

	g_regionFlags |= 0x8000;
	g_regionFlags = (g_regionFlags & 0xFF00) | (((g_regionFlags & 0x00FF) + 1) & 0xFF);

	g_mouseLock--;
}

/**
 * Show the mouse if needed. Should be used in combination with
 *  GUI_Mouse_Hide_InWidget().
 */
void GUI_Mouse_Show_InWidget(void)
{
	GUI_Mouse_Show_InRegion();
}

/**
 * Hide the mouse when it is inside the specified widget. Works with
 *  #GUI_Mouse_Show_InWidget(), which only calls #GUI_Mouse_Show() when
 *  mouse was really hidden.
 * @param widgetIndex The index of the widget to check on.
 */
void GUI_Mouse_Hide_InWidget(uint16 widgetIndex)
{
	uint16 left, top;
	uint16 width, height;

	left   = g_widgetProperties[widgetIndex].xBase << 3;
	top    = g_widgetProperties[widgetIndex].yBase;
	width  = g_widgetProperties[widgetIndex].width << 3;
	height = g_widgetProperties[widgetIndex].height;

	GUI_Mouse_Hide_InRegion(left, top, left + width - 1, top + height - 1);
}

#ifndef ATARI_ST_ONLY
/**
 * Draws a chess-pattern filled rectangle.
 * @param left The X-position of the rectangle.
 * @param top The Y-position of the rectangle.
 * @param width The width of the rectangle.
 * @param height The height of the rectangle.
 * @param colour The colour of the rectangle.
 */
void GUI_DrawBlockedRectangle(int16 left, int16 top, int16 width, int16 height, uint8 colour)
{
	uint8 *screen;

#ifdef TOS
	if (GUI_Sidebar_Active()) {
		int16 row, column;
		for (row = 0; row < height; row++) {
			for (column = ((height - row) ^ width) & 1; column < width; column += 2)
				GUI_Sidebar_Fill(left + column, top + row, left + column, top + row, colour);
		}
		return;
	}
#endif
	if (width <= 0) return;
	if (height <= 0) return;
	if (left >= SCREEN_WIDTH) return;
	if (top >= SCREEN_HEIGHT) return;

	if (left < 0) {
		if (left + width <= 0) return;
		width += left;
		left = 0;
	}
	if (top < 0) {
		if (top + height <= 0) return;
		height += top;
		top = 0;
	}

	if (left + width >= SCREEN_WIDTH) {
		width = SCREEN_WIDTH - left;
	}
	if (top + height >= SCREEN_HEIGHT) {
		height = SCREEN_HEIGHT - top;
	}

	screen = GFX_Screen_GetActive();
	screen += top * SCREEN_WIDTH + left;

	for (; height > 0; height--) {
		int i = width;

		if ((height & 1) != (width & 1)) {
			screen++;
			i--;
		}

		for (; i > 0; i -= 2) {
			*screen = colour;
			screen += 2;
		}

		screen += SCREEN_WIDTH - width - (height & 1);
	}
}
#endif

/**
 * Set the mouse to the given position on the screen.
 *
 * @param x The new X-position of the mouse.
 * @param y The new Y-position of the mouse.
 */
void GUI_Mouse_SetPosition(uint16 x, uint16 y)
{
	while (g_mouseLock != 0) sleepIdle();
	g_mouseLock++;

	if (x < g_mouseRegionLeft)   x = g_mouseRegionLeft;
	if (x > g_mouseRegionRight)  x = g_mouseRegionRight;
	if (y < g_mouseRegionTop)    y = g_mouseRegionTop;
	if (y > g_mouseRegionBottom) y = g_mouseRegionBottom;

	g_mouseX = x;
	g_mouseY = y;

	Video_Mouse_SetPosition(x, y);

	if (g_mouseX != g_mousePrevX || g_mouseY != g_mousePrevY) {
		GUI_Mouse_Hide();
		GUI_Mouse_Show();
	}

	g_mouseLock--;
}

/**
 * Remap all the colours in the region with the ones indicated by the remap palette.
 * @param left The left of the region to remap.
 * @param top The top of the region to remap.
 * @param width The width of the region to remap.
 * @param height The height of the region to remap.
 * @param screenID The screen to do the remapping on.
 * @param remap The pointer to the remap palette.
 */
void GUI_Palette_RemapScreen(uint16 left, uint16 top, uint16 width, uint16 height, Screen screenID, const uint8 *remap)
{
	uint8 *screen = GFX_Screen_Get_ByIndex(screenID);

	screen += top * SCREEN_WIDTH + left;
	for (; height > 0; height--) {
		int i;
		for (i = width; i > 0; i--) {
			uint8 pixel = *screen;
			*screen++ = remap[pixel];
		}
		screen += SCREEN_WIDTH - width;
	}
}

uint16 GCC_OPTIMIZE_SIZE GUI_HallOfFame_Tick(void)
{
	static uint32 l_timerNext = 0;
	static int16 colouringDirection = 1;

	if (!GUI_HallOfFame_PulseEnabled()) return 0;
	if (l_timerNext >= g_timerGUI) return 0;
	l_timerNext = g_timerGUI + 2;

	if (*s_palette1_houseColour >= 63) {
		colouringDirection = -1;
	} else if (*s_palette1_houseColour <= 35) {
		colouringDirection = 1;
	}

	*s_palette1_houseColour += colouringDirection;

	GFX_SetPalette(g_palette1);

	return 0;
}

static Widget *GUI_HallOfFame_CreateButtons(HallOfFameStruct *data)
{
	const char *resumeString;
	const char *clearString;
	Widget *wClear;
	Widget *wResume;
	uint16 width;

	memcpy(s_temporaryColourBorderSchema, s_colourBorderSchema, sizeof(s_colourBorderSchema));
	memcpy(s_colourBorderSchema, s_HOF_ColourBorderSchema, sizeof(s_colourBorderSchema));

	resumeString = String_Get_ByIndex(STR_RESUME_GAME2);
	clearString  = String_Get_ByIndex(STR_CLEAR_LIST);

	width = max(Font_GetStringWidth(resumeString), Font_GetStringWidth(clearString)) + 6;

	/* "Clear List" */
	wClear = GUI_Widget_Allocate(100, *clearString, 160 - width - 18, 180, 0xFFFE, STR_CLEAR_LIST);
	wClear->width     = width;
	wClear->height    = 10;
	wClear->clickProc = &GUI_Widget_HOF_ClearList_Click;
	memset(&wClear->flags, 0, sizeof(wClear->flags));
	wClear->flags.requiresClick = true;
	wClear->flags.clickAsHover = true;
	wClear->flags.loseSelect = true;
	wClear->flags.notused2 = true;
	wClear->flags.buttonFilterLeft = 4;
	wClear->flags.buttonFilterRight = 4;
	wClear->data      = data;

	/* "Resume Game" */
	wResume = GUI_Widget_Allocate(101, *resumeString, 178, 180, 0xFFFE, STR_RESUME_GAME2);
	wResume->width     = width;
	wResume->height    = 10;
	wResume->clickProc = &GUI_Widget_HOF_Resume_Click;
	memset(&wResume->flags, 0, sizeof(wResume->flags));
	wResume->flags.requiresClick = true;
	wResume->flags.clickAsHover = true;
	wResume->flags.loseSelect = true;
	wResume->flags.notused2 = true;
	wResume->flags.buttonFilterLeft = 4;
	wResume->flags.buttonFilterRight = 4;
	wResume->data      = data;

	return GUI_Widget_Insert(wClear, wResume);
}

static void GCC_OPTIMIZE_SIZE GUI_HallOfFame_DeleteButtons(Widget *w)
{
	while (w != NULL) {
		Widget *next = w->next;

		free(w);

		w = next;
	}

	memcpy(s_colourBorderSchema, s_temporaryColourBorderSchema, sizeof(s_temporaryColourBorderSchema));
}

static void GCC_OPTIMIZE_SIZE GUI_HallOfFame_Encode(HallOfFameStruct *data)
{
	uint8 i;
	uint8 *d;

	for (d = (uint8 *)data, i = 0; i < 128; i++, d++) *d = (*d + i) ^ 0xA7;
}

static void GCC_OPTIMIZE_SIZE GUI_HallOfFame_Decode(HallOfFameStruct *data)
{
	uint8 i;
	uint8 *d;

	for (d = (uint8 *)data, i = 0; i < 128; i++, d++) *d = (*d ^ 0xA7) - i;
}

enum { HALL_OF_FAME_ENTRIES = 8 };

static uint16 GCC_OPTIMIZE_SIZE GUI_HallOfFame_InsertScore(HallOfFameStruct *data, uint16 score)
{
	uint16 i;
	for (i = 0; i < HALL_OF_FAME_ENTRIES; i++, data++) {
		if (data->score >= score) continue;

		memmove(data + 1, data, (HALL_OF_FAME_ENTRIES - i - 1) * sizeof(*data));
		memset(data->name, 0, 6);
		data->score = score;
		data->houseID = g_playerHouseID;
		data->rank = GUI_HallOfFame_GetRank(score);
		data->campaignID = g_campaignID;

		return i + 1;
	}

	return 0;
}

void GCC_OPTIMIZE_SIZE GUI_HallOfFame_Show(uint16 score)
{
	uint16 width;
	uint16 editLine;
	Widget *w;
	uint8 fileID;
	HallOfFameStruct data[HALL_OF_FAME_ENTRIES];
	Screen target = SCREEN_1;

	GUI_Mouse_Hide_Safe();

	if (score == 0xFFFF) {
		if (!File_Exists_Personal("SAVEFAME.DAT")) {
			GUI_Mouse_Show_Safe();
			return;
		}
		s_ticksPlayed = 0;
	}

	if (!File_Exists_Personal("SAVEFAME.DAT")) {
		uint16 written;

		memset(data, 0, sizeof(data));

		GUI_HallOfFame_Encode(data);

		fileID = File_Open_Personal("SAVEFAME.DAT", FILE_MODE_WRITE);
		written = File_Write(fileID, data, sizeof(data));
		File_Close(fileID);

		if (written != sizeof(data)) {
			Warning("Hall of Fame: cannot write SAVEFAME.DAT\n");
			GUI_Mouse_Show_Safe();
			return;
		}
	}

	if (File_ReadBlockFile_Personal("SAVEFAME.DAT", data, sizeof(data)) != sizeof(data)) {
		Warning("Hall of Fame: cannot read the complete SAVEFAME.DAT table\n");
		GUI_Mouse_Show_Safe();
		return;
	}

	GUI_HallOfFame_Decode(data);

#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		if (!Video_Atari_PresentEnter())
			GUI_Atari_ArtworkError("Cannot prepare the planar Hall of Fame.", NULL);
		if (!Video_Atari_Mono()) GUI_SetPaletteAnimated(g_palette2, 15);
		Video_Atari_PresentPalette(g_palette1);
		target = SCREEN_0;
	}
#endif
	GUI_HallOfFame_DrawBackground(score, true, target);

	if (score == 0xFFFF) {
		editLine = 0;
	} else {
		editLine = GUI_HallOfFame_InsertScore(data, score);
	}

	width = GUI_HallOfFame_DrawData(data, false);

#ifdef TOS
	if (target == SCREEN_0) {
		GUI_SetPaletteAnimated(g_palette1, 15);
		Video_Atari_PresentLeave();
	} else
#endif
		GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, SCREEN_HEIGHT, SCREEN_1, SCREEN_0);

	if (editLine != 0) {
		WidgetProperties backupProperties;
		char *name;
		bool redrawField = false;

		name = data[editLine - 1].name;

		memcpy(&backupProperties, &g_widgetProperties[19], sizeof(WidgetProperties));

		g_widgetProperties[19].xBase = 4;
		g_widgetProperties[19].yBase = (editLine - 1) * 11 + 90;
		g_widgetProperties[19].width = width / 8;
		g_widgetProperties[19].height = 11;
		g_widgetProperties[19].fgColourBlink = 6;
		g_widgetProperties[19].fgColourNormal = 116;
#ifdef TOS
		if (target == SCREEN_0) {
			redrawField = true;
			if (Video_Atari_Mono()) g_widgetProperties[19].fgColourBlink = 15;
		}
#endif

		GUI_DrawText_Wrapper(NULL, 0, 0, 0, 0, 0x22);

		while (*name == '\0') {
			char *nameEnd;

			GUI_EditBox(name, sizeof(data[0].name) - 1, 19, NULL, &GUI_HallOfFame_Tick, true, redrawField);

			if (*name == '\0') continue;

			nameEnd = name + strlen(name);

			while (nameEnd > name && nameEnd[-1] <= ' ') *--nameEnd = '\0';
		}

		memcpy(&g_widgetProperties[19], &backupProperties, sizeof(WidgetProperties));

		GUI_HallOfFame_DrawData(data, true);

		GUI_HallOfFame_Encode(data);

		fileID = File_Open_Personal("SAVEFAME.DAT", FILE_MODE_WRITE);
		File_Write(fileID, data, sizeof(data));
		File_Close(fileID);
	}

	GUI_Mouse_Show_Safe();

	w = GUI_HallOfFame_CreateButtons(data);

	Input_History_Clear();

	GFX_Screen_SetActive(SCREEN_0);

	for (g_doQuitHOF = false; !g_doQuitHOF; sleepIdle()) {
		GUI_Widget_HandleEvents(w);
	}

	GUI_HallOfFame_DeleteButtons(w);

	Input_History_Clear();

	if (score != 0xFFFF && GUI_HallOfFame_PulseEnabled()) memset(g_palette1 + 255 * 3, 0, 3);
}

uint16 GCC_OPTIMIZE_SIZE GUI_HallOfFame_DrawData(HallOfFameStruct *data, bool show)
{
	Screen target = SCREEN_1;
	Screen oldScreenID;
	const char *scoreString;
	const char *battleString;
	uint16 width = 0;
	uint16 offsetY;
	uint16 scoreX;
	uint16 battleX;
	uint8 i;

#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		target = SCREEN_0;
		GUI_Mouse_Hide_Safe();
	}
#endif
	oldScreenID = GFX_Screen_SetActive(target);
	GUI_DrawFilledRectangle(8, 80, 311, 178, 116);
	GUI_DrawText_Wrapper(NULL, 0, 0, 0, 0, 0x22);

	battleString = String_Get_ByIndex(STR_BATTLE);
	scoreString = String_Get_ByIndex(STR_SCORE);

	scoreX = 320 - Font_GetStringWidth(scoreString) / 2 - 12;
	battleX = scoreX - Font_GetStringWidth(scoreString) / 2 - 8 - Font_GetStringWidth(battleString) / 2;
	offsetY = 80;

	GUI_DrawText_Wrapper(String_Get_ByIndex(STR_NAME_AND_RANK), 32, offsetY, 8, 0, 0x22);
	GUI_DrawText_Wrapper(battleString, battleX, offsetY, 8, 0, 0x122);
	GUI_DrawText_Wrapper(scoreString, scoreX, offsetY, 8, 0, 0x122);

	offsetY = 90;
	for (i = 0; i < 8; i++, offsetY += 11) {
		char buffer[81];
		const char *p1, *p2;

		if (data[i].score == 0) break;

		if (g_config.language == LANGUAGE_FRENCH) {
			p1 = String_Get_ByIndex(_rankScores[data[i].rank].rankString);
			p2 = g_table_houseInfo[data[i].houseID].name;
		} else {
			p1 = g_table_houseInfo[data[i].houseID].name;
			p2 = String_Get_ByIndex(_rankScores[data[i].rank].rankString);
		}
		snprintf(buffer, sizeof(buffer), "%s, %s %s", data[i].name, p1, p2);

		if (*data[i].name == '\0') {
			width = battleX - 36 - Font_GetStringWidth(buffer);
		} else {
			GUI_DrawText_Wrapper(buffer, 32, offsetY, 15, 0, 0x22);
		}

		GUI_DrawText_Wrapper("%u.", 24, offsetY, 15, 0, 0x222, i + 1);
		GUI_DrawText_Wrapper("%u", battleX, offsetY, 15, 0, 0x122, data[i].campaignID);
		GUI_DrawText_Wrapper("%u", scoreX, offsetY, 15, 0, 0x122, data[i].score);
	}

	if (show && target == SCREEN_1) {
		GUI_Mouse_Hide_Safe();
		GUI_Screen_Copy(1, 80, 1, 80, 38, 100, SCREEN_1, SCREEN_0);
		GUI_Mouse_Show_Safe();
	}

	GFX_Screen_SetActive(oldScreenID);
	if (target == SCREEN_0) GUI_Mouse_Show_Safe();

	return width;
}

/**
 * Draw a filled rectangle using xor.
 * @param left The left position of the rectangle.
 * @param top The top position of the rectangle.
 * @param right The right position of the rectangle.
 * @param bottom The bottom position of the rectangle.
 * @param colour The colour of the rectangle.
 */
void GUI_DrawXorFilledRectangle(int16 left, int16 top, int16 right, int16 bottom, uint8 colour)
{
	uint16 x;
	uint16 y;
	uint16 height;
	uint16 width;

	uint8 *screen = GFX_Screen_GetActive();

	if (left >= SCREEN_WIDTH) return;
	if (left < 0) left = 0;

	if (top >= SCREEN_HEIGHT) return;
	if (top < 0) top = 0;

	if (right >= SCREEN_WIDTH) right = SCREEN_WIDTH - 1;
	if (right < 0) right = 0;

	if (bottom >= SCREEN_HEIGHT) bottom = SCREEN_HEIGHT - 1;
	if (bottom < 0) bottom = 0;

	if (left > right) return;
	if (top > bottom) return;

	screen += left + top * SCREEN_WIDTH;
	width = right - left + 1;
	height = bottom - top + 1;
	for (y = 0; y < height; y++) {
		for (x = 0; x < width; x++) {
			*screen++ ^= colour;
		}
		screen += SCREEN_WIDTH - width;
	}
}

/**
 * Create the remap palette for the givern house.
 * @param houseID The house ID.
 */
void GUI_Palette_CreateRemap(uint8 houseID)
{
	int16 i;
	int16 loc4;
	int16 loc6;
	uint8 *remap;

	remap = g_remap;
	for (i = 0; i < 0x100; i++, remap++) {
		*remap = i & 0xFF;

		loc6 = i / 16;
		loc4 = i % 16;
#ifdef TOS
		g_monoWidgetRemap[i] = *remap;
#endif
		if (loc6 == 9 && loc4 <= 6) {
			*remap = (houseID << 4) + 0x90 + loc4;
#ifdef TOS
			/* Use opaque black; index zero would disappear in native sprite masks. */
			g_monoWidgetRemap[i] = 12;
#endif
		}
	}
}

void GUI_InvalidateViewportMessage(void)
{
#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		uint16 x;

		if (!s_viewportMessageDrawn) return;
		/* The retained pixels still belong to the last displayed origin. */
		for (x = 0; x < GUI_GLYPH_VIEWPORT_WIDTH / 16; x++) Map_Update(g_minimapPosition + x + 6 * 64, 0, true);
		return;
	}
#endif
	g_viewport_forceRedraw = true;
}

/**
 * Draw the screen.
 * This also handles animation tick and other viewport related activity.
 * @param screenID The screen to draw on.
 */
void GUI_DrawScreen(Screen screenID)
{
	static uint32 s_timerViewportMessage = 0;
	bool hasScrolled = false;
	GFX_ViewportScrollResult scrollResult = GFX_VIEWPORT_SCROLL_REDRAW;
	bool viewportMoved;
	Screen oldScreenID;
	uint16 xpos;
#ifdef TOS
	bool nativeViewport = Video_Atari_CursorDirect();
#endif

	if (g_selectionType == SELECTIONTYPE_MENTAT) return;
	if (g_selectionType == SELECTIONTYPE_DEBUG) return;
	if (g_selectionType == SELECTIONTYPE_UNKNOWN6) return;
	if (g_selectionType == SELECTIONTYPE_INTRO) return;

	oldScreenID = GFX_Screen_SetActive(screenID);

	if (!GFX_Screen_IsActive(SCREEN_0)) g_viewport_forceRedraw = true;

#ifdef TOS
	if (nativeViewport) Map_SetViewportDamagePosition(g_minimapPosition);
#endif
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_DIRECT_TERRAIN)
	if (nativeViewport) GUI_Widget_Viewport_BeginDirectTerrain();
#endif
	Explosion_Tick();
	Animation_Tick();
	Unit_Sort();

	viewportMoved = g_viewportPosition != g_minimapPosition;
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_DIRECT_TERRAIN)
	GUI_Widget_Viewport_EndDirectTerrain(nativeViewport && !viewportMoved &&
	    !g_viewport_forceRedraw && GFX_Screen_IsActive(SCREEN_0));
#endif
	if (!g_viewport_forceRedraw && viewportMoved) {
		uint16 viewportX = Tile_GetPackedX(g_viewportPosition);
		uint16 viewportY = Tile_GetPackedY(g_viewportPosition);
		int16 xOffset = Tile_GetPackedX(g_minimapPosition) - viewportX; /* Horizontal offset between viewport and minimap. */
		int16 yOffset = Tile_GetPackedY(g_minimapPosition) - viewportY; /* Vertical offset between viewport and minmap. */
		int16 dx = xOffset, dy = yOffset;

		/* Overlap remaining in tiles. */
		int16 xOverlap = g_viewportColumns - abs(xOffset);
		int16 yOverlap = 10 - abs(yOffset);

		int16 x, y;

		if (xOverlap < 1 || yOverlap < 1) {
			g_viewport_forceRedraw = true;
		} else if (!g_viewport_forceRedraw && (xOverlap != g_viewportColumns || yOverlap != 10)) {
			Map_SetSelectionObjectPosition(0xFFFF);
			hasScrolled = true;

			GUI_Mouse_Hide_InWidget(2);

#if defined(TOS) && !defined(ATARI_ST_ONLY)
			if (GUI_Widget_Viewport_CanReuseScroll())
#endif
				scrollResult = GFX_ScrollViewport(max(-xOffset, 0) * 16,
				    40 + max(-yOffset, 0) * 16, xOverlap * 16, yOverlap * 16,
				    xOffset * 16, yOffset * 16);
		} else {
			g_viewport_forceRedraw = true;
		}

		xOffset = max(0, xOffset);
		yOffset = max(0, yOffset);

#ifdef TOS
		if (nativeViewport) Map_SetViewportDamagePosition(g_viewportPosition);
#endif
		for (y = 0; y < 10; y++) {
			uint16 mapYBase = (y + viewportY) << 6;

			for (x = 0; x < g_viewportColumns; x++) {
				if (VIEWPORT_WIDE && VIEWPORT_OVER_RADAR(x * 16, 40 + y * 16)) continue;
				if (x >= xOffset && (xOffset + xOverlap) > x && y >= yOffset && (yOffset + yOverlap) > y &&
				    !g_viewport_forceRedraw &&
				    !(VIEWPORT_WIDE && VIEWPORT_OVER_RADAR((x - dx) * 16, 40 + (y - dy) * 16))) continue;

				/* When the display overlap is preserved, leave its tiles clean. */
				Map_Update(x + viewportX + mapYBase,
				    scrollResult == GFX_VIEWPORT_SCROLL_REPAIR_EDGES ? 4 : 0, true);
			}
		}
	}

#ifdef TOS
	if (nativeViewport) Map_SetViewportDamagePosition(g_viewportPosition);
#endif
	if (hasScrolled) {
		Map_SetSelectionObjectPosition(0xFFFF);

#ifdef TOS
		if (!Video_Atari_CursorDirect() || s_viewportMessageDrawn)
#endif
#ifdef TOS
		for (xpos = 0; xpos < (nativeViewport ? GUI_GLYPH_VIEWPORT_WIDTH / 16 : 14); xpos++) {
#else
		for (xpos = 0; xpos < 14; xpos++) {
#endif
			uint16 v = g_minimapPosition + xpos + 6*64;

#ifdef TOS
			if (nativeViewport) {
				Map_Update(v, 4, true);
				continue;
			}
#endif
			BitArray_Set(g_dirtyViewport, v);
			BitArray_Set(g_dirtyMinimap, v);

			g_dirtyViewportCount++;
		}
	}

	g_minimapPosition = g_viewportPosition;
	g_selectionRectanglePosition = g_selectionPosition;

	if (g_viewportMessageCounter != 0 && s_timerViewportMessage < g_timerGUI) {
		g_viewportMessageCounter--;
		s_timerViewportMessage = g_timerGUI + 60;

#ifdef TOS
		if (!Video_Atari_CursorDirect() || s_viewportMessageDrawn ||
		    ((g_viewportMessageCounter & 1) != 0 && g_viewportMessageText != NULL))
#endif
#ifdef TOS
		for (xpos = 0; xpos < (nativeViewport ? GUI_GLYPH_VIEWPORT_WIDTH / 16 : 14); xpos++) {
#else
		for (xpos = 0; xpos < 14; xpos++) {
#endif
			Map_Update(g_viewportPosition + xpos + 6 * 64, 0, true);
		}
	}

	GUI_Widget_Viewport_Draw(g_viewport_forceRedraw, hasScrolled, scrollResult, !GFX_Screen_IsActive(SCREEN_0));

#ifdef TOS
	s_viewportMessageDrawn = (g_viewportMessageCounter & 1) != 0 && g_viewportMessageText != NULL;
#endif
	g_viewport_forceRedraw = false;

	GFX_Screen_SetActive(oldScreenID);

	Map_SetSelectionObjectPosition(g_selectionRectanglePosition);
#ifdef TOS
	if (!nativeViewport || viewportMoved)
#endif
		Map_UpdateMinimapPosition(g_minimapPosition, false);

#ifdef TOS
	if (!GUI_Widget_Viewport_TileCursorActive() &&
	    !(Video_Atari_CursorDirect() && g_selectionType == SELECTIONTYPE_PLACE && screenID == SCREEN_0)) Video_Atari_PlacementHide();
	if (nativeViewport) GUI_Widget_Viewport_FinishRadar();
#endif
	GUI_Mouse_Show_InWidget();
}

/**
 * Set a new palette, but animate it in slowly.
 * @param palette The new palette.
 * @param ticksOfAnimation The amount of ticks it should take.
 */
void GUI_SetPaletteAnimated(uint8 *palette, int16 ticksOfAnimation)
{
	bool progress;
	int16 diffPerTick;
	int16 tickSlice;
	uint32 timerCurrent;
	int16 highestDiff;
	int16 ticks;
	uint16 tickCurrent;
	uint8 data[256 * 3];
	int i;

	if (palette == NULL) return;

	memcpy(data, g_paletteActive, 256 * 3);

#ifdef TOS
	/* Fast path: full-screen fades to/from a uniform palette (all-black,
	 * or the intro's all-white flash) never need to re-quantize/rebuild
	 * anything, see Video_Atari_TryPaletteFadeUniform() in video_atari.c.
	 * Every other animation - e.g. in-game palette cycling effects, or a
	 * cross-fade between two unrelated pictures - falls through to the
	 * normal path below unchanged. */
	if (Video_Atari_TryPaletteFadeUniform(data, palette, ticksOfAnimation)) {
		memcpy(g_paletteActive, data, 256 * 3);
		return;
	}
#endif

	highestDiff = 0;
	for (i = 0; i < 256 * 3; i++) {
		int16 diff = (int16)palette[i] - (int16)data[i];
		highestDiff = max(highestDiff, abs(diff));
	}

	ticks = ticksOfAnimation << 8;
	if (highestDiff != 0) ticks /= highestDiff;

	/* Find a nice value to change every timeslice */
	tickSlice = ticks;
	diffPerTick = 1;
	while (diffPerTick <= highestDiff && ticks < (2 << 8)) {
		ticks += tickSlice;
		diffPerTick++;
	}

	tickCurrent = 0;
	timerCurrent = g_timerSleep;

	for (;;) {
		progress = false;	/* will be set true if any color is changed */

		tickCurrent  += (uint16)ticks;
		timerCurrent += (uint32)(tickCurrent >> 8);
		tickCurrent  &= 0xFF;

		for (i = 0; i < 256 * 3; i++) {
			int16 goal = palette[i];
			int16 current = data[i];

			if (goal == current) continue;

			progress = true;
			if (goal > current) {
				current += diffPerTick;
				if (current > goal) current = goal;
			} else {
				current -= diffPerTick;
				if (current < goal) current = goal;
			}
			data[i] = (uint8)current;
		}

		/* if no color was changed, the target palette has been reached */
		if (!progress) break;

		GFX_SetPalette(data);

		while (g_timerSleep < timerCurrent) sleepIdle();
	}
}
