/** @file src/gui/viewport_key.h Opaque viewport sprite identity storage. */

#ifndef GUI_VIEWPORT_KEY_H
#define GUI_VIEWPORT_KEY_H

typedef struct ViewportCompositeKey {
	uint32 main;
	uint32 tail[2]; /* Defined only when the main word's variable-layer prefix is nonzero. */
	uint8 slotHint; /* Physical cache slot plus one, or zero. */
} ViewportCompositeKey;

static inline void ViewportCompositeKey_Clear(ViewportCompositeKey *key)
{
	key->main = 0;
	key->slotHint = 0;
}

#endif
