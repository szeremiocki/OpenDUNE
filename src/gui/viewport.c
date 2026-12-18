/** @file src/gui/viewport.c Viewport routines. */

#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "types.h"
#include "../os/common.h"
#include "../os/endian.h"
#include "../os/math.h"
#include "../os/error.h"

#include "gui.h"
#include "widget.h"
#include "../audio/driver.h"
#include "../audio/sound.h"
#include "../config.h"
#include "../explosion.h"
#include "../gfx.h"
#include "../house.h"
#include "../input/mouse.h"
#include "../map.h"
#include "../opendune.h"
#include "../pool/house.h"
#include "../pool/pool.h"
#include "../pool/unit.h"
#include "../scenario.h"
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
#include "../video/atari_shapes.h"
#endif

#if defined(TOS) && defined(VIEWPORT_DEBUG_DAMAGE)
#include "../input/input.h"
#endif

/* ENHANCEMENT -- Minimum time (in game ticks, 120Hz) that a scroll cursor is
 * kept before it may revert to a non-scroll cursor. Absorbs the rapid
 * flip-flopping caused by the very narrow scroll edge widgets. */
#define VIEWPORT_CURSOR_HYSTERESIS 12

#ifdef TOS
/* btst Dn,(An,Dm.w): the bit number is taken mod 8 on memory operands. */
static inline __attribute__((always_inline)) bool Viewport_DirtyBitSet(uint16 packed, bool local)
{
	/* Tight effect footprints have no centre-discovery halo. Let the existing
	 * sprite-bounds filters find overlapping foreground instead. */
	if (local) return g_viewportNoHaloDamage || Map_ViewportCandidateDirty(packed);
	__asm__ goto("btst %0,(%1,%2.w)\n\tbeq %l3" : : "d"(packed), "a"(g_dirtyViewport), "d"((uint16)(packed >> 3)) : "cc", "memory" : clear);
	return true;
clear:
	return false;
}
#else
#define Viewport_DirtyBitSet(packed, local) BitArray_Test(g_dirtyViewport, (packed))
#endif

/* Build with -DVIEWPORT_CHECK_PACKED_TILE to verify the Unit.packedTile cache. */
#if defined(TOS) && defined(VIEWPORT_CHECK_PACKED_TILE)
#define VIEWPORT_CHECK_PACKED(u) assert((u)->packedTile == Tile_PackTile((u)->o.position))
#else
#define VIEWPORT_CHECK_PACKED(u) ((void)0)
#endif

static uint32 s_tickCursor;                                 /*!< Stores last time Viewport changed the cursor spriteID. */
static uint32 s_tickMapScroll;                              /*!< Stores last time Viewport ran MapScroll function. */
static uint32 s_tickClick;                                  /*!< Stores last time Viewport handled a click. */

#ifdef TOS
#define MINIMAP_UPDATE_INTERVAL 30 /* 2 Hz on the 60 Hz GUI timer. */

static bool s_viewportWasPlanar;
#ifndef ATARI_ST_ONLY
static bool s_viewportRepairActive;
#endif
static bool s_viewportSpriteFilterActive;
static bool s_viewportSpriteNeedsRedraw;
static uint32 s_viewportSpriteDamage[10];
static uint8 s_minimapAppearance[64 * 64];
static uint8 s_minimapAppearanceValid[64 * 64 / 8];
static uint16 s_minimapAppearanceScale;
static uint32 s_minimapLastUpdate;
static bool s_minimapUpdateStarted;
#define MINIMAP_X VIEWPORT_RADAR_X
#define MINIMAP_Y VIEWPORT_RADAR_Y
#define MINIMAP_SIZE VIEWPORT_RADAR_SIZE
#define MINIMAP_WORDS (MINIMAP_SIZE / 4)
static uint16 s_minimapPlanar[MINIMAP_SIZE][MINIMAP_WORDS];
static uint8 s_minimapDirty[MINIMAP_SIZE];
static uint8 s_minimapPens[256], s_minimapColours[32];
static uint16 s_minimapRim[MINIMAP_SIZE][MINIMAP_WORDS];
static bool s_minimapRimReady;
static uint16 s_minimapPalette, s_minimapOutline = 0xffff;
static VideoAtariRadarMask s_minimapOutlineMasks[2];
static uint16 s_minimapMaskLeft = 0xffff, s_minimapMaskScale, s_minimapMaskPalette;
static bool s_minimapReady, s_minimapPending;
static uint16 s_radarCursorX, s_radarCursorY, s_radarCursorSize;
static enum { RADAR_UNARMED, RADAR_ARMED, RADAR_PANNING } s_radarMode;
static void Minimap_UpdatePalette(void);

#ifdef VIEWPORT_DEBUG_DAMAGE
static volatile bool s_damageDebugEnabled;
static bool s_damageDebugShortcutDown;
static bool s_damageDebugCollect;
static uint32 s_damageDebugAccepted[10];

bool GUI_Widget_Viewport_DebugInput(uint16 input)
{
	if (!Video_Atari_CursorDirect() || g_mouseMode != INPUT_MOUSE_MODE_NORMAL) return false;
	if ((input & 0xff) != 0x78) return false; /* Dune keycode for F9. */
	if ((input & 0x800) != 0) {
		if (!s_damageDebugShortcutDown) return false;
		s_damageDebugShortcutDown = false;
		return true;
	}
	if (s_damageDebugShortcutDown) return true;
	if ((input & 0x700) != 0 || g_gameMode != GM_NORMAL) return false;
	s_damageDebugShortcutDown = true;
	s_damageDebugEnabled = !s_damageDebugEnabled;
	return true;
}

static bool GUI_Widget_Viewport_DebugKeyDown(void)
{
	uint16 key;

	for (key = 1; key < 0x7f; key++) {
		if (key != 0x2d && Input_Test(key) != 0) return true;
	}
	return false;
}

static void GUI_Widget_Viewport_DebugWait(void)
{
	Input_History_Clear();
	while (s_damageDebugEnabled && GUI_Widget_Viewport_DebugKeyDown()) {
		SleepAndProcessBackgroundTasks();
		Input_History_Clear();
	}
	while (s_damageDebugEnabled) {
		uint16 key;

		if (!Input_IsInputAvailable()) {
			SleepAndProcessBackgroundTasks();
			continue;
		}
		key = Input_Wait();
		if ((key & 0x800) != 0) continue;
		key &= 0xff;
		if (key == 0 || key == 0x2d || key >= 0x7f) continue;
		if (key == 0x6e) s_damageDebugEnabled = false;
		/* Consume the release too: this press must not skip the next phase
		 * or become a gameplay click after leaving the debugger. */
		while (GUI_Widget_Viewport_DebugKeyDown()) {
			SleepAndProcessBackgroundTasks();
			Input_History_Clear();
		}
		Input_History_Clear();
		return;
	}
}

static void GUI_Widget_Viewport_DebugPhase(const uint32 rows[10], bool accepted)
{
	bool gameTimer = Timer_SetTimer(TIMER_GAME, false);
	bool guiTimer = Timer_SetTimer(TIMER_GUI, false);

	Video_Atari_DebugDamageBegin(rows, accepted);
	GUI_Widget_Viewport_DebugWait();
	Video_Atari_DebugDamageEnd();
	Timer_SetTimer(TIMER_GUI, guiTimer);
	Timer_SetTimer(TIMER_GAME, gameTimer);
}

static void GUI_Widget_Viewport_DebugBegin(bool planar)
{
	uint32 candidates[10];
	uint16 y;

	s_damageDebugCollect = planar && s_damageDebugEnabled &&
	    g_gameMode == GM_NORMAL && g_mouseMode == INPUT_MOUSE_MODE_NORMAL;
	memset(s_damageDebugAccepted, 0, sizeof(s_damageDebugAccepted));
	if (!s_damageDebugCollect) return;
	for (y = 0; y < 10; y++)
		candidates[y] = (g_viewportCandidateDamage[y + 1] >> 1) & VIEWPORT_COLUMN_BITS;
	GUI_Widget_Viewport_DebugPhase(candidates, false);
	s_damageDebugCollect = s_damageDebugEnabled;
}

void GUI_Widget_Viewport_DebugRect(int16 left, int16 top, int16 right, int16 bottom)
{
	uint32 columns;
	uint16 y;

	if (!s_damageDebugCollect) return;
	left = max(left, 0);
	top = max(top, 40);
	right = min(right, VIEWPORT_PIXEL_WIDTH);
	bottom = min(bottom, 200);
	if (left >= right || top >= bottom) return;
	columns = VIEWPORT_COLUMNS_BETWEEN(left >> 4, (right + 15) >> 4);
	for (y = (top - 40) >> 4; y < (bottom - 40 + 15) >> 4; y++)
		s_damageDebugAccepted[y] |= columns;
}

static void GUI_Widget_Viewport_DebugEnd(void)
{
	if (s_damageDebugCollect && s_damageDebugEnabled) {
		Video_Atari_DisplayListFlush();
		GUI_Widget_Viewport_DebugPhase(s_damageDebugAccepted, true);
	}
	s_damageDebugCollect = false;
}
#endif

void GUI_Widget_Viewport_InvalidateMinimap(void)
{
	s_minimapMaskLeft = 0xffff;
	s_minimapReady = false;
	s_minimapPending = false;
	memset(s_minimapDirty, 0, sizeof(s_minimapDirty));
	memset(s_minimapAppearanceValid, 0, sizeof(s_minimapAppearanceValid));
	s_minimapAppearanceScale = g_scenario.mapScale;
	s_minimapLastUpdate = 0;
	s_minimapUpdateStarted = false;
}

#ifndef ATARI_ST_ONLY
bool GUI_Widget_Viewport_CanReuseScroll(void)
{
	return s_viewportWasPlanar == Video_Atari_CursorDirect();
}
#endif

static bool GUI_Widget_Viewport_MinimapUpdateDue(void)
{
	uint32 now;

	if (!Video_Atari_CursorDirect()) return true;
	now = g_timerGUI;
	if (s_minimapUpdateStarted && now - s_minimapLastUpdate < MINIMAP_UPDATE_INTERVAL) return false;
	s_minimapLastUpdate = now;
	s_minimapUpdateStarted = true;
	return true;
}

static bool __attribute__((noinline)) GUI_Widget_Viewport_PrepareRows(void)
{
	uint16 y;
	bool updateDisplay = false;
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_DIRECT_TERRAIN)
	bool deferred = g_viewportDeferredTerrainPending;
#endif

	for (y = 0; y < 10; y++) {
		uint32 viewport = (g_viewportCandidateDamage[y + 1] >> 1) & VIEWPORT_COLUMN_BITS;
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_DIRECT_TERRAIN)
		uint32 terrain = g_viewportDirectDamage[y];
		if (deferred) terrain |= g_viewportTerrainDamage[y];
#else
		uint32 terrain = g_viewportTerrainDamage[y];
#endif

		if ((viewport | terrain) == 0) continue;
		updateDisplay = true;
		g_viewportCandidateDamage[y + 1] |= (uint32)terrain << 1;
	}
	return updateDisplay;
}

static void GUI_Widget_Viewport_BeginSpriteDamage(bool active)
{
	s_viewportSpriteFilterActive = active;
	s_viewportSpriteNeedsRedraw = true;
	if (!active) return;
	/* RepairTiles consumes pending rows; preserve the original sprite damage. */
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_DIRECT_TERRAIN)
	memcpy(s_viewportSpriteDamage, g_viewportDirectDamage, sizeof(s_viewportSpriteDamage));
	if (g_viewportDeferredTerrainPending) {
		for (uint16 y = 0; y < 10; y++) s_viewportSpriteDamage[y] |= g_viewportTerrainDamage[y];
	}
#else
	memcpy(s_viewportSpriteDamage, g_viewportTerrainDamage, sizeof(s_viewportSpriteDamage));
#endif
}

#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_SPRITE_COLUMNS)
static bool GUI_Widget_Viewport_SpriteDamageColumns(uint16 first, uint16 end, uint16 top, uint16 bottom, bool redraw)
{
	uint16 row, endRow = (bottom - 40 + 15) >> 4;
	uint32 columns = VIEWPORT_COLUMNS_BETWEEN(first, end);

	for (row = (top - 40) >> 4; row < endRow; row++) {
		if (redraw) s_viewportSpriteDamage[row] |= columns;
		else if ((s_viewportSpriteDamage[row] & columns) != 0) return true;
	}
	return redraw;
}

bool GUI_Widget_Viewport_ShouldDrawSpriteColumns(uint16 first, uint16 end, uint16 top, uint16 bottom)
{
	bool draw = !s_viewportSpriteFilterActive ||
	    GUI_Widget_Viewport_SpriteDamageColumns(first, end, top, bottom, s_viewportSpriteNeedsRedraw);
#ifdef VIEWPORT_DEBUG_DAMAGE
	if (draw && (!s_viewportSpriteFilterActive || s_viewportSpriteNeedsRedraw))
		GUI_Widget_Viewport_DebugRect(first << 4, top, end << 4, bottom);
#endif
	return draw;
}
#endif

static bool GUI_Widget_Viewport_SpriteDamageRect(int16 left, int16 top, int16 right, int16 bottom, bool redraw)
{
	uint16 first, end, y, firstRow, endRow;
	uint32 columns;

	left = max(left, 0);
	top = max(top, 40);
	right = min(right, VIEWPORT_PIXEL_WIDTH);
	bottom = min(bottom, 200);
	if (left >= right || top >= bottom) return false;
	first = left >> 4;
	end = (right + 15) >> 4;
	columns = VIEWPORT_COLUMNS_BETWEEN(first, end);
	firstRow = (top - 40) >> 4;
	endRow = (bottom - 40 + 15) >> 4;
	if (!redraw) {
		for (y = firstRow; y < endRow; y++) {
			if ((s_viewportSpriteDamage[y] & columns) != 0) return true;
		}
		return false;
	}
	/* Independently dirty foreground writes can require later recomposition.
	 * Repair-only sprites stay inside the existing damage instead. */
	for (y = firstRow; y < endRow; y++) s_viewportSpriteDamage[y] |= columns;
	return true;
}

/* Read-only equivalent of the "no redraw needed" branch of SpriteDamageRect():
 * true only when the exact test would also reject a sprite inside this box. */
static bool GUI_Widget_Viewport_SpriteDamageFree(int16 left, int16 top, int16 right, int16 bottom)
{
	uint16 first, end, y, firstRow, endRow;
	uint32 columns;

	if (!s_viewportSpriteFilterActive || s_viewportSpriteNeedsRedraw) return false;
	left = max(left, 0);
	top = max(top, 40);
	right = min(right, VIEWPORT_PIXEL_WIDTH);
	bottom = min(bottom, 200);
	if (left >= right || top >= bottom) return true;
	first = left >> 4;
	end = (right + 15) >> 4;
	columns = VIEWPORT_COLUMNS_BETWEEN(first, end);
	firstRow = (top - 40) >> 4;
	endRow = (bottom - 40 + 15) >> 4;
	for (y = firstRow; y < endRow; y++) {
		if ((s_viewportSpriteDamage[y] & columns) != 0) return false;
	}
	return true;
}

void GUI_Widget_Viewport_InvalidateUnitBounds(Unit *unit)
{
	/* Zero width marks the entire cached rectangle as unusable. */
	unit->viewportBoundsWidth = 0;
}

/* Same bounds GUI_ViewportPlanarSprite() hands to ShouldDrawSprite() for a
 * centred, widget-positioned unit with layers. */
static void GUI_Widget_Viewport_UpdateUnitBounds(Unit *unit, uint16 index, int flags,
                                                 const GUI_SpriteLayers *layers)
{
#ifdef ATARI_ST_ONLY
	const uint8 *sprite = AtariBattleSprites_Record(index);
	int16 width = sprite[0], height = sprite[1];
#else
	const uint8 *sprite = g_sprites[index];
	int16 width = READ_LE_UINT16(sprite + 3), height = sprite[2];
#endif
	int16 left, top, right, bottom, i;
	const GUI_SpriteBounds *bounds = GUI_ViewportSpriteBounds(index, flags);
	bool visible = bounds->left != bounds->right && bounds->top != bounds->bottom;

	left = -width / 2 + bounds->left;
	top = -height / 2 + bounds->top;
	right = -width / 2 + bounds->right;
	bottom = -height / 2 + bounds->bottom;
	for (i = 0; i < layers->count; i++) {
		const GUI_SpriteLayer *layer = &layers->layer[i];
		const uint8 *layerSprite = g_sprites[layer->spriteID];
#ifdef ATARI_ST_ONLY
		if (AtariBattleSprites_Contains(layer->spriteID)) layerSprite = AtariBattleSprites_Record(layer->spriteID);
		int16 layerWidth = AtariBattleSprites_Contains(layer->spriteID) ? layerSprite[0] : READ_LE_UINT16(layerSprite + 3);
		int16 layerHeight = AtariBattleSprites_Contains(layer->spriteID) ? layerSprite[1] : layerSprite[2];
#else
		int16 layerWidth = READ_LE_UINT16(layerSprite + 3), layerHeight = layerSprite[2];
#endif
		int16 layerLeft, layerTop, layerRight, layerBottom;

		bounds = GUI_ViewportSpriteBounds(layer->spriteID, layer->flags);
		if (bounds->left == bounds->right || bounds->top == bounds->bottom) continue;
		layerLeft = layer->offsetX - layerWidth / 2 + bounds->left;
		layerTop = layer->offsetY - layerHeight / 2 + bounds->top;
		layerRight = layer->offsetX - layerWidth / 2 + bounds->right;
		layerBottom = layer->offsetY - layerHeight / 2 + bounds->bottom;
		left = visible ? min(left, layerLeft) : layerLeft;
		top = visible ? min(top, layerTop) : layerTop;
		right = visible ? max(right, layerRight) : layerRight;
		bottom = visible ? max(bottom, layerBottom) : layerBottom;
		visible = true;
	}
	if (!visible) {
		unit->viewportBoundsLeft = unit->viewportBoundsTop = 0;
		unit->viewportBoundsWidth = unit->viewportBoundsHeight = 0;
		return;
	}
	assert(left >= -128 && left <= 127 && top >= -128 && top <= 127);
	assert(right > left && right - left <= 80 && bottom > top && bottom - top <= 64);
	unit->viewportBoundsLeft = (int8)left;
	unit->viewportBoundsTop = (int8)top;
	unit->viewportBoundsHeight = (uint8)(bottom - top);
	unit->viewportBoundsWidth = (uint8)(right - left);
}

static bool GUI_Widget_Viewport_UnitDamageFree(const Unit *unit, int16 x, int16 y)
{
	int16 left = x + (g_widgetProperties[2].xBase << 3) + unit->viewportBoundsLeft;
	int16 top = y + g_widgetProperties[2].yBase + unit->viewportBoundsTop;

	if (unit->viewportBoundsWidth == 0) return true;
	/* The retained footprint is centre-relative, not keyed to body parity. */
	return GUI_Widget_Viewport_SpriteDamageFree(left - !Video_Atari_ViewportBlitter(), top,
	    left + unit->viewportBoundsWidth, top + unit->viewportBoundsHeight);
}

bool GUI_Widget_Viewport_ShouldDrawSprite(int16 left, int16 top, int16 right, int16 bottom)
{
	bool draw = !s_viewportSpriteFilterActive ||
	    GUI_Widget_Viewport_SpriteDamageRect(left, top, right, bottom, s_viewportSpriteNeedsRedraw);
#ifdef VIEWPORT_DEBUG_DAMAGE
	if (draw && (!s_viewportSpriteFilterActive || s_viewportSpriteNeedsRedraw))
		GUI_Widget_Viewport_DebugRect(left, top, right, bottom);
#endif
	return draw;
}

const uint32 *GUI_Widget_Viewport_SpriteRepairMask(void)
{
	return s_viewportSpriteFilterActive && !s_viewportSpriteNeedsRedraw ? s_viewportSpriteDamage : NULL;
}

void GUI_Widget_Viewport_InvalidateSpriteDamage(void)
{
	uint16 y;

	if (!s_viewportSpriteFilterActive) return;
	for (y = 0; y < 10; y++) s_viewportSpriteDamage[y] = VIEWPORT_COLUMN_BITS;
}

static uint8 s_viewportSelectionTiles[10][VIEWPORT_MAX_COLUMNS];
static uint8 s_viewportSelectionPen;
static bool s_viewportSelectionActive;

static void GUI_Widget_Viewport_PrepareSelection(void)
{
	static uint16 position = 0xffff, viewport = 0xffff, width, height;
	uint16 next = g_unitSelected == NULL && g_selectionType != SELECTIONTYPE_PLACE &&
	    Structure_Get_ByPackedTile(g_selectionRectanglePosition) != NULL ? g_selectionRectanglePosition : 0xffff;
	uint8 pen = Video_Atari_GetPalettePen(0xff);
	uint16 pass, x, y;

	s_viewportSelectionActive = next != 0xffff;
	if (next == position && viewport == g_viewportPosition &&
	    width == g_selectionWidth && height == g_selectionHeight && pen == s_viewportSelectionPen) return;
	for (pass = 0; pass < 2; pass++) {
		uint16 origin = pass == 0 ? position : next;
		uint16 w = pass == 0 ? width : g_selectionWidth;
		uint16 h = pass == 0 ? height : g_selectionHeight;
		if (origin == 0xffff) continue;
		assert(w >= 1 && w <= 3 && h >= 1 && h <= 3);
		for (y = 0; y < h; y++) {
			for (x = 0; x < w; x++) {
				if (x == 0 || x + 1 == w || y == 0 || y + 1 == h)
					Map_Update(origin + (y << 6) + x, 0, false);
			}
		}
	}
	memset(s_viewportSelectionTiles, 0, sizeof(s_viewportSelectionTiles));
	position = next;
	viewport = g_viewportPosition;
	width = g_selectionWidth;
	height = g_selectionHeight;
	s_viewportSelectionPen = pen;
	if (position == 0xffff) return;
	for (y = 0; y < height; y++) {
		int16 row = Tile_GetPackedY(position) - Tile_GetPackedY(viewport) + y;
		if (row < 0 || row >= 10) continue;
		for (x = 0; x < width; x++) {
			int16 col = Tile_GetPackedX(position) - Tile_GetPackedX(viewport) + x;
			uint8 edges = (y == 0 ? GFX_SELECTION_TOP : 0) |
			    (y + 1 == height ? GFX_SELECTION_BOTTOM : 0) |
			    (x == 0 ? GFX_SELECTION_LEFT : 0) |
			    (x + 1 == width ? GFX_SELECTION_RIGHT : 0);
			if (col >= 0 && col < g_viewportColumns && edges != 0)
				s_viewportSelectionTiles[row][col] = edges | (y * 3 + x);
		}
	}
}

typedef struct ViewportRipple {
	int16 x, y;
	uint16 spriteID, worm;
} ViewportRipple;

/* Two worms with three stamps apiece, plus the four projectile slots. */
static ViewportRipple s_viewportRipples[10];
static uint16 s_viewportRippleCount, s_viewportRipplePosition;

static bool GUI_Widget_Viewport_RippleRows(uint16 col, uint16 row, VideoAtariTerrainRipple *masks)
{
	uint16 i;
	bool any = false;
	int16 x = col * 16, y = 40 + row * 16;

	memset(masks, 0, sizeof(*masks));
	for (i = 0; i < s_viewportRippleCount; i++) {
		const ViewportRipple *stamp = &s_viewportRipples[i];
		uint16 width, height, groups, shift;
		int16 sx = x - stamp->x, sy = y - stamp->y, line, end, group;
		const uint16 *src = GUI_ViewportSpriteOpacity(stamp->spriteID, &width, &height);

		if (src == NULL || sx <= -16 || sx >= width || sy <= -16 || sy >= height) continue;
		groups = (width + 15) >> 4;
		shift = (uint16)sx & 15;
		group = sx >> 4;
		line = (max(0, -sy) + 1) & ~1;
		end = min(16, height - sy);
		for (; line < end; line += 2) {
			const uint16 *words = src + (sy + line) * groups;
			uint16 mask = group >= 0 ? (uint16)(words[group] << shift) : 0;
			if (shift != 0 && group + 1 < groups) mask |= words[group + 1] >> (16 - shift);
			masks->displacement[line] |= mask;
			if (stamp->worm) masks->worm[line] |= mask;
			any |= mask != 0;
		}
	}
	return any;
}

#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_DIRECT_TERRAIN)
bool g_viewportDirectTerrainOpen;
#endif


#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_DIRECT_TERRAIN)
void GUI_Widget_Viewport_BeginDirectTerrain(void)
{
#ifdef ATARI_EXPERIMENT_UNGUARDED_TERRAIN
	if (g_videoDisplayListActive || !s_viewportWasPlanar || g_viewport_forceRedraw) return;
#else
	if (g_videoDisplayListActive || !s_viewportWasPlanar || g_viewport_forceRedraw ||
	    g_viewportPosition != g_minimapPosition || VIEWPORT_WIDE ||
	    !GFX_Screen_IsActive(SCREEN_0) || !Video_Atari_CursorDirect() ||
	    Video_Atari_Mono() || !GFX_PlanarTilesReady()) return;
#endif

	Map_SetViewportDamagePosition(g_minimapPosition);
#ifdef ATARI_EXPERIMENT_UNGUARDED_TERRAIN
	GFX_PrimeDirectTerrainPixels(g_minimapPosition);
#endif
	Video_Atari_DisplayListBegin();
	g_viewportDirectTerrainOpen = true;
}

void GUI_Widget_Viewport_EndDirectTerrain(bool keepList)
{
	if (!g_viewportDirectTerrainOpen) return;
	g_viewportDirectTerrainOpen = false;
	if (!keepList) Video_Atari_DisplayListEnd();
}

#ifndef ATARI_EXPERIMENT_UNGUARDED_TERRAIN
bool GUI_Widget_Viewport_TryQueueTerrain(uint16 packed, uint16 col, uint16 row)
{
	VideoAtariTerrainRipple ripple;

	if (!g_videoDisplayListActive || g_viewportPosition != g_minimapPosition || g_viewport_forceRedraw ||
	    !GFX_Screen_IsActive(SCREEN_0) || !GFX_PlanarTilesReady() ||
	    s_viewportSelectionTiles[row][col] != 0 ||
	    (s_viewportRippleCount != 0 && GUI_Widget_Viewport_RippleRows(col, row, &ripple))) return false;
	return GFX_TryQueueTerrainTile(packed, col, row);
}
#endif
#endif

#ifdef ATARI_ST_ONLY
static __attribute__((noinline))
#endif
void GUI_Widget_Viewport_RepairTiles(
#ifdef ATARI_ST_ONLY
	void
#else
	int16 left, int16 top, int16 right, int16 bottom
#endif
)
{
	uint16 x, y;
	uint16 first, firstRow, endRow;
	uint32 endMask;
#if !defined(ATARI_ST_ONLY) || defined(VIEWPORT_DEBUG_DAMAGE)
	uint32 firstColumn;
#endif
	uint16 fullyFoggedTileID;

#ifdef ATARI_ST_ONLY
	first = 0;
	firstRow = 0;
	endRow = lengthof(g_viewportTerrainDamage);
	endMask = VIEWPORT_COLUMN_BITS;
#else
	if (!s_viewportRepairActive) return;
	left = max(left, 0);
	top = max(top, 40);
	right = min(right, VIEWPORT_PIXEL_WIDTH);
	bottom = min(bottom, 200);
	if (left >= right || top >= bottom) return;
	first = left >> 4;
	firstRow = (top - 40) >> 4;
	endRow = (bottom - 40 + 15) >> 4;
	endMask = VIEWPORT_COLUMNS_BETWEEN(first, (right + 15) >> 4);
#endif
#if !defined(ATARI_ST_ONLY) || defined(VIEWPORT_DEBUG_DAMAGE)
	firstColumn = 1UL << first;
#endif
	fullyFoggedTileID = g_iconMap[g_iconMap[ICM_ICONGROUP_FOG_OF_WAR] + 15];

	for (y = firstRow; y < endRow; y++) {
		uint16 packedRow = g_viewportPosition + (y << 6);
		uint32 remaining = g_viewportTerrainDamage[y];
#if !defined(ATARI_ST_ONLY) || defined(VIEWPORT_DEBUG_DAMAGE)
		uint32 column = firstColumn;
#endif

		if (remaining == 0) continue;
#ifdef ATARI_ST_ONLY
		/* The only repair pass owns the whole row, including the radar cutout. */
		g_viewportTerrainDamage[y] = 0;
#endif
		uint32 visible = endMask;
		if (VIEWPORT_WIDE && y >= (VIEWPORT_RADAR_Y - 40) / 16)
			visible &= ~VIEWPORT_RADAR_COLUMNS;
		remaining = (remaining & visible) >> first;
		if (remaining == 0) continue;
		Video_Atari_DisplayListCheck(VIDEO_ATARI_DISPLAY_TILE_ROW_BYTES);

		for (x = first; remaining != 0; x++, remaining >>= 1
#if !defined(ATARI_ST_ONLY) || defined(VIEWPORT_DEBUG_DAMAGE)
		     , column <<= 1
#endif
		    ) {
			uint16 packed;
			if ((remaining & 1) == 0) continue;
			packed = packedRow + x;
			uint16 tileLeft = x << 4, tileTop = (y << 4) + 40;
			VideoAtariTerrainRipple rippleMasks;
			const VideoAtariTerrainRipple *ripple = NULL;
			Tile *t;

#ifdef VIEWPORT_DEBUG_DAMAGE
			if (s_damageDebugCollect) s_damageDebugAccepted[y] |= column;
#endif
#ifndef ATARI_ST_ONLY
			/* First-touch repair must not restore tiles twice. */
			g_viewportTerrainDamage[y] &= ~column;
#endif
			t = &g_map[packed];
			if (s_viewportRippleCount != 0 && GUI_Widget_Viewport_RippleRows(x, y, &rippleMasks))
				ripple = &rippleMasks;
			if (s_viewportSelectionTiles[y][x] != 0) {
				uint16 overlay = g_debugScenario ? 0 : t->overlayTileID;
				if (!g_debugScenario && (overlay == g_veiledTileID || overlay == fullyFoggedTileID)) overlay = 0xffff;
				GFX_DrawPlanarSelectionTile(t->groundTileID, overlay, tileLeft, tileTop,
				    t->houseID, s_viewportSelectionTiles[y][x], s_viewportSelectionPen, ripple);
			} else {
				uint16 overlay = g_debugScenario ? 0 : t->overlayTileID;
				if (!g_debugScenario && (overlay == g_veiledTileID || overlay == fullyFoggedTileID)) {
					GFX_DrawPlanarViewportFog(x, y);
				} else {
					if (ripple != NULL || overlay != 0 || !GFX_QueueViewportTileFast(t->groundTileID, x, y, t->houseID))
						GFX_DrawPlanarViewportTile(t->groundTileID, overlay, x, y, t->houseID, packed, ripple);
				}
			}
		}
	}
}
#endif

#ifdef TOS
bool GUI_Widget_Viewport_ScrollBlocked(uint16 widgetIndex)
{
	const MapInfo *mapInfo = &g_mapInfos[g_scenario.mapScale];

	switch (widgetIndex) {
		case 39: return Tile_GetPackedY(g_minimapPosition) <= mapInfo->minY;
		case 40: return Tile_GetPackedX(g_minimapPosition) >= mapInfo->minX + mapInfo->sizeX - g_viewportColumns;
		case 41: return Tile_GetPackedX(g_minimapPosition) <= mapInfo->minX;
		case 42: return Tile_GetPackedY(g_minimapPosition) >= mapInfo->minY + mapInfo->sizeY - 10;
		default: return false;
	}
}
#endif

/**
 * Handles the Click events for the Viewport widget.
 *
 * @param w The widget.
 */
static uint16 Viewport_RadarTile(uint16 x, uint16 y)
{
	uint16 scale = g_scenario.mapScale + 1;
	const MapInfo *map = &g_mapInfos[g_scenario.mapScale];
	return Tile_PackXY(
	    min((max(x, VIEWPORT_RADAR_X) - VIEWPORT_RADAR_X) / scale, map->sizeX - 1) + map->minX,
	    min((max(y, VIEWPORT_RADAR_Y) - VIEWPORT_RADAR_Y) / scale, map->sizeY - 1) + map->minY);
}

#ifdef TOS
/* Return true only for a pan gesture. The arming press and its hold never pan. */
static bool Viewport_RadarPan(uint8 buttons, bool wide, bool inside, bool placing)
{
	if (!inside || (wide && placing)) {
		s_radarMode = RADAR_UNARMED;
		return false;
	}
	if (!wide) return (buttons & 0x30) != 0;
	if (buttons & 0x10) {
		if (s_radarMode == RADAR_UNARMED) {
			s_radarMode = RADAR_ARMED;
			return false;
		}
		s_radarMode = RADAR_PANNING;
	} else if (!(buttons & 0x20) && s_radarMode == RADAR_PANNING) {
		s_radarMode = RADAR_ARMED;
	}
	return s_radarMode == RADAR_PANNING && (buttons & 0x30) != 0;
}
#endif

bool GUI_Widget_Viewport_Click(Widget *w)
{
	uint16 direction;
	uint16 x, y;
	uint16 spriteID;
	uint16 packed;
	bool click, drag;
	bool nativeRadar = false, radarMap = false;

	spriteID = g_cursorSpriteID;
	switch (w->index) {
		default: break;
		case 39: spriteID = 1; break;
		case 40: spriteID = 2; break;
		case 41: spriteID = 4; break;
		case 42: spriteID = 3; break;
		case 43: spriteID = g_cursorDefaultSpriteID; break;
		case 44: spriteID = g_cursorDefaultSpriteID; break;
		case 45: spriteID = 0; break;
	}

	if (spriteID != g_cursorSpriteID) {
		/* HotSpots for different cursor types. */
		static const XYPosition cursorHotSpots[6] = {{0, 0}, {5, 0}, {8, 5}, {5, 8}, {0, 5}, {8, 8}};

		/* ENHANCEMENT -- The scroll edge widgets are only 2 to 16 pixels wide,
		 * so a pointer resting near the border oscillates between an edge
		 * widget and the viewport, flipping the cursor many times per second.
		 * Every flip runs a mouse hide/restore, which marks a dirty block and
		 * costs a c2p conversion. Switching *to* a scroll arrow stays instant
		 * so the affordance still appears immediately, but switching *away*
		 * from one is held back briefly to absorb the jitter. */
		bool leavingScroll = (g_cursorSpriteID >= 1 && g_cursorSpriteID <= 4) &&
			!(spriteID >= 1 && spriteID <= 4);
#ifdef TOS
		static const uint16 scrollWidgets[4] = {39, 40, 42, 41};
		if (leavingScroll && Video_Atari_CursorDirect() &&
		    GUI_Widget_Viewport_ScrollBlocked(scrollWidgets[g_cursorSpriteID - 1])) {
			leavingScroll = false;
		}
#endif

		if (leavingScroll && s_tickCursor + VIEWPORT_CURSOR_HYSTERESIS > g_timerGame) {
			/* Keep the current scroll cursor a little longer. */
		} else {
			s_tickCursor = g_timerGame;

			Sprites_SetMouseSprite(cursorHotSpots[spriteID].x, cursorHotSpots[spriteID].y, g_sprites[spriteID]);

			g_cursorSpriteID = spriteID;
		}
	}

	if (w->index == 45) return true;

#ifdef TOS
	if (w->index == 44 && Video_Atari_CursorDirect()) {
		uint8 buttons = w->state.buttonState;
		bool placing = g_selectionType == SELECTIONTYPE_PLACE;
		bool inside;

		x = (buttons & 0x11) ? g_mouseClickX : g_mouseX;
		y = (buttons & 0x11) ? g_mouseClickY : g_mouseY;
		inside = VIEWPORT_OVER_RADAR(x, y);
		if (Viewport_RadarPan(buttons, VIEWPORT_WIDE, inside, placing))
			Map_SetViewportPosition(Viewport_RadarTile(x, y));
		if (!inside) return false;
		if ((buttons & 0x70) != 0 || (!VIEWPORT_WIDE && placing)) return true;
		nativeRadar = true;
		radarMap = !VIEWPORT_WIDE || s_radarMode != RADAR_UNARMED;
	}
#endif

	click = false;
	drag = false;

	if ((w->state.buttonState & 0x11) != 0) {
		click = true;
		g_var_37B8 = false;
	} else if ((w->state.buttonState & 0x22) != 0 && !g_var_37B8) {
		drag = true;
	}

	/* ENHANCEMENT -- Dune2 depends on slow CPUs to limit the rate mouse clicks are handled. */
	if (g_dune2_enhanced && (click || drag)) {
		if (s_tickClick + 2 >= g_timerGame) return true;
		s_tickClick = g_timerGame;
	}

	direction = 0xFFFF;
	switch (w->index) {
		default: break;
		case 39: direction = 0; break;
		case 40: direction = 2; break;
		case 41: direction = 6; break;
		case 42: direction = 4; break;
	}

	if (direction != 0xFFFF) {
		/* Always scroll if we have a click or a drag */
		if (!click && !drag) {
			/* Wait for either one of the timers */
			if (s_tickMapScroll + 10 >= g_timerGame || s_tickCursor + 20 >= g_timerGame) return true;
			/* Don't scroll if we have a structure/unit selected and don't want to autoscroll */
			if (g_gameConfig.autoScroll == 0 && (g_selectionType == SELECTIONTYPE_STRUCTURE || g_selectionType == SELECTIONTYPE_UNIT)) return true;
		}

		s_tickMapScroll = g_timerGame;

		Map_MoveDirection(direction);
		return true;
	}

	if (click) {
		x = g_mouseClickX;
		y = g_mouseClickY;
	} else {
		x = g_mouseX;
		y = g_mouseY;
	}

	if (w->index == 43 || (nativeRadar && !radarMap)) {
		x =  x / 16 + Tile_GetPackedX(g_minimapPosition);
		y = (y - 40) / 16 + Tile_GetPackedY(g_minimapPosition);
	} else if (w->index == 44) {
		packed = Viewport_RadarTile(x, y);
		x = Tile_GetPackedX(packed);
		y = Tile_GetPackedY(packed);
	}

	packed = Tile_PackXY(x, y);

	if (click && g_selectionType == SELECTIONTYPE_TARGET) {
		Unit *u;
		ActionType action;
		uint16 encoded;

		GUI_DisplayText(NULL, -1);

		if (g_unitHouseMissile != NULL) {
			Unit_LaunchHouseMissile(packed);
			return true;
		}

		u = g_unitActive;

		action = g_activeAction;

		Object_Script_Variable4_Clear(&u->o);
		u->targetAttack   = 0;
		u->targetMove     = 0;
		u->route[0] = 0xFF;

		if (action != ACTION_MOVE && action != ACTION_HARVEST) {
			encoded = Tools_Index_Encode(Unit_FindTargetAround(packed), IT_TILE);
		} else {
			encoded = Tools_Index_Encode(packed, IT_TILE);
		}

		Unit_SetAction(u, action);

		if (action == ACTION_MOVE) {
			Unit_SetDestination(u, encoded);
		} else if (action == ACTION_HARVEST) {
			u->targetMove = encoded;
		} else {
			Unit *target;

			Unit_SetTarget(u, encoded);
			target = Tools_Index_GetUnit(u->targetAttack);
			if (target != NULL) target->blinkCounter = 8;
		}

		if (g_enableVoices == 0) {
			Driver_Sound_Play(36, 0xFF);
		} else if (g_table_unitInfo[u->o.type].movementType == MOVEMENT_FOOT) {
			Sound_StartSound(g_table_actionInfo[action].soundID);
		} else {
			Sound_StartSound(((Tools_Random_256() & 0x1) == 0) ? 20 : 17);
		}

		g_unitActive   = NULL;
		g_activeAction = 0xFFFF;

		GUI_ChangeSelectionType(SELECTIONTYPE_UNIT);
		return true;
	}

	if (click && g_selectionType == SELECTIONTYPE_PLACE) {
		const StructureInfo *si;
		Structure *s;
		House *h;

		s = g_structureActive;
		si = &g_table_structureInfo[g_structureActiveType];
		h = g_playerHouse;

		if (nativeRadar) Map_SetSelection(packed);
		if (Structure_Place(s, g_selectionPosition)) {
			Voice_Play(20);

			if (s->o.type == STRUCTURE_PALACE) House_Get_ByIndex(s->o.houseID)->palacePosition = s->o.position;

			if (g_structureActiveType == STRUCTURE_REFINERY && g_validateStrictIfZero == 0) {
				Unit *u;

				g_validateStrictIfZero++;
				u = Unit_CreateWrapper(g_playerHouseID, UNIT_HARVESTER, Tools_Index_Encode(s->o.index, IT_STRUCTURE));
				g_validateStrictIfZero--;

				if (u == NULL) {
					h->harvestersIncoming++;
				} else {
					u->originEncoded = Tools_Index_Encode(s->o.index, IT_STRUCTURE);
				}
			}

			GUI_ChangeSelectionType(SELECTIONTYPE_STRUCTURE);

			s = Structure_Get_ByPackedTile(g_structureActivePosition);
			if (s != NULL) {
				if ((Structure_GetBuildable(s) & (1 << s->objectType)) == 0) Structure_BuildObject(s, 0xFFFE);
			}

			g_structureActiveType = 0xFFFF;
			g_structureActive     = NULL;
			g_selectionState      = 0; /* Invalid. */

			GUI_DisplayHint(si->o.hintStringID, si->o.spriteID);

			House_UpdateRadarState(h);

			if (h->powerProduction < h->powerUsage) {
				if ((h->structuresBuilt & (1 << STRUCTURE_OUTPOST)) != 0) {
					GUI_DisplayText(String_Get_ByIndex(STR_NOT_ENOUGH_POWER_FOR_RADAR_BUILD_WINDTRAPS), 3);
				}
			}
			return true;
		}

		Voice_Play(47);

		if (g_structureActiveType == STRUCTURE_SLAB_1x1 || g_structureActiveType == STRUCTURE_SLAB_2x2) {
			GUI_DisplayText(String_Get_ByIndex(STR_CAN_NOT_PLACE_FOUNDATION_HERE), 2);
		} else {
			GUI_DisplayHint(STR_STRUCTURES_MUST_BE_PLACED_ON_CLEAR_ROCK_OR_CONCRETE_AND_ADJACENT_TO_ANOTHER_FRIENDLY_STRUCTURE, 0xFFFF);
			GUI_DisplayText(String_Get_ByIndex(STR_CAN_NOT_PLACE_S_HERE), 2, String_Get_ByIndex(si->o.stringID_abbrev));
		}
		return true;
	}

	if (click && (w->index == 43 || nativeRadar)) {
		uint16 position;

		if (g_debugScenario) {
			position = packed;
		} else {
			position = Unit_FindTargetAround(packed);
		}

		if (g_map[position].overlayTileID != g_veiledTileID || g_debugScenario) {
			if (Map_HasObject(position) || g_debugScenario) {
				Map_SetSelection(position);
				Unit_DisplayStatusText(g_unitSelected);
			}
		}

		if ((w->state.buttonState & 0x10) != 0) Map_SetViewportPosition(packed);

		return true;
	}

	if ((click || drag) && w->index == 44 && !nativeRadar) {
		Map_SetViewportPosition(packed);
		return true;
	}

	if (g_selectionType == SELECTIONTYPE_TARGET) {
		Map_SetSelection(Unit_FindTargetAround(packed));
	} else if (g_selectionType == SELECTIONTYPE_PLACE) {
		Map_SetSelection(packed);
	}

	return true;
}

/* ENHANCEMENT -- cache of the per-(spriteID, houseID) house-colour
 * remap table computed by GUI_GetSpriteHousePalette().
 * That function is pure (its result depends only on the sprite's own
 * static data plus houseID). Native planar draws call it only on
 * component cache misses; legacy draws still prepare the table each draw.
 * A given (spriteID, houseID) pair almost always yields the exact
 * same 16-byte table it did last time. `g_sprites[]` is populated once
 * by Sprites_Init() at startup and never reallocated/freed until
 * process exit (Sprites_Uninit()), so this cache never needs
 * invalidating for the lifetime of a session.
 *
 * Keyed by `spriteID` (the small, dense integer index into
 * `g_sprites[]` that every call site already has on hand -- e.g.
 * `groundSpriteID`, `turretSpriteID` -- rather than the sprite pointer
 * itself): unlike a pointer, `spriteID * HOUSE_MAX + houseID` is
 * already a small, dense, collision-free key by construction, so no
 * actual hashing is needed, only a cheap multiply-by-6 (which GCC can
 * even strength-reduce to shifts/adds) and a power-of-two mask -- no
 * 32-bit multiply, no probing needed for the common case (only real
 * hash-table collisions, from wraparound if the table were ever this
 * full, would need it, and this table is sized generously so that
 * never happens for the actual number of house-colourable sprites in
 * this game's asset set). Open addressing is still used defensively:
 * if the table were ever completely full, we just skip caching that
 * entry (falls back to recomputing it every time) rather than doing
 * anything unsafe. */
#define PALETTE_HOUSE_CACHE_SIZE 512

typedef struct PaletteHouseCacheEntry {
	uint8 palette[16];
	uint16 key;		/*!< spriteID * HOUSE_MAX + houseID; 0xffff means empty. */
} PaletteHouseCacheEntry;

static PaletteHouseCacheEntry s_paletteHouseCache[PALETTE_HOUSE_CACHE_SIZE];
static bool s_paletteHouseCacheReady;

/* ENHANCEMENT -- newlib's memcpy()/memmove() on this m68k-atari-mint
 * toolchain is a generic, non-inlined library routine (confirmed via
 * Hatari profile: every 16-byte memcpy() call here showed up as a JSR
 * into `_memmove`, averaging ~670 cycles/call across all its callers --
 * direction/overlap checks, alignment probing, a byte-at-a-time
 * softening loop for misaligned tails -- none of which this fixed
 * 16-byte, always-non-overlapping, byte-granularity copy needs. That
 * call overhead alone was the dominant cost of a "cache hit", larger
 * than the entire 16-entry compute loop it replaces. A plain unrolled
 * byte-copy loop is both simpler and far cheaper here.
 *
 * NOTE: tried declaring `s_paletteHouseCache`'s `palette[16]` field
 * `aligned(4)` and using `__builtin_assume_aligned()` to let GCC emit
 * straight-line longword copies instead of a runtime alignment probe.
 * GCC warned "alignment ... is greater than maximum object file
 * alignment 2" -- this toolchain's m68k-atari a.out object format only
 * supports up to 2-byte section alignment, so a *static* array's
 * requested 4-byte alignment cannot actually be honoured by the linker.
 * Asserting 4-byte alignment anyway (via `__builtin_assume_aligned`)
 * would be unsafe: plain 68000 raises an address-error exception on a
 * misaligned long-word access, so if the array ends up at an
 * odd/2-byte-only address, that "optimization" would crash on real
 * hardware. This byte-wise copy has no such assumption and is safe
 * regardless of where the linker places the static array. */
static void PaletteHouseCache_Copy16(uint8 *dst, const uint8 *src)
{
	int i;
	for (i = 0; i < 16; i++) dst[i] = src[i];
}

/**
 * Get palette house of sprite for the viewport
 *
 * @param spriteID Index of the sprite within g_sprites[].
 * @param houseID The House to recolour it with.
 * @param paletteHouse the palette to set
 */
bool GUI_GetSpriteHousePalette(uint16 spriteID, uint8 houseID, uint8 *paletteHouse)
{
	const uint8 *sprite;
	int i;
	uint16 key;
	uint16 slot;
	uint16 probes;

	sprite = g_sprites[spriteID];
	if (sprite == NULL) return false;

	/* flag 0x1 indicates if the sprite has a palette */
	if ((sprite[0] & 0x1) == 0) return false;

	if (!s_paletteHouseCacheReady) {
		for (i = 0; i < PALETTE_HOUSE_CACHE_SIZE; i++) s_paletteHouseCache[i].key = 0xffff;
		s_paletteHouseCacheReady = true;
	}

	key = spriteID * HOUSE_MAX + houseID;
	slot = key & (PALETTE_HOUSE_CACHE_SIZE - 1);
	for (probes = 0; probes < PALETTE_HOUSE_CACHE_SIZE; probes++) {
		PaletteHouseCacheEntry *entry = &s_paletteHouseCache[slot];

		if (entry->key == key) {
			PaletteHouseCache_Copy16(paletteHouse, entry->palette);
			return true;
		}

		if (entry->key == 0xffff) break;	/* empty slot: not cached yet */

		slot = (slot + 1) & (PALETTE_HOUSE_CACHE_SIZE - 1);
	}

	if (houseID == 0) {
		PaletteHouseCache_Copy16(paletteHouse, sprite + 10);
	} else {
		for (i = 0; i < 16; i++) {
			uint8 v = sprite[10 + i];

			if (v >= 0x90 && v <= 0x98) {
				v += houseID << 4;
			}

			paletteHouse[i] = v;
		}
	}

	/* Cache the freshly computed table, if we found a free (or matching)
	 * slot within PALETTE_HOUSE_CACHE_SIZE probes above. If the table is
	 * completely full this just silently skips caching -- correctness
	 * doesn't depend on it, only speed does. */
	if (probes < PALETTE_HOUSE_CACHE_SIZE) {
		PaletteHouseCacheEntry *entry = &s_paletteHouseCache[slot];
		entry->key = key;
		PaletteHouseCache_Copy16(entry->palette, paletteHouse);
	}
	return true;
}

static int GUI_Widget_Viewport_HousePaletteFlags(uint16 spriteID, uint8 houseID, uint8 *palette)
{
#ifdef TOS
	if (Video_Atari_CursorDirect()) {
#ifdef ATARI_ST_ONLY
		if (AtariBattleSprites_Contains(spriteID))
			return AtariBattleSprites_Record(spriteID)[2] ? DRAWSPRITE_FLAG_PAL | DRAWSPRITE_FLAG_PAL_DEFERRED : 0;
#endif
		const uint8 *sprite = g_sprites[spriteID];
		return sprite != NULL && (sprite[0] & 1) != 0 ?
		    DRAWSPRITE_FLAG_PAL | DRAWSPRITE_FLAG_PAL_DEFERRED : 0;
	}
#endif
	return GUI_GetSpriteHousePalette(spriteID, houseID, palette) ? DRAWSPRITE_FLAG_PAL : 0;
}

static void GUI_Widget_Viewport_AddSpriteLayer(GUI_SpriteLayers *layers, uint16 spriteID,
                                               uint8 house, int16 x, int16 y, int flags)
{
	GUI_SpriteLayer *layer;
	layer = &layers->layer[layers->count++];
	layer->spriteID = spriteID;
	layer->colourHouse = GUI_SPRITE_COLOUR_EMBEDDED;
	layer->offsetX = x;
	layer->offsetY = y;
	layer->flags = flags;
	if (house != GUI_SPRITE_COLOUR_EMBEDDED) {
		int paletteFlags = GUI_Widget_Viewport_HousePaletteFlags(spriteID, house, layer->palette);
		if (paletteFlags != 0) {
			layer->colourHouse = house;
			layer->flags |= paletteFlags;
		}
	}
}

static uint16 GUI_Widget_Viewport_GroundSprites(Unit *u, int *flags, GUI_SpriteLayers *layers, uint16 parts)
{
	static const uint16 directions[8][2] = {
		{0, 0}, {1, 0}, {2, 0}, {3, 0},
		{4, 0}, {3, 1}, {2, 1}, {1, 1}
	};
	static const uint16 infantry[8][2] = {
		{0, 0}, {1, 0}, {1, 0}, {1, 0},
		{2, 0}, {1, 1}, {1, 1}, {1, 1}
	};
	const UnitInfo *ui = &g_table_unitInfo[u->o.type];
	uint8 orientation = Orientation_Orientation256ToOrientation8(u->orientation[0].current);
	uint16 index = ui->groundSpriteID;

	layers->count = 0;
	*flags = 0;
	if (u->spriteOffset < 0 && ui->destroyedSpriteID != 0) {
		index = ui->destroyedSpriteID - u->spriteOffset - 1;
	} else {
		switch (ui->displayMode) {
			case DISPLAYMODE_UNIT:
			case DISPLAYMODE_ROCKET:
				if (ui->movementType == MOVEMENT_SLITHER) break;
				index += directions[orientation][0];
				*flags = directions[orientation][1];
				break;
			case DISPLAYMODE_INFANTRY_3_FRAMES: {
				static const uint16 frames[4] = {0, 1, 0, 2};
				index += infantry[orientation][0] * 3 + frames[u->spriteOffset & 3];
				*flags = infantry[orientation][1];
			} break;
			case DISPLAYMODE_INFANTRY_4_FRAMES:
				index += infantry[orientation][0] * 4 + (u->spriteOffset & 3);
				*flags = infantry[orientation][1];
				break;
			default: break;
		}
	}
	if (u->o.type != UNIT_SANDWORM && u->o.flags.s.isHighlighted) *flags |= DRAWSPRITE_FLAG_REMAP;
	if (ui->o.flags.blurTile) *flags |= DRAWSPRITE_FLAG_BLUR;
	*flags |= DRAWSPRITE_FLAG_WIDGETPOS | DRAWSPRITE_FLAG_CENTER;

	if ((parts & UNIT_SPRITE_HARVEST) && u->o.type == UNIT_HARVESTER &&
	    u->actionID == ACTION_HARVEST && u->spriteOffset >= 0) {
		uint16 type = Map_GetLandscapeType(Tile_PackTile(u->o.position));
		assert(ui->turretSpriteID == 0xFFFF);
		if (type == LST_SPICE || type == LST_THICK_SPICE) {
			static const int16 offsets[8][2] = {
				{0, 7}, {-7, 6}, {-14, 1}, {-9, -6},
				{0, -9}, {9, -6}, {14, 1}, {7, 6}
			};
			uint16 spriteID = (u->spriteOffset % 3) + 0xDF + directions[orientation][0] * 3;
			GUI_Widget_Viewport_AddSpriteLayer(layers, spriteID, GUI_SPRITE_COLOUR_EMBEDDED,
			                                  offsets[orientation][0], offsets[orientation][1], directions[orientation][1]);
		}
	}
	if ((parts & UNIT_SPRITE_TURRET) && u->spriteOffset >= 0 && ui->turretSpriteID != 0xFFFF) {
		int16 offsetX = 0, offsetY = 0;
		orientation = Orientation_Orientation256ToOrientation8(u->orientation[ui->o.flags.hasTurret ? 1 : 0].current);
		switch (ui->turretSpriteID) {
			case 0x8D: offsetY = -2; break;
			case 0x92: offsetY = -3; break;
			case 0x7E: {
				static const int16 offsets[8][2] = {
					{0, -5}, {0, -5}, {2, -3}, {2, -1},
					{-1, -3}, {-2, -1}, {-2, -3}, {-1, -5}
				};
				offsetX = offsets[orientation][0];
				offsetY = offsets[orientation][1];
			} break;
			case 0x88: {
				static const int16 offsets[8][2] = {
					{0, -4}, {-1, -3}, {2, -4}, {0, -3},
					{-1, -3}, {0, -3}, {-2, -4}, {1, -3}
				};
				offsetX = offsets[orientation][0];
				offsetY = offsets[orientation][1];
			} break;
			default: break;
		}
		GUI_Widget_Viewport_AddSpriteLayer(layers, ui->turretSpriteID + directions[orientation][0],
		                                  Unit_GetHouseID(u), offsetX, offsetY, directions[orientation][1]);
	}
	if ((parts & UNIT_SPRITE_SMOKE) && u->o.flags.s.isSmoking) {
		uint16 spriteID = 180 + (u->spriteOffset & 3);
		if (spriteID == 183) spriteID = 181;
		GUI_Widget_Viewport_AddSpriteLayer(layers, spriteID, GUI_SPRITE_COLOUR_EMBEDDED, 0, -14, 0);
	}
	if ((parts & UNIT_SPRITE_SELECTION) && u == g_unitSelected) {
		GUI_Widget_Viewport_AddSpriteLayer(layers, 6, GUI_SPRITE_COLOUR_EMBEDDED, 0, 0, 0);
	}
	return index;
}

static const uint16 s_viewportRocketDirections[16][2] = {
	{0, 0}, {1, 0}, {2, 0}, {3, 0},
	{4, 0}, {3, 2}, {2, 2}, {1, 2},
	{0, 2}, {3, 3}, {2, 3}, {3, 3},
	{4, 1}, {3, 1}, {2, 1}, {1, 1}
};

#ifdef TOS
uint8 GUI_Widget_Viewport_ProjectileFlipMask(uint16 spriteID)
{
	uint8 flips = 0;
	uint16 i, direction;
	if (spriteID == 174 || spriteID == 175) return 1;
	assert(spriteID >= 258 && spriteID <= 277);
	direction = (spriteID - 258) % 5;
	for (i = 0; i < lengthof(s_viewportRocketDirections); i++) {
		if (s_viewportRocketDirections[i][0] == direction)
			flips |= 1u << s_viewportRocketDirections[i][1];
	}
	return flips;
}
#endif

static uint16 GUI_Widget_Viewport_AirSprite(Unit *u, int *flags)
{
	static const uint16 directions[8][2] = {
		{0, 0}, {1, 0}, {2, 0}, {1, 2},
		{0, 2}, {1, 3}, {2, 1}, {1, 1}
	};
	const UnitInfo *ui = &g_table_unitInfo[u->o.type];
	uint16 index = ui->groundSpriteID;
	uint8 orientation = u->orientation[0].current;
	*flags = DRAWSPRITE_FLAG_WIDGETPOS | DRAWSPRITE_FLAG_CENTER;
	switch (ui->displayMode) {
		case DISPLAYMODE_SINGLE_FRAME:
			if (u->o.flags.s.bulletIsBig) index++;
			break;
		case DISPLAYMODE_UNIT:
			orientation = Orientation_Orientation256ToOrientation8(orientation);
			index += directions[orientation][0];
			*flags |= directions[orientation][1];
			break;
		case DISPLAYMODE_ROCKET: {
			orientation = Orientation_Orientation256ToOrientation16(orientation);
			index += s_viewportRocketDirections[orientation][0];
			*flags |= s_viewportRocketDirections[orientation][1];
		} break;
		case DISPLAYMODE_ORNITHOPTER: {
			static const uint16 frames[4] = {2, 1, 0, 1};
			orientation = Orientation_Orientation256ToOrientation8(orientation);
			index += directions[orientation][0] * 3 + frames[u->spriteOffset & 3];
			*flags |= directions[orientation][1];
		} break;
		default: *flags = 0; break;
	}
	if (ui->flags.hasAnimationSet && u->o.flags.s.animationFlip) index += 5;
	if (u->o.type == UNIT_CARRYALL && u->o.flags.s.inTransport) index += 3;
	return index;
}

#ifdef TOS
void GUI_Widget_Viewport_DamageUnit(Unit *unit, uint16 parts)
{
	GUI_SpriteLayers layers;
	int flags;
	uint16 index, i;
	int16 wobbleX = 0, wobbleY = 0;
	MapSpriteDamage damage = unit->o.type == UNIT_HARVESTER ? MAP_SPRITE_DAMAGE_HARVESTER :
	    g_table_unitInfo[unit->o.type].flags.isBullet ? MAP_SPRITE_DAMAGE_SMALL_EFFECT : MAP_SPRITE_DAMAGE_NORMAL;

	if (g_table_unitInfo[unit->o.type].movementType == MOVEMENT_WINGER) {
		index = GUI_Widget_Viewport_AirSprite(unit, &flags);
		layers.count = 0;
	} else {
		index = GUI_Widget_Viewport_GroundSprites(unit, &flags, &layers, parts);
		wobbleX = g_table_tilediff[0][unit->wobbleIndex].x;
		wobbleY = g_table_tilediff[0][unit->wobbleIndex].y;
	}
	if (parts & UNIT_SPRITE_BODY) {
		Map_UpdateSprite(index, unit->o.position, wobbleX, wobbleY, flags, damage);
		if (unit->o.type == UNIT_SANDWORM) {
			Map_UpdateSprite(index, unit->targetLast, 0, 0, flags, MAP_SPRITE_DAMAGE_NORMAL);
			Map_UpdateSprite(index, unit->targetPreLast, 0, 0, flags, MAP_SPRITE_DAMAGE_NORMAL);
		}
	}
	for (i = 0; i < layers.count; i++) {
		const GUI_SpriteLayer *layer = &layers.layer[i];
		Map_UpdateSprite(layer->spriteID, unit->o.position, wobbleX + layer->offsetX, wobbleY + layer->offsetY,
		    layer->flags, damage == MAP_SPRITE_DAMAGE_HARVESTER ? damage : MAP_SPRITE_DAMAGE_NORMAL);
	}
}
#endif

#if defined(GFX_DIRTY_SOURCE_STATS)
static uint32 s_eagerRows;
static uint32 s_eagerTiles;
static uint32 s_eagerTilesCopied;

static void Viewport_CountEager(uint16 wantedTiles, uint16 copiedTiles)
{
	s_eagerRows++;
	s_eagerTiles += wantedTiles;
	s_eagerTilesCopied += copiedTiles;
}

void Viewport_EagerReport(void)
{
	if (s_eagerRows == 0) return;
	Warning("viewport rows: %u copied, wanted %u, copied %u (%u%% eager)\n",
		(unsigned)s_eagerRows, (unsigned)s_eagerTiles, (unsigned)s_eagerTilesCopied,
		(unsigned)(s_eagerTiles == 0 ? 100 : (s_eagerTilesCopied - s_eagerTiles) * 100 / s_eagerTiles));
	s_eagerRows = 0;
	s_eagerTiles = 0;
	s_eagerTilesCopied = 0;
}
#else
#define Viewport_CountEager(a,b) do { (void)(a); (void)(b); } while (0)
#endif

#ifdef TOS
/* Placement tint state: the footprint last drawn, in viewport pixels. */
static bool s_placeTintShown, s_placeTintInvalid;
static int16 s_placeTintX, s_placeTintY, s_placeTintW, s_placeTintH;

static void GUI_Widget_Viewport_PlacementDirty(int16 x, int16 y, int16 w, int16 h)
{
	int16 col, row;

	for (row = (y - 40) >> 4; row < (y - 40 + h) >> 4; row++) {
		if (row < 0 || row >= 10) continue;
		for (col = x >> 4; col < (x + w) >> 4; col++) {
			if (col < 0 || col >= g_viewportColumns) continue;
			Map_Update((g_viewportPosition + Tile_PackXY(col, row)) & 0xFFF, 0, true);
		}
	}
}

/* Tile cursor (tile_cursor=1): the pointer is hidden over the battlefield and
 * the tile under it carries a frame, drawn like the placement tint. */
static bool s_tileCursorShown, s_tileCursorOwns;
static VideoAtariTileCursorShape s_tileCursorShape;
static uint16 s_tileCursorCol, s_tileCursorRow, s_tileCursorViewport;

static void GUI_Widget_Viewport_TileCursorPrepare(bool placing)
{
	bool show = false;
	bool scroll = g_cursorSpriteID >= 1 && g_cursorSpriteID <= 4;
	VideoAtariTileCursorShape shape = TILE_CURSOR_NORMAL;
	uint16 col = 0, row = 0;

	/* Ownership outlives the frame so hysteresis cannot revive a classic arrow. */
	bool radar = VIEWPORT_OVER_RADAR(g_mouseX, g_mouseY);

	if ((g_tileCursor != 0 || radar) && !placing && g_mouseDisabled == 0) {
		Video_Atari_PlacementCursor(true);
		s_tileCursorOwns = true;
	} else if (s_tileCursorOwns) {
		if (!placing) Video_Atari_PlacementCursor(false);
		s_tileCursorOwns = false;
	}
	if (s_tileCursorOwns && !radar && g_mouseX <= VIEWPORT_PIXEL_WIDTH + 10 && g_mouseY >= 24 && g_mouseY < 200 &&
	    (scroll || (g_mouseX < VIEWPORT_PIXEL_WIDTH && g_mouseY >= 40))) {
		show = true;
		col = min(g_mouseX >> 4, g_viewportColumns - 1);
		row = g_mouseY < 40 ? 0 : (g_mouseY - 40) >> 4;
		switch (g_cursorSpriteID) {
			case 1: shape = TILE_CURSOR_SCROLL_UP; row = 0; break;
			case 2: shape = TILE_CURSOR_SCROLL_RIGHT; col = g_viewportColumns - 1; break;
			case 3: shape = TILE_CURSOR_SCROLL_DOWN; row = 9; break;
			case 4: shape = TILE_CURSOR_SCROLL_LEFT; col = 0; break;
			case 5: shape = TILE_CURSOR_TARGET; break;
			default: break;
		}
	}
	if (s_tileCursorShown && s_tileCursorViewport != g_viewportPosition) {
		/* Scrolling moved the old frame's pixels with the map. */
		int16 dx = (int16)Tile_GetPackedX(s_tileCursorViewport) - (int16)Tile_GetPackedX(g_viewportPosition);
		int16 dy = (int16)Tile_GetPackedY(s_tileCursorViewport) - (int16)Tile_GetPackedY(g_viewportPosition);
		GUI_Widget_Viewport_PlacementDirty((int16)((s_tileCursorCol + dx) << 4),
		    (int16)(((s_tileCursorRow + dy) << 4) + 40), 16, 16);
	} else if (show == s_tileCursorShown &&
	           (!show || (col == s_tileCursorCol && row == s_tileCursorRow && shape == s_tileCursorShape))) {
		return;
	}
	if (s_tileCursorShown) GUI_Widget_Viewport_PlacementDirty((int16)(s_tileCursorCol << 4), (int16)((s_tileCursorRow << 4) + 40), 16, 16);
	if (show) GUI_Widget_Viewport_PlacementDirty((int16)(col << 4), (int16)((row << 4) + 40), 16, 16);
	s_tileCursorShown = show;
	s_tileCursorCol = col;
	s_tileCursorRow = row;
	s_tileCursorShape = shape;
	s_tileCursorViewport = g_viewportPosition;
}

bool GUI_Widget_Viewport_TileCursorActive(void)
{
	return s_tileCursorOwns;
}

void GUI_Widget_Viewport_ReleaseCursor(void)
{
	/* A modal can preserve the battlefield page instead of repainting it. */
	if (s_tileCursorShown)
		GUI_Widget_Viewport_PlacementDirty((int16)(s_tileCursorCol << 4),
		    (int16)((s_tileCursorRow << 4) + 40), 16, 16);
	s_tileCursorOwns = s_tileCursorShown = false;
	s_radarMode = RADAR_UNARMED;
	Video_Atari_PlacementHide();
}

/* Runs before the dirty scan so old and new footprints get repaired. */
static bool GUI_Widget_Viewport_PlacementPrepare(void)
{
	bool show = g_selectionType == SELECTIONTYPE_PLACE;
	int16 x = ((int16)Tile_GetPackedX(g_selectionRectanglePosition) - (int16)Tile_GetPackedX(g_minimapPosition)) * 16;
	int16 y = ((int16)Tile_GetPackedY(g_selectionRectanglePosition) - (int16)Tile_GetPackedY(g_minimapPosition)) * 16 + 40;
	int16 w = (int16)g_selectionWidth * 16, h = (int16)g_selectionHeight * 16;
	bool invalid = g_selectionState == 0;

	if (show) Video_Atari_PlacementCursor(true);
	if (show == s_placeTintShown &&
	    (!show || (x == s_placeTintX && y == s_placeTintY && w == s_placeTintW &&
	               h == s_placeTintH && invalid == s_placeTintInvalid))) return show;
	if (s_placeTintShown) GUI_Widget_Viewport_PlacementDirty(s_placeTintX, s_placeTintY, s_placeTintW, s_placeTintH);
	if (show) GUI_Widget_Viewport_PlacementDirty(x, y, w, h);
	s_placeTintShown = show;
	s_placeTintX = x; s_placeTintY = y; s_placeTintW = w; s_placeTintH = h;
	s_placeTintInvalid = invalid;
	if (!show) Video_Atari_PlacementCursor(false);
	return show;
}

static void GUI_Widget_Viewport_AddRipple(ViewportRipple *stamps, uint16 *count,
                                          uint16 spriteID, tile32 position, bool worm)
{
	uint16 x, y, width, height;
	int16 left, top;

	if ((position.x == 0 && position.y == 0) || !Map_IsPositionInViewport(position, &x, &y)) return;
	if (GUI_ViewportSpriteOpacity(spriteID, &width, &height) == NULL) return;
	left = (int16)x + (g_widgetProperties[2].xBase << 3) - width / 2;
	top = (int16)y + g_widgetProperties[2].yBase - height / 2;
	if (left >= VIEWPORT_PIXEL_WIDTH || top >= 200 || left + width <= 0 || top + height <= 40) return;
	assert(*count < lengthof(s_viewportRipples));
	stamps[(*count)++] = (ViewportRipple){left, top, spriteID, worm};
}

static void GUI_Widget_Viewport_DirtyRipples(const ViewportRipple *stamps, uint16 count)
{
	uint16 i;

	for (i = 0; i < count; i++) {
		uint16 width, height;
		const ViewportRipple *stamp = &stamps[i];
		int16 x = stamp->x, y = stamp->y;

		if (GUI_ViewportSpriteOpacity(stamp->spriteID, &width, &height) == NULL) continue;
		GUI_Widget_Viewport_PlacementDirty(x & ~15, ((y - 40) & ~15) + 40,
		    ((x + width + 15) & ~15) - (x & ~15),
		    ((y - 40 + height + 15) & ~15) - ((y - 40) & ~15));
	}
}

static void GUI_Widget_Viewport_PrepareRipples(bool forceRedraw)
{
	ViewportRipple stamps[lengthof(s_viewportRipples)];
	const UnitInfo *worm = &g_table_unitInfo[UNIT_SANDWORM];
	const UnitInfo *sonic = &g_table_unitInfo[UNIT_SONIC_BLAST];
	uint16 i, count = 0;

	for (i = worm->indexStart; i <= worm->indexEnd; i++) {
		Unit *u = Unit_Get_ByIndex(i);
		if (!u->o.flags.s.used || u->o.type != UNIT_SANDWORM ||
		    (u->o.flags.s.isNotOnMap && g_validateStrictIfZero == 0)) continue;
		if (!g_map[Unit_PackedTile(u)].isUnveiled && !g_debugScenario) continue;
		GUI_Widget_Viewport_AddRipple(stamps, &count, worm->groundSpriteID, u->o.position, true);
		GUI_Widget_Viewport_AddRipple(stamps, &count, worm->groundSpriteID, u->targetLast, true);
		GUI_Widget_Viewport_AddRipple(stamps, &count, worm->groundSpriteID, u->targetPreLast, true);
	}
	for (i = sonic->indexStart; i <= sonic->indexEnd; i++) {
		Unit *u = Unit_Get_ByIndex(i);
		int flags;
		uint16 spriteID;
		if (!u->o.flags.s.used || u->o.flags.s.isNotOnMap || u->o.type != UNIT_SONIC_BLAST) continue;
		if (!g_map[Unit_PackedTile(u)].isUnveiled && !g_debugScenario) continue;
		spriteID = GUI_Widget_Viewport_AirSprite(u, &flags);
		GUI_Widget_Viewport_AddRipple(stamps, &count, spriteID, u->o.position, false);
	}
	if (!forceRedraw) {
		int16 dx = (Tile_GetPackedX(s_viewportRipplePosition) - Tile_GetPackedX(g_viewportPosition)) * 16;
		int16 dy = (Tile_GetPackedY(s_viewportRipplePosition) - Tile_GetPackedY(g_viewportPosition)) * 16;
		for (i = 0; i < s_viewportRippleCount; i++) {
			s_viewportRipples[i].x += dx;
			s_viewportRipples[i].y += dy;
		}
		if (s_viewportRippleCount != count || memcmp(s_viewportRipples, stamps, count * sizeof(*stamps)) != 0) {
			GUI_Widget_Viewport_DirtyRipples(s_viewportRipples, s_viewportRippleCount);
			GUI_Widget_Viewport_DirtyRipples(stamps, count);
		}
	}
	memcpy(s_viewportRipples, stamps, count * sizeof(*stamps));
	s_viewportRippleCount = count;
	s_viewportRipplePosition = g_viewportPosition;
}
#endif

/**
 * Redraw parts of the viewport that require redrawing.
 *
 * @param forceRedraw If true, dirty flags are ignored, and everything is drawn.
 * @param hasScrolled Viewport position has changed
 * @param scrollResult Remaining repaint work when hasScrolled is true.
 * @param drawToMainScreen True if and only if we are drawing to the main screen and not some buffer screen.
 */
void GUI_Widget_Viewport_Draw(bool forceRedraw, bool hasScrolled, GFX_ViewportScrollResult scrollResult, bool drawToMainScreen)
{
	uint8 paletteHouse[16] = {0};    /*!< Used for palette manipulation to get housed coloured units etc. */
	const uint16 fullyFoggedTileID = g_iconMap[g_iconMap[ICM_ICONGROUP_FOG_OF_WAR] + 15];
	uint16 x;
	uint16 y;
	uint16 i;
	uint16 curPos;
	bool updateDisplay;
	bool trackCopyDamage = true;
	Screen oldScreenID;
	uint16 oldWidgetID;
	static int16 minX[10];
	static int16 maxX[10];
#ifdef TOS
	bool planarViewport = Video_Atari_CursorDirect();
	assert(!planarViewport || (!drawToMainScreen && GFX_PlanarTilesReady() && GUI_ViewportSpriteCacheReady()));
	trackCopyDamage = !planarViewport;
#endif
	if ((hasScrolled && scrollResult == GFX_VIEWPORT_SCROLL_REDRAW)
#ifdef TOS
	    || planarViewport != s_viewportWasPlanar
#endif
	   ) {
		forceRedraw = true;
		g_selectionRectangleNeedRepaint = true;
	}

#ifndef TOS
	PoolFindStruct find;
#endif

	updateDisplay = forceRedraw;

	if (trackCopyDamage) {
		memset(minX, 0xF, sizeof(minX));
		memset(maxX, 0, sizeof(maxX));
	}

#ifdef TOS
	oldScreenID = GFX_Screen_SetActive(planarViewport ? SCREEN_0 : SCREEN_1);
	GUI_SetViewportPlanar(planarViewport);
#else
	oldScreenID = GFX_Screen_SetActive(SCREEN_1);
#endif

	oldWidgetID = Widget_SetCurrentWidget(2);

#ifdef TOS
#ifndef ATARI_ST_ONLY
	s_viewportRepairActive = planarViewport;
#endif
	if (planarViewport) {
		Map_SetViewportDamagePosition(g_viewportPosition);
		GUI_Widget_Viewport_PrepareRipples(forceRedraw);
		GUI_Widget_Viewport_PrepareSelection();
		GUI_Widget_Viewport_TileCursorPrepare(GUI_Widget_Viewport_PlacementPrepare());
		GFX_PrepareViewportProtection(forceRedraw);
		Video_Atari_BeginViewportProtection(s_tileCursorShown,
		    s_tileCursorCol, s_tileCursorRow, s_tileCursorShape);
	}
#endif
	if (g_dirtyViewportCount != 0 || forceRedraw) {
#ifdef TOS
		if (planarViewport) {
			if (forceRedraw) {
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_DIRECT_TERRAIN) && defined(ATARI_EXPERIMENT_UNGUARDED_TERRAIN)
				GFX_InvalidateDirectTerrainPixels();
#endif
				for (y = 0; y < 10; y++) {
					g_viewportTerrainDamage[y] = VIEWPORT_COLUMN_BITS;
					g_viewportCandidateDamage[y + 1] |= VIEWPORT_COLUMN_BITS << 1;
				}
			} else if (GUI_Widget_Viewport_PrepareRows()) {
				updateDisplay = true;
			}
		}
#ifndef ATARI_ST_ONLY
		else
#endif
#endif
#ifndef ATARI_ST_ONLY
		for (y = 0; y < 10; y++) {
			uint16 top = (y << 4) + 0x28;	/* 40 */
			for (x = 0; x < (drawToMainScreen ? 15 : 16); x++) {
				Tile *t;
				uint16 left;
				bool viewportDirty;

				curPos = g_viewportPosition + Tile_PackXY(x, y);

				viewportDirty = x < 15 && !forceRedraw && BitArray_Test(g_dirtyViewport, curPos);
				if (viewportDirty) {
					if (maxX[y] < x) maxX[y] = x;
					if (minX[y] > x) minX[y] = x;
					updateDisplay = true;
				}

				if (!BitArray_Test(g_dirtyMinimap, curPos) && !forceRedraw) continue;

				BitArray_Set(g_dirtyViewport, curPos);

				if (x < 15) {
					updateDisplay = true;
					if (maxX[y] < x) maxX[y] = x;
					if (minX[y] > x) minX[y] = x;
				}

				t = &g_map[curPos];
				left = x << 4;

				if (!g_debugScenario &&
				    (t->overlayTileID == g_veiledTileID || t->overlayTileID == fullyFoggedTileID)) {
					GUI_DrawFilledRectangle(left, top, left + 15, top + 15, 12);
					continue;
				}

				GFX_DrawTile(t->groundTileID, left, top, t->houseID);

				if (t->overlayTileID != 0 && !g_debugScenario) {
					GFX_DrawTile(t->overlayTileID, left, top, t->houseID);
				}
			}
		}
#endif
		g_dirtyViewportCount = 0;
	}

#ifdef TOS
	#ifdef VIEWPORT_DEBUG_DAMAGE
	GUI_Widget_Viewport_DebugBegin(planarViewport);
	#endif
	if (planarViewport
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_DIRECT_TERRAIN)
	    && !g_videoDisplayListActive
#endif
	   ) Video_Atari_DisplayListBegin();
	GUI_Widget_Viewport_BeginSpriteDamage(planarViewport && !forceRedraw && !hasScrolled);
#ifdef ATARI_ST_ONLY
	/* Snapshot sprite damage before the terrain pass consumes it. */
#if defined(ATARI_EXPERIMENT_DIRECT_TERRAIN)
	if (planarViewport && (forceRedraw || g_viewportDeferredTerrainPending)) {
		GUI_Widget_Viewport_RepairTiles();
		g_viewportDeferredTerrainPending = false;
	}
#else
	if (planarViewport && updateDisplay)
		GUI_Widget_Viewport_RepairTiles();
#endif
#endif
#endif

	/* Draw Sandworm */
#ifdef TOS
	for (i = g_table_unitInfo[UNIT_SANDWORM].indexStart; i <= g_table_unitInfo[UNIT_SANDWORM].indexEnd; i++) {
#else
	find.type    = UNIT_SANDWORM;
	find.index   = 0xFFFF;
	find.houseID = HOUSE_INVALID;

	while (true) {
#endif
		Unit *u;

#ifdef TOS
		u = Unit_Get_ByIndex(i);
		if (!u->o.flags.s.used || u->o.type != UNIT_SANDWORM) continue;
		if (u->o.flags.s.isNotOnMap && g_validateStrictIfZero == 0) continue;
#else
		u = Unit_Find(&find);

		if (u == NULL) break;
#endif

#ifdef TOS
		s_viewportSpriteNeedsRedraw = u->o.flags.s.isDirty || forceRedraw;
		if (!s_viewportSpriteNeedsRedraw && (!planarViewport || u != g_unitSelected)) continue;
#else
		if (!u->o.flags.s.isDirty && !forceRedraw) continue;
#endif
		u->o.flags.s.isDirty = false;

		if (!g_map[Tile_PackTile(u->o.position)].isUnveiled && !g_debugScenario) continue;

#ifdef TOS
		if (!planarViewport)
#endif
		{
			uint16 id = g_table_unitInfo[u->o.type].groundSpriteID;
			const tile32 positions[] = {u->o.position, u->targetLast, u->targetPreLast};
			uint16 j;
			for (j = 0; j < lengthof(positions); j++) {
				if (Map_IsPositionInViewport(positions[j], &x, &y))
					GUI_DrawViewportSprite(id, GUI_SPRITE_COLOUR_EMBEDDED, x, y,
					    DRAWSPRITE_FLAG_BLUR | DRAWSPRITE_FLAG_WIDGETPOS | DRAWSPRITE_FLAG_CENTER, NULL, NULL);
			}
		}
		if (u == g_unitSelected && Map_IsPositionInViewport(u->o.position, &x, &y)) {
			GUI_DrawViewportSprite(6, GUI_SPRITE_COLOUR_EMBEDDED, x, y,
			    DRAWSPRITE_FLAG_WIDGETPOS | DRAWSPRITE_FLAG_CENTER, NULL, NULL);
		}
	}

	if (g_unitSelected == NULL && (g_selectionRectangleNeedRepaint || hasScrolled)
#ifdef TOS
	    && !(planarViewport && (g_selectionType == SELECTIONTYPE_PLACE || s_viewportSelectionActive))
#endif
	    && (Structure_Get_ByPackedTile(g_selectionRectanglePosition) != NULL || g_selectionType == SELECTIONTYPE_PLACE || g_debugScenario)
	   ) {
		uint16 x1 = (Tile_GetPackedX(g_selectionRectanglePosition) - Tile_GetPackedX(g_minimapPosition)) << 4;
		uint16 y1 = ((Tile_GetPackedY(g_selectionRectanglePosition) - Tile_GetPackedY(g_minimapPosition)) << 4) + 0x28;
		uint16 x2 = x1 + (g_selectionWidth << 4) - 1;
		uint16 y2 = y1 + (g_selectionHeight << 4) - 1;

		GUI_SetClippingArea(0, 40, VIEWPORT_PIXEL_WIDTH - 1, SCREEN_HEIGHT - 1);
#if defined(TOS) && !defined(ATARI_ST_ONLY)
		GUI_Widget_Viewport_RepairTiles((int16)x1, (int16)y1, (int16)(x2 + 1), (int16)(y2 + 1));
#endif
		GUI_DrawWiredRectangle(x1, y1, x2, y2, 0xFF);
#ifdef TOS
		if (s_viewportSpriteFilterActive) {
			GUI_Widget_Viewport_SpriteDamageRect((int16)x1, (int16)y1, (int16)(x2 + 1), (int16)(y2 + 1), true);
		}
#endif

		if (g_selectionState == 0 && g_selectionType == SELECTIONTYPE_PLACE) {
			GUI_DrawLine(x1, y1, x2, y2, 0xFF);
			GUI_DrawLine(x2, y1, x1, y2, 0xFF);
		}

		GUI_SetClippingArea(0, 0, SCREEN_WIDTH - 1, SCREEN_HEIGHT - 1);

		g_selectionRectangleNeedRepaint = false;
	}

	/* Draw ground units */
	if (g_dirtyUnitCount != 0 || forceRedraw || updateDisplay) {
#ifdef TOS
		/* Only house.c/load.c change it, never during a draw. */
		const bool strictIfZero = (g_validateStrictIfZero == 0);

		for (i = 0; i < g_unitFindCount; i++) {
#else
		find.type    = 0xFFFF;
		find.index   = 0xFFFF;
		find.houseID = HOUSE_INVALID;
		while (true) {
#endif
			Unit *u;
			uint16 packed;
			uint16 index;
			int spriteFlags;
			GUI_SpriteLayers layers;
			uint8 bodyHouse;

#ifdef TOS
			u = g_unitFindArray[i];
			if (strictIfZero && u->o.flags.s.isNotOnMap) continue;
#else
			u = Unit_Find(&find);
			if (u == NULL) break;
#endif

			if (u->o.index < 20 || u->o.index > 101) continue;

			packed = Unit_PackedTile(u);
			VIEWPORT_CHECK_PACKED(u);

			if ((!u->o.flags.s.isDirty || u->o.flags.s.isNotOnMap) && !forceRedraw && !Viewport_DirtyBitSet(packed, planarViewport)) continue;
#ifdef TOS
			s_viewportSpriteNeedsRedraw = u->o.flags.s.isDirty || forceRedraw;
#endif
			u->o.flags.s.isDirty = false;

			if (!g_map[packed].isUnveiled && !g_debugScenario) continue;

			if (!Map_IsPositionInViewport(u->o.position, &x, &y)) continue;

			x += g_table_tilediff[0][u->wobbleIndex].x;
			y += g_table_tilediff[0][u->wobbleIndex].y;

#ifdef TOS
			bool boundsReady = u->o.type != UNIT_HARVESTER && u->viewportBoundsWidth != 0;
			if (boundsReady && !s_viewportSpriteNeedsRedraw &&
			    GUI_Widget_Viewport_UnitDamageFree(u, x, y)) continue;
#endif
			spriteFlags = 0;
			layers.count = 0;
			index = GUI_Widget_Viewport_GroundSprites(u, &spriteFlags, &layers, UNIT_SPRITE_ALL);
#ifdef TOS
			if (!boundsReady) {
				GUI_Widget_Viewport_UpdateUnitBounds(u, index, spriteFlags, &layers);
				if (u->viewportBoundsWidth == 0) continue;
				if (!s_viewportSpriteNeedsRedraw &&
				    GUI_Widget_Viewport_UnitDamageFree(u, x, y)) continue;
			}
#endif

			bodyHouse = (u->deviated != 0) ? u->deviatedHouse : Unit_GetHouseID(u);
			int paletteFlags = GUI_Widget_Viewport_HousePaletteFlags(index, bodyHouse, paletteHouse);
			if (paletteFlags != 0) {
				spriteFlags |= paletteFlags;
			} else {
				bodyHouse = GUI_SPRITE_COLOUR_EMBEDDED;
			}

			if (spriteFlags & DRAWSPRITE_FLAG_PAL) {
				GUI_DrawViewportSprite(index, bodyHouse, x, y, spriteFlags, &layers, u,
				               paletteHouse, g_paletteMapping2, 1);
			} else {
				GUI_DrawViewportSprite(index, bodyHouse, x, y, spriteFlags, &layers, u,
				               g_paletteMapping2, 1);
			}
		}

		g_dirtyUnitCount = 0;
	}

	/* draw explosions */
	{
	Explosion *explosions = Explosion_Get_ByIndex(0);

	for (i = 0; i < g_explosionHigh; i++) {
		Explosion *e = explosions + i;

		/* Inactive slots are by far the common case, so reject them before
		 * doing any work. Tile_PackTile() and the BitArray_Test() below used
		 * to run for all EXPLOSION_MAX slots every frame, which cost ~34% of
		 * this function. Marking isDirty on a slot with no commands is dead
		 * anyway: Explosion_Create() clears isDirty when it claims a slot. */
		if (e->commands == NULL) continue;

		curPos = Tile_PackTile(e->position);

#ifdef TOS
		s_viewportSpriteNeedsRedraw = e->isDirty || forceRedraw;
#endif
		if (Viewport_DirtyBitSet(curPos, planarViewport)) e->isDirty = true;

		if (!e->isDirty && !forceRedraw) continue;
		if (e->spriteID == 0) continue;

		e->isDirty = false;

		if (!g_map[curPos].isUnveiled && !g_debugScenario) continue;
		if (!Map_IsPositionInViewport(e->position, &x, &y)) continue;

		GUI_DrawViewportSprite(e->spriteID, GUI_SPRITE_COLOUR_EMBEDDED, x, y,
		    DRAWSPRITE_FLAG_WIDGETPOS | DRAWSPRITE_FLAG_CENTER, NULL, NULL);
	}
	}

#if defined(TOS) && !defined(ATARI_ST_ONLY)
	if (updateDisplay) GUI_Widget_Viewport_RepairTiles(0, 40, VIEWPORT_PIXEL_WIDTH, 200);
	s_viewportRepairActive = false;
#endif
	/* draw air units */
	if (g_dirtyAirUnitCount != 0 || forceRedraw || updateDisplay
	   ) {
#ifdef TOS
		/* Air slots are 0-15: walk them directly, highest first, so that
		 * missiles and bullets (12-15) are drawn below aircraft (0-10). */
		int16 airSlot;

		for (airSlot = 15; airSlot >= 0; airSlot--) {
#else
		find.type    = 0xFFFF;
		find.index   = 0xFFFF;
		find.houseID = HOUSE_INVALID;

		while (true) {
#endif
			Unit *u;
			UnitInfo *ui;
			uint16 index;
			int spriteFlags;

#ifdef TOS
			u = &g_unitArray[airSlot];
			if (!u->o.flags.s.used || u->o.flags.s.isNotOnMap) continue;
			if (planarViewport && u->o.type == UNIT_SONIC_BLAST) {
				u->o.flags.s.isDirty = false;
				continue;
			}
#else
			u = Unit_Find(&find);

			if (u == NULL) break;

			if (u->o.index > 15) continue;
#endif

			curPos = Unit_PackedTile(u);
			VIEWPORT_CHECK_PACKED(u);

#ifdef TOS
			if (!u->o.flags.s.isDirty && !forceRedraw && !Viewport_DirtyBitSet(curPos, planarViewport)) continue;
#else
			if ((!u->o.flags.s.isDirty || u->o.flags.s.isNotOnMap) && !forceRedraw && !BitArray_Test(g_dirtyViewport, curPos)) continue;
#endif
#ifdef TOS
			s_viewportSpriteNeedsRedraw = u->o.flags.s.isDirty || forceRedraw;
#endif
			u->o.flags.s.isDirty = false;

			if (!g_map[curPos].isUnveiled && !g_debugScenario) continue;

			ui = &g_table_unitInfo[u->o.type];

			if (!Map_IsPositionInViewport(u->o.position, &x, &y)) continue;

			index = GUI_Widget_Viewport_AirSprite(u, &spriteFlags);

			if (ui->o.flags.hasShadow
#ifdef TOS
			    && !planarViewport
#endif
			   ) {
				GUI_DrawViewportSprite(index, GUI_SPRITE_COLOUR_EMBEDDED, x + 1, y + 3,
				    (spriteFlags & ~DRAWSPRITE_FLAG_PAL) | DRAWSPRITE_FLAG_REMAP | DRAWSPRITE_FLAG_BLUR,
				    NULL, NULL, g_paletteMapping1, 1);
			}
			if (ui->o.flags.blurTile) spriteFlags |= DRAWSPRITE_FLAG_BLUR;

			int paletteFlags = GUI_Widget_Viewport_HousePaletteFlags(index, Unit_GetHouseID(u), paletteHouse);
			if (paletteFlags != 0) {
				GUI_DrawViewportSprite(index, Unit_GetHouseID(u), x, y, spriteFlags | paletteFlags,
				    NULL, NULL, paletteHouse);
			} else {
				GUI_DrawViewportSprite(index, GUI_SPRITE_COLOUR_EMBEDDED, x, y, spriteFlags, NULL, NULL);
			}
		}

		g_dirtyAirUnitCount = 0;
	}

#ifdef TOS
	if (planarViewport && s_placeTintShown &&
	    GUI_Widget_Viewport_SpriteDamageRect(s_placeTintX, s_placeTintY, s_placeTintX + s_placeTintW,
	                                         s_placeTintY + s_placeTintH, !s_viewportSpriteFilterActive)) {
		Video_Atari_PlacementTint(s_placeTintX, s_placeTintY, s_placeTintW, s_placeTintH, s_placeTintInvalid);
	}
	#ifdef VIEWPORT_DEBUG_DAMAGE
	GUI_Widget_Viewport_DebugEnd();
	#endif
	if (planarViewport && s_tileCursorShown &&
	    GUI_Widget_Viewport_SpriteDamageRect((int16)(s_tileCursorCol << 4), (int16)((s_tileCursorRow << 4) + 40),
	                                         (int16)((s_tileCursorCol << 4) + 16), (int16)((s_tileCursorRow << 4) + 56),
	                                         !s_viewportSpriteFilterActive)) {
		if (g_videoDisplayListActive && g_videoTileCursorTail != NULL) {
			Video_Atari_DisplayListCheck(VIDEO_ATARI_DISPLAY_CURSOR_BYTES);
			Video_Atari_QueueTileCursor();
		} else {
			Video_Atari_TileCursorFrame(s_tileCursorCol, s_tileCursorRow, s_tileCursorShape);
		}
	}
	s_viewportSpriteFilterActive = false;
	Video_Atari_EndViewportProtection();
	if (planarViewport) {
		if ((g_viewportMessageCounter & 1) != 0 && g_viewportMessageText != NULL) {
			GUI_DrawText_Planar(g_viewportMessageText, 112, 139, 15, 0, 0x132);
		}
		Video_Atari_DisplayListEnd();
#if defined(ATARI_ST_ONLY) && defined(ATARI_EXPERIMENT_DIRECT_TERRAIN)
		memset(g_viewportDirectDamage, 0, sizeof(g_viewportDirectDamage));
#endif
	}
#endif
	if (updateDisplay) {
#ifdef TOS
		if (planarViewport) {
#ifdef ATARI_ST_ONLY
			Map_ClearViewportCandidates();
#else
			Map_ClearViewportDamage();
#endif
		}
		else
#endif
		{
			memset(g_dirtyMinimap,  0, sizeof(g_dirtyMinimap));
			memset(g_dirtyViewport, 0, sizeof(g_dirtyViewport));
		}
	}

	if (g_changedTilesCount != 0
#ifdef TOS
	    && GUI_Widget_Viewport_MinimapUpdateDue()
#endif
	   ) {
		bool init = false;
		bool update = false;
		uint16 minY = 0xffff;
		uint16 maxY = 0;
		uint16 tileCount = g_changedTilesCount;
		Screen oldScreenID2 = SCREEN_1;
#ifdef TOS
		bool scanPending = Video_Atari_CursorDirect() && tileCount == lengthof(g_changedTiles);

		if (scanPending) tileCount = 4096;
#endif
		for (i = 0; i < tileCount; i++) {
#ifdef TOS
			if (scanPending) {
				if (!BitArray_Test(g_changedTilesMap, i)) continue;
				curPos = i;
			} else
#endif
			curPos = g_changedTiles[i];
			BitArray_Clear(g_changedTilesMap, curPos);

			if (!init) {
				init = true;

#ifdef TOS
				if (planarViewport) Minimap_UpdatePalette();
				else
#endif
				{
					oldScreenID2 = GFX_Screen_SetActive(SCREEN_1);
					GUI_Mouse_Hide_InWidget(3);
				}
			}

			if (GUI_Widget_Viewport_DrawTile(curPos))
			{
#ifdef TOS
				if (planarViewport) continue;
#endif
				y = Tile_GetPackedY(curPos) - g_mapInfos[g_scenario.mapScale].minY; /* +136 */
				y *= (g_scenario.mapScale + 1);
				if (y > maxY) maxY = y;
				if (y < minY) minY = y;
			}

#ifdef TOS
			if (!planarViewport)
#endif
			if (!update && BitArray_Test(g_displayedMinimap, curPos)) update = true;
		}

#ifdef TOS
		if (!planarViewport)
#endif
		if (update) Map_UpdateMinimapPosition(g_minimapPosition, true);

		if (init) {
#ifdef TOS
			if (planarViewport) {
				GUI_Widget_Viewport_SetMinimapOutline(g_minimapPosition);
			} else
#endif
			{
				if (hasScrolled) {	/* The white rectangle may have moved. */
					minY = 0;
					maxY = 63 - g_scenario.mapScale;
				}
				/* MiniMap : redraw only lines that changed */
				if (minY <= maxY) GUI_Screen_Copy(32, 136 + minY, 32, 136 + minY, 8, maxY + 1 + g_scenario.mapScale - minY, SCREEN_ACTIVE, SCREEN_0);

				GFX_Screen_SetActive(oldScreenID2);

				GUI_Mouse_Show_InWidget();
			}
		}

#ifdef TOS
		if (scanPending) {
			g_changedTilesCount = 0;
		} else
#endif
		if (g_changedTilesCount == lengthof(g_changedTiles)) {
			g_changedTilesCount = 0;

			for (i = 0; i < 4096; i++) {
				if (!BitArray_Test(g_changedTilesMap, i)) continue;
				g_changedTiles[g_changedTilesCount++] = i;
				if (g_changedTilesCount == lengthof(g_changedTiles)) break;
			}
		} else {
			g_changedTilesCount = 0;
		}
	}

	if ((g_viewportMessageCounter & 1) != 0 && g_viewportMessageText != NULL) {
#ifdef TOS
		if (!planarViewport) GUI_DrawText_Planar(g_viewportMessageText, 112, 139, 15, 0, 0x132);
#else
		GUI_DrawText_Wrapper(g_viewportMessageText, 112, 139, 15, 0, 0x132);
#endif
		if (trackCopyDamage) {
			minX[6] = -1;
			maxX[6] = 14;
		}
	}

	if (updateDisplay && !drawToMainScreen && trackCopyDamage) {
		if (g_viewport_fadein && Config_ViewportFadeEnabled()) {
			/* ST/STE dissolves require native planar viewport drawing
			 * with a selectable destination screen before re-enabling. */
			GUI_Mouse_Hide_InWidget(g_curWidgetIndex);

			/* ENHANCEMENT -- When fading in the game on start, you don't see the fade as it is against the already drawn screen. */
			if (g_dune2_enhanced) {
				Screen oldScreenID2 = GFX_Screen_SetActive(SCREEN_0);
				GUI_DrawFilledRectangle(g_curWidgetXBase << 3, g_curWidgetYBase, (g_curWidgetXBase + g_curWidgetWidth) << 3, g_curWidgetYBase + g_curWidgetHeight, 0);
				GFX_Screen_SetActive(oldScreenID2);
			}

			GUI_Screen_FadeIn(g_curWidgetXBase, g_curWidgetYBase, g_curWidgetXBase, g_curWidgetYBase, g_curWidgetWidth, g_curWidgetHeight, SCREEN_ACTIVE, SCREEN_0);
			GUI_Mouse_Show_InWidget();

			g_viewport_fadein = false;
		} else {
			bool init = false;

			for (i = 0; i < 10; i++) {
				uint16 width;
				uint16 height;
				int16 realMin = minX[i];
				int16 realMax = maxX[i];
				if (hasScrolled) {
					/* Legacy scrolling moved only the back buffer. */
					minX[i] = 0;
					maxX[i] = 14;
				}

				if (maxX[i] < minX[i]) continue;
				Viewport_CountEager(realMax >= realMin ? realMax - realMin + 1 : 0,
				                    maxX[i] - minX[i] + 1);

				x = minX[i] * 2;
				y = (i << 4) + 0x28;
				width  = (maxX[i] - minX[i] + 1) * 2;
				height = 16;

				if (!init) {
					GUI_Mouse_Hide_InWidget(g_curWidgetIndex);

					init = true;
				}

				GFX_Screen_SetDirtySource(DIRTY_SRC_VIEWPORT);
				GUI_Screen_Copy(x, y, x, y, width, height, SCREEN_ACTIVE, SCREEN_0);
				GFX_Screen_SetDirtySource(DIRTY_SRC_SCREENCOPY);
			}

			if (init) GUI_Mouse_Show_InWidget();
		}
	}

#ifdef TOS
	GUI_SetViewportPlanar(false);
	s_viewportWasPlanar = planarViewport;
#endif
	GFX_Screen_SetActive(oldScreenID);

	Widget_SetCurrentWidget(oldWidgetID);
}

/**
 * Draw a single tile on the screen.
 *
 * @param packed The tile to draw.
 * @param forceDraw Repaint even when the cached appearance is unchanged.
 * @return True when pixels were drawn, false when no publication is needed.
 */
#ifdef TOS
static void Minimap_Merge(uint16 *row, uint16 group, uint16 mask, uint8 pen)
{
	uint16 *dst = row + group * 4;
	uint16 plane;
	for (plane = 0; plane < 4; plane++, pen >>= 1)
		dst[plane] = (dst[plane] & ~mask) | ((pen & 1) != 0 ? mask : 0);
}

static void Minimap_Put(uint16 x, uint16 y, uint8 colour)
{
#ifdef ATARI_ST_ONLY
	static const uint16 dot[16] = {
		0x8000, 0x4000, 0x2000, 0x1000, 0x0800, 0x0400, 0x0200, 0x0100,
		0x0080, 0x0040, 0x0020, 0x0010, 0x0008, 0x0004, 0x0002, 0x0001
	};
#endif
	uint8 key = Video_Atari_GetPalettePen(colour);
	s_minimapPens[colour] = key;
	BitArray_Set(s_minimapColours, colour);
#ifdef ATARI_ST_ONLY
	Minimap_Merge(s_minimapPlanar[y], x >> 4, dot[x & 15], key);
#else
	Minimap_Merge(s_minimapPlanar[y], x >> 4, 0x8000u >> (x & 15), key);
#endif
	s_minimapDirty[y] = 1;
	s_minimapPending = true;
}

typedef enum MinimapMonoPattern {
	MINIMAP_MONO_SAND, MINIMAP_MONO_SPICE, MINIMAP_MONO_ROCK,
	MINIMAP_MONO_SHROUD, MINIMAP_MONO_OBJECT
} MinimapMonoPattern;

static void Minimap_PaintMono(uint16 x, uint16 y, uint16 size, MinimapMonoPattern pattern)
{
	/* Each word repeats a two-physical-pixel row; the two scanlines are stored separately. */
	static const uint16 whiteBits[][2] = {
		{0xffff, 0xffff}, {0x5555, 0xffff}, {0xaaaa, 0x5555},
		{0x0000, 0x5555}, {0x0000, 0x0000}
	};
	uint16 first = x >> 4, last = (x + size - 1) >> 4;
	uint16 invert = Video_Atari_MonoWhiteIsOne() ? 0 : 0xffff;
	uint16 top = whiteBits[pattern][0] ^ invert, bottom = whiteBits[pattern][1] ^ invert;

	for (uint16 group = first; group <= last; group++) {
		uint16 mask = (0xffffu >> (group == first ? x & 15 : 0)) &
		    (0xffffu << (group == last ? 15 - ((x + size - 1) & 15) : 0));
		uint16 bits[4];
		Video_Atari_MonoMaskWords(mask, bits);
		for (uint16 row = y; row < y + size; row++) {
			uint16 *dst = s_minimapPlanar[row] + group * 2;
			dst[0] = (dst[0] & ~bits[0]) | (top & bits[0]);
			dst[1] = (dst[1] & ~bits[1]) | (top & bits[1]);
			dst[8] = (dst[8] & ~bits[2]) | (bottom & bits[2]);
			dst[9] = (dst[9] & ~bits[3]) | (bottom & bits[3]);
		}
	}
	memset(s_minimapDirty + y, 1, size);
	s_minimapPending = true;
}

static bool Minimap_DrawMonoTile(uint16 packed, uint16 size, bool revealed, bool forceDraw)
{
	const MapInfo *map = &g_mapInfos[g_scenario.mapScale];
	MinimapMonoPattern pattern = MINIMAP_MONO_SHROUD;
	uint16 x = (Tile_GetPackedX(packed) - map->minX) * size;
	uint16 y = (Tile_GetPackedY(packed) - map->minY) * size;

	if (x + size > MINIMAP_SIZE || y + size > MINIMAP_SIZE) return false;
	if (revealed) {
		uint16 type = Map_GetLandscapeType(packed);
		if (type == LST_STRUCTURE || Unit_Get_ByPackedTile(packed) != NULL)
			pattern = MINIMAP_MONO_OBJECT;
		else if (type == LST_NORMAL_SAND || type == LST_ENTIRELY_DUNE || type == LST_PARTIAL_DUNE)
			pattern = MINIMAP_MONO_SAND;
		else if (type == LST_SPICE || type == LST_THICK_SPICE)
			pattern = MINIMAP_MONO_SPICE;
		else
			pattern = MINIMAP_MONO_ROCK;
	} else {
		const Structure *s = Structure_Get_ByPackedTile(packed);
		if (s != NULL && s->o.houseID == g_playerHouseID) pattern = MINIMAP_MONO_OBJECT;
	}
	if (!forceDraw && BitArray_Test(s_minimapAppearanceValid, packed) &&
	    s_minimapAppearance[packed] == pattern) return false;
	Minimap_PaintMono(x, y, size, pattern);
	s_minimapAppearance[packed] = pattern;
	BitArray_Set(s_minimapAppearanceValid, packed);
	return true;
}

static void Minimap_PrepareOutlineMasks(uint16 left, uint16 mapScale)
{
	/* At x = 0, bit 63 is the leftmost pixel. Each pair is {edge, sides}. */
	const uint16 rightBit = 64 - g_viewportColumns * (mapScale + 1);
	const bool mono = Video_Atari_Mono();
	const uint16 palette = mono ? 0 : s_minimapPalette;
	uint16 fill[4], shape, i;

	if (left == s_minimapMaskLeft && mapScale == s_minimapMaskScale &&
	    palette == s_minimapMaskPalette) return;
	s_minimapMaskLeft = left;
	s_minimapMaskScale = mapScale;
	s_minimapMaskPalette = palette;

	if (mono) {
		fill[0] = Video_Atari_MonoWhiteIsOne() ? 0xffff : 0;
	} else {
		uint8 pen = Video_Atari_GetPalettePen(15);
		for (i = 0; i < 4; i++) fill[i] = (pen & (1u << i)) ? 0xffff : 0;
	}

	for (shape = 0; shape < 2; shape++) {
		VideoAtariRadarMask *mask = &s_minimapOutlineMasks[shape];
		uint64_t coverage = (shape == 0 ? UINT64_MAX << rightBit :
		    (UINT64_C(1) << 63) | (UINT64_C(1) << rightBit)) >> left;
		uint16 group;
		for (group = 0; group < 4; group++, coverage <<= 16) {
			uint16 bits = coverage >> 48;
			if (mono) {
				uint16 expanded[4];
				Video_Atari_MonoMaskWords(bits, expanded);
				/* Solid white uses identical masks on both physical scanlines. */
				for (i = 0; i < 2; i++) {
					mask->keep[group * 2 + i] = ~expanded[i];
					mask->set[group * 2 + i] = expanded[i] & fill[0];
				}
			} else {
				for (i = 0; i < 4; i++) {
					mask->keep[group * 4 + i] = ~bits;
					mask->set[group * 4 + i] = bits & fill[i];
				}
			}
		}
	}
}

static void Minimap_MarkOutlineBand(uint16 previous, uint16 next)
{
	const MapInfo *map = &g_mapInfos[g_scenario.mapScale];
	uint16 scale = g_scenario.mapScale + 1;
	const uint16 positions[] = {previous, next};
	uint16 top = MINIMAP_SIZE, end = 0, i;

	for (i = 0; i < lengthof(positions); i++) {
		uint16 packed = positions[i], y;
		if (packed == 0xffff || !Map_IsValidPosition(packed)) continue;
		y = (Tile_GetPackedY(packed) - map->minY) * scale;
		top = min(top, y);
		end = max(end, min(MINIMAP_SIZE, y + 10 * scale));
	}
	if (top >= end) return;

	/* One wide copy costs less setup than separate runs along the borders. */
	memset(s_minimapDirty + top, 1, end - top);
	s_minimapPending = true;
}

static void Minimap_Publish(void)
{
	uint16 y = 0, top = MINIMAP_SIZE, bottom = MINIMAP_SIZE;
	uint16 scale = g_scenario.mapScale + 1;
	const MapInfo *map = &g_mapInfos[g_scenario.mapScale];
	if (s_minimapOutline != 0xffff && Map_IsValidPosition(s_minimapOutline)) {
		uint16 left = (Tile_GetPackedX(s_minimapOutline) - map->minX) * scale;
		top = (Tile_GetPackedY(s_minimapOutline) - map->minY) * scale;
		bottom = top + 10 * scale - 1;
		Minimap_PrepareOutlineMasks(left, g_scenario.mapScale);
	}
	while (y < MINIMAP_SIZE) {
		uint16 end = y;
		if (!s_minimapDirty[y]) { y++; continue; }
		do {
			s_minimapDirty[end++] = 0;
		} while (end < MINIMAP_SIZE && s_minimapDirty[end]);
		Video_Atari_PublishRadarRows(s_minimapPlanar + y, MINIMAP_X, MINIMAP_Y + y,
		    end - y, MINIMAP_Y + top, MINIMAP_Y + bottom, s_minimapOutlineMasks,
		    s_radarCursorX, MINIMAP_Y + s_radarCursorY, s_radarCursorSize);
		y = end;
	}
	s_minimapPending = false;
}
#endif

static bool GUI_Widget_Viewport_DrawTileInternal(uint16 packed, bool forceDraw)
{
	uint16 x;
	uint16 y;
	uint16 colour;
	uint16 spriteID;
	uint16 mapScale;
	bool revealed;
#ifdef TOS
	bool cacheAppearance;
	uint16 appearance;
#else
	(void)forceDraw;
#endif

	colour = 12;
	spriteID = 0xFFFF;

	if (Tile_IsOutOfMap(packed) || !Map_IsValidPosition(packed)) return false;

	mapScale = g_scenario.mapScale + 1;

	if (mapScale == 0) return false;
#ifdef TOS
	cacheAppearance = Video_Atari_CursorDirect();
	if (!cacheAppearance)
#endif
	if (BitArray_Test(g_displayedMinimap, packed)) return false;

	revealed = (g_map[packed].isUnveiled && g_playerHouse->flags.radarActivated) || g_debugScenario;
#ifdef TOS
	if (cacheAppearance) {
		if (s_minimapAppearanceScale != g_scenario.mapScale) GUI_Widget_Viewport_InvalidateMinimap();
		if (Video_Atari_Mono()) return Minimap_DrawMonoTile(packed, mapScale, revealed, forceDraw);
	}
#endif
	if (revealed) {
		uint16 type = Map_GetLandscapeType(packed);
		Unit *u;

		if (mapScale > 1) {
			spriteID = g_scenario.mapScale + g_table_landscapeInfo[type].spriteID - 1;
		} else {
			colour = g_table_landscapeInfo[type].radarColour;
		}

		if (g_table_landscapeInfo[type].radarColour == 0xFFFF) {
			if (mapScale > 1) {
				spriteID = mapScale + g_map[packed].houseID * 2 + 29;
			} else {
				colour = g_table_houseInfo[g_map[packed].houseID].minimapColor;
			}
		}

		u = Unit_Get_ByPackedTile(packed);

		if (u != NULL) {
			if (mapScale > 1) {
				if (u->o.type == UNIT_SANDWORM) {
					spriteID = mapScale + 53;
				} else {
					spriteID = mapScale + Unit_GetHouseID(u) * 2 + 29;
				}
			} else {
				if (u->o.type == UNIT_SANDWORM) {
					colour = 255;
				} else {
					colour = g_table_houseInfo[Unit_GetHouseID(u)].minimapColor;
				}
			}
		}
	} else {
		Structure *s;

		s = Structure_Get_ByPackedTile(packed);

		if (s != NULL && s->o.houseID == g_playerHouseID) {
			if (mapScale > 1) {
				spriteID = mapScale + s->o.houseID * 2 + 29;
			} else {
				colour = g_table_houseInfo[s->o.houseID].minimapColor;
			}
		} else {
			if (mapScale > 1) {
				spriteID = g_scenario.mapScale + g_table_landscapeInfo[LST_ENTIRELY_MOUNTAIN].spriteID - 1;
			} else {
				colour = 12;
			}
		}
	}

#ifdef TOS
	appearance = spriteID == 0xFFFF ? colour & 0xFF : spriteID;
	if (cacheAppearance) {
		if (appearance > 0xFF) {
			BitArray_Clear(s_minimapAppearanceValid, packed);
			cacheAppearance = false;
		} else if (!forceDraw && BitArray_Test(s_minimapAppearanceValid, packed) &&
		           s_minimapAppearance[packed] == appearance) {
			return false;
		}
	}
#endif

	x = Tile_GetPackedX(packed);
	y = Tile_GetPackedY(packed);

	x -= g_mapInfos[g_scenario.mapScale].minX;
	y -= g_mapInfos[g_scenario.mapScale].minY;

#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		if (spriteID != 0xffff) {
#ifdef ATARI_ST_ONLY
			uint16 size;
			const uint8 *rows = AtariShapes_GetRadar(spriteID, &size);
			if (rows == NULL) return false;
			x *= mapScale;
			y *= mapScale;
			if (x + size > MINIMAP_SIZE || y + size > MINIMAP_SIZE) return false;
			for (uint16 row = 0; row < size; row++, rows += 4)
				for (uint16 col = 0; col < size; col++)
					if ((rows[0] & (0x80u >> col)) != 0) Minimap_Put(x + col, y + row, rows[1 + col]);
#else
			uint16 size, mask, row, col;
			const uint8 *pixels = GUI_GetMinimapIcon(spriteID, &size, &mask);
			if (pixels == NULL) return false;
			x *= mapScale;
			y *= mapScale;
			if (x + size > MINIMAP_SIZE || y + size > MINIMAP_SIZE) return false;
			for (row = 0; row < size; row++)
				for (col = 0; col < size; col++, pixels++, mask >>= 1)
					if ((mask & 1) != 0) Minimap_Put(x + col, y + row, *pixels);
#endif
		} else {
			Minimap_Put(x, y, colour);
		}
	} else
#endif
	{
		if (spriteID != 0xFFFF) {
			x *= mapScale;
			y *= mapScale;
			GUI_DrawSprite(SCREEN_ACTIVE, g_sprites[spriteID], spriteID, GUI_SPRITE_COLOUR_EMBEDDED, x, y, 3, DRAWSPRITE_FLAG_WIDGETPOS);
		} else {
			GFX_PutPixel(x + 256, y + 136, colour & 0xFF);
		}
	}
#ifdef TOS
	if (cacheAppearance) {
		s_minimapAppearance[packed] = (uint8)appearance;
		BitArray_Set(s_minimapAppearanceValid, packed);
	}
#endif
	return true;
}

bool GUI_Widget_Viewport_DrawTile(uint16 packed)
{
	return GUI_Widget_Viewport_DrawTileInternal(packed, false);
}

/* Outline restoration must repaint even if the underlying icon is unchanged. */
bool GUI_Widget_Viewport_DrawTileForce(uint16 packed)
{
	return GUI_Widget_Viewport_DrawTileInternal(packed, true);
}

#ifdef TOS
void GUI_Widget_Viewport_CaptureMinimapRim(const uint16 *chrome)
{
	Video_Atari_CopyPlanar(s_minimapRim[0], MINIMAP_WORDS, 0, 0,
	    chrome, SCREEN_WIDTH / 4, MINIMAP_X, MINIMAP_Y, MINIMAP_SIZE, MINIMAP_SIZE);
	s_minimapRimReady = true;
}

static void Minimap_Rim(void)
{
	const MapInfo *map = &g_mapInfos[g_scenario.mapScale];
	uint16 width = map->sizeX * (g_scenario.mapScale + 1);
	uint16 height = map->sizeY * (g_scenario.mapScale + 1);
	if (!s_minimapRimReady) return;
	if (width < MINIMAP_SIZE) {
		uint16 masks[MINIMAP_SIZE / 16] = {0};
		for (uint16 x = width; x < MINIMAP_SIZE; x++)
			masks[x >> 4] |= 0x8000u >> (x & 15);
		Video_Atari_MergePlanarRows(s_minimapPlanar[0], MINIMAP_WORDS,
		    s_minimapRim[0], MINIMAP_WORDS, masks, 0, MINIMAP_SIZE / 16, height);
	}
	if (height < MINIMAP_SIZE) {
		memcpy(s_minimapPlanar[height], s_minimapRim[height],
		    (MINIMAP_SIZE - height) * sizeof(s_minimapRim[0]));
	}
}

static void Minimap_Rebuild(void)
{
	uint16 i;
	GUI_Widget_Viewport_InvalidateMinimap();
	memset(s_minimapColours, 0, sizeof(s_minimapColours));
	s_minimapPalette = Video_Atari_GetPaletteGeneration();
	if (Video_Atari_Mono()) {
		memset(s_minimapPlanar, Video_Atari_MonoWhiteIsOne() ? 0 : 0xff, sizeof(s_minimapPlanar));
	} else {
		uint8 pen = Video_Atari_GetPalettePen(0);
		BitArray_Set(s_minimapColours, 0);
		s_minimapPens[0] = pen;
		for (uint16 y = 0; y < MINIMAP_SIZE; y++)
			for (uint16 g = 0; g < 4; g++) Minimap_Merge(s_minimapPlanar[y], g, 0xffff, pen);
	}
	for (i = 0; i < 4096; i++) GUI_Widget_Viewport_DrawTileForce(i);
	Minimap_Rim();
	s_minimapReady = true;
}

static void Minimap_UpdatePalette(void)
{
	uint16 generation = Video_Atari_GetPaletteGeneration(), i;
	if (!s_minimapReady || s_minimapPalette == generation) return;
	s_minimapPalette = generation;
	if (Video_Atari_Mono()) return;
	for (i = 0; i < 256; i++) {
		if (BitArray_Test(s_minimapColours, i) && s_minimapPens[i] != Video_Atari_GetPalettePen(i)) {
			Minimap_Rebuild();
			memset(s_minimapDirty, 1, sizeof(s_minimapDirty));
			s_minimapPending = true;
			return;
		}
	}
	Minimap_MarkOutlineBand(s_minimapOutline, s_minimapOutline);
}

void GUI_Widget_Viewport_SetMinimapOutline(uint16 packed)
{
	if (!s_minimapReady) return;
	if (!s_minimapPending && s_minimapOutline == packed &&
	    s_minimapPalette == Video_Atari_GetPaletteGeneration()) return;
	Minimap_UpdatePalette();
	if (packed != s_minimapOutline) {
		Minimap_MarkOutlineBand(s_minimapOutline, packed);
		s_minimapOutline = packed;
	}
	if (s_minimapPending) Minimap_Publish();
}

void GUI_Widget_Viewport_FinishRadar(void)
{
	uint16 x = 0, y = 0, size = 0;
	bool hover = g_mouseDisabled == 0 && VIEWPORT_OVER_RADAR(g_mouseX, g_mouseY);
	bool placing = g_selectionType == SELECTIONTYPE_PLACE;

	if (!hover || placing) s_radarMode = RADAR_UNARMED;
	if (!s_minimapReady) return;
	if (hover && (VIEWPORT_WIDE || !placing)) {
		if (VIEWPORT_WIDE && s_radarMode == RADAR_UNARMED) {
			size = 16;
			x = (g_mouseX - MINIMAP_X) & ~15;
			y = (g_mouseY - MINIMAP_Y) & ~15;
		} else {
			const MapInfo *map = &g_mapInfos[g_scenario.mapScale];
			uint16 packed = Viewport_RadarTile(g_mouseX, g_mouseY);
			size = g_scenario.mapScale + 1;
			x = (Tile_GetPackedX(packed) - map->minX) * size;
			y = (Tile_GetPackedY(packed) - map->minY) * size;
		}
	}
	if (x != s_radarCursorX || y != s_radarCursorY || size != s_radarCursorSize) {
		memset(s_minimapDirty + s_radarCursorY, 1, s_radarCursorSize);
		memset(s_minimapDirty + y, 1, size);
		s_radarCursorX = x;
		s_radarCursorY = y;
		s_radarCursorSize = size;
		Minimap_Publish();
	}
}

void GUI_Widget_Viewport_RefreshMinimapPalette(void)
{
	GUI_Widget_Viewport_SetMinimapOutline(s_minimapOutline);
}

void GUI_Widget_Viewport_RepublishMinimap(void)
{
	if (!s_minimapReady) return;
	Minimap_UpdatePalette();
	memset(s_minimapDirty, 1, sizeof(s_minimapDirty));
	Minimap_Publish();
}

void GUI_Widget_Viewport_MinimapLayoutChanged(void)
{
	s_radarMode = RADAR_UNARMED;
	s_minimapMaskLeft = 0xffff;
	s_minimapOutline = g_viewportPosition;
	s_radarCursorSize = 0;
	GUI_Widget_Viewport_RepublishMinimap();
}

void GUI_Widget_Viewport_ShowMinimap(void)
{
	if (!s_minimapReady) Minimap_Rebuild();
	Minimap_UpdatePalette();
	Minimap_Rim();
	s_minimapOutline = g_minimapPosition;
	GUI_Widget_Viewport_RepublishMinimap();
}
#endif

/**
 * Redraw the whole map.
 *
 * @param screenID To which screen we should draw the map. Can only be SCREEN_0 or SCREEN_1. Any non-zero is forced to SCREEN_1.
 */
void GUI_Widget_Viewport_RedrawMap(Screen screenID)
{
	Screen oldScreenID = SCREEN_1;
	uint16 i;

#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		Minimap_Rebuild();
		s_minimapOutline = g_minimapPosition;
		GUI_Widget_Viewport_RepublishMinimap();
		return;
	}
	GUI_Widget_Viewport_InvalidateMinimap();
#endif
	if (screenID == SCREEN_0) oldScreenID = GFX_Screen_SetActive(SCREEN_1);

	for (i = 0; i < 4096; i++) GUI_Widget_Viewport_DrawTileForce(i);

	Map_UpdateMinimapPosition(g_minimapPosition, true);

	if (screenID != SCREEN_0) return;

	GFX_Screen_SetActive(oldScreenID);

	GUI_Mouse_Hide_InWidget(3);
	GUI_Screen_Copy(32, 136, 32, 136, 8, 64, SCREEN_1, SCREEN_0);
	GUI_Mouse_Show_InWidget();
}
