#ifndef GUI_SPRITE_INTERNAL_H
#define GUI_SPRITE_INTERNAL_H

#include <stdarg.h>
#include "gui.h"

void GUI_DrawSpriteInternal(Screen screenID, const uint8 *sprite, int16 x, int16 y,
    uint16 windowID, int flags, va_list *ap, uint8 *target, uint16 width, uint16 height);
void GUI_DrawViewportSpriteChunky(uint16 spriteID, int16 x, int16 y,
    int flags, const GUI_SpriteLayers *layers, va_list *ap);

struct ViewportCompositeKey;
void GUI_ViewportPlanarSprite(const uint8 *sprite, uint16 spriteID, uint8 colourHouse,
    int16 x, int16 y, int flags, va_list *ap,
    const GUI_SpriteLayers *layers, struct ViewportCompositeKey *key);

#endif
