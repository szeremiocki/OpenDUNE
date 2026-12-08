/** @file Atari sprite submission. */

#include <assert.h>
#include "types.h"
#include "sprite_internal.h"
#include "sidebar.h"
#include "viewport_key.h"
#include "../pool/unit.h"
#include "../sprites.h"
#include "../unit.h"
#include "../video/video.h"

void GFX_InvalidateUnitSprite(void *renderState)
{
	ViewportCompositeKey *key = renderState;
	if (key != NULL) ViewportCompositeKey_Clear(key);
}

static ViewportCompositeKey *GFX_UnitSpriteKey(Unit *unit)
{
	static ViewportCompositeKey keys[UNIT_INDEX_MAX];

	/* Harvest layers depend on terrain, not just on the unit. */
	if (unit == NULL || unit->o.type == UNIT_HARVESTER) return NULL;
	ViewportCompositeKey *key = unit->renderState;
	if (key == NULL) {
		assert(unit->o.index < UNIT_INDEX_MAX);
		key = &keys[unit->o.index];
		/* A newly allocated or loaded unit may reuse this pool slot. */
		ViewportCompositeKey_Clear(key);
		unit->renderState = key;
	}
	return key;
}

void GUI_DrawSprite(Screen screenID, const uint8 *sprite, uint16 spriteID, uint8 colourHouse,
    int16 x, int16 y, uint16 windowID, int flags, ...)
{
	va_list ap;
	(void)colourHouse;

	va_start(ap, flags);
	if (GUI_Sidebar_Active()) {
		const uint8 *remap = NULL;
		uint16 count = 0;

		assert(windowID == 0);
		if (flags & DRAWSPRITE_FLAG_REMAP) {
			remap = va_arg(ap, uint8 *);
			count = (uint16)va_arg(ap, int);
		}
		GUI_Sidebar_Sprite(sprite, spriteID, x, y, flags, remap, count);
	} else {
		GUI_DrawSpriteInternal(screenID, sprite, x, y, windowID, flags, &ap, NULL, 0, 0);
	}
	va_end(ap);
}

void GUI_DrawViewportSprite(uint16 spriteID, uint8 colourHouse, int16 x, int16 y,
    int flags, const GUI_SpriteLayers *layers, Unit *unit, ...)
{
	va_list ap;

	va_start(ap, unit);
#ifndef ATARI_ST_ONLY
	if (!Video_Atari_CursorDirect()) {
		GUI_DrawViewportSpriteChunky(spriteID, x, y, flags, layers, &ap);
		va_end(ap);
		return;
	}
#endif
	assert(GFX_Screen_IsActive(SCREEN_0));
	Video_Atari_DisplayListCheck(VIDEO_ATARI_DISPLAY_SPRITE_BYTES);
	GUI_ViewportPlanarSprite(g_sprites[spriteID], spriteID, colourHouse, x, y, flags, &ap, layers,
	    GFX_UnitSpriteKey(unit));
	va_end(ap);
}
