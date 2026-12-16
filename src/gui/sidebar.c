/** @file src/gui/sidebar.c Planar drawing of the ST sidebar straight into the live screen. */

#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "gui.h"
#include "widget.h"
#include "sidebar.h"
#include "glyph.h"
#include "../config.h"
#include "../os/common.h"
#include "../os/error.h"
#include "../os/math.h"
#include "../os/endian.h"
#include "../sprites.h"
#include "../video/video.h"
#include "../video/atari_shapes.h"

enum { SIDEBAR_GROUPS = 4, SIDEBAR_SPRITE_FIRST = 24, SIDEBAR_SPRITE_LAST = 105,
       SIDEBAR_SPRITES = SIDEBAR_SPRITE_LAST - SIDEBAR_SPRITE_FIRST + 1, SIDEBAR_STATS_Y = 88 };

#ifndef ATARI_ST_ONLY
typedef struct SidebarSprite {
	uint16 width, height;
	uint16 *masks;
	uint16 data[];
} SidebarSprite;

/* Solid 32x24 portraits share this buffer for compact masks. */
static uint16 s_opaqueSpriteMasks[2 * 24];

/* Pixels (4 words per group); only transparent/padded sprites also own compact masks. */
static SidebarSprite *s_sprites[SIDEBAR_SPRITES];
#endif

/* Destination of the primitives: the sidebar's top-left group in a planar surface. */
static uint16 *s_dst;
static uint16 s_stride, s_textOriginY;
static bool s_active, s_valid, s_complete;
static int16 s_clipLeft, s_clipTop, s_clipRight, s_clipBottom;

enum { PRODUCTION_LABEL_MAX_ROWS = 21 };
static uint16 s_productionBacking[PRODUCTION_LABEL_MAX_ROWS][SIDEBAR_GROUPS * 4];
static uint16 s_productionTop, s_productionPalette;

bool GUI_Sidebar_Active(void) { return s_active; }
bool GUI_Sidebar_FlatButtons(const Widget *w)
{
	return Video_Atari_CursorDirect() && w->parentID == 0 && w->index >= 4 && w->index <= 11 &&
	    w->offsetX > SIDEBAR_X && w->offsetY > SIDEBAR_Y &&
	    w->offsetX + w->width < SIDEBAR_X + SIDEBAR_WIDTH &&
	    w->offsetY + w->height < SIDEBAR_Y + SIDEBAR_HEIGHT;
}
bool GUI_Sidebar_Valid(void)
{
	return s_valid;
}
void GUI_Sidebar_Invalidate(void)
{
	s_valid = false;
	s_productionTop = 0;
}

void GUI_Sidebar_Free(void)
{
	assert(!s_active);
#ifndef ATARI_ST_ONLY
	for (uint16 i = 0; i < SIDEBAR_SPRITES; i++) {
		free(s_sprites[i]);
		s_sprites[i] = NULL;
	}
#endif
	GUI_Sidebar_Invalidate();
}

void GUI_Sidebar_Begin(void)
{
	assert(Video_Atari_CursorDirect() && !s_active && !VIEWPORT_WIDE);
	s_dst = Video_Atari_LiveBegin(SIDEBAR_X, SIDEBAR_Y, SIDEBAR_WIDTH, SIDEBAR_HEIGHT);
	s_stride = VIDEO_ATARI_LIVE_STRIDE;
	s_textOriginY = SIDEBAR_Y;
	s_active = true;
	s_complete = true;
	s_clipLeft = s_clipTop = 0;
	s_clipRight = SIDEBAR_WIDTH - 1;
	s_clipBottom = SIDEBAR_HEIGHT - 1;
}

void GUI_Sidebar_End(void)
{
	assert(s_active);
	s_active = false;
	Video_Atari_LiveEnd(SIDEBAR_X, SIDEBAR_Y, SIDEBAR_WIDTH, SIDEBAR_HEIGHT);
	/* A widget-only update cannot validate the rest of a replaced panel. */
	s_valid |= s_complete;
}

void GUI_Sidebar_CaptureProductionLabel(uint16 top)
{
	const uint16 end = SIDEBAR_Y + SIDEBAR_HEIGHT;

	s_productionTop = 0;
	if (!s_active || top < end - PRODUCTION_LABEL_MAX_ROWS || top >= end) return;
	/* Capture after painting the button and portrait, before painting the caption. */
	Video_Atari_CopyPlanar(s_productionBacking[0], SIDEBAR_GROUPS * 4, 0, 0,
	    s_dst, s_stride, 0, top - SIDEBAR_Y, SIDEBAR_WIDTH, end - top);
	s_productionPalette = Video_Atari_GetPaletteGeneration();
	s_productionTop = top;
}

static bool GUI_Sidebar_ProductionLabelReady(uint16 top)
{
	return s_valid && top != 0 && top == s_productionTop &&
	    s_productionPalette == Video_Atari_GetPaletteGeneration();
}

static void GUI_Sidebar_CopyProductionLabel(uint16 top)
{
	Video_Atari_CopyPlanar(s_dst, s_stride, 0, top - SIDEBAR_Y,
	    s_productionBacking[0], SIDEBAR_GROUPS * 4, 0, 0,
	    SIDEBAR_WIDTH, SIDEBAR_Y + SIDEBAR_HEIGHT - top);
}

bool GUI_Sidebar_RestoreProductionLabel(uint16 top)
{
	if (!s_active || !GUI_Sidebar_ProductionLabelReady(top)) return false;
	GUI_Sidebar_CopyProductionLabel(top);
	return true;
}

bool GUI_Sidebar_BeginProductionLabel(uint16 top)
{
	uint16 bytes;

	assert(!s_active && !VIEWPORT_WIDE);
	if (!GUI_Sidebar_ProductionLabelReady(top)) return false;
	bytes = (SIDEBAR_Y + SIDEBAR_HEIGHT - top) * sizeof(s_productionBacking[0]);
	s_dst = Video_Atari_ShakeScratch(bytes);
	if (s_dst == NULL) return false;
	s_stride = SIDEBAR_GROUPS * 4;
	s_textOriginY = top;
	s_clipLeft = 0;
	s_clipRight = SIDEBAR_WIDTH - 1;
	s_clipTop = top - SIDEBAR_Y;
	s_clipBottom = SIDEBAR_HEIGHT - 1;
	memcpy(s_dst, s_productionBacking, bytes);
	s_active = true;
	return true;
}

void GUI_Sidebar_EndProductionLabel(uint16 top)
{
	assert(s_active && top == s_productionTop);
	s_active = false;
	Video_Atari_PublishNativeRect(s_dst, NULL,
	    SIDEBAR_WIDTH, 0, SIDEBAR_WIDTH, SIDEBAR_Y + SIDEBAR_HEIGHT - top, SIDEBAR_X, top);
}

static void GUI_Sidebar_RestoreBand(int16 top, int16 bottom)
{
	int16 oldTop = s_clipTop, oldBottom = s_clipBottom;

	s_clipTop = top - SIDEBAR_Y;
	s_clipBottom = bottom - SIDEBAR_Y;
	GUI_Widget_DrawBorder(6, 0, false);
	s_clipTop = oldTop;
	s_clipBottom = oldBottom;
}

void GUI_Sidebar_RestoreStats(void)
{
	GUI_Sidebar_RestoreBand(SIDEBAR_STATS_Y, SIDEBAR_Y + SIDEBAR_HEIGHT - 1);
}

void GUI_Sidebar_RestoreTitle(void)
{
	GUI_Sidebar_RestoreBand(SIDEBAR_Y, 50);
}

void GUI_Sidebar_RestoreRepair(const Widget *w)
{
	const Widget *portrait = GUI_Widget_Get_ByIndex(g_widgetLinkedListHead, 6);
	const Widget *production = GUI_Widget_Get_ByIndex(g_widgetLinkedListHead, 5);
	int16 top = w->offsetY - 1, bottom = w->offsetY + w->height;

	GUI_Sidebar_RestoreBand(top, bottom);
	/* Preserve the neighboring outlines that share the button's first/last rows. */
	if (portrait != NULL && !portrait->flags.invisible &&
	    portrait->offsetY + portrait->height >= top && portrait->offsetY + portrait->height <= bottom)
		GUI_DrawLine(portrait->offsetX - 1, portrait->offsetY + portrait->height,
		    portrait->offsetX + portrait->width, portrait->offsetY + portrait->height, 12);
	if (production != NULL && !production->flags.invisible &&
	    production->offsetY - 1 >= top && production->offsetY - 1 <= bottom)
		GUI_DrawLine(production->offsetX - 1, production->offsetY - 1,
		    production->offsetX + production->width, production->offsetY - 1, 12);
}

bool GUI_Sidebar_WidgetBegin(const Widget *w)
{
	if (s_active || VIEWPORT_WIDE || !GFX_Screen_IsActive(SCREEN_0) ||
	    !Video_Atari_CursorDirect() || w->index < 3 || w->index > 11) return false;
	if (w->parentID != 0 || w->offsetX <= SIDEBAR_X || w->offsetY <= SIDEBAR_Y ||
	    w->offsetX + w->width >= SIDEBAR_X + SIDEBAR_WIDTH ||
	    w->offsetY + w->height >= SIDEBAR_Y + SIDEBAR_HEIGHT) return false;
	if (GUI_Widget_Get_ByIndex(g_widgetLinkedListHead, w->index) != w) return false;
	GUI_Sidebar_Begin();
	s_complete = false;
	return true;
}

void GUI_Sidebar_Fill(int16 left, int16 top, int16 right, int16 bottom, uint8 colour)
{
	const uint16 pen = Video_Atari_GetPalettePen(colour);

	left = max(left - SIDEBAR_X, s_clipLeft);
	right = min(right - SIDEBAR_X, s_clipRight);
	top = max(top - SIDEBAR_Y, s_clipTop);
	bottom = min(bottom - SIDEBAR_Y, s_clipBottom);
	if (left > right || top > bottom) return;

	Video_Atari_PaintPlanar(s_dst, s_stride, left, top, right - left + 1, bottom - top + 1,
	    NULL, 0, pen, 0, 0);
}

bool GUI_Sidebar_Border(int16 left, int16 top, uint16 width, uint16 height, const uint8 colours[4], bool fill)
{
	int16 x0 = left - SIDEBAR_X, y0 = top - SIDEBAR_Y;

	if (!s_active || !fill || width < 2 || height < 3) return false;
	if (x0 < s_clipLeft || x0 + (int16)width - 1 > s_clipRight || y0 < s_clipTop || y0 + (int16)height - 1 > s_clipBottom) return false;
	if (x0 < 0 || y0 < 0 || y0 + (int16)height > SIDEBAR_HEIGHT || x0 + (int16)width > SIDEBAR_GROUPS * 16) return false;
	Video_Atari_DrawPlanarBorder(s_dst + y0 * s_stride, s_stride, x0, width, height, colours);
	return true;
}

void GUI_Sidebar_Char(unsigned char c, uint16 x, uint16 y, const uint8 colours[16])
{
	uint16 planes[16 * 4] = { 0 }, masks[16] = { 0 };
	int16 localX = (int16)x - SIDEBAR_X, localY = (int16)y - SIDEBAR_Y;
#ifdef ATARI_ST_ONLY
	const Font *font = g_fontCurrent;
	if (font == NULL || c >= font->count) return;
	const FontChar *fc = &font->chars[c];
	uint16 width = fc->width, height = font->height;
	if (!FONT_CHAR_PRESENT(fc) || width == 0 || width > 16 || height == 0 || height > 16 ||
	    localX < s_clipLeft || localX + width - 1 > s_clipRight ||
	    localY < s_clipTop || localY + height - 1 > s_clipBottom) return;
	GUI_Glyph_DrawOne(font, colours, c, 0, height, planes, 4, masks, 1);
	Video_Atari_BlitPlanarSprite(s_dst + (y - s_textOriginY) * s_stride, s_stride, SIDEBAR_GROUPS,
	    planes, masks, 16, height, localX);
#else
	const char text[2] = { (char)c, '\0' };
	int16 left, right, top, bottom;
	uint16 row;
	const uint16 groups = GUI_Glyph_Line(g_fontCurrent, colours, text, 0, 1, 16, planes, 4, masks, 1);

	if (groups != 1) return;
	left = max(localX, s_clipLeft);
	right = min(localX + 15, s_clipRight);
	top = max(localY, s_clipTop);
	bottom = min(localY + g_fontCurrent->height - 1, s_clipBottom);
	if (left > right || top > bottom) return;
	for (row = top - localY; row <= bottom - localY; row++)
		masks[row] &= (0xffffu >> (left - localX)) & (0xffffu << (15 - (right - localX)));
	Video_Atari_BlitPlanarSprite(s_dst + (top + SIDEBAR_Y - s_textOriginY) * s_stride, s_stride, SIDEBAR_GROUPS,
	    planes + (top - localY) * 4, masks + top - localY, 16, bottom - top + 1, localX);
#endif
}

bool GUI_Sidebar_Text(const char *string, int16 left, int16 top, const uint8 colours[16])
{
	uint16 px, group, height;

	if (g_fontCurrent == NULL) return false;
	height = g_fontCurrent->height;
	if (left < SIDEBAR_X || top < s_textOriginY ||
	    top + height > SIDEBAR_Y + SIDEBAR_HEIGHT) return false;
	px = max(left - SIDEBAR_X, 0);
	group = px >> 4;
	if (group >= SIDEBAR_GROUPS) return false;
	/* Glyphs that do not fit before the screen edge are skipped, not clipped. Each line break
	 * restarts at the same left edge one font line lower; the caller provides the room. */
	if (GUI_Glyph_Line(g_fontCurrent, colours, string, px & 15, SIDEBAR_GROUPS - group, height,
	    s_dst + Video_Atari_PlanarOffset(s_stride, group * 16, top - s_textOriginY), s_stride,
	    NULL, SIDEBAR_GROUPS) == GLYPH_LINE_UNSUPPORTED) return false;
	for (string += strcspn(string, "\n\r"); *string != '\0'; string += strcspn(string, "\n\r")) {
		while (*string == '\n' || *string == '\r') string++;
		top += height;
		if (top >= SIDEBAR_Y + SIDEBAR_HEIGHT) break;
		GUI_Glyph_Line(g_fontCurrent, colours, string, px & 15, SIDEBAR_GROUPS - group,
		    min(height, SIDEBAR_Y + SIDEBAR_HEIGHT - top),
		    s_dst + Video_Atari_PlanarOffset(s_stride, group * 16, top - s_textOriginY), s_stride,
		    NULL, SIDEBAR_GROUPS);
	}
	return true;
}

#ifndef ATARI_ST_ONLY
static bool GUI_Sidebar_SpriteOpaque(uint16 spriteID, uint16 width, uint16 height)
{
	/* Stock SHAPES.SHP rectangles; changed geometry keeps the generic opacity decoder. */
	if (spriteID >= 24 && spriteID <= 26) {
		uint16 size = spriteID == 24 ? 5 : 8;
		return width == size && height == size;
	}
	return ((spriteID >= 28 && spriteID <= 30) || (spriteID >= 65 && spriteID <= 105)) &&
	    width == 32 && height == 24;
}

bool GUI_Sidebar_PortraitOpaque(uint16 spriteID)
{
	const uint8 *sprite = g_sprites[spriteID];
	uint16 width = READ_LE_UINT16(sprite + 3);

	return width == 32 && GUI_Sidebar_SpriteOpaque(spriteID, width, sprite[2]);
}

static void GCC_OPTIMIZE_SIZE GUI_Sidebar_DecodeSprite(const uint8 *sprite, uint16 width, uint16 height,
                                    uint16 *pixels, uint16 *masks, bool opaque)
{
	union { uint32 align; uint8 bytes[64 * 48]; } chunky;
	uint16 row, col, groups = width >> 4;

	if (!opaque) {
		assert(masks != NULL);
		memset(masks, 0, groups * height * sizeof(*masks));
		memset(chunky.bytes, 0, width * height);
		GUI_DrawSpriteOpacity(chunky.bytes, width, height, sprite, 0, 0);
		for (row = 0; row < height; row++)
			for (col = 0; col < width; col++)
				if (chunky.bytes[row * width + col] != 0)
					masks[row * groups + (col >> 4)] |= 0x8000u >> (col & 15);
	} else if (masks != NULL) {
		uint16 mask = 0xffffu << (16 - READ_LE_UINT16(sprite + 3));
		assert(groups == 1);
		for (row = 0; row < height; row++) masks[row] = mask;
	}
	if (masks != NULL) memset(chunky.bytes, 0, width * height);
	GUI_DrawSpriteToBuffer(chunky.bytes, width, height, sprite, 0, 0);
	Video_Atari_EncodePlanar(chunky.bytes, pixels, width, height);
	if (masks != NULL) Video_Atari_ExpandSpriteMasks(pixels, NULL, masks, width, height);
}
#else
bool GUI_Sidebar_PortraitOpaque(uint16 spriteID)
{
	AtariShape shape;
	return AtariShapes_Get(spriteID, &shape) && shape.opaque;
}
#endif

void GUI_Sidebar_Sprite(const uint8 *sprite, uint16 spriteID, int16 x, int16 y,
                        int flags, const uint8 *remap, uint16 remapCount)
{
#ifdef ATARI_ST_ONLY
	AtariShape shape;
#else
	SidebarSprite *entry;
	uint16 groups, words;
	const uint16 *masks, *pixels;
	uint16 height;
#endif
	int16 localX = x - SIDEBAR_X, localY = y - SIDEBAR_Y;

	if (spriteID < SIDEBAR_SPRITE_FIRST || spriteID > SIDEBAR_SPRITE_LAST ||
	    (flags & ~DRAWSPRITE_FLAG_REMAP) != 0 || remapCount != 0) {
		Error("Unsupported sidebar sprite request %u (flags %04x, remap %u)\n",
		    spriteID, (unsigned int)flags, remapCount);
		exit(1);
	}
	assert(g_sprites[spriteID] == sprite);
	VARIABLE_NOT_USED(remap);
#ifdef ATARI_ST_ONLY
	VARIABLE_NOT_USED(sprite);
	if (!AtariShapes_Get(spriteID, &shape))
		GUI_Atari_ArtworkError("Missing prepared sidebar sprite.", NULL);
	assert(localX >= 0 && localY >= 0 && localY + shape.height <= SIDEBAR_HEIGHT);
	Video_Atari_BlitPlanarSprite(s_dst + localY * s_stride, s_stride, SIDEBAR_GROUPS,
	    shape.pixels, shape.masks, shape.width, shape.height, localX);
#else
	entry = s_sprites[spriteID - SIDEBAR_SPRITE_FIRST];
	if (entry == NULL) {
		uint16 sourceWidth = READ_LE_UINT16(sprite + 3);
		uint16 width = (sourceWidth + 15) & ~15;
		uint16 height = sprite[2];
		bool opaque = GUI_Sidebar_SpriteOpaque(spriteID, sourceWidth, height);
		bool sharedMasks = opaque && sourceWidth == width;
		if (width == 0 || width > 64 || height == 0 || height > 48) {
			Error("Unsupported sidebar sprite %u (%ux%u)\n", spriteID, width, height);
			exit(1);
		}
		groups = width >> 4;
		words = groups * height;
		entry = calloc(1, sizeof(*entry) + words * (sharedMasks ? 4 : 5) * sizeof(uint16));
		if (entry == NULL) {
			Error("Out of memory for sidebar sprite %u\n", spriteID);
			exit(1);
		}
		entry->width = width;
		entry->height = height;
		entry->masks = sharedMasks ? s_opaqueSpriteMasks : entry->data + words * 4;
		if (sharedMasks && s_opaqueSpriteMasks[0] == 0)
			memset(s_opaqueSpriteMasks, 0xff, sizeof(s_opaqueSpriteMasks));
		GUI_Sidebar_DecodeSprite(sprite, width, height, entry->data,
		    sharedMasks ? NULL : entry->masks, opaque);
		s_sprites[spriteID - SIDEBAR_SPRITE_FIRST] = entry;
	}
	masks = entry->masks;
	pixels = entry->data;
	height = entry->height;
	assert(localX >= 0 && localY >= 0 && localY + height <= SIDEBAR_HEIGHT);
	Video_Atari_BlitPlanarSprite(s_dst + localY * s_stride, s_stride, SIDEBAR_GROUPS,
	    pixels, masks, entry->width, height, localX);
#endif
}
