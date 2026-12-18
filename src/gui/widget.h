/** @file src/gui/widget.h %Widget definitions. */

#ifndef GUI_WIDGET_H
#define GUI_WIDGET_H

#include "../gfx.h"

/**
 * Types of WidgetClick available in the game.
 */
typedef enum WidgetClickType {
	WIDGET_CLICK_MENTAT         = 0,
	WIDGET_CLICK_OPTIONS        = 1,
	WIDGET_CLICK_NAME           = 2,
	WIDGET_CLICK_PICTURE        = 3,
	WIDGET_CLICK_REPAIR_UPGRADE = 4,
	WIDGET_CLICK_BUILD_PLACE    = 5,
	WIDGET_CLICK_CANCEL         = 6,
	WIDGET_CLICK_UNIT_COMMAND_1 = 7,
	WIDGET_CLICK_UNIT_COMMAND_2 = 8,
	WIDGET_CLICK_UNIT_COMMAND_3 = 9,
	WIDGET_CLICK_UNIT_COMMAND_4 = 10,
	WIDGET_CLICK_VIEWPORT_1     = 11,
	WIDGET_CLICK_VIEWPORT_2     = 12,
	WIDGET_CLICK_VIEWPORT_3     = 13,
	WIDGET_CLICK_VIEWPORT_4     = 14,
	WIDGET_CLICK_VIEWPORT_5     = 15,
	WIDGET_CLICK_VIEWPORT_6     = 16,
	WIDGET_CLICK_VIEWPORT_7     = 17,

	WIDGET_CLICK_MAX            = 18,
	WIDGET_CLICK_INVALID        = 0xFFFF
} WidgetClickType;


/**
 * Types of DrawMode available in the game.
 */
typedef enum DrawMode {
	DRAW_MODE_NONE                = 0,                      /*!< Draw nothing. */
	DRAW_MODE_SPRITE              = 1,                      /*!< Draw a sprite. */
	DRAW_MODE_TEXT                = 2,                      /*!< Draw text. */
	DRAW_MODE_UNKNOWN3            = 3,
	DRAW_MODE_CUSTOM_PROC         = 4,                      /*!< Draw via a custom defined function. */
	DRAW_MODE_WIRED_RECTANGLE     = 5,                      /*!< Draw a wired rectangle. */
	DRAW_MODE_XORFILLED_RECTANGLE = 6,                      /*!< Draw a filled rectangle using xor. */

	DRAW_MODE_SPRITE_HOUSE_INK   = 7,                      /*!< Sprite with a black house ramp in ST-High. */
	DRAW_MODE_MENTAT_SPRITE      = 8,
	DRAW_MODE_MAX                 = 9
} DrawMode;

struct Widget;

/**
 * The parameter for a given DrawMode.
 */
typedef union WidgetDrawParameter {
	uint16 spriteID;                                        /*!< Parameter for tile and native sprite modes. */
	void *sprite;                                           /*!< Parameter for DRAW_MODE_SPRITE. */
	char *text;                                             /*!< Parameter for DRAW_MODE_TEXT. */
	void (*proc)(struct Widget *);                          /*!< Parameter for DRAW_MODE_CUSTOM_PROC. */
} WidgetDrawParameter;

typedef bool (ClickProc)(struct Widget *);

/**
 * A Widget as stored in the memory.
 */
typedef struct Widget {
	struct Widget *next;                                    /*!< Next widget in the list. */
	uint16 index;                                           /*!< Index of the widget. */
	uint16 shortcut;                                        /*!< What key triggers this widget. */
	uint16 shortcut2;                                       /*!< What key (also) triggers this widget. */
	uint8  drawModeNormal;                                  /*!< Draw mode when normal. */
	uint8  drawModeSelected;                                /*!< Draw mode when selected. */
	uint8  drawModeDown;                                    /*!< Draw mode when down. */
	struct {
		BIT_U8 requiresClick:1;                             /*!< Requires click. */
		BIT_U8 notused1:1;
		BIT_U8 clickAsHover:1;                              /*!< Click as hover. */
		BIT_U8 invisible:1;                                 /*!< Widget is invisible. */
		BIT_U8 greyWhenInvisible:1;                         /*!< Make the widget grey out when made invisible, instead of making it invisible. */
		BIT_U8 noClickCascade:1;                            /*!< Don't cascade the click event to any other widgets. */
		BIT_U8 loseSelect:1;                                /*!< Lose select when leave. */
		BIT_U8 notused2:1;
		BIT_U8 buttonFilterLeft:4;                          /*!< Left button filter. */
		BIT_U8 buttonFilterRight:4;                         /*!< Right button filter. */
	} flags;                                                /*!< General flags of the Widget. */
	WidgetDrawParameter drawParameterNormal;                /*!< Draw parameter when normal. */
	WidgetDrawParameter drawParameterSelected;              /*!< Draw parameter when selected. */
	WidgetDrawParameter drawParameterDown;                  /*!< Draw parameter when down. */
	uint16 parentID;                                        /*!< Parent window we are nested in. */
	 int16 offsetX;                                         /*!< X position from parent we are at, in pixels. */
	 int16 offsetY;                                         /*!< Y position from parent we are at, in pixels. */
	uint16 width;                                           /*!< Width of widget in pixels. */
	uint16 height;                                          /*!< Height of widget in pixels. */
	uint8  fgColourNormal;                                  /*!< Foreground colour for draw proc when normal. */
	uint8  bgColourNormal;                                  /*!< Background colour for draw proc when normal. */
	uint8  fgColourSelected;                                /*!< Foreground colour for draw proc when selected. */
	uint8  bgColourSelected;                                /*!< Background colour for draw proc when selected. */
	uint8  fgColourDown;                                    /*!< Foreground colour for draw proc when down. */
	uint8  bgColourDown;                                    /*!< Background colour for draw proc when down. */
	struct {
		BIT_U8 selected:1;                                  /*!< Selected. */
		BIT_U8 hover1:1;                                    /*!< Hover. */
		BIT_U8 hover2:1;                                    /*!< Hover. */
		BIT_U8 selectedLast:1;                              /*!< Last Selected. */
		BIT_U8 hover1Last:1;                                /*!< Last Hover. */
		BIT_U8 hover2Last:1;                                /*!< Last Hover. */
		BIT_U8 notused:1;
		BIT_U8 keySelected:1;                               /*!< Key Selected. */
		BIT_U8 buttonState:8;                               /*!< Button state. */
	} state;                                                /*!< State of the Widget. */
	ClickProc *clickProc;                                   /*!< Function to execute when widget is pressed. */
	void *data;                                             /*!< If non-NULL, it points to WidgetScrollbar or HallOfFameData belonging to this widget. */
	uint16 stringID;                                        /*!< Strings to print on the widget. Index above 0xFFF2 are special. */
} Widget;

typedef void (ScrollbarDrawProc)(Widget *);

/**
 * Scrollbar information as stored in the memory.
 */
typedef struct WidgetScrollbar {
	Widget *parent;                                         /*!< Parent widget we belong to. */
	uint16 size;                                            /*!< Size (in pixels) of the scrollbar. */
	uint16 position;                                        /*!< Current position of the scrollbar. */
	uint16 scrollMax;                                       /*!< Maximum position of the scrollbar cursor. */
	uint16 scrollPageSize;                                  /*!< Amount of elements to scroll per page. */
	uint16 scrollPosition;                                  /*!< Current position of the scrollbar cursor. */
	uint8  pressed;                                         /*!< If non-zero, the scrollbar is currently pressed. */
	uint8  dirty;                                           /*!< If non-zero, the scrollbar is dirty (requires repaint). */
	uint16 pressedPosition;                                 /*!< Position where we clicked on the scrollbar when pressed. */
	ScrollbarDrawProc *drawProc;                            /*!< Draw proc (called on every draw). Can be null. */
} WidgetScrollbar;


/**
 * Static information per WidgetClick type.
 */
typedef struct WidgetInfo {
	int16 index;                       /*!< ?? */
	ClickProc *clickProc;              /*!< Function to execute when widget is pressed. */
	int16 shortcut;                    /*!< ?? */
	uint16 flags;                      /*!< ?? */
	int16  spriteID;                   /*!< ?? */
	uint16 offsetX;                    /*!< ?? */
	uint16 offsetY;                    /*!< ?? */
	uint16 width;                      /*!< only used if spriteID < 0 */
	uint16 height;                     /*!< only used if spriteID < 0 */
	uint16 stringID;                   /*!< ?? */
} WidgetInfo;

/**
 * Static information per WidgetClick type.
 */
typedef struct WindowDesc {
	uint16 index;                                           /*!< Index of the Window. */
	int16 stringID;                                         /*!< String for the Window. */
	bool   addArrows;                                       /*!< If true, arrows are added to the Window. */
	uint8  widgetCount;                                     /*!< Amount of widgets following. */
	struct {
		uint16 stringID;                                    /*!< String of the Widget. */
		uint16 offsetX;                                     /*!< Offset in X-position of the Widget (relative to Window). */
		uint16 offsetY;                                     /*!< Offset in Y-position of the Widget (relative to Window). */
		uint16 width;                                       /*!< Width of the Widget. */
		uint16 height;                                      /*!< Height of the Widget. */
		uint16 labelStringId;                               /*!< Label of the Widget. */
		uint16 shortcut2;                                   /*!< The shortcut to trigger the Widget. */
	} widgets[7];                                           /*!< The Widgets belonging to the Window. */
} WindowDesc;

/** Widget properties. */
typedef struct WidgetProperties {
	uint16 xBase;                                           /*!< Horizontal base coordinate divided by 8. */
	uint16 yBase;                                           /*!< Vertical base coordinate. */
	uint16 width;                                           /*!< Width of the widget divided by 8. */
	uint16 height;                                          /*!< Height of the widget. */
	uint8  fgColourBlink;                                   /*!< Foreground colour for 'blink'. */
	uint8  fgColourNormal;                                  /*!< Foreground colour for 'normal'. */
	uint8  fgColourSelected;                                /*!< Foreground colour when 'selected' */
} WidgetProperties;

extern WidgetInfo g_table_gameWidgetInfo[19];
extern WidgetInfo g_table_factoryWidgetInfo[13];

extern WindowDesc g_optionsWindowDesc;
extern WindowDesc g_gameControlWindowDesc;
extern WindowDesc g_yesNoWindowDesc;
extern WindowDesc g_saveLoadWindowDesc;
extern WindowDesc g_savegameNameWindowDesc;

extern Widget *g_widgetLinkedListHead;
extern Widget *g_widgetLinkedListTail;
extern Widget *g_widgetInvoiceTail;
extern Widget *g_widgetMentatFirst;
extern Widget *g_widgetMentatTail;
extern Widget *g_widgetMentatScrollUp;
extern Widget *g_widgetMentatScrollDown;
extern Widget *g_widgetMentatScrollbar;

extern WidgetProperties g_widgetProperties[22];
extern uint16 g_curWidgetIndex;
extern uint16 g_curWidgetXBase;
extern uint16 g_curWidgetYBase;
extern uint16 g_curWidgetWidth;
extern uint16 g_curWidgetHeight;
extern uint8  g_curWidgetFGColourBlink;
extern uint8  g_curWidgetFGColourNormal;

extern Widget g_table_windowWidgets[9];


extern Widget *GUI_Widget_GetNext(Widget *w);
extern Widget *GUI_Widget_Get_ByIndex(Widget *w, uint16 index);
extern uint16  GUI_Widget_HandleEvents(Widget *w);
/* Suppress sidebar widget drawing and hit-testing without disabling its commands. */
extern void    GUI_Widget_SetSidebarWidgetsShown(bool shown);
#ifdef TOS
extern void GUI_Widget_MarkWindowPainted(const Widget *w);
#endif
#ifdef TOS
extern void GUI_Widget_InvalidateIdleBattle(void);
#endif
#ifdef TOS
extern void GUI_Widget_PrepareSpriteDraws(Widget *w);
extern void GUI_Widget_FreeSpriteDraws(void);
#endif
extern void    GUI_Widget_MakeInvisible(Widget *w);
extern void    GUI_Widget_MakeVisible(Widget *w);
extern void    GUI_Widget_Draw(Widget *w);
extern uint8   GUI_Widget_GetShortcut(uint8 c);
extern Widget *GUI_Widget_Allocate(uint16 index, uint16 shortcut, uint16 offsetX, uint16 offsetY, uint16 spriteID, uint16 stringID);
extern Widget *GUI_Widget_Allocate_WithScrollbar(uint16 index, uint16 parentID, uint16 offsetX, uint16 offsetY, int16 width, int16 height, ScrollbarDrawProc *drawProc);
extern Widget *GUI_Widget_AllocateScrollBtn(uint16 index, uint16 parentID, uint16 offsetX, uint16 offsetY, void *sprite1, void *sprite2, Widget *widget2, bool isDown);
extern void    GUI_Widget_MakeNormal(Widget *w, bool clickProc);
extern void    GUI_Widget_MakeSelected(Widget *w, bool clickProc);
extern Widget *GUI_Widget_Link(Widget *w1, Widget *w2);
extern uint16 GUI_Widget_Scrollbar_Init(Widget *w, int16 scrollMax, int16 scrollPageSize, int16 scrollPosition);
extern uint16 GUI_Widget_Scrollbar_CalculatePosition(WidgetScrollbar *scrollbar);
extern uint16 GUI_Widget_Scrollbar_CalculateScrollPosition(WidgetScrollbar *scrollbar);
extern void GUI_Widget_Free_WithScrollbar(Widget *w);
extern Widget *GUI_Widget_Insert(Widget *w1, Widget *w2);
extern uint16 Widget_SetCurrentWidget(uint16 index);
extern uint16 Widget_SetAndPaintCurrentWidget(uint16 index);
extern void Widget_PaintCurrentWidget(void);

/* viewport.c */
extern bool GUI_Widget_Viewport_Click(Widget *w);
extern void GUI_Widget_Viewport_Draw(bool forceRedraw, bool hasScrolled, GFX_ViewportScrollResult scrollResult, bool drawToMainScreen);
#ifdef TOS
extern bool GUI_Widget_Viewport_ScrollBlocked(uint16 widgetIndex);
extern bool GUI_Widget_Viewport_TileCursorActive(void);
extern void GUI_Widget_Viewport_ReleaseCursor(void);
#endif
#ifdef TOS
#ifndef ATARI_ST_ONLY
extern bool GUI_Widget_Viewport_CanReuseScroll(void);
#endif
extern void GUI_Widget_Viewport_InvalidateMinimap(void);
extern void GUI_Widget_Viewport_ShowMinimap(void);
extern void GUI_Widget_Viewport_FinishRadar(void);
extern void GUI_Widget_Viewport_MinimapLayoutChanged(void);
extern void GUI_Widget_Viewport_CaptureMinimapRim(const uint16 *chrome);
extern void GUI_Widget_Viewport_SetMinimapOutline(uint16 packed);
extern void GUI_Widget_Viewport_RefreshMinimapPalette(void);
extern void GUI_Widget_Viewport_RepublishMinimap(void);
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_DIRECT_TERRAIN)
extern bool g_viewportDirectTerrainOpen;
extern void GUI_Widget_Viewport_BeginDirectTerrain(void);
extern void GUI_Widget_Viewport_EndDirectTerrain(bool keepList);
#ifndef ATARI_EXPERIMENT_UNGUARDED_TERRAIN
extern bool GUI_Widget_Viewport_TryQueueTerrain(uint16 packed, uint16 col, uint16 row);
#endif
#endif
#ifndef ATARI_ST_ONLY
extern void GUI_Widget_Viewport_RepairTiles(int16 left, int16 top, int16 right, int16 bottom);
#endif
extern bool GUI_Widget_Viewport_ShouldDrawSprite(int16 left, int16 top, int16 right, int16 bottom);
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_SPRITE_COLUMNS)
extern bool GUI_Widget_Viewport_ShouldDrawSpriteColumns(uint16 first, uint16 end, uint16 top, uint16 bottom);
#endif
extern uint8 GUI_Widget_Viewport_ProjectileFlipMask(uint16 spriteID);
/* Non-NULL after admission means publish only these tile intersections. */
extern const uint32 *GUI_Widget_Viewport_SpriteRepairMask(void);
extern void GUI_Widget_Viewport_InvalidateSpriteDamage(void);
#ifdef VIEWPORT_DEBUG_DAMAGE
extern void GUI_Widget_Viewport_DebugRect(int16 left, int16 top, int16 right, int16 bottom);
#endif
#endif
#ifdef GFX_DIRTY_SOURCE_STATS
extern void Viewport_EagerReport(void);
#endif
extern bool GUI_Widget_Viewport_DrawTile(uint16 packed);
extern bool GUI_Widget_Viewport_DrawTileForce(uint16 packed);
extern void GUI_Widget_Viewport_RedrawMap(Screen screenID);

/* widget_click.c */
extern bool GUI_Widget_SpriteTextButton_Click(Widget *w);
extern bool GUI_Widget_Scrollbar_ArrowUp_Click(Widget *w);
extern bool GUI_Widget_Scrollbar_ArrowDown_Click(Widget *w);
extern bool GUI_Widget_Scrollbar_Click(Widget *w);
extern bool GUI_Widget_TextButton_Click(Widget *w);
extern bool GUI_Widget_TextButton_OpensTarget(const Widget *w);
extern bool GUI_Widget_Name_Click(Widget *w);
extern bool GUI_Widget_Cancel_Click(Widget *w);
extern bool GUI_Widget_Picture_Click(Widget *w);
extern bool GUI_Widget_RepairUpgrade_Click(Widget *w);
extern bool GUI_Widget_Options_Click(Widget *w);
extern bool GUI_Widget_SaveLoad_Click(bool save);
extern bool GUI_Widget_HOF_ClearList_Click(Widget *w);
extern bool GUI_Widget_HOF_Resume_Click(Widget *w);
extern bool GUI_Production_List_Click(Widget *w);
extern bool GUI_Production_Upgrade_Click(Widget *w);
extern bool GUI_Production_ResumeGame_Click(Widget *w);
extern bool GUI_Production_Down_Click(Widget *w);
extern bool GUI_Production_Up_Click(Widget *w);
extern bool GUI_Purchase_Invoice_Click(Widget *w);
extern bool GUI_Production_BuildThis_Click(Widget *w);
extern bool GUI_Purchase_Plus_Click(Widget *w);
extern bool GUI_Purchase_Minus_Click(Widget *w);

/* widget_draw.c */
extern void GUI_Widget_TextButton_Draw(Widget *w);
extern void GUI_Widget_TextButton_DrawCaption(const Widget *w, uint16 x, uint16 y);
#ifdef TOS
extern bool GUI_Widget_TextButton_RepaintHover(const Widget *w, uint16 x, uint16 y);
#endif
extern void GUI_Widget_SpriteButton_Draw(Widget *w);
extern void GUI_Widget_SpriteTextButton_Draw(Widget *w);
extern void GUI_Widget_TextButton2_Draw(Widget *w);
extern void GUI_Widget_Scrollbar_Draw(Widget *w);
extern void GUI_Widget_ActionPanel_Draw(bool forceDraw);
extern void GUI_Widget_DrawBorder(uint16 widgetIndex, uint16 borderType, bool pressed);
extern void GUI_Widget_DrawTextPanel(uint16 widgetIndex, uint16 borderType, bool pressed);
extern void GUI_Widget_DrawAll(Widget *w);

#endif /* GUI_WIDGET_H */
