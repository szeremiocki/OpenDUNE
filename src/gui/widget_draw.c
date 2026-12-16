/** @file src/gui/widget_draw.c %Widget drawing routines. */

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "types.h"
#include "../os/common.h"

#include "font.h"
#include "gui.h"
#include "widget.h"
#include "sidebar.h"
#include "../os/error.h"
#include "../os/math.h"
#include "../config.h"
#include "../gfx.h"
#include "../opendune.h"
#include "../house.h"
#include "../map.h"
#include "../pool/house.h"
#include "../pool/unit.h"
#include "../sprites.h"
#include "../string.h"
#include "../structure.h"
#include "../table/strings.h"
#include "../tile.h"
#include "../unit.h"
#include "../video/atari_shapes.h"
#include "../video/video.h"

#ifdef TOS
static uint16 GUI_Widget_ActionPanel_GetPlanarActionType(bool forceDraw);
#endif

static void GUI_Widget_FlatButtonFrame(const Widget *w)
{
	GUI_DrawWiredRectangle(w->offsetX, w->offsetY,
	    w->offsetX + w->width - 1, w->offsetY + w->height - 1, 20);
}

static void GUI_Widget_DrawSidebarSeparator(void)
{
	GUI_DrawLine(261, 95, 312, 95, 16);
}

static uint16 GUI_Widget_ProductionPercent(const Structure *s)
{
	uint16 buildTime, timeLeft;

	if (g_productionStringID == STR_UPGRADINGD_DONE) return 100 - s->upgradeTimeLeft;
	if (g_productionStringID != STR_D_DONE) return 0;
	if (s->o.type == STRUCTURE_CONSTRUCTION_YARD) {
		buildTime = g_table_structureInfo[s->objectType].o.buildTime;
	} else if (s->o.type == STRUCTURE_REPAIR) {
		if (s->o.linkedID == 0xFF) return 0;
		buildTime = g_table_unitInfo[Unit_Get_ByIndex(s->o.linkedID)->o.type].o.buildTime;
	} else {
		buildTime = g_table_unitInfo[s->objectType].o.buildTime;
	}
	timeLeft = buildTime - (s->countDown + 255) / 256;
	return 100 * timeLeft / buildTime;
}

static void GUI_Widget_DrawStructureStats(const Structure *s, const StructureInfo *si, const House *h)
{
	switch (s->o.type) {
		case STRUCTURE_WINDTRAP: {
			uint16 powerOutput = s->o.hitpoints * -si->powerUsage / si->o.hitpoints;
			uint16 powerAverage = h->windtrapCount == 0 ? 0 : h->powerUsage / h->windtrapCount;

			GUI_Widget_DrawSidebarSeparator();
			GUI_DrawText_Wrapper(String_Get_ByIndex(STR_POWER_INFONEEDEDOUTPUT), 258, 88, 29, 0, 0x11);
			GUI_DrawText_Wrapper("%3d", 292, g_fontCurrent->height * 2 + 80, 29, 0, 0x11, powerAverage);
			GUI_DrawText_Wrapper("%3d", 292, g_fontCurrent->height * 3 + 80,
			    powerOutput >= powerAverage ? 29 : 6, 0, 0x11, powerOutput);
		} break;

		case STRUCTURE_STARPORT:
			if (h->starportLinkedID != 0xFFFF) {
				GUI_DrawText_Wrapper(String_Get_ByIndex(STR_FRIGATEARRIVAL_INTMINUS_D), 258, 88, 29, 0, 0x11, h->starportTimeLeft);
			} else {
				GUI_DrawText_Wrapper(String_Get_ByIndex(STR_FRIGATE_INORBIT_ANDAWAITINGORDER), 258, 88, 29, 0, 0x11);
			}
			break;

		case STRUCTURE_REFINERY:
		case STRUCTURE_SILO: {
			uint16 creditsStored = h->credits > h->creditsStorage ? si->creditsStorage :
			    h->credits * si->creditsStorage / h->creditsStorage;

			GUI_Widget_DrawSidebarSeparator();
			GUI_DrawText_Wrapper(String_Get_ByIndex(STR_SPICEHOLDS_4DMAX_4D), 258, 88, 29, 0, 0x11,
			    creditsStored, si->creditsStorage <= 1000 ? si->creditsStorage : 1000);
		} break;

		case STRUCTURE_OUTPOST:
			GUI_Widget_DrawSidebarSeparator();
			GUI_DrawText_Wrapper(String_Get_ByIndex(STR_RADAR_SCANFRIEND_2DENEMY_2D), 258, 88, 29, 0, 0x11,
			    h->unitCountAllied, h->unitCountEnemy);
			break;

		default: break;
	}
}

static void GUI_Widget_DrawRepairUpgrade(Widget *w, const Structure *s)
{
	bool selected;

	if (w == NULL) return;
	if (s->o.flags.s.upgrading) {
		w->stringID = STR_UPGRADING;
		selected = true;
	} else if (s->o.hitpoints != g_table_structureInfo[s->o.type].o.hitpoints) {
		selected = s->o.flags.s.repairing;
		w->stringID = selected ? STR_REPAIRING : STR_REPAIR;
	} else if (s->upgradeTimeLeft != 0) {
		w->stringID = STR_UPGRADE;
		selected = false;
	} else {
#ifdef TOS
		if (GUI_Sidebar_Active() && !w->flags.invisible) GUI_Sidebar_RestoreRepair(w);
#endif
		GUI_Widget_MakeInvisible(w);
		return;
	}
#ifdef TOS
	if (VIEWPORT_WIDE) w->shortcut = GUI_Widget_GetShortcut(*String_Get_ByIndex(w->stringID));
	if (GUI_Sidebar_Active()) w->flags.invisible = false;
	else
#endif
	GUI_Widget_MakeVisible(w);
	if (selected) GUI_Widget_MakeSelected(w, false);
	else GUI_Widget_MakeNormal(w, false);
}


void GUI_Widget_TextButton_DrawCaption(const Widget *w, uint16 x, uint16 y)
{
	uint16 id = w->stringID;
	uint8 colour = w->state.hover2 ? 231 : 232;
	const char *text = GUI_String_Get_ByIndex(id);

	if (id == STR_CANCEL || id == STR_PREVIOUS || id == STR_YES || id == STR_NO)
		GUI_DrawText_Wrapper(text, x + w->width / 2, y + 2, colour, 0, 0x122);
	else
		GUI_DrawText_Wrapper(text, x + 3, y + 2, colour, 0, 0x22);
}

#ifdef TOS
bool GUI_Widget_TextButton_RepaintHover(const Widget *w, uint16 x, uint16 y)
{
	if (!Video_Atari_CursorDirect() || !GFX_Screen_IsActive(SCREEN_0) ||
	    w->drawModeNormal != DRAW_MODE_CUSTOM_PROC ||
	    w->drawModeSelected != DRAW_MODE_CUSTOM_PROC ||
	    w->drawModeDown != DRAW_MODE_CUSTOM_PROC ||
	    w->drawParameterNormal.proc != GUI_Widget_TextButton_Draw ||
	    w->drawParameterSelected.proc != GUI_Widget_TextButton_Draw ||
	    w->drawParameterDown.proc != GUI_Widget_TextButton_Draw) return false;

	/* The text and its glyph mask are unchanged; repaint just those pixels. */
	GUI_Widget_TextButton_DrawCaption(w, x, y);
	return true;
}
#endif

/**
 * Draw a text button widget to the display, relative to its parent.
 *
 * @param w The widget (which is a button) to draw.
 */
void GUI_Widget_TextButton_Draw(Widget *w)
{
	Screen oldScreenID;
	uint16 positionX, positionY;
	uint16 width, height;
	uint16 state;
	bool planar = false;

	if (w == NULL) return;

#ifdef TOS
	planar = Video_Atari_CursorDirect();
#endif
	oldScreenID = GFX_Screen_SetActive(planar ? SCREEN_0 : SCREEN_1);

	positionX = w->offsetX + (g_widgetProperties[w->parentID].xBase << 3);
	positionY = w->offsetY +  g_widgetProperties[w->parentID].yBase;
	width     = w->width;
	height    = w->height;

	g_widgetProperties[19].xBase  = positionX >> 3;
	g_widgetProperties[19].yBase  = positionY;
	g_widgetProperties[19].width  = width >> 3;
	g_widgetProperties[19].height = height;

	state  = (w->state.selected) ? 0 : 2;

	GUI_Widget_DrawTextPanel(19, state, true);
	GUI_Widget_TextButton_DrawCaption(w, positionX, positionY);

	if (!planar && oldScreenID == SCREEN_0) {
		GUI_Mouse_Hide_InRegion(positionX, positionY, positionX + width, positionY + height);
		GUI_Screen_Copy(positionX >> 3, positionY, positionX >> 3, positionY, width >> 3, height, SCREEN_1, SCREEN_0);
		GUI_Mouse_Show_InRegion();
	}

	GFX_Screen_SetActive(oldScreenID);
}

/**
 * Draw a sprite button widget to the display, relative to 0,0.
 *
 * @param w The widget (which is a button) to draw.
 */
void GUI_Widget_SpriteButton_Draw(Widget *w)
{
	Screen oldScreenID;
	uint16 positionX, positionY;
	uint16 width, height;
	uint16 spriteID;
	bool buttonDown;
	bool flat = false;

	if (w == NULL) return;

	spriteID = 0;
	if (g_unitSelected != NULL) {
		const UnitInfo *ui;

		ui = &g_table_unitInfo[g_unitSelected->o.type];

		spriteID = ui->o.spriteID;
	} else {
		const StructureInfo *si;
		Structure *s;

		s = Structure_Get_ByPackedTile(g_selectionPosition);
		if (s == NULL) return;
		si = &g_table_structureInfo[s->o.type];

		spriteID = si->o.spriteID;
	}

	oldScreenID = SCREEN_ACTIVE;
	if (GFX_Screen_IsActive(SCREEN_0)) {
		oldScreenID = GFX_Screen_SetActive(SCREEN_1);
	}

	buttonDown = w->state.hover2;
#ifdef TOS
	flat = GUI_Sidebar_FlatButtons(w);
#endif

	positionX = w->offsetX;
	positionY = w->offsetY;
	width     = w->width;
	height    = w->height;

	GUI_DrawWiredRectangle(positionX - 1, positionY - 1, positionX + width, positionY + height, 12);
	GUI_DrawSprite(SCREEN_ACTIVE, g_sprites[spriteID], spriteID, GUI_SPRITE_COLOUR_EMBEDDED, positionX, positionY, 0, DRAWSPRITE_FLAG_REMAP, g_paletteMapping1, buttonDown && !flat ? 1 : 0);
	if (buttonDown && flat) {
		GUI_DrawWiredRectangle(positionX, positionY, positionX + width - 1, positionY + height - 1, 20);
	} else {
		GUI_DrawBorder(positionX, positionY, width, height, buttonDown ? 0 : 1, false);
	}

#ifdef TOS
	if (GUI_Sidebar_Active()) {
		if (oldScreenID == SCREEN_0) GFX_Screen_SetActive(SCREEN_0);
		return;
	}
#endif
	if (oldScreenID != SCREEN_0) return;

	GUI_Mouse_Hide_InRegion(positionX - 1, positionY - 1, positionX + width + 1, positionY + height + 1);
	GFX_Screen_Copy2(positionX - 1, positionY - 1, positionX - 1, positionY - 1, width + 2, height + 2, SCREEN_1, SCREEN_0, false);
	GUI_Mouse_Show_InRegion();

	GFX_Screen_SetActive(SCREEN_0);
}

/**
 * Draw a sprite/text button widget to the display, relative to 0,0.
 *
 * @param w The widget (which is a button) to draw.
 */
static uint16 GUI_Widget_ProductionLabelTop(const Widget *w)
{
	return w->offsetY + w->height - (g_productionStringID == STR_UPGRADINGD_DONE ? 19 : 9);
}

static void GUI_Widget_SetProductionShortcut(Widget *w)
{
	uint16 id = g_productionStringID;

	if (id == STR_D_DONE || id == STR_UPGRADINGD_DONE) id = STR_ON_HOLD;
	w->shortcut = GUI_Widget_GetShortcut(*String_Get_ByIndex(id));
}

static void GUI_Widget_DrawProductionLabel(const Widget *w, uint8 colour, uint16 percent)
{
	const char *text = String_Get_ByIndex(g_productionStringID);
	uint16 y = GUI_Widget_ProductionLabelTop(w);

	if (g_productionStringID == STR_UPGRADINGD_DONE) {
		GUI_DrawText_Wrapper(text, w->offsetX + 1, y, colour, 0, 0x021, percent);
	} else {
		uint16 x = w->offsetX + w->width / 2;
		if (g_productionStringID == STR_D_DONE)
			GUI_DrawText_Wrapper(text, x, y, colour, 0, 0x121, percent);
		else
			GUI_DrawText_Wrapper(text, x, y, g_productionStringID == STR_PLACE_IT ? 0xEF : colour, 0, 0x121);
	}
}

void GUI_Widget_SpriteTextButton_Draw(Widget *w)
{
	Screen oldScreenID;
	Structure *s;
	uint16 positionX, positionY;
	uint16 width, height;
	uint16 spriteID;
	bool buttonDown;
	bool flat = false;

	if (w == NULL) return;

	spriteID    = 0;

	s = Structure_Get_ByPackedTile(g_selectionPosition);
	if (s == NULL) return;

	GUI_UpdateProductionStringID();

	oldScreenID = SCREEN_ACTIVE;
	if (GFX_Screen_IsActive(SCREEN_0)) {
		oldScreenID = GFX_Screen_SetActive(SCREEN_1);
	}

	buttonDown = w->state.hover2;
#ifdef TOS
	flat = GUI_Sidebar_FlatButtons(w);
#endif

	positionX = w->offsetX;
	positionY = w->offsetY;
	width     = w->width;
	height    = w->height;

	GUI_DrawWiredRectangle(positionX - 1, positionY - 1, positionX + width, positionY + height, 12);
	GUI_DrawBorderRepeating(positionX, positionY, width, height, buttonDown && !flat ? 0 : 1);

	{
		switch (g_productionStringID) {
			case STR_LAUNCH:
				spriteID = 0x1E;
				break;

			case STR_FREMEN:
				spriteID = 0x5E;
				break;

			case STR_SABOTEUR:
				spriteID = 0x60;
				break;

			case STR_UPGRADINGD_DONE:
			default:
				spriteID = 0x0;
				break;

			case STR_PLACE_IT:
			case STR_COMPLETED:
			case STR_ON_HOLD:
			case STR_BUILD_IT:
			case STR_D_DONE:
				if (s->o.type == STRUCTURE_CONSTRUCTION_YARD) {
					const StructureInfo *si;
					uint16 spriteWidth;
					uint16 x, y;
					uint8 *sprite;

					GUI_DrawSprite(SCREEN_ACTIVE, g_sprites[63], 63, GUI_SPRITE_COLOUR_EMBEDDED, positionX + 37, positionY + 5, 0, DRAWSPRITE_FLAG_REMAP, g_paletteMapping1, buttonDown && !flat ? 2 : 0);

					sprite = g_sprites[24];
#ifdef ATARI_ST_ONLY
					AtariShape cell;
					if (!AtariShapes_Get(24, &cell)) {
						GUI_Atari_ArtworkError("Cannot load the prepared sidebar footprint cell.", NULL);
						return;
					}
					spriteWidth = cell.logicalWidth + 1;
#else
					spriteWidth = Sprite_GetWidth(sprite) + 1;
#endif

					si = &g_table_structureInfo[s->objectType];

					for (y = 0; y < g_table_structure_layoutSize[si->layout].height; y++) {
						for (x = 0; x < g_table_structure_layoutSize[si->layout].width; x++) {
							GUI_DrawSprite(SCREEN_ACTIVE, sprite, 24, GUI_SPRITE_COLOUR_EMBEDDED, positionX + x * spriteWidth + 38, positionY + y * spriteWidth + 6, 0, 0);
						}
					}

					spriteID = si->o.spriteID;
				} else {
					const UnitInfo *ui;

					ui = &g_table_unitInfo[s->objectType];
					spriteID = ui->o.spriteID;
				}
				break;
		}

		if (spriteID != 0) GUI_DrawSprite(SCREEN_ACTIVE, g_sprites[spriteID], spriteID, GUI_SPRITE_COLOUR_EMBEDDED, positionX + 2, positionY + 2, 0, DRAWSPRITE_FLAG_REMAP, g_paletteMapping1, buttonDown && !flat ? 1 : 0);
	}

#ifdef TOS
	if (GUI_Sidebar_Active()) {
		bool progress = g_productionStringID == STR_D_DONE || g_productionStringID == STR_UPGRADINGD_DONE;
		GUI_Sidebar_CaptureProductionLabel(progress && !buttonDown ? GUI_Widget_ProductionLabelTop(w) : 0);
	}
#endif
	GUI_Widget_DrawProductionLabel(w, buttonDown && !flat ? 0xE : 0xF, GUI_Widget_ProductionPercent(s));
	if (buttonDown && flat) GUI_Widget_FlatButtonFrame(w);

	GUI_Widget_SetProductionShortcut(w);

#ifdef TOS
	if (GUI_Sidebar_Active()) {
		if (oldScreenID == SCREEN_0) GFX_Screen_SetActive(SCREEN_0);
		return;
	}
#endif
	if (oldScreenID != SCREEN_0) return;

	GUI_Mouse_Hide_InRegion(positionX - 1, positionY - 1, positionX + width + 1, positionY + height + 1);
	GFX_Screen_Copy2(positionX - 1, positionY - 1, positionX - 1, positionY - 1, width + 2, height + 2, SCREEN_1, SCREEN_0, false);
	GUI_Mouse_Show_InRegion();

	GFX_Screen_SetActive(SCREEN_0);
}

/**
 * Draw a text button widget to the display, relative to 0,0.
 *
 * @param w The widget (which is a button) to draw.
 */
void GUI_Widget_TextButton2_Draw(Widget *w)
{
	Screen oldScreenID;
	uint16 stringID;
	uint16 positionX, positionY;
	uint16 width, height;
	uint8 colour;
	bool buttonSelected;
	bool buttonDown;
	bool flat = false;
	bool planar = false;

	if (w == NULL) return;

	oldScreenID = SCREEN_ACTIVE;
	if (GFX_Screen_IsActive(SCREEN_0)) {
#ifdef TOS
		planar = Video_Atari_CursorDirect() && !GUI_Sidebar_Active();
#endif
		if (!planar) oldScreenID = GFX_Screen_SetActive(SCREEN_1);
	}

	stringID = w->stringID;

	buttonSelected = w->state.selected;
	buttonDown     = w->state.hover2;
#ifdef TOS
	flat = GUI_Sidebar_FlatButtons(w);
#endif

	positionX = w->offsetX;
	positionY = w->offsetY;
	width     = w->width;
	height    = w->height;

	if (planar)
		GUI_Mouse_Hide_InRegion(positionX - 1, positionY - 1, positionX + width + 1, positionY + height + 1);

	colour = 0xF;
	if (buttonSelected && !(buttonDown && flat)) {
		colour = 0x6;
	} else if (buttonDown && !flat) {
		colour = 0xE;
	}

	if ((!buttonDown || flat) && stringID == STR_REPAIR) {
		colour = 0xEF;
	}

	GUI_DrawWiredRectangle(positionX - 1, positionY - 1, positionX + width, positionY + height, 12);
	GUI_DrawBorderRepeating(positionX, positionY, width, height, buttonDown && !flat ? 0 : 1);
	GUI_DrawText_Wrapper(String_Get_ByIndex(stringID), positionX + width / 2, positionY + 1, colour, 0, 0x121);
	if (buttonDown && flat) GUI_Widget_FlatButtonFrame(w);

	w->shortcut = GUI_Widget_GetShortcut(*String_Get_ByIndex(stringID));

	if (planar) {
		GUI_Mouse_Show_InRegion();
		return;
	}
#ifdef TOS
	if (GUI_Sidebar_Active()) {
		if (oldScreenID == SCREEN_0) GFX_Screen_SetActive(SCREEN_0);
		return;
	}
#endif
	if (oldScreenID != SCREEN_0) return;

	GUI_Mouse_Hide_InRegion(positionX - 1, positionY - 1, positionX + width + 1, positionY + height + 1);
	GFX_Screen_Copy2(positionX - 1, positionY - 1, positionX - 1, positionY - 1, width + 2, height + 2, SCREEN_1, SCREEN_0, false);
	GUI_Mouse_Show_InRegion();

	GFX_Screen_SetActive(SCREEN_0);
}

/**
 * Draw a scrollbar widget to the display, relative to its parent.
 *
 * @param w The widget (which is a scrollbar) to draw.
 */
void GUI_Widget_Scrollbar_Draw(Widget *w)
{
	WidgetScrollbar *scrollbar;
	uint16 positionX, positionY;
	uint16 width, height;
	uint16 scrollLeft, scrollTop;
	uint16 scrollRight, scrollBottom;

	if (w == NULL) return;
	if (w->flags.invisible) return;

	scrollbar = w->data;

	width  = w->width;
	height = w->height;

	positionX = w->offsetX;
	if (w->offsetX < 0) positionX += g_widgetProperties[w->parentID].width << 3;
	positionX += g_widgetProperties[w->parentID].xBase<< 3;

	positionY = w->offsetY;
	if (w->offsetY < 0) positionY += g_widgetProperties[w->parentID].height;
	positionY += g_widgetProperties[w->parentID].yBase;

	if (width > height) {
		scrollLeft   = scrollbar->position + 1;
		scrollTop    = 1;
		scrollRight  = scrollLeft + scrollbar->size - 1;
		scrollBottom = height - 2;
	} else {
		scrollLeft   = 1;
		scrollTop    = scrollbar->position + 1;
		scrollRight  = width - 2;
		scrollBottom = scrollTop + scrollbar->size - 1;
	}

	if (GFX_Screen_IsActive(SCREEN_0)) {
		GUI_Mouse_Hide_InRegion(positionX, positionY, positionX + width - 1, positionY + height - 1);
	}

	/* Draw background */
	GUI_DrawFilledRectangle(positionX, positionY, positionX + width - 1, positionY + height - 1, w->bgColourNormal);

	/* Draw where we currently are */
	GUI_DrawFilledRectangle(positionX + scrollLeft, positionY + scrollTop, positionX + scrollRight, positionY + scrollBottom, (scrollbar->pressed == 0) ? w->fgColourNormal : w->fgColourSelected);

	if (GFX_Screen_IsActive(SCREEN_0)) {
		GUI_Mouse_Show_InRegion();
	}

	/* Call custom callback function if set */
	if (scrollbar->drawProc != NULL) scrollbar->drawProc(w);

	scrollbar->dirty = 0;
}

static void GUI_Widget_SetCommand(Widget *w, uint16 action)
{
	w->stringID = g_table_actionInfo[action].stringID;
	w->shortcut = GUI_Widget_GetShortcut(*String_Get_ByIndex(w->stringID));
	if (g_config.language == LANGUAGE_FRENCH) {
		if (w->stringID == STR_MOVE) w->shortcut2 = 0x27;
		else if (w->stringID == STR_RETURN) w->shortcut2 = 0x13;
	} else if (g_config.language == LANGUAGE_GERMAN && w->stringID == STR_GUARD) {
		w->shortcut2 = 0x17;
	}
}

/**
 * Gets the action type used to determine how to draw the panel on the right side of the screen.
 *
 * @param forceDraw Wether to draw the panel even if nothing changed.
 */
static uint16 GUI_Widget_ActionPanel_GetActionType(bool forceDraw)
{
	static uint16 displayedActionType       = 1;
	static uint16 displayedHitpoints        = 0xFFFF;
	static uint16 displayedIndex            = 0xFFFF;
	static uint16 displayedCountdown        = 0xFFFF;
	static uint16 displayedObjectType       = 0xFFFF;
	static uint32 displayedStructureFlags   = 0;
	static uint16 displayedLinkedID         = 0xFFFF;
	static uint16 displayedHouseID          = 0xFFFF;
	static uint16 displayedActiveAction     = 0xFFFF;
	static uint16 displayedMissileCountdown = 0;
	static uint16 displayedUpgradeTime      = 0xFFFF;
	static uint16 displayedStarportTime     = 0xFFFF;

	uint16 actionType = 0;
	Structure *s = NULL;
	Unit *u = NULL;

#ifdef TOS
	if (Video_Atari_CursorDirect()) return GUI_Widget_ActionPanel_GetPlanarActionType(forceDraw);
#endif
	if (g_selectionType == SELECTIONTYPE_PLACE) {
		if (displayedActionType != 7 || forceDraw) actionType = 7; /* Placement */
	} else if (g_unitHouseMissile != NULL) {
		if (displayedMissileCountdown != g_houseMissileCountdown || forceDraw) actionType = 8; /* House Missile */
	} else if (g_unitSelected != NULL) {
		if (g_selectionType == SELECTIONTYPE_TARGET) {
			uint16 activeAction = g_activeAction;

			if (activeAction != displayedActiveAction || forceDraw) {
				switch (activeAction) {
					case ACTION_ATTACK: actionType = 4; break; /* Attack */
					case ACTION_MOVE:   actionType = 5; break; /* Movement */
					default:            actionType = 6; break; /* Harvest */
				}
			}

			if (actionType == displayedActionType && !forceDraw) actionType = 0;
		} else {
			u = g_unitSelected;

			if (forceDraw
				|| u->o.index     != displayedIndex
				|| u->o.hitpoints != displayedHitpoints
				|| u->o.houseID   != displayedHouseID
				|| u->actionID    != displayedActiveAction) {
					actionType = 2; /* Unit */
			}
		}
	} else if (!Tile_IsOutOfMap(g_selectionPosition) && (g_map[g_selectionPosition].isUnveiled || g_debugScenario)) {
		if (Map_GetLandscapeType(g_selectionPosition) == LST_STRUCTURE) {
			s = Structure_Get_ByPackedTile(g_selectionPosition);

			if (forceDraw
				|| s->o.hitpoints       != displayedHitpoints
				|| s->o.index           != displayedIndex
				|| s->countDown         != displayedCountdown
				|| s->upgradeTimeLeft   != displayedUpgradeTime
				|| s->o.linkedID        != displayedLinkedID
				|| s->objectType        != displayedObjectType
				|| s->o.houseID         != displayedHouseID
				|| House_Get_ByIndex(s->o.houseID)->starportTimeLeft != displayedStarportTime
				|| s->o.flags.all       != displayedStructureFlags) {
					g_structureHighHealth = (s->o.hitpoints > (g_table_structureInfo[s->o.type].o.hitpoints / 2));
					actionType = 3; /* Structure */
			}
		} else {
			actionType = 1;
		}
	} else {
		actionType = 1;
	}

	switch (actionType) {
		case 8: /* House Missile */
			displayedMissileCountdown = g_houseMissileCountdown;
			displayedIndex = 0xFFFF;
			break;

		case 1:
		case 4: /* Attack */
		case 5: /* Movement */
		case 6: /* Harvest */
		case 7: /* Placement */
			displayedIndex = 0xFFFF;
			displayedMissileCountdown = 0xFFFF;
			if (!forceDraw && actionType == displayedActionType) actionType = 0;
			break;

		case 2: /* Unit */
			displayedHitpoints        = u->o.hitpoints;
			displayedIndex            = u->o.index;
			displayedActiveAction     = u->actionID;
			displayedMissileCountdown = 0xFFFF;
			displayedHouseID          = u->o.houseID;
			break;

		case 3: /* Structure */
			displayedHitpoints        = s->o.hitpoints;
			displayedIndex            = s->o.index;
			displayedObjectType       = s->objectType;
			displayedCountdown        = s->countDown;
			displayedUpgradeTime      = s->upgradeTimeLeft;
			displayedLinkedID         = s->o.linkedID;
			displayedStructureFlags   = s->o.flags.all;
			displayedHouseID          = s->o.houseID;
			displayedMissileCountdown = 0xFFFF;
			displayedStarportTime     = House_Get_ByIndex(s->o.houseID)->starportTimeLeft;
			break;

		case 0:
		default:
			break;
	}

	if (actionType != 0) displayedActionType = actionType;

	return actionType;
}

#ifdef TOS
typedef struct SidebarVisibleState {
	uint16 actionType, type, index, house, owner, player, language, debug;
	uint16 healthWidth, healthColour, action, repair, upgrade;
	uint16 production, percent, objectType, linkedType;
	uint16 value1, value2, value3;
} SidebarVisibleState;

/* Set when the unit's command is the only thing that changed since the last panel draw. */
static bool s_planarActionOnly;
enum { SIDEBAR_UPDATE_HEALTH = 1, SIDEBAR_UPDATE_STATS = 2,
       SIDEBAR_UPDATE_REPAIR = 4, SIDEBAR_UPDATE_PRODUCTION = 8,
       SIDEBAR_UPDATE_PRODUCTION_LABEL = 16 };
static uint16 s_planarUpdates;
enum { SIDEBAR_REDRAW_BACKGROUND = 1, SIDEBAR_REDRAW_PORTRAIT = 2,
       SIDEBAR_REDRAW_NAME = 4, SIDEBAR_REDRAW_GAUGE = 8,
       SIDEBAR_REDRAW_HEALTH = 16, SIDEBAR_REDRAW_COMMANDS = 32,
       SIDEBAR_REDRAW_ALL = 63 };
static uint16 s_planarRedraw;

static uint16 GUI_Widget_ActionPanel_GetPlanarActionType(bool forceDraw)
{
	static SidebarVisibleState displayed;
	static bool wasWide;
	const bool wide = VIEWPORT_WIDE;
	SidebarVisibleState state;
	bool valid;
	const Object *o = NULL;
	const ObjectInfo *oi = NULL;
	Structure *s = NULL;
	Unit *u = NULL;

	memset(&state, 0, sizeof(state));
	state.actionType = 1;
	state.player = g_playerHouseID;
	state.language = g_config.language;
	state.debug = g_debugGame;
	if (g_selectionType == SELECTIONTYPE_PLACE) {
		state.actionType = 7;
		state.type = g_structureActiveType;
	} else if (g_unitHouseMissile != NULL) {
		state.actionType = 8;
		if (!wide) state.value1 = g_houseMissileCountdown > 1 ? g_houseMissileCountdown - 1 : 0;
	} else if (g_unitSelected != NULL) {
		if (g_selectionType == SELECTIONTYPE_TARGET) {
			state.actionType = g_activeAction == ACTION_ATTACK ? 4 : g_activeAction == ACTION_MOVE ? 5 : 6;
		} else {
			state.actionType = 2;
			u = g_unitSelected;
			o = &u->o;
			oi = &g_table_unitInfo[o->type].o;
			state.owner = Unit_GetHouseID(u);
			if (state.owner == g_playerHouseID || g_debugGame)
				state.action = u->nextActionID != ACTION_INVALID ? u->nextActionID : u->actionID;
		}
	} else if (!Tile_IsOutOfMap(g_selectionPosition) &&
	           (g_map[g_selectionPosition].isUnveiled || g_debugScenario) &&
	           Map_GetLandscapeType(g_selectionPosition) == LST_STRUCTURE) {
		s = Structure_Get_ByPackedTile(g_selectionPosition);
		state.actionType = 3;
		o = &s->o;
		oi = &g_table_structureInfo[o->type].o;
		state.owner = o->houseID;
		if (s->upgradeTimeLeft == 0 && Structure_IsUpgradable(s)) s->upgradeTimeLeft = 100;
		GUI_UpdateProductionStringID();
	}
	if (o != NULL) {
		state.type = o->type;
		state.index = o->index;
		state.house = o->houseID;
		if (!wide) {
			uint16 current = min(o->hitpoints, oi->hitpoints), maximum = max(1, oi->hitpoints);
			state.healthWidth = max(1, current * 24 / maximum);
			state.healthColour = current <= maximum / 4 ? 8 : current <= maximum / 2 ? 5 : 4;
		}
	}
	if (s != NULL && (state.owner == g_playerHouseID || g_debugGame)) {
		g_structureHighHealth = o->hitpoints > oi->hitpoints / 2;
		state.repair = o->flags.s.upgrading ? 3 : o->hitpoints != oi->hitpoints ?
		               (o->flags.s.repairing ? 2 : 1) : 0;
		state.upgrade = s->upgradeTimeLeft != 0;
		if (oi->flags.factory || o->type == STRUCTURE_PALACE) {
			state.production = g_productionStringID;
			if (!wide) {
				state.percent = GUI_Widget_ProductionPercent(s);
				state.objectType = s->objectType;
			}
			state.value3 = s->countDown == 0;
		}
	}
	if (!wide && s != NULL && (state.owner == g_playerHouseID || g_debugGame)) {
		House *h = House_Get_ByIndex(o->houseID);
		const StructureInfo *si = &g_table_structureInfo[o->type];
		Unit *linked;

		switch (o->type) {
			case STRUCTURE_REPAIR:
				linked = Structure_GetLinkedUnit(s);
				state.linkedType = linked == NULL ? 0 : linked->o.type + 1;
				if (linked != NULL) {
					uint16 steps = g_table_unitInfo[linked->o.type].o.buildTime / 4;
					state.value1 = (steps - (s->countDown >> 8)) * 100 / steps;
				}
				break;
			case STRUCTURE_WINDTRAP:
				state.value1 = o->hitpoints * -si->powerUsage / oi->hitpoints;
				state.value2 = h->windtrapCount == 0 ? 0 : h->powerUsage / h->windtrapCount;
				break;
			case STRUCTURE_STARPORT:
				state.value1 = h->starportLinkedID != 0xFFFF;
				state.value2 = state.value1 ? h->starportTimeLeft : 0;
				break;
			case STRUCTURE_REFINERY:
			case STRUCTURE_SILO:
				state.value1 = h->credits > h->creditsStorage ? si->creditsStorage :
				               h->credits * si->creditsStorage / h->creditsStorage;
				break;
			case STRUCTURE_OUTPOST:
				state.value1 = h->unitCountAllied;
				state.value2 = h->unitCountEnemy;
				break;
			default:
				break;
		}
	}
	s_planarActionOnly = false;
	s_planarUpdates = 0;
	s_planarRedraw = SIDEBAR_REDRAW_ALL;
	if (wide) {
		bool update = forceDraw || !wasWide || !Memory_Equal16(&state, &displayed, sizeof(state));

		wasWide = true;
		if (!update) return 0;
		displayed = state;
		return state.actionType;
	}
	valid = !wasWide && GUI_Sidebar_Valid();
	wasWide = false;
	if (!forceDraw && valid && Memory_Equal16(&state, &displayed, sizeof(state))) return 0;
	/* Selection changes also request forceDraw; an unchanged selection still forces restoration. */
	if (valid && state.actionType == 2 && displayed.actionType == 2 &&
	    state.player == displayed.player && state.language == displayed.language && state.debug == displayed.debug &&
	    g_fontNew6p->height <= 8 && GUI_Sidebar_PortraitOpaque(oi->spriteID) &&
	    GUI_Sidebar_PortraitOpaque(g_table_unitInfo[displayed.type].o.spriteID) &&
	    (!forceDraw || state.index != displayed.index || state.type != displayed.type ||
	     state.house != displayed.house || state.owner != displayed.owner)) {
		bool wasPlayer = displayed.owner == state.player || state.debug;
		bool isPlayer = state.owner == state.player || state.debug;
		bool sameType = state.type == displayed.type;

		if (wasPlayer == isPlayer || (!wasPlayer && isPlayer && sameType)) {
			s_planarRedraw = sameType ? 0 : SIDEBAR_REDRAW_PORTRAIT | SIDEBAR_REDRAW_NAME;
			if (state.healthWidth != displayed.healthWidth || state.healthColour != displayed.healthColour)
				s_planarRedraw |= SIDEBAR_REDRAW_HEALTH;
			if (isPlayer) s_planarRedraw |= SIDEBAR_REDRAW_COMMANDS;
		}
	}
	if (!forceDraw && valid) {
		if (state.actionType == 2 || state.actionType == 3) {
			SidebarVisibleState same = state;
			uint16 updates = 0;

			if (state.healthWidth != displayed.healthWidth || state.healthColour != displayed.healthColour) {
				same.healthWidth = displayed.healthWidth;
				same.healthColour = displayed.healthColour;
				updates |= SIDEBAR_UPDATE_HEALTH;
			}
			if (state.actionType == 3 &&
			    (state.type == STRUCTURE_WINDTRAP || state.type == STRUCTURE_STARPORT ||
			     state.type == STRUCTURE_REFINERY || state.type == STRUCTURE_SILO || state.type == STRUCTURE_OUTPOST) &&
			    (state.value1 != displayed.value1 || state.value2 != displayed.value2)) {
				same.value1 = displayed.value1;
				same.value2 = displayed.value2;
				updates |= SIDEBAR_UPDATE_STATS;
			}
			if (state.actionType == 3 &&
			    (state.repair != displayed.repair || state.upgrade != displayed.upgrade) &&
			    GUI_Widget_Get_ByIndex(g_widgetLinkedListHead, 4) != NULL) {
				same.repair = displayed.repair;
				same.upgrade = displayed.upgrade;
				updates |= SIDEBAR_UPDATE_REPAIR;
			}
			if (state.actionType == 3 &&
			    (state.production != displayed.production || state.percent != displayed.percent ||
			     state.objectType != displayed.objectType)) {
				const Widget *production = GUI_Widget_Get_ByIndex(g_widgetLinkedListHead, 5);

				if (production != NULL && !production->flags.invisible) {
					same.production = displayed.production;
					same.percent = displayed.percent;
					same.objectType = displayed.objectType;
					if (state.type != STRUCTURE_PALACE) same.value3 = displayed.value3;
					if (state.production == displayed.production && state.objectType == displayed.objectType &&
					    state.value3 == displayed.value3 && !production->state.hover2 &&
					    (state.production == STR_D_DONE || state.production == STR_UPGRADINGD_DONE))
						updates |= SIDEBAR_UPDATE_PRODUCTION_LABEL;
					else
						updates |= SIDEBAR_UPDATE_PRODUCTION;
				}
			}
			if (Memory_Equal16(&same, &displayed, sizeof(state))) s_planarUpdates = updates;
		}
		if (state.actionType == 2 && displayed.actionType == 2 && state.action != displayed.action) {
			SidebarVisibleState same = state;

			same.action = displayed.action;
			s_planarActionOnly = Memory_Equal16(&same, &displayed, sizeof(state));
		}
	}
	displayed = state;
	return state.actionType;
}
#endif

/**
 * Draw the panel on the right side of the screen, with the actions of the
 *  selected item.
 *
 * @param forceDraw Wether to draw the panel even if nothing changed.
 */
void GUI_Widget_ActionPanel_Draw(bool forceDraw)
{
	const StructureInfo *si;
	const ObjectInfo *oi;
	const UnitInfo *ui;
	uint16 actionType;
	Screen oldScreenID;
	uint16 oldWidgetID;
	bool isNotPlayerOwned;
	Object *o;
	Unit *u;
	Structure *s;
	House *h;
	Widget *buttons[4];
	Widget *widget24, *widget28, *widget2C, *widget30, *widget34;
#ifdef TOS
	bool native = Video_Atari_CursorDirect();
	const bool wide = native && VIEWPORT_WIDE;
#else
	const bool wide = false;
#endif
	bool factoryPreview;

	o  = NULL;
	u  = NULL;
	s  = NULL;
	h  = NULL;

	oi = NULL;
	ui = NULL;
	si = NULL;
	isNotPlayerOwned = false;

	actionType = GUI_Widget_ActionPanel_GetActionType(forceDraw);
	if (actionType == 0) return;

	switch (actionType) {
		case 2: { /* Unit */
			u  = g_unitSelected;
			ui = &g_table_unitInfo[u->o.type];

			o  = &u->o;
			oi = &ui->o;

			isNotPlayerOwned = (g_playerHouseID == Unit_GetHouseID(u)) ? false : true;

			h = House_Get_ByIndex(u->o.houseID);
		} break;

		case 3: { /* Structure */
			s  = Structure_Get_ByPackedTile(g_selectionPosition);
			si = &g_table_structureInfo[s->o.type];

			o  = &s->o;
			oi = &si->o;

			isNotPlayerOwned = (g_playerHouseID == s->o.houseID) ? false : true;

			h = House_Get_ByIndex(s->o.houseID);

			if (s->upgradeTimeLeft == 0 && Structure_IsUpgradable(s)) s->upgradeTimeLeft = 100;
			GUI_UpdateProductionStringID();
		} break;

		case 7: { /* Placement */
			si = &g_table_structureInfo[g_structureActiveType];

			o = NULL;
			oi = &si->o;

			isNotPlayerOwned = false;

			h = House_Get_ByIndex(g_playerHouseID);
		} break;

		case 8: { /* House Missile */
			u  = g_unitHouseMissile;
			ui = &g_table_unitInfo[u->o.type];

			o  = &u->o;
			oi = &ui->o;

			isNotPlayerOwned = (g_playerHouseID == Unit_GetHouseID(u)) ? false : true;

			h = House_Get_ByIndex(g_playerHouseID);
		} break;

		case 4: /* Attack */
		case 5: /* Movement */
		case 6: /* Harvest */
		default: /* Default */
			break;

	}
	factoryPreview = actionType == 3 && !isNotPlayerOwned && oi->flags.factory;

#ifdef TOS
	if (native && s_planarUpdates != 0) {
		if (s_planarUpdates == SIDEBAR_UPDATE_PRODUCTION_LABEL) {
			const Widget *production = GUI_Widget_Get_ByIndex(g_widgetLinkedListHead, 5);
			uint16 top = GUI_Widget_ProductionLabelTop(production);

			if (GUI_Sidebar_BeginProductionLabel(top)) {
				GUI_Widget_DrawProductionLabel(production, 0xF, GUI_Widget_ProductionPercent(s));
				GUI_Sidebar_EndProductionLabel(top);
				return;
			}
		}
		oldScreenID = GFX_Screen_SetActive(SCREEN_1);
		GUI_Sidebar_Begin();
		if ((s_planarUpdates & SIDEBAR_UPDATE_HEALTH) != 0) GUI_DrawProgressbar(o->hitpoints, oi->hitpoints);
		if ((s_planarUpdates & SIDEBAR_UPDATE_STATS) != 0) {
			GUI_Sidebar_RestoreStats();
			GUI_Widget_DrawStructureStats(s, si, h);
		}
		if ((s_planarUpdates & SIDEBAR_UPDATE_REPAIR) != 0) {
			Widget *repair = GUI_Widget_Get_ByIndex(g_widgetLinkedListHead, 4);

			GUI_Widget_DrawRepairUpgrade(repair, s);
		}
		if ((s_planarUpdates & (SIDEBAR_UPDATE_PRODUCTION | SIDEBAR_UPDATE_PRODUCTION_LABEL)) != 0) {
			Widget *production = GUI_Widget_Get_ByIndex(g_widgetLinkedListHead, 5);
			if ((s_planarUpdates & SIDEBAR_UPDATE_PRODUCTION_LABEL) != 0 &&
			    GUI_Sidebar_RestoreProductionLabel(GUI_Widget_ProductionLabelTop(production))) {
				GUI_Widget_DrawProductionLabel(production, 0xF, GUI_Widget_ProductionPercent(s));
			} else {
				GUI_Widget_Draw(production);
			}
		}
		GUI_Sidebar_End();
		GFX_Screen_SetActive(oldScreenID);
		return;
	}
	if (native && actionType == 2 && s_planarActionOnly) {
		const uint16 *actions = oi->actionsPlayer;
		const uint16 actionCurrent = (u->nextActionID != ACTION_INVALID) ? u->nextActionID : u->actionID;
		int i;

		if (isNotPlayerOwned && o->type != UNIT_HARVESTER) actions = g_table_actionsAI;

		oldScreenID = GFX_Screen_SetActive(SCREEN_1);
		GUI_Sidebar_Begin();
		for (i = 0; i < 4; i++) {
			Widget *button = GUI_Widget_Get_ByIndex(g_widgetLinkedListHead, i + 8);
			const bool selected = actions[i] == actionCurrent;

			if (button->state.selected == selected) continue;
			if (selected) GUI_Widget_MakeSelected(button, false);
			else GUI_Widget_MakeNormal(button, false);
		}
		GUI_Sidebar_End();
		GFX_Screen_SetActive(oldScreenID);
		return;
	}
#endif

	oldScreenID = SCREEN_ACTIVE;
	oldWidgetID = g_curWidgetIndex;

	if (actionType != 0) {
		Widget *w = g_widgetLinkedListHead;
		int i;

		if (!wide) {
			oldScreenID = GFX_Screen_SetActive(SCREEN_1);
			oldWidgetID = Widget_SetCurrentWidget(6);
		}
#ifdef TOS
		if (native) {
			GUI_Widget_InvalidateIdleBattle();
			if (!wide) GUI_Sidebar_Begin();
		}
#endif

		widget30 = GUI_Widget_Get_ByIndex(w, 7);
		widget24 = GUI_Widget_Get_ByIndex(w, 4);
		widget28 = GUI_Widget_Get_ByIndex(w, 6);
		widget2C = GUI_Widget_Get_ByIndex(w, 5);
		widget34 = GUI_Widget_Get_ByIndex(w, 3);

		/* Create the 4 buttons */
		for (i = 0; i < 4; i++) {
			buttons[i] = GUI_Widget_Get_ByIndex(w, i + 8);
		}

#ifdef TOS
		if (!native || (s_planarRedraw & SIDEBAR_REDRAW_BACKGROUND) != 0)
#endif
		{
			GUI_Widget_MakeInvisible(widget30);
			GUI_Widget_MakeInvisible(widget24);
			GUI_Widget_MakeInvisible(widget28);
			GUI_Widget_MakeInvisible(widget2C);
			GUI_Widget_MakeInvisible(widget34);
			for (i = 0; i < 4; i++) GUI_Widget_MakeInvisible(buttons[i]);
			if (!wide) GUI_Widget_DrawBorder(g_curWidgetIndex, 0, 0);
		}
	}

	if (!wide && actionType > 1) {
		uint16 stringID = STR_NULL;
		uint16 spriteID = 0xFFFF;

		switch (actionType) {
			case 4: stringID = STR_TARGET; break; /* Attack */
			case 5: stringID = STR_MOVEMENT; break; /* Movement */
			case 6: stringID = STR_HARVEST;  break; /* Harvest */

			case 2: /* Unit */
			case 3: /* Structure */
			case 7: /* Placement */
			case 8: /* House Missile */
				stringID = oi->stringID_abbrev;
				break;

			default: break;
		}

		if (stringID != STR_NULL
#ifdef TOS
		    && (!native || (s_planarRedraw & SIDEBAR_REDRAW_NAME) != 0)
#endif
		) {
#ifdef TOS
			if (native && (s_planarRedraw & SIDEBAR_REDRAW_BACKGROUND) == 0)
				GUI_Sidebar_RestoreTitle();
#endif
			GUI_DrawText_Wrapper(String_Get_ByIndex(stringID), 288, 43, 29, 0, 0x111);
		}

		switch (actionType) {
			case 3: /* Structure */
				if (factoryPreview) break;
				/* Fall through */
			case 2: /* Unit */
			case 7: /* Placement */
				spriteID = oi->spriteID;
				break;

			case 5: /* Movement */
			case 6: /* Harvest */
				spriteID = 0x1D;
				break;

			case 4: /* Attack */
				spriteID = 0x1C;
				break;

			case 8: /* House Missile */
				spriteID = 0x1E;
				break;

			default:
				spriteID = 0xFFFF;
				break;
		}

		if (spriteID != 0xFFFF
#ifdef TOS
		    && (!native || (s_planarRedraw & SIDEBAR_REDRAW_PORTRAIT) != 0)
#endif
		) {
			GUI_DrawSprite(SCREEN_ACTIVE, g_sprites[spriteID], spriteID, GUI_SPRITE_COLOUR_EMBEDDED, 258, 51, 0, 0);
		}

		/* Unit / Structure */
		if ((actionType == 2 || actionType == 3)
#ifdef TOS
		    && (!native || (s_planarRedraw & (SIDEBAR_REDRAW_GAUGE | SIDEBAR_REDRAW_HEALTH)) != 0)
#endif
		) {
#ifdef TOS
			if (native && (s_planarRedraw & SIDEBAR_REDRAW_GAUGE) == 0) {
				GUI_DrawProgressbar(o->hitpoints, oi->hitpoints);
			} else
#endif
			{
				GUI_DrawProgressbar(o->hitpoints, oi->hitpoints);
				GUI_DrawSprite(SCREEN_ACTIVE, g_sprites[27], 27, GUI_SPRITE_COLOUR_EMBEDDED, 292, 60, 0, 0);
				GUI_DrawText_Wrapper(String_Get_ByIndex(STR_DMG), 296, 65, 29, 0, 0x11);
			}
		}

	}

	/* Wide layout uses the same widget state, with widget painting suppressed. */
	if (factoryPreview) GUI_Widget_MakeVisible(widget28);
	if (actionType >= 4 && actionType <= 7) GUI_Widget_MakeVisible(widget30);

	if (actionType > 1) {
		if (!isNotPlayerOwned || g_debugGame) {
			switch (actionType) {
				case 2: /* Unit */
				{
					const uint16 *actions;
					uint16 actionCurrent;
					int i;

					GUI_Widget_MakeVisible(widget34);

#ifdef TOS
					if (native && (s_planarRedraw & SIDEBAR_REDRAW_COMMANDS) == 0) break;
#endif
					actionCurrent = (u->nextActionID != ACTION_INVALID) ? u->nextActionID : u->actionID;

					actions = oi->actionsPlayer;
					if (isNotPlayerOwned && o->type != UNIT_HARVESTER) actions = g_table_actionsAI;

					for (i = 0; i < 4; i++) {
#ifdef TOS
						bool unchanged = native && (s_planarRedraw & SIDEBAR_REDRAW_BACKGROUND) == 0 &&
						    !buttons[i]->flags.invisible &&
						    buttons[i]->stringID == g_table_actionInfo[actions[i]].stringID &&
						    buttons[i]->state.selected == (actions[i] == actionCurrent) &&
						    (actions[i] == actionCurrent || (!buttons[i]->state.hover1 && !buttons[i]->state.hover2));
#endif
						GUI_Widget_SetCommand(buttons[i], actions[i]);

#ifdef TOS
						if (native) buttons[i]->flags.invisible = false;
						else
#endif
						GUI_Widget_MakeVisible(buttons[i]);

#ifdef TOS
						if (unchanged) continue;
#endif
						if (actions[i] == actionCurrent) {
							GUI_Widget_MakeSelected(buttons[i], false);
						} else {
							GUI_Widget_MakeNormal(buttons[i], false);
						}
					}
				} break;

				case 3: /* Structure */
				{
					GUI_Widget_MakeVisible(widget34);

					GUI_Widget_DrawRepairUpgrade(widget24, s);

					if (o->type != STRUCTURE_STARPORT) {
						if (oi->flags.factory || (o->type == STRUCTURE_PALACE && s->countDown == 0)) {
#ifdef TOS
							if (native) widget2C->flags.invisible = false;
							else
#endif
							GUI_Widget_MakeVisible(widget2C);
							if (wide) GUI_Widget_SetProductionShortcut(widget2C);
							else GUI_Widget_Draw(widget2C);
						}
					}

					if (wide) break;
					switch (o->type) {
						case STRUCTURE_SLAB_1x1: break;
						case STRUCTURE_SLAB_2x2: break;
						case STRUCTURE_PALACE: break;
						case STRUCTURE_LIGHT_VEHICLE: break;
						case STRUCTURE_HEAVY_VEHICLE: break;
						case STRUCTURE_HIGH_TECH: break;
						case STRUCTURE_HOUSE_OF_IX: break;
						case STRUCTURE_WOR_TROOPER: break;
						case STRUCTURE_CONSTRUCTION_YARD: break;
						case STRUCTURE_BARRACKS: break;
						case STRUCTURE_WALL: break;
						case STRUCTURE_TURRET: break;
						case STRUCTURE_ROCKET_TURRET: break;

						case STRUCTURE_REPAIR: {
							uint16 percent;
							uint16 steps;
							Unit *u2;

							u2 = Structure_GetLinkedUnit(s);
							if (u2 == NULL) break;

							GUI_DrawSprite(SCREEN_ACTIVE, g_sprites[g_table_unitInfo[u2->o.type].o.spriteID], g_table_unitInfo[u2->o.type].o.spriteID, GUI_SPRITE_COLOUR_EMBEDDED, 260, 89, 0, 0);

							steps = g_table_unitInfo[u2->o.type].o.buildTime / 4;
							percent = (steps - (s->countDown >> 8)) * 100 / steps;

							GUI_DrawText_Wrapper(String_Get_ByIndex(STR_D_DONE), 258, 116, 29, 0, 0x11, percent);
						} break;

						case STRUCTURE_WINDTRAP:
						case STRUCTURE_STARPORT:
						case STRUCTURE_REFINERY:
						case STRUCTURE_SILO:
						case STRUCTURE_OUTPOST:
							GUI_Widget_DrawStructureStats(s, si, h);
							break;
					}
				} break;

				case 4: /* Attack */
					if (!wide) GUI_DrawText_Wrapper(String_Get_ByIndex(STR_SELECTTARGET), 259, 76, g_curWidgetFGColourBlink, 0, 0x11);
					break;

				case 5: /* Movement */
					if (!wide) GUI_DrawText_Wrapper(String_Get_ByIndex(STR_SELECTDESTINATION), 259, 76, g_curWidgetFGColourBlink, 0, 0x11);
					break;

				case 6: /* Harvest */
					if (!wide) GUI_DrawText_Wrapper(String_Get_ByIndex(STR_SELECTPLACE_TOHARVEST), 259, 76, g_curWidgetFGColourBlink, 0, 0x11);
					break;

				case 7: /* Placement */
					if (!wide) GUI_DrawText_Wrapper(String_Get_ByIndex(STR_SELECTLOCATION_TOBUILD), 259, 84, g_curWidgetFGColourBlink, 0, 0x11);
					break;

				case 8: /* House Missile */
				{
					int16 count = (int16)g_houseMissileCountdown - 1;
					if (wide) break;
					if (count <= 0) count = 0;

					GUI_DrawText_Wrapper(String_Get_ByIndex(STR_PICK_TARGETTMINUS_D), 259, 84, g_curWidgetFGColourBlink, 0, 0x11, count);
				} break;

				default:
					break;
			}
		}
	}

	if (wide) return;
	if (actionType != 0) {
		bool presented = false;
#ifdef TOS
		if (native) {
			GUI_Sidebar_End();
			presented = true;
		}
#endif
		if (!presented) {
			GUI_Mouse_Hide_InWidget(6);
			GUI_Screen_Copy(g_curWidgetXBase, g_curWidgetYBase, g_curWidgetXBase, g_curWidgetYBase, g_curWidgetWidth, g_curWidgetHeight, SCREEN_ACTIVE, SCREEN_0);
			GUI_Mouse_Show_InWidget();
		}
	}

	if (actionType > 1
#ifdef TOS
	    || (native && actionType != 0)
#endif
	) {
		Widget_SetCurrentWidget(oldWidgetID);
		GFX_Screen_SetActive(oldScreenID);
	}
}

/**
 * Draw the border around a widget.
 * @param widgetIndex The widget index to draw the border around.
 * @param borderType The type of border. 0 = normal, 1 = thick depth, 2 = double, 3 = thin depth.
 * @param pressed True if the button is pressed.
 */
static void GUI_Widget_DrawBorderInternal(uint16 widgetIndex, uint16 borderType, bool pressed, bool textPanel)
{
#ifndef TOS
	(void)textPanel;
#endif
	static const uint8 borderIndexSize[][2] = {
		{0, 0}, {2, 4}, {1, 1}, {2, 1}
	};

	uint16 left   = g_widgetProperties[widgetIndex].xBase << 3;
	uint16 top    = g_widgetProperties[widgetIndex].yBase;
	uint16 width  = g_widgetProperties[widgetIndex].width << 3;
	uint16 height = g_widgetProperties[widgetIndex].height;

	uint16 colourSchemaIndex = (pressed) ? 2 : 0;
	uint16 size;
	bool cursor = GFX_Screen_IsActive(SCREEN_0);

	if (cursor) {
		GUI_Mouse_Hide_InRegion(left, top, left + width, top + height);
	}

#ifdef TOS
	if (textPanel && GUI_DrawMonoTextField(left, top, width, height))
		GUI_DrawBorder(left, top, width, height, colourSchemaIndex + 1, false);
	else
#endif
		GUI_DrawBorderRepeating(left, top, width, height, colourSchemaIndex + 1);

	size = borderIndexSize[borderType][1];

	if (size != 0) {
		colourSchemaIndex += borderIndexSize[borderType][0];
		GUI_DrawBorder(left + size, top + size, width - (size * 2), height - (size * 2), colourSchemaIndex, false);
	}

	if (cursor) {
		GUI_Mouse_Show_InRegion();
	}
}

void GUI_Widget_DrawBorder(uint16 widgetIndex, uint16 borderType, bool pressed)
{
	GUI_Widget_DrawBorderInternal(widgetIndex, borderType, pressed, false);
}

void GUI_Widget_DrawTextPanel(uint16 widgetIndex, uint16 borderType, bool pressed)
{
	GUI_Widget_DrawBorderInternal(widgetIndex, borderType, pressed, true);
}

/**
 * Draw all widgets, starting with the one given by the parameters.
 * @param w First widget of the chain to draw.
 */
void GUI_Widget_DrawAll(Widget *w)
{
	while (w != NULL) {
		GUI_Widget_Draw(w);
		w = GUI_Widget_GetNext(w);
	}
}
