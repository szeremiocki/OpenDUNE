/** @file src/gui/gui.h Generic GUI definitions. */

#ifndef GUI_GUI_H
#define GUI_GUI_H

#include "../gfx.h"

struct Unit;
#ifdef TOS
extern void GUI_Widget_Viewport_InvalidateUnitBounds(struct Unit *unit);
struct Font;
typedef struct GUITextState {
	struct Font *font;
	int8 spacing;
	uint8 colours[16];
	uint16 fontFlags, styleFlags;
	uint16 *planarTarget;
} GUITextState;
extern void GUI_TextState_Get(GUITextState *state);
extern void GUI_TextState_Set(const GUITextState *state);
extern void GUI_Widget_Viewport_DamageUnit(struct Unit *unit, uint16 parts);
#ifdef VIEWPORT_DEBUG_DAMAGE
extern bool GUI_Widget_Viewport_DebugInput(uint16 input);
#endif
#endif

/**
 * Factory results.
 */
typedef enum FactoryResult {
	FACTORY_RESUME       = 0,
	FACTORY_BUY          = 1,
	FACTORY_UPGRADE      = 2,
	FACTORY_CONTINUE     = 0xFFFF
} FactoryResult;

/**
 * The possible selection types.
 */
typedef enum SelectionType {
	SELECTIONTYPE_MENTAT    = 0,                            /*!< Used in most mentat screens. */
	SELECTIONTYPE_TARGET    = 1,                            /*!< Used when attacking or moving a unit, the target screen. */
	SELECTIONTYPE_PLACE     = 2,                            /*!< Used when placing a structure. */
	SELECTIONTYPE_UNIT      = 3,                            /*!< Used when selecting a Unit. */
	SELECTIONTYPE_STRUCTURE = 4,                            /*!< Used when selecting a Structure or nothing. */
	SELECTIONTYPE_DEBUG     = 5,                            /*!< Used when debugging scenario. */
	SELECTIONTYPE_UNKNOWN6  = 6,                            /*!< ?? */
	SELECTIONTYPE_INTRO     = 7,                            /*!< Used in intro of the game. */

	SELECTIONTYPE_MAX       = 8
} SelectionType;

/**
 * Hall Of Fame data struct.
 */
typedef struct HallOfFameStruct {
	char name[6];                                           /*!< Name of the entry. */
	uint16 score;                                           /*!< Score of the entry. */
	uint16 rank;                                            /*!< Rank of the entry. */
	uint16 campaignID;                                      /*!< Which campaign was reached. */
	uint8  houseID;                                         /*!< Which house was playing. */
	uint8  padding1;                                        /*!< Padding bytes. */
	uint16 padding2;                                        /*!< Padding bytes. */
} HallOfFameStruct;
assert_compile(sizeof(HallOfFameStruct) == 16);

/**
 * Factory Window Item struct.
 */
typedef struct FactoryWindowItem {
	uint16 objectType;                                      /*!< Which object is this item. */
	int8   amount;                                          /*!< How many are available. */
	uint16 credits;                                         /*!< What is the current price. */
	uint16 sortPriority;                                    /*!< The sorting priority. */
	struct ObjectInfo *objectInfo;                          /*!< The ObjectInfo of the item. */
} FactoryWindowItem;

/**
 * Information for the selection type.
 */
typedef struct SelectionTypeStruct {
	 int8  visibleWidgets[20];                              /*!< List of index of visible widgets, -1 terminated. */
	bool   variable_04;                                     /*!< ?? */
	bool   variable_06;                                     /*!< ?? */
	uint16 defaultWidget;                                   /*!< Index of the default Widget. */
} SelectionTypeStruct;

struct Widget;

extern const SelectionTypeStruct g_table_selectionType[SELECTIONTYPE_MAX];

extern uint8 *g_palette_998A;
extern uint8 g_remap[256];
#ifdef TOS
extern uint8 g_monoWidgetRemap[256];
#endif
extern FactoryWindowItem g_factoryWindowItems[25];
extern uint16 g_factoryWindowOrdered;
extern uint16 g_factoryWindowBase;
extern uint16 g_factoryWindowTotal;
extern uint16 g_factoryWindowSelected;
extern uint16 g_factoryWindowUpgradeCost;
extern bool g_factoryWindowConstructionYard;
extern FactoryResult g_factoryWindowResult;
extern bool g_factoryWindowStarport;
extern uint16 g_productionStringID;
extern bool g_textDisplayNeedsUpdate;
extern uint32 g_strategicRegionBits;

extern uint16 g_viewportMessageCounter;
extern const char *g_viewportMessageText;
extern uint16 g_viewportPosition;
extern uint16 g_minimapPosition;
extern uint16 g_selectionRectanglePosition;
extern uint16 g_selectionPosition;
extern uint16 g_selectionWidth;
extern uint16 g_selectionHeight;
extern int16  g_selectionState;
extern bool g_doQuitHOF;

extern uint16 g_mouseSpriteHotspotX;
extern uint16 g_mouseSpriteHotspotY;
extern uint16 g_mouseWidth;
extern uint16 g_mouseHeight;

extern uint16 g_cursorSpriteID;
extern uint16 g_cursorDefaultSpriteID;

extern bool g_structureHighHealth;
extern bool g_var_37B8;

/**
 * flags used for GUI_DrawSprite()
 */
/* reverse X axis (void) (RTL = Right To Left) */
#define DRAWSPRITE_FLAG_RTL 0x0001
/* reverse Y axis (void) */
#define DRAWSPRITE_FLAG_BOTTOMUP 0x0002
/* Zoom (int zoom_factor_x, int zoomRatioY) UNUSED ? */
#define DRAWSPRITE_FLAG_ZOOM 0x0004
/* Remap (uint8* remap, int remapCount) */
#define DRAWSPRITE_FLAG_REMAP 0x0100
/* blur - SandWorm effect (void) */
#define DRAWSPRITE_FLAG_BLUR 0x0200
/* sprite has house colors (set internally, no need to be set by caller) */
#define DRAWSPRITE_FLAG_SPRITEPAL 0x0400
/* Set increment value for blur/sandworm effect (int) UNUSED ? */
#define DRAWSPRITE_FLAG_BLURINCR 0x1000
/* house colors argument (uint8 houseColors[16]) */
#define DRAWSPRITE_FLAG_PAL 0x2000
/* position relative to widget (void)*/
#define DRAWSPRITE_FLAG_WIDGETPOS 0x4000
/* position posX,posY is relative to center of sprite */
#define DRAWSPRITE_FLAG_CENTER 0x8000
/* ENHANCEMENT -- ST/STE: force the old direct-SCREEN_0 write path, even
 * when the destination would otherwise qualify for the private-scratch-
 * buffer/present-transparent fast path (see GUI_DrawSprite()'s "toPlanar"
 * handling). Also preserves the legacy chunky cursor path on machines
 * without a direct-planar cursor. Cursor preparation uses private memory
 * instead, through GUI_DrawSpriteToBuffer(). */
#define DRAWSPRITE_FLAG_NO_PLANAR_DIRECT 0x10000
#ifdef TOS
/* Native viewport PAL: defer its canonical house table until a component miss.
 * The usual PAL argument is present but unused. */
#define DRAWSPRITE_FLAG_PAL_DEFERRED 0x80000
#endif

#ifdef TOS
/* Opaque bounds in the original canvas; right/bottom are exclusive. */
typedef struct GUI_SpriteBounds {
	uint8 left, top, right, bottom;
} GUI_SpriteBounds;

extern GUI_SpriteBounds g_viewportSpriteBounds[355][4];

static inline const GUI_SpriteBounds *GUI_ViewportSpriteBounds(uint16 spriteID, int flags)
{
	return &g_viewportSpriteBounds[spriteID][flags & (DRAWSPRITE_FLAG_RTL | DRAWSPRITE_FLAG_BOTTOMUP)];
}

static inline bool GUI_ViewportIsResidentRocket(uint16 spriteID)
{
	return spriteID >= 258 && spriteID <= 277;
}

static inline bool GUI_ViewportIsResidentBullet(uint16 spriteID)
{
	return spriteID == 174 || spriteID == 175;
}

static inline uint16 GUI_ViewportCpuProjectileSnap(uint16 spriteID, int16 left, uint16 opaqueLeft)
{
	if (GUI_ViewportIsResidentRocket(spriteID)) return (uint16)(left + opaqueLeft) & 1;
	if (GUI_ViewportIsResidentBullet(spriteID)) return (uint16)left & 1;
	return 0;
}
#endif

#define GUI_ClearScreen(screenID) GFX_ClearScreen(screenID)
extern void GUI_DrawScreen(Screen screenID);
extern void GUI_InvalidateViewportMessage(void);
#define GUI_SPRITE_ID_UNKNOWN 0xffff
#define GUI_SPRITE_COLOUR_EMBEDDED 0xfe
#define GUI_SPRITE_COLOUR_UNKNOWN 0xff
typedef struct GUI_SpriteLayer {
	uint16 spriteID;
	uint8 colourHouse;
	int16 offsetX, offsetY;
	int flags;
	uint8 palette[16];
} GUI_SpriteLayer;

typedef struct GUI_SpriteLayers {
	uint16 count;
	GUI_SpriteLayer layer[3];
} GUI_SpriteLayers;

/* colourHouse identifies the canonical viewport house palette when PAL is
 * set, otherwise EMBEDDED. Arbitrary palettes must use UNKNOWN. */
extern void GUI_DrawSprite(Screen screenID, const uint8 *sprite, uint16 spriteID, uint8 colourHouse,
                           int16 posX, int16 posY, uint16 windowID, int flags, ...);
/* Battlefield destination. Layers are centered at offsets from (x, y).
 * The owning unit is optional. Palette/remap varargs are selected by flags. */
extern void GUI_DrawViewportSprite(uint16 spriteID, uint8 colourHouse, int16 x, int16 y,
    int flags, const GUI_SpriteLayers *layers, struct Unit *unit, ...);
extern bool GUI_GetSpriteHousePalette(uint16 spriteID, uint8 houseID, uint8 *paletteHouse);
#ifdef TOS
/* Plain sprite draw, clipped to a tightly packed private buffer. No present
 * or screen-buffer access; transparent pixels leave the buffer unchanged. */
extern void GUI_DrawSpriteToBuffer(uint8 *buffer, uint16 width, uint16 height, const uint8 *sprite, int16 x, int16 y);
typedef struct GUI_PlanarSprite {
	uint16 *pixels;
	uint16 width, height;
} GUI_PlanarSprite;
extern bool GUI_PreparePlanarSprite(GUI_PlanarSprite *frame, uint8 *sprite,
                                   uint16 left, uint16 top, const uint8 *remap);
extern bool GUI_PreparePlanarSpriteWithColours(GUI_PlanarSprite *frame, uint8 *sprite,
                                              uint16 left, uint16 top, const uint8 *remap, uint8 colours[32]);
#ifdef ATARI_ST_ONLY
extern void GUI_DrawClippedPlanarSprite(uint8 *sprite, int16 x, int16 y, uint16 windowID, const uint8 *remap);
#endif
/* Write 1 for drawn pixels, including opaque logical colour 0; leave holes unchanged. */
extern void GUI_DrawSpriteOpacity(uint8 *buffer, uint16 width, uint16 height, const uint8 *sprite, int16 x, int16 y);
/* Rebuild after loading SHAPES.SHP; unsupported assets retain sprite drawing. */
extern void GUI_InitCreditsCache(void);
extern void GUI_InitMinimapIconCache(void);
extern void GUI_FreeMinimapIconCache(void);
extern const uint8 *GUI_GetMinimapIcon(uint16 spriteID, uint16 *size, uint16 *mask);
#ifdef ATARI_ST_ONLY
extern void GUI_InitViewportSpriteMasks(void);
#endif
extern void GUI_InitViewportSpriteCache(void);
extern void GUI_FreeViewportSpriteCache(void);
extern void GUI_ReserveViewportEffects(void);
extern bool GUI_ViewportSpriteCacheReady(void);
extern const uint16 *GUI_ViewportSpriteOpacity(uint16 spriteID, uint16 *width, uint16 *height);
extern void GUI_SetViewportPlanar(bool active);
#endif

/* One-shot survey for the sprite pre-decode idea; reports to error.log.
 * Build with -DGUI_SPRITE_PREDECODE_STATS_ENABLE. */
#if defined(GUI_SPRITE_PREDECODE_STATS_ENABLE)
#define GUI_SPRITE_PREDECODE_STATS
extern void GUI_Sprite_Stats_Report(void);
#endif
extern void GUI_DrawInterfaceAndRadar(Screen screenID);
#ifdef TOS
extern void GUI_RedrawViewportLayout(void);
#endif
#ifdef TOS
enum { GUI_MONO_TEXT_FIELD_COLOUR = 116 };
extern bool GUI_DrawMonoTextField(uint16 x, uint16 y, uint16 width, uint16 height);
extern void GUI_Atari_ArtworkError(const char *message, const char *source);
extern void GUI_Atari_PresentArtwork(const char *source, int16 fadeTicks);
#endif
extern void GUI_Palette_RemapScreen(uint16 left, uint16 top, uint16 width, uint16 height, Screen screenID, const uint8 *remap);
extern void GUI_Screen_Copy(int16 xSrc, int16 ySrc, int16 xDst, int16 yDst, int16 width, int16 height, Screen screenSrc, Screen screenDst);
extern void GUI_Screen_FadeIn(uint16 xSrc, uint16 ySrc, uint16 xDst, uint16 yDst, uint16 width, uint16 height, Screen screenSrc, Screen screenDst);
extern void GUI_Screen_FadeIn2(int16 x, int16 y, int16 width, int16 height, Screen screenSrc, Screen screenDst, uint16 delay, bool skipNull);
#ifdef TOS
/* Same 8x2 dissolve and timing, reading the retained native WSA image. */
extern bool GUI_Screen_FadeInPlanar(void *wsa, uint16 xDst, uint16 yDst, uint16 width, uint16 height);
extern bool GUI_Screen_DissolvePlanarPage(const uint16 *page, uint16 x, uint16 y, uint16 width, uint16 height, uint16 cellWidth);
#endif

#ifndef ATARI_ST_ONLY
extern void GUI_DrawBlockedRectangle(int16 left, int16 top, int16 width, int16 height, uint8 colour);
#endif
extern void GUI_DrawBorder(uint16 left, uint16 top, uint16 width, uint16 height, uint16 colourSchemaIndex, bool fill);
extern void GUI_DrawBorderRepeating(uint16 left, uint16 top, uint16 width, uint16 height, uint16 colourSchemaIndex);
extern void GUI_DrawCredits(uint8 houseID, uint16 mode);
extern void GUI_DrawFilledRectangle(int16 left, int16 top, int16 right, int16 bottom, uint8 colour);
extern void GUI_DrawLine(int16 x1, int16 y1, int16 x2, int16 y2, uint8 color);
extern void GUI_DrawProgressbar(uint16 current, uint16 max);
extern void GUI_DrawText_Monospace(char *string, uint16 left, uint16 top, uint8 fgColour, uint8 bgColour, uint16 charWidth);
extern void GUI_DrawWiredRectangle(uint16 left, uint16 top, uint16 right, uint16 bottom, uint8 colour);
extern void GUI_DrawXorFilledRectangle(int16 left, int16 top, int16 right, int16 bottom, uint8 colour);

extern void GUI_Palette_CreateMapping(const uint8 *palette, uint8 *colors, uint8 reference, uint8 intensity);
extern void GUI_Palette_CreateRemap(uint8 houseID);
extern void GUI_SetPaletteAnimated(uint8 *palette, int16 ticksOfAnimation);
extern void GUI_PaletteAnimate(void);

extern void GUI_DisplayText(const char *str, int importance, ...);
/* Matching literal status renews its hold only when no messages are pending. */
extern void GUI_DisplayTextLiteral(const char *str, int importance);
/* Renew matching displayed text only if no message is queued or scrolling. */
extern bool GUI_KeepDisplayTextLiteral(const char *str);
extern void GUI_DrawText(const char *string, int16 left, int16 top, uint8 fgColour, uint8 bgColour);
extern void GUI_DrawText_Wrapper(const char *string, int16 left, int16 top, uint8 fgColour, uint8 bgColour, int flags, ...);
#ifdef TOS
extern void GUI_DrawText_Planar(const char *string, int16 left, int16 top, uint8 fgColour, uint8 bgColour, int flags);
#endif
extern uint16 GUI_DisplayModalMessage(const char *str, unsigned int stringID, ...);
extern uint16 GUI_DisplayHint(uint16 stringID, uint16 spriteID);

extern void GUI_UpdateProductionStringID(void);
extern uint16 GUI_SplitText(char *str, uint16 maxwidth, char delimiter);
extern void GUI_EndStats_Show(uint16 killedAllied, uint16 killedEnemy, uint16 destroyedAllied, uint16 destroyedEnemy, uint16 harvestedAllied, uint16 harvestedEnemy, int16 score, uint8 houseID);
extern uint8 GUI_PickHouse(void);
extern void GUI_ChangeSelectionType(uint16 selectionType);
extern void GUI_InitColors(const uint8 *colors, uint8 first, uint8 last);
extern void GUI_SetClippingArea(uint16 left, uint16 top, uint16 right, uint16 bottom);
extern FactoryResult GUI_DisplayFactoryWindow(uint8 structureType, uint16 upgradeCost);
extern void GUI_FactoryWindow_RestoreSelection(void);
#ifdef TOS
extern void GUI_FactoryWindow_FinishReturn(void);
#endif
extern char *GUI_String_Get_ByIndex(int16 stringID);
extern uint16 GUI_StrategicMap_Show(uint16 campaignID, bool win);
extern uint16 GUI_Get_Scrollbar_Position(struct Widget *w);
extern void GUI_FactoryWindow_B495_0F30(void);
extern struct FactoryWindowItem *GUI_FactoryWindow_GetItem(int16 offset);
extern void GUI_FactoryWindow_DrawDetails(void);
extern void GUI_FactoryWindow_DrawCaption(const char *caption);
extern void GUI_FactoryWindow_UpdateDetails(const FactoryWindowItem *item);
extern void GUI_FactoryWindow_UpdateSelection(bool selectionChanged);
extern void GUI_FactoryWindow_PrepareScrollList(void);
extern void GUI_FactoryWindow_PresentScrollFrame(uint16 sourceY);
extern void GUI_Mouse_Show(void);
extern void GUI_Mouse_Hide(void);
extern void GUI_Mouse_Show_Safe(void);
extern void GUI_Mouse_Hide_Safe(void);
extern void GUI_Mouse_Show_InRegion(void);
extern void GUI_Mouse_Hide_InRegion(uint16 left, uint16 top, uint16 right, uint16 bottom);
extern void GUI_Mouse_Show_InWidget(void);
extern void GUI_Mouse_Hide_InWidget(uint16 widgetIndex);
extern void GUI_Mouse_SetPosition(uint16 x, uint16 y);
extern uint16 GUI_HallOfFame_Tick(void);
extern void GUI_HallOfFame_Show(uint16 score);
extern uint16 GUI_HallOfFame_DrawData(HallOfFameStruct *data, bool show);

/* editbox.c */
extern uint16 GUI_EditBox(char *text, uint16 maxLength, uint16 widgetID, struct Widget *w, uint16 (*tickProc)(void), bool paint, bool redrawField);

#endif /* GUI_GUI_H */
