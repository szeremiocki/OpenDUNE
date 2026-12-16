/** @file src/gui/mentat.c Mentat gui routines. */

#include <stdlib.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "multichar.h"
#include "types.h"
#include "../os/endian.h"
#include "../os/sleep.h"
#include "../os/strings.h"
#include "../os/error.h"
#include "../os/math.h"

#include "mentat.h"

#include "font.h"
#include "gui.h"
#include "widget.h"
#include "../audio/driver.h"
#include "../audio/sound.h"
#include "../file.h"
#include "../atari_pack.h"
#include "../gfx.h"
#include "../house.h"
#include "../input/input.h"
#include "../input/mouse.h"
#include "../load.h"
#include "../opendune.h"
#include "../scenario.h"
#include "../sprites.h"
#include "../string.h"
#include "../table/strings.h"
#include "../timer.h"
#include "../tools.h"
#include "../wsa.h"
#ifdef TOS
#include "glyph.h"
#include "../video/atari_cps.h"
#include "../video/atari_mono.h"
#include "../video/video.h"
#endif
#ifdef ATARI_ST_ONLY
#include "../video/atari_shapes.h"
#define s_mentatSpritePositions g_atariMentatPositions
#else

/**
 * Information about the mentat.
 *
 * eyeX, eyeY, mouthX, mouthY, otherX, otherY, shoulderX, shoulderY
 */
static const uint8 s_mentatSpritePositions[6][8] = {
	{0x20,0x58,0x20,0x68,0x00,0x00,0x80,0x68}, /* Harkonnen mentat. */
	{0x28,0x50,0x28,0x60,0x48,0x98,0x80,0x80}, /* Atreides mentat. */
	{0x10,0x50,0x10,0x60,0x58,0x90,0x80,0x80}, /* Ordos mentat. */
	{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
	{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
	{0x40,0x50,0x38,0x60,0x00,0x00,0x00,0x00}, /* Intro houses (mercenaries) mentat. */
};
#endif


enum { MENTAT_EYES, MENTAT_MOUTH, MENTAT_OTHER, MENTAT_PARTS, MENTAT_FRAMES = 5 };
#ifndef ATARI_ST_ONLY
static uint8 *s_mentatSprites[MENTAT_PARTS][MENTAT_FRAMES];
#endif

bool g_interrogation;      /*!< Asking a security question (changes mentat eye movement). */
static uint8 s_eyesLeft;    /*!< Left of the changing eyes. */
static uint8 s_eyesTop;     /*!< Top of the changing eyes. */
static uint8 s_eyesRight;   /*!< Right of the changing eyes. */
static uint8 s_eyesBottom;  /*!< Bottom of the changing eyes. */

uint32 g_interrogationTimer; /*!< Speaking time-out for security question. */
static uint8 s_mouthLeft;   /*!< Left of the moving mouth. */
static uint8 s_mouthTop;    /*!< Top of the moving mouth. */
static uint8 s_mouthRight;  /*!< Right of the moving mouth. */
static uint8 s_mouthBottom; /*!< Bottom of the moving mouth. */

static uint8 s_otherLeft; /*!< Left of the other object (ring of Ordos mentat, book of atreides mentat). */
static uint8 s_otherTop;  /*!< Top of the other object (ring of Ordos mentat, book of atreides mentat). */
bool g_disableOtherMovement; /*!< Disable moving of the other object. */

uint8 g_shoulderLeft; /*!< Left of the right shoulder of the house mentats (to put them in front of the display in the background). */
uint8 g_shoulderTop;  /*!< Top of the right shoulder of the house mentats (to put them in front of the display in the background). */

static bool s_selectMentatHelp = false; /*!< Selecting from the list of in-game help subjects. */
static uint8 *s_helpDirectory;
static uint8 *s_helpSubjects = NULL;
enum { MENTAT_HELP_WIDGET_COUNT = 13, HELP_LIST_X = 16, HELP_SCROLLBAR_X = 168 };
#ifdef TOS
static Widget *s_helpListWidgets;
static uint8 *s_firstHelpSubject;
static uint16 *s_helpRowMasks;
static uint16 *s_helpScrollStrip;
static bool s_helpMasksAttempted;
enum { HELP_ROW_HEIGHT = 8, HELP_VISIBLE_ROWS = 11, HELP_TEXT_WIDTH = 168,
       HELP_MASK_GROUPS = (HELP_TEXT_WIDTH + 15) / 16,
       HELP_STRIP_STRIDE = HELP_MASK_GROUPS * 4, HELP_STRIP_HEIGHT = 96 };
#endif

static char s_mentatFilename[13];
static uint16 s_topHelpList;
static uint16 s_selectedHelpSubject;
static uint16 s_numberHelpSubjects;

#ifdef TOS
static uint8 s_helpPageHouse;
static bool s_helpPageRoomIntact;
static uint16 s_helpPageTop, s_helpPageSelection, s_helpPageSubjectCount;
#ifndef ATARI_ST_ONLY
static GUI_PlanarSprite s_planarFrames[MENTAT_PARTS][MENTAT_FRAMES];
static uint16 s_framePaletteGeneration;
#endif
static struct MentatPlanarShoulder {
	const uint8 *sprite;
	const uint16 *pixels;
	uint16 generation, left, top, width, height, x, y, groups, rows;
	int16 shoulderX, shoulderY;
} s_planarShoulder;

void GUI_Mentat_FreePlanarFrames(void)
{
#ifndef ATARI_ST_ONLY
	uint16 part, i;

	free((void *)s_planarShoulder.pixels);
	for (part = 0; part < MENTAT_PARTS; part++)
		for (i = 0; i < MENTAT_FRAMES; i++) {
			free(s_planarFrames[part][i].pixels);
			s_planarFrames[part][i] = (GUI_PlanarSprite){0};
		}
#endif
	memset(&s_planarShoulder, 0, sizeof(s_planarShoulder));
}

#ifndef ATARI_ST_ONLY
static bool GUI_Mentat_PreparePart(uint16 part, uint16 left, uint16 top, uint8 colours[32])
{
	uint16 i;

	for (i = 0; i < MENTAT_FRAMES; i++)
		if (!GUI_PreparePlanarSpriteWithColours(&s_planarFrames[part][i], s_mentatSprites[part][i],
		    left, top, NULL, colours))
			return false;
	return true;
}

static bool GUI_Mentat_PrepareFrames(uint8 colours[32])
{
	GUI_Mentat_FreePlanarFrames();
	if (!Video_Atari_CursorDirect()) return false;
	s_framePaletteGeneration = Video_Atari_GetPaletteGeneration();
	if (!GUI_Mentat_PreparePart(MENTAT_MOUTH, s_mouthLeft, s_mouthTop, colours) ||
	    !GUI_Mentat_PreparePart(MENTAT_EYES, s_eyesLeft, s_eyesTop, colours) ||
	    (!g_disableOtherMovement && !GUI_Mentat_PreparePart(MENTAT_OTHER, s_otherLeft, s_otherTop, colours))) {
		Warning("Mentat animation: could not allocate a planar frame\n");
		return false;
	}
	return true;
}

void GUI_Mentat_PreparePlanarFrames(void)
{
	GUI_Mentat_PrepareFrames(NULL);
}

static void GUI_Mentat_PresentPortraitSprite(const GUI_PlanarSprite *frame, uint16 left, uint16 top)
{
	const uint16 *masks = frame->pixels + (size_t)(frame->width / 4) * frame->height;

	/* Mentat draws outside battlefield/sidebar batches; the frame may be temporary. */
	assert(!g_videoDisplayListActive);
	Video_Atari_PresentPlanarText(frame->pixels, masks, frame->width, frame->height, left & ~15, top);
}

static void GUI_Mentat_DrawPlanarPortraitSprite(uint8 *sprite, uint16 left, uint16 top)
{
	GUI_PlanarSprite frame = {0};

	if (!GUI_PreparePlanarSprite(&frame, sprite, left, top, NULL)) {
		Warning("Mentat portrait: could not allocate a planar sprite\n");
		return;
	}
	if (frame.pixels == NULL) return;
	GUI_Mentat_PresentPortraitSprite(&frame, left, top);
	free(frame.pixels);
}
#else
void GUI_Mentat_PreparePlanarFrames(void) {}

static uint16 GUI_Mentat_PortraitID(uint16 frame)
{
	return ATARI_MENTAT_PORTRAIT_FIRST + g_playerHouseID * ATARI_MENTAT_PORTRAIT_COUNT + frame;
}

static void GUI_Mentat_DrawNativePortrait(uint16 id, uint16 left, uint16 top)
{
	AtariShape shape;
	if (AtariMentatSprites_Get(id, &shape) && (left & ~15) + shape.width <= SCREEN_WIDTH &&
	    top + shape.height <= SCREEN_HEIGHT)
		Video_Atari_PresentPlanarText(shape.pixels, shape.masks, shape.width, shape.height, left & ~15, top);
}
#endif
#endif

static void GUI_Mentat_DrawFrame(uint16 part, uint16 frame, uint16 left, uint16 top)
{
#ifdef ATARI_ST_ONLY
	static const uint8 first[] = {0, 5, 11};
	if (part != MENTAT_OTHER || frame < 4)
		GUI_Mentat_DrawNativePortrait(GUI_Mentat_PortraitID(first[part] + frame), left, top);
#else
	uint8 *sprite = s_mentatSprites[part][frame];

#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		const GUI_PlanarSprite *native = &s_planarFrames[part][frame];

		if (native->pixels != NULL && s_framePaletteGeneration == Video_Atari_GetPaletteGeneration())
			GUI_Mentat_PresentPortraitSprite(native, left, top);
		else
			GUI_Mentat_DrawPlanarPortraitSprite(sprite, left, top);
		return;
	}
#endif
	GUI_Mouse_Hide_InRegion(left, top, left + Sprite_GetWidth(sprite), top + Sprite_GetHeight(sprite));
	GUI_DrawSprite(SCREEN_0, sprite, GUI_SPRITE_ID_UNKNOWN, GUI_SPRITE_COLOUR_EMBEDDED, left, top, 0, 0);
	GUI_Mouse_Show_InRegion();
#endif
}

/**
 * Show the Mentat screen with a dialog (Proceed / Repeat).
 * @param houseID The house to show the mentat of.
 * @param stringID The string to show.
 * @param wsaFilename The WSA to show.
 * @param musicID The Music to play.
 */
static void GUI_Mentat_ShowDialog(uint8 houseID, uint16 stringID, const char *wsaFilename, uint16 musicID)
{
	Widget *w1, *w2;

	if (g_debugSkipDialogs) {
		Debug("Skipping Mentat dialog...\n");
		return;
	}

#ifdef ATARI_ST_ONLY
	if (!Sprites_LoadMentat(houseID))
		GUI_Atari_ArtworkError("Cannot load Mentat sprites. See error.log.", NULL);
#endif
	w1 = GUI_Widget_Allocate(1, GUI_Widget_GetShortcut(String_Get_ByIndex(STR_PROCEED)[0]), 168, 168, 379, 0);
	w2 = GUI_Widget_Allocate(2, GUI_Widget_GetShortcut(String_Get_ByIndex(STR_REPEAT)[0]), 240, 168, 381, 0);

	w1 = GUI_Widget_Link(w1, w2);

	Sound_Output_Feedback(0xFFFE);

	Driver_Voice_Play(NULL, 0xFF);

	Music_Play(musicID);

	stringID += STR_HOUSE_HARKONNENFROM_THE_DARK_WORLD_OF_GIEDI_PRIME_THE_SAVAGE_HOUSE_HARKONNEN_HAS_SPREAD_ACROSS_THE_UNIVERSE_A_CRUEL_PEOPLE_THE_HARKONNEN_ARE_RUTHLESS_TOWARDS_BOTH_FRIEND_AND_FOE_IN_THEIR_FANATICAL_PURSUIT_OF_POWER + houseID * 40;

	do {
		strncpy(g_readBuffer, String_Get_ByIndex(stringID), g_readBufferSize);
		sleepIdle();
	} while (GUI_Mentat_Show(g_readBuffer, wsaFilename, w1) == 0x8002);

	free(w2);
	free(w1);

#ifdef ATARI_ST_ONLY
	Sprites_UnloadMentat();
#endif
	if (musicID != 0xFFFF) Driver_Music_FadeOut();
}

static void GUI_Mentat_HelpListLoop(void)
{
	uint16 key;

	for (key = 0; key != 0x8001; sleepIdle()) {
		Widget *w = g_widgetMentatTail;

		GUI_Mentat_Animation(0);

		key = GUI_Widget_HandleEvents(w);

		if ((key & 0x800) != 0) key = 0;

		if (key == 0x8001) break;

		key &= 0x80FF;

		s_selectMentatHelp = true;

		switch (key) {
			case 0x0053:
			case 0x0060: /* NUMPAD 8 / ARROW UP */
			case 0x0453:
			case 0x0460:
				if (s_selectedHelpSubject != 0) {
					GUI_Mentat_List_Click(GUI_Widget_Get_ByIndex(w, s_selectedHelpSubject + 2));
					break;
				}

				GUI_Widget_Scrollbar_ArrowUp_Click(g_widgetMentatScrollbar);
				break;

			case 0x0054:
			case 0x0062: /* NUMPAD 2 / ARROW DOWN */
			case 0x0454:
			case 0x0462:
				if (s_selectedHelpSubject < 10) {
					GUI_Mentat_List_Click(GUI_Widget_Get_ByIndex(w, s_selectedHelpSubject + 4));
					break;
				}

				GUI_Widget_Scrollbar_ArrowDown_Click(g_widgetMentatScrollbar);
				break;

			case 0x0055:
			case 0x0065: /* NUMPAD 9 / PAGE UP */
			case 0x0455:
			case 0x0465: {
				uint8 i;
				for (i = 0; i < 11; i++) GUI_Widget_Scrollbar_ArrowUp_Click(g_widgetMentatScrollbar);
			} break;

			case 0x0056:
			case 0x0067: /* NUMPAD 3 / PAGE DOWN */
			case 0x0456:
			case 0x0467: {
				uint8 i;
				for (i = 0; i < 11; i++) GUI_Widget_Scrollbar_ArrowDown_Click(g_widgetMentatScrollbar);
			} break;

			case 0x0041: /* MOUSE LEFT BUTTON */
				break;

			case 0x002B: /* NUMPAD 5 / RETURN */
			case 0x003D: /* SPACE */
			case 0x042B:
			case 0x043D:
				GUI_Mentat_List_Click(GUI_Widget_Get_ByIndex(w, s_selectedHelpSubject + 3));
				break;

			default: break;
		}

		s_selectMentatHelp = false;
	}
}

static bool GUI_Mentat_LoadHelpSubjects(void)
{
	char source[8];
	uint8 *data = NULL;
	uint32 length, kept = 0;
	uint16 count = 0;

	snprintf(source, sizeof(source), "MENTAT%c", g_table_houseInfo[g_playerHouseID].name[0]);
	snprintf(s_mentatFilename, sizeof(s_mentatFilename), "%.12s", String_GenerateFilename(source));

#ifdef ATARI_ST_ONLY
	data = String_HelpReadDirectory(s_mentatFilename, &length);
#else
	uint8 fileID = ChunkFile_Open(s_mentatFilename);
	if (fileID == FILE_INVALID) goto invalid;
	length = ChunkFile_Seek(fileID, HTOBE32(CC_NAME));
	uint32 size = File_GetSize(fileID);
	uint32 position = File_Seek(fileID, 8, 1);
	if (length != 0 && position <= size && length <= size - position) {
		data = malloc(length);
		if (data != NULL && File_Read(fileID, data, length) != length) {
			free(data);
			data = NULL;
		}
	}
	ChunkFile_Close(fileID);
#endif
	if (data == NULL) goto invalid;

	for (uint32 offset = 0; offset < length;) {
		uint8 bytes = data[offset];
		if (bytes < 9 || bytes > length - offset ||
		    memchr(data + offset + 7, '\0', bytes - 8) == NULL) goto invalid;
		if (data[offset + bytes - 1] <= g_campaignID + 1) {
			if (count == 0x7fff) goto invalid;
			memmove(data + kept, data + offset, bytes);
			data[kept + bytes - 1] = bytes; /* Backward traversal uses the trailing size. */
			kept += bytes;
			count++;
		}
		offset += bytes;
	}

	s_helpDirectory = s_helpSubjects = data;
#ifdef TOS
	s_firstHelpSubject = data;
#endif
	s_numberHelpSubjects = count;
	s_topHelpList = s_selectedHelpSubject = 0;
	return true;

invalid:
	free(data);
	Warning("Mentat Help: cannot load subject directory from %s\n", s_mentatFilename);
	return false;
}

static uint8 GUI_Mentat_HelpSubjectColour(bool highlighted)
{
#ifdef TOS
	if (Video_Atari_Mono()) return highlighted ? 15 : 12;
#endif
	return highlighted ? 8 : 15;
}

#ifdef TOS
static bool GUI_Mentat_PreparePlanarShoulder(void);

static void GUI_Mentat_FreeHelpDrawingCaches(void)
{
	free(s_helpRowMasks);
	s_helpRowMasks = NULL;
	free(s_helpScrollStrip);
	s_helpScrollStrip = NULL;
	s_helpMasksAttempted = false;
}

static void GUI_Mentat_BuildHelpRowMasks(void)
{
	uint8 *subject = s_firstHelpSubject;
	const Font *font = g_fontCurrent;
	GUITextState style;
	uint16 pixels[HELP_MASK_GROUPS * HELP_ROW_HEIGHT * 4];

	s_helpMasksAttempted = true;
	GUI_TextState_Get(&style);
	if (!GUI_Glyph_Usable(font) || font->height > HELP_ROW_HEIGHT || s_numberHelpSubjects == 0) return;
	s_helpRowMasks = calloc(s_numberHelpSubjects, HELP_MASK_GROUPS * HELP_ROW_HEIGHT * sizeof(uint16));
	if (s_helpRowMasks == NULL) {
		Warning("Mentat Help: cannot allocate row masks; drawing labels directly\n");
		return;
	}
	style.colours[1] = 15;
	for (uint16 i = 0; i < s_numberHelpSubjects; i++) {
		const char *label = (const char *)subject + 7;
		uint16 phase = subject[6] == '0' ? 0 : 8, x = phase;
		uint16 masks[HELP_MASK_GROUPS * HELP_ROW_HEIGHT] = {0};
		uint16 *rowMask = s_helpRowMasks + (size_t)i * HELP_MASK_GROUPS * HELP_ROW_HEIGHT;

		for (const unsigned char *s = (const unsigned char *)label; *s != '\0'; s++) {
			const FontChar *fc;
			int advance;

			if (*s >= font->count || *s == '\r' || *s == '\n') goto unsupported;
			fc = &font->chars[*s];
			advance = fc->width + style.spacing;
			if (advance < 0 || x + fc->width > HELP_TEXT_WIDTH) goto unsupported;
#ifdef ATARI_ST_ONLY
			for (uint16 ink = 2; ink < 16; ink++)
				if ((fc->inks & (1u << ink)) && style.colours[ink] != 0) goto unsupported;
#else
			if (fc->data != NULL) {
				for (uint16 p = 0; p < (uint16)fc->width * fc->usedLines; p++) {
					uint8 ink = fc->data[p] & 15;
					if (ink != 1 && style.colours[ink] != 0) goto unsupported;
				}
			}
#endif
			x += advance;
		}
		memset(pixels, 0, sizeof(pixels));
		if (GUI_Glyph_Line(font, style.colours, label, phase, HELP_MASK_GROUPS, HELP_ROW_HEIGHT,
		    pixels, HELP_MASK_GROUPS * 4, masks, HELP_MASK_GROUPS) == GLYPH_LINE_UNSUPPORTED)
			goto unsupported;
		/* Treat each 16-pixel column as one already-positioned glyph at paint time. */
		for (uint16 g = 0; g < HELP_MASK_GROUPS; g++)
			for (uint16 y = 0; y < HELP_ROW_HEIGHT; y++)
				rowMask[g * HELP_ROW_HEIGHT + y] = masks[y * HELP_MASK_GROUPS + g];
		if (i + 1 < s_numberHelpSubjects) subject = String_NextString(subject);
	}
	s_helpScrollStrip = malloc((size_t)HELP_STRIP_STRIDE * HELP_STRIP_HEIGHT * sizeof(*s_helpScrollStrip));
	if (s_helpScrollStrip == NULL)
		Warning("Mentat Help: cannot allocate scroll strip; drawing directly\n");
	return;

unsupported:
	free(s_helpRowMasks);
	s_helpRowMasks = NULL;
	Warning("Mentat Help: row masks cannot represent this font or label; drawing labels directly\n");
}

static void GUI_Mentat_PaintHelpRow(uint16 index, uint16 *dst, uint16 stride, uint16 y, uint8 colour)
{
	const uint16 *masks = s_helpRowMasks + (size_t)index * HELP_MASK_GROUPS * HELP_ROW_HEIGHT;
	VideoAtariGlyph glyphs[HELP_MASK_GROUPS];
	VideoAtariGlyphValue ink = {0, colour};
	uint16 count = 0;

	for (uint16 g = 0; g < HELP_MASK_GROUPS; g++, masks += HELP_ROW_HEIGHT) {
		for (uint16 row = 0; row < HELP_ROW_HEIGHT; row++) {
			if (masks[row] == 0) continue;
			glyphs[count++] = (VideoAtariGlyph){masks, g * 16};
			break;
		}
	}
	if (count != 0) {
		const VideoAtariGlyphRun run = {glyphs, &ink, count, 1, 0, HELP_ROW_HEIGHT, y};
		Video_Atari_DrawPlanarGlyphs(&run, dst, stride, NULL, 0);
	}
}

static void GUI_Mentat_PaintHelpShoulder(uint16 x, uint16 y, uint16 *strip)
{
	const struct MentatPlanarShoulder *s = &s_planarShoulder;
	uint16 sx, sy, stride, groups, rows, stripX = x, stripY = y;
	const uint16 *pixels, *masks;
	uint16 *dst;

	if (strip == NULL && !GUI_Mentat_PreparePlanarShoulder()) {
		Warning("Mentat Help: cannot cache the clipped shoulder\n");
#ifdef ATARI_ST_ONLY
		GUI_Mentat_DrawNativePortrait(GUI_Mentat_PortraitID(10), g_shoulderLeft, g_shoulderTop);
#else
		GUI_Mentat_DrawPlanarPortraitSprite(g_sprites[397 + g_playerHouseID * 15], g_shoulderLeft, g_shoulderTop);
#endif
		return;
	}
	if (s->pixels == NULL) return;
	sx = s->left + s->x;
	sy = s->top + s->y;
	if (x >= sx + s->groups * 16 || y >= sy + s->rows) return;
	if (x < sx) x = sx;
	if (y < sy) y = sy;
	stride = s->groups * 4;
	groups = s->groups - (x - sx) / 16;
	rows = s->rows - (y - sy);
	pixels = s->pixels + Video_Atari_PlanarOffset(stride, x - sx, y - sy);
	masks = s->pixels + (size_t)stride * s->rows + (size_t)(y - sy) * s->groups + (x - sx) / 16;
	if (strip != NULL) {
		uint16 right = stripX + HELP_MASK_GROUPS * 16;
		uint16 bottom = stripY + HELP_STRIP_HEIGHT;
		if (x >= right || y >= bottom) return;
		if (groups > (right - x) / 16) groups = (right - x) / 16;
		if (rows > bottom - y) rows = bottom - y;
		dst = strip + Video_Atari_PlanarOffset(HELP_STRIP_STRIDE, x - stripX, y - stripY);
		Video_Atari_MergePlanarRows(dst, HELP_STRIP_STRIDE, pixels, stride, masks, s->groups, groups, rows);
		return;
	}
	dst = Video_Atari_LiveBegin(x, y, groups * 16, rows);
	Video_Atari_MergePlanarRows(dst, SCREEN_WIDTH / 4, pixels, stride, masks, s->groups, groups, rows);
	Video_Atari_LiveEnd(x, y, groups * 16, rows);
}

static bool GUI_Mentat_ResetHelpStrip(uint16 x, uint16 y, uint8 colour)
{
	uint16 *strip = s_helpScrollStrip;
	if (!GUI_Mentat_PreparePlanarShoulder()) return false;

	if (Video_Atari_Mono()) {
		for (uint16 row = 0; row < 2; row++) {
			uint16 words[4];
			uint16 *dst = strip + row * HELP_STRIP_STRIDE;
			Video_Atari_MonoColourWords(GUI_MONO_TEXT_FIELD_COLOUR, y + row, words);
			for (uint16 i = 0; i < HELP_STRIP_STRIDE / 2; i++) {
				dst[i] = words[0];
				dst[i + HELP_STRIP_STRIDE / 2] = words[2];
			}
		}
	} else {
		Video_Atari_PaintPlanar(strip, HELP_STRIP_STRIDE, 0, 0, HELP_MASK_GROUPS * 16, 2,
		    NULL, 0, Video_Atari_GetPalettePen(colour), 0, 0);
	}
	for (uint16 filled = 2; filled < HELP_STRIP_HEIGHT;) {
		uint16 count = HELP_STRIP_HEIGHT - filled;
		if (count > filled) count = filled;
		memcpy(strip + filled * HELP_STRIP_STRIDE, strip, (size_t)count * HELP_STRIP_STRIDE * sizeof(*strip));
		filled += count;
	}
	GUI_Mentat_PaintHelpShoulder(x, y, strip);
	return true;
}
#endif

static void GUI_Mentat_UpdateHelpList(bool force, bool paint)
{
	static uint16 displayedHelpSubject = 0;
	static char emptyLabel[] = "";

	Screen oldScreenID;
	Widget *line;
	Widget *w = g_widgetMentatTail;
	uint8 *helpSubjects = s_helpSubjects;
	uint16 copyX, copyY, copyWidth, copyHeight;
	bool full = true;
	bool native = false;
	uint16 i;
#ifdef TOS
	uint16 *rows = NULL;
	uint16 rowX, rowY, rowStride = SCREEN_WIDTH / 4;
	bool staged = false;
#endif

	if (!force && s_topHelpList == displayedHelpSubject) return;

	displayedHelpSubject = s_topHelpList;

#ifdef TOS
	native = Video_Atari_CursorDirect();
	full = force || !native;
#endif
	oldScreenID = GFX_Screen_SetActive(native ? SCREEN_0 : SCREEN_1);
	if (native) GUI_Mouse_Hide_Safe();
	Widget_SetCurrentWidget(8);
	copyX = g_curWidgetXBase;
	copyY = g_curWidgetYBase;
	copyWidth = g_curWidgetWidth;
	copyHeight = g_curWidgetHeight;
	if (!full) {
		/* The first visible row and the top scrollbar arrow start at y+16.
		 * The category labels are the leftmost changing content, at x+16. */
		copyX += HELP_LIST_X / 8;
		copyY += 16;
		copyWidth -= HELP_LIST_X / 8;
		copyHeight -= 16;
	}
#ifdef TOS
	rowX = (g_curWidgetXBase << 3) + HELP_LIST_X;
	rowY = g_curWidgetYBase + 16;
	staged = paint && native && !full && s_helpScrollStrip != NULL &&
	    (copyWidth << 3) == HELP_TEXT_WIDTH && copyHeight == HELP_STRIP_HEIGHT && (rowX & 15) == 0 &&
	    GUI_Mentat_ResetHelpStrip(rowX, rowY, g_curWidgetFGColourNormal);
	if (paint && !staged)
#else
	if (paint)
#endif
	{
#ifdef TOS
		if (!native || !GUI_DrawMonoTextField(copyX << 3, copyY, copyWidth << 3, copyHeight))
#endif
			GUI_DrawFilledRectangle(copyX << 3, copyY, ((copyX + copyWidth) << 3) - 1,
			                        copyY + copyHeight - 1, g_curWidgetFGColourNormal);

#ifdef TOS
		if (native) GUI_Mentat_PaintHelpShoulder(copyX << 3, copyY, NULL);
		else
#endif
			GUI_DrawSprite(SCREEN_1, g_sprites[397 + g_playerHouseID * 15], 397 + g_playerHouseID * 15, GUI_SPRITE_COLOUR_EMBEDDED, g_shoulderLeft, g_shoulderTop, 0, 0);
	}

	if (paint && full)
		GUI_DrawText_Wrapper(String_Get_ByIndex(STR_SELECT_SUBJECT), (g_curWidgetXBase << 3) + 16, g_curWidgetYBase + 2, 12, 0, 0x12);
	GUI_DrawText_Wrapper(NULL, 0, 0, 0, 0, 0x11);

#ifdef TOS
	if (paint && native && !s_helpMasksAttempted) GUI_Mentat_BuildHelpRowMasks();
	if (staged) {
		rows = s_helpScrollStrip;
		rowStride = HELP_STRIP_STRIDE;
	} else if (paint && native && s_helpRowMasks != NULL) {
		rows = Video_Atari_LiveBegin(rowX, rowY, HELP_MASK_GROUPS * 16, HELP_VISIBLE_ROWS * HELP_ROW_HEIGHT);
	}
#endif
	line = GUI_Widget_Get_ByIndex(w, 3);
	for (i = 0; i < 11; i++) {
		const bool valid = s_topHelpList + i < s_numberHelpSubjects;
		char *label = valid ? (char *)helpSubjects + 7 : emptyLabel;
		line->drawParameterDown.text     = label;
		line->drawParameterSelected.text = label;
		line->drawParameterNormal.text   = label;

		if (!valid || helpSubjects[6] == '0') {
			line->offsetX          = 16;
			line->fgColourSelected = 11;
			line->fgColourDown     = 11;
			line->fgColourNormal   = 11;
			line->stringID         = 0x30;
		} else {
			uint8 colour = GUI_Mentat_HelpSubjectColour(i == s_selectedHelpSubject);
			line->offsetX          = 24;
			line->fgColourSelected = colour;
			line->fgColourDown     = colour;
			line->fgColourNormal   = colour;
			line->stringID         = 0x31;
		}

#ifdef TOS
		if (rows != NULL) {
			uint16 dy = i * HELP_ROW_HEIGHT;
			line->state.selectedLast = line->state.selected;
			line->state.hover1Last = line->state.hover2;
			line->state.selected = line->state.hover1 = line->state.hover2 = false;
			if (valid)
				GUI_Mentat_PaintHelpRow(s_topHelpList + i, rows + (uint32)dy * rowStride,
				    rowStride, rowY + dy, line->fgColourNormal);
		} else
#endif
			if (paint) GUI_Widget_MakeNormal(line, false);

		line = GUI_Widget_GetNext(line);
		if (s_topHelpList + i + 1 < s_numberHelpSubjects) helpSubjects = String_NextString(helpSubjects);
	}

#ifdef TOS
	if (staged) {
		Video_Atari_PresentPlanarRect(rows, rowStride * sizeof(*rows), rowX, rowY,
		    HELP_SCROLLBAR_X - HELP_LIST_X, HELP_STRIP_HEIGHT);
	} else if (rows != NULL) {
		Video_Atari_LiveEnd(rowX, rowY, HELP_MASK_GROUPS * 16, HELP_VISIBLE_ROWS * HELP_ROW_HEIGHT);
	}
#endif
	GUI_Widget_Scrollbar_Init(GUI_Widget_Get_ByIndex(w, 15), s_numberHelpSubjects, 11, s_topHelpList);

	if (paint) {
		GUI_Widget_Draw(GUI_Widget_Get_ByIndex(w, 16));
		GUI_Widget_Draw(GUI_Widget_Get_ByIndex(w, 17));
	}

	if (!native) {
		GUI_Mouse_Hide_Safe();
		GUI_Screen_Copy(copyX, copyY, copyX, copyY, copyWidth, copyHeight, SCREEN_1, SCREEN_0);
	}
	GUI_Mouse_Show_Safe();
	GFX_Screen_SetActive(oldScreenID);
}

static void GUI_Mentat_Draw(bool force)
{
	GUI_Mentat_UpdateHelpList(force, true);
}

static bool GUI_Mentat_ComposeBackground(const char *wsaFilename, uint8 houseID);

#ifdef TOS
static void GUI_Mentat_SetupPortrait(uint8 houseID);

#ifndef ATARI_ST_ONLY
typedef struct MentatFrameHeader {
	char magic[4];
	uint32 format, mapping;
	uint8 colours[32];
	struct { uint16 width, height; } frames[MENTAT_PARTS][MENTAT_FRAMES];
} MentatFrameHeader;

static bool GUI_Mentat_ReadFrames(FILE *file)
{
	MentatFrameHeader header;
	VideoAtariPlanarCacheInfo native;
	uint16 part, i;
	const uint16 left[MENTAT_PARTS] = {s_eyesLeft, s_mouthLeft, s_otherLeft};
	const uint16 top[MENTAT_PARTS] = {s_eyesTop, s_mouthTop, s_otherTop};

	Video_Atari_GetPlanarCacheInfo(&native);
	if (fread(&header, 1, sizeof(header), file) != sizeof(header) ||
	    memcmp(header.magic, "MTF2", 4) != 0 || header.format != native.format ||
	    header.mapping != Video_Atari_PlanarMappingHash(header.colours)) return false;

	for (part = 0; part < MENTAT_PARTS; part++) {
		for (i = 0; i < MENTAT_FRAMES; i++) {
			GUI_PlanarSprite *frame = &s_planarFrames[part][i];
			uint8 *sprite = s_mentatSprites[part][i];
			uint16 width = Sprite_GetWidth(sprite), height = Sprite_GetHeight(sprite);
			size_t words;

			if (width != 0) width = ((left[part] & 15) + width + 15) & ~15;
			if (height == 0 || top[part] + height > SCREEN_HEIGHT ||
			    (left[part] & ~15) + width > SCREEN_WIDTH) width = 0;
			if (width == 0) height = 0;
			if (header.frames[part][i].width != width || header.frames[part][i].height != height)
				goto invalid;
			if (width == 0) continue;

			/* Four native words plus one compact transparency mask per group. */
			words = (size_t)(width / 16) * height * 5;
			frame->pixels = malloc(words * sizeof(*frame->pixels));
			if (frame->pixels == NULL || fread(frame->pixels, sizeof(*frame->pixels), words, file) != words)
				goto invalid;
			frame->width = width;
			frame->height = height;
		}
	}
	s_framePaletteGeneration = Video_Atari_GetPaletteGeneration();
	return true;

invalid:
	GUI_Mentat_FreePlanarFrames();
	return false;
}

static void GUI_Mentat_WriteFrames(const char *name, const uint8 colours[32])
{
	MentatFrameHeader header = {0};
	VideoAtariPlanarCacheInfo native;
	FILE *file = fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, name, "wb");
	uint16 part, i;
	bool saved = false;

	if (file == NULL) goto done;
	if (fwrite(&header, sizeof(header), 1, file) != 1) goto done;
	for (part = 0; part < MENTAT_PARTS; part++) {
		for (i = 0; i < MENTAT_FRAMES; i++) {
			const GUI_PlanarSprite *frame = &s_planarFrames[part][i];
			size_t words = (size_t)(frame->width / 16) * frame->height * 5;
			header.frames[part][i].width = frame->width;
			header.frames[part][i].height = frame->height;
			if (words != 0 && fwrite(frame->pixels, sizeof(*frame->pixels), words, file) != words)
				goto done;
		}
	}
	Video_Atari_GetPlanarCacheInfo(&native);
	memcpy(header.magic, "MTF2", 4);
	header.format = native.format;
	memcpy(header.colours, colours, sizeof(header.colours));
	header.mapping = Video_Atari_PlanarMappingHash(colours);
	saved = fflush(file) == 0 && fseek(file, 0, SEEK_SET) == 0 &&
	    fwrite(&header, sizeof(header), 1, file) == 1;
done:
	if (file != NULL && fclose(file) != 0) saved = false;
	if (!saved) Warning("Cannot write planar Mentat animation to %s\n", name);
}
#endif

static void GUI_Mentat_LoadPlanarRoom(const char *source)
{
	uint16 *page;
	bool loaded;

	GFX_Screen_SetActive(SCREEN_0);
	page = Video_Atari_LiveBegin(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
	loaded = AtariCPS_Load(source, 0, page, NULL, NULL);
	Video_Atari_LiveEnd(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
	if (!loaded) GUI_Atari_ArtworkError("Missing or unusable artwork: ", source);
	GUI_Mentat_SetupPortrait(g_playerHouseID);
	Widget_SetAndPaintCurrentWidget(8);
#ifdef ATARI_ST_ONLY
	GUI_Mentat_DrawNativePortrait(GUI_Mentat_PortraitID(10), g_shoulderLeft, g_shoulderTop);
#else
	GUI_Mentat_DrawPlanarPortraitSprite(g_sprites[397 + g_playerHouseID * 15], g_shoulderLeft, g_shoulderTop);
#endif
}

bool GUI_Mentat_BeginPlanarRoom(void)
{
	char source[13];
	const char *palette = g_playerHouseID == HOUSE_MERCENARY ? "BENE.PAL" : "IBM.PAL";
	bool fadeIn = !Video_Atari_Mono();

	snprintf(source, sizeof(source), "MENTAT%c.CPS", g_table_houseInfo[g_playerHouseID].name[0]);
	GUI_Widget_Viewport_ReleaseCursor();
	GUI_Mouse_Hide_Safe();
	if (!Video_Atari_PresentEnter())
		GUI_Atari_ArtworkError("Cannot prepare the Mentat display.", NULL);
	if (fadeIn) GUI_SetPaletteAnimated(g_palette2, 15);
	if (!File_Exists(palette) || File_ReadBlockFile(palette, g_palette1, 768) != 768)
		GUI_Atari_ArtworkError(g_playerHouseID == HOUSE_MERCENARY
		    ? "Missing or unusable Mentat palette: BENE.PAL"
		    : "Missing or unusable Mentat palette: IBM.PAL", NULL);
	/* Set the final mapping while the hardware palette is still black. */
	if (fadeIn) Video_Atari_PresentPalette(g_palette1);
	else GUI_SetPaletteAnimated(g_palette1, 15);
	GUI_Mentat_LoadPlanarRoom(source);
	return fadeIn;
}
#endif

/**
 * Shows the Help window.
 * @param proceed Display a "Proceed" button if true, "Exit" otherwise.
 * @param privatePage Whether Help already owns the alternate native target.
 */
static void GUI_Mentat_ShowHelpList(bool proceed, bool privatePage, bool reused)
{
	Screen oldScreenID;
	bool nativeBackground = false;
#ifdef TOS
#ifndef ATARI_ST_ONLY
	char frameName[13];
	bool framesReady = false;
#endif
	bool keepPicker = false;
#else
	VARIABLE_NOT_USED(privatePage);
	VARIABLE_NOT_USED(reused);
#endif

	if (!GUI_Mentat_LoadHelpSubjects()) return;

#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		keepPicker = reused && s_numberHelpSubjects == s_helpPageSubjectCount;
		if (keepPicker) {
			GUI_Mentat_SelectHelpSubject(s_helpPageTop);
			s_selectedHelpSubject = s_helpPageSelection;
		}
		s_helpListWidgets = malloc(MENTAT_HELP_WIDGET_COUNT * sizeof(*s_helpListWidgets));
		if (s_helpListWidgets == NULL) {
			Warning("Mentat Help: cannot allocate list widgets\n");
			free(s_helpDirectory);
			s_helpDirectory = s_helpSubjects = s_firstHelpSubject = NULL;
			return;
		}
	}
#endif

	oldScreenID = GFX_Screen_SetActive(
#ifdef TOS
	    Video_Atari_CursorDirect() ? SCREEN_0 :
#endif
	    SCREEN_1);

	/* ENHANCEMENT -- After visiting Mentat (the help) window, auto-repeat of keys gets disabled. */
	if (!g_dune2_enhanced) Input_Flags_SetBits(INPUT_FLAG_KEY_REPEAT);
	Input_History_Clear();

#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		char source[13];
		char house = g_table_houseInfo[g_playerHouseID].name[0];
		snprintf(source, sizeof(source), "MENTAT%c.CPS", house);
		if (reused) {
			GUI_Mentat_SetupPortrait(g_playerHouseID);
		} else {
			GUI_Mouse_Hide_Safe();
			GUI_Mentat_LoadPlanarRoom(source);
			GUI_Mouse_Show_Safe();
		}
		nativeBackground = true;
#ifndef ATARI_ST_ONLY
		if (!g_disableOtherMovement) {
			FILE *file;
			snprintf(frameName, sizeof(frameName), "MENTAT%c.%s", house, Video_Atari_Mono() ? "MFM" : "MFP");
			file = fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, frameName, "rb");
			if (file != NULL) {
				framesReady = GUI_Mentat_ReadFrames(file);
				fclose(file);
			}
		}
#endif
	} else
#endif
	GUI_Mentat_ComposeBackground(NULL, g_playerHouseID);

	g_widgetMentatFirst = GUI_Widget_Allocate(1, GUI_Widget_GetShortcut(*String_Get_ByIndex(STR_EXIT)), 200, 168, proceed ? 379 : 377, 5);
	g_widgetMentatFirst->shortcut2 = 'n';

	GUI_Mentat_Create_HelpScreen_Widgets();

	if (!nativeBackground) {
		GUI_Mouse_Hide_Safe();
		GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, SCREEN_HEIGHT, SCREEN_1, SCREEN_0);
		GUI_Mouse_Show_Safe();
	}

#ifdef TOS
	if (keepPicker) GUI_Mentat_UpdateHelpList(true, false);
	else
#endif
		GUI_Mentat_Draw(true);

	GFX_Screen_SetActive(SCREEN_0);

#if defined(TOS) && !defined(ATARI_ST_ONLY)
	if (!framesReady || s_framePaletteGeneration != Video_Atari_GetPaletteGeneration()) {
		if (nativeBackground && !g_disableOtherMovement) {
			uint8 colours[32] = {0};
			if (GUI_Mentat_PrepareFrames(colours)) GUI_Mentat_WriteFrames(frameName, colours);
		} else {
			GUI_Mentat_PreparePlanarFrames();
		}
	}
#endif
#ifdef TOS
	if (privatePage) {
		s_helpPageRoomIntact = true;
		GUI_Widget_MarkWindowPainted(g_widgetMentatTail);
		Video_Atari_ShowModalPage(false);
	}
#endif
	GUI_Mentat_HelpListLoop();
#ifdef TOS
	if (privatePage && s_helpPageRoomIntact) {
		s_helpPageHouse = g_playerHouseID;
		s_helpPageTop = s_topHelpList;
		s_helpPageSelection = s_selectedHelpSubject;
		s_helpPageSubjectCount = s_numberHelpSubjects;
		Video_Atari_RetainModalPage(ATARI_MODAL_MENTAT);
	}
	GUI_Mentat_FreePlanarFrames();
#endif

	free(g_widgetMentatFirst); g_widgetMentatFirst = NULL;

	Load_Palette_Mercenaries();

	GUI_Widget_Free_WithScrollbar(g_widgetMentatScrollbar);
	g_widgetMentatScrollbar = NULL;

	free(g_widgetMentatScrollUp); g_widgetMentatScrollUp = NULL;
	free(g_widgetMentatScrollDown); g_widgetMentatScrollDown = NULL;
	g_widgetMentatTail = NULL;
	free(s_helpDirectory);
	s_helpDirectory = s_helpSubjects = NULL;
#ifdef TOS
	s_firstHelpSubject = NULL;
	free(s_helpListWidgets);
	s_helpListWidgets = NULL;
	GUI_Mentat_FreeHelpDrawingCaches();
#endif

	/* ENHANCEMENT -- After visiting Mentat (the help) window, auto-repeat of keys gets disabled. */
	if (!g_dune2_enhanced) Input_Flags_ClearBits(INPUT_FLAG_KEY_REPEAT);

	GFX_Screen_SetActive(oldScreenID);
}

/**
 * Handle clicks on the Mentat widget.
 * @return True, always.
 */
bool GUI_Widget_Mentat_Click(Widget *w)
{
	bool keepTiles = false;
	bool privatePage = false;
	bool reused = false;
#ifdef TOS
	uint8 palette[sizeof(g_paletteActive)];
	uint16 cursor = g_cursorSpriteID;
	uint16 widget = g_curWidgetIndex;
#else
	VARIABLE_NOT_USED(w);
#endif

	FILE_TRACE_BEGIN("mentat-help");
#ifdef ATARI_ST_ONLY
	bool restoreEffects = Voice_SuspendBattleEffects();
	if (!Sprites_LoadMentat(g_playerHouseID)) {
		Warning("Mentat Help: cannot load scene sprites\n");
		Voice_ResumeBattleEffects(restoreEffects);
		FILE_TRACE_END();
		return true;
	}
#endif
	ATARI_PACK_ADD(ATARI_PACK_BIT(ATARI_PACK_MENTAT));
	g_cursorSpriteID = 0;

	Sprites_SetMouseSprite(0, 0, g_sprites[0]);

	Sound_Output_Feedback(0xFFFE);

	Driver_Voice_Play(NULL, 0xFF);

	Music_Play(g_table_houseInfo[g_playerHouseID].musicBriefing);

#ifdef TOS
	keepTiles = Video_Atari_CursorDirect();
	if (keepTiles) GUI_Widget_Viewport_ReleaseCursor();
#endif
	if (!keepTiles) Sprites_UnloadTiles();

	Timer_SetTimer(TIMER_GAME, false);

#ifdef TOS
	if (keepTiles) {
		Screen oldScreenID = GFX_Screen_SetActive(SCREEN_0);
		/* Preserve the battlefield with the Help button already released. */
		GUI_Widget_MakeNormal(w, false);
		GFX_Screen_SetActive(oldScreenID);
		privatePage = Video_Atari_BeginRetainedModalPage(
		    g_playerHouseID == s_helpPageHouse ? ATARI_MODAL_MENTAT : ATARI_MODAL_NONE, &reused);
		if (privatePage) memcpy(palette, g_paletteActive, sizeof(palette));
	}
#endif

	if (!keepTiles || privatePage) GUI_Mentat_ShowHelpList(false, privatePage, reused);
	else Warning("Mentat Help: alternate planar page unavailable\n");

#ifdef ATARI_ST_ONLY
	Sprites_UnloadMentat();
#endif
#ifdef TOS
	if (keepTiles) {
		if (privatePage && memcmp(palette, g_paletteActive, sizeof(palette)) != 0) GFX_SetPalette(palette);
		Widget_SetCurrentWidget(widget);
		g_cursorSpriteID = cursor;
		Sprites_SetMouseSprite(0, 0, g_sprites[cursor]);
		Input_History_Clear();
		if (privatePage) Video_Atari_EndModalPage();
	}
#endif

#ifdef ATARI_ST_ONLY
	Voice_ResumeBattleEffects(restoreEffects);
#endif
	Timer_SetTimer(TIMER_GAME, true);

	Driver_Sound_Play(1, 0xFF);

	if (!keepTiles) Sprites_LoadTiles();

	g_textDisplayNeedsUpdate = true;

	if (!keepTiles) GUI_DrawInterfaceAndRadar(SCREEN_0);

	Music_Play(Tools_RandomLCG_Range(0, 5) + 8);

	ATARI_PACK_END();
	FILE_TRACE_END();
	return true;
}

static uint16 GUI_Mentat_LoopInternal(const char *wsaFilename, char *pictureDetails,
	char *text, bool loopAnimation, Widget *w, bool *installedOK, bool fadeIn, void **retainedWSA);

/**
 * Show the Mentat screen.
 * @param spriteBuffer The buffer of the strings.
 * @param wsaFilename The WSA to show.
 * @param w The widgets to handle. Can be NULL for no widgets.
 * @return Return value of GUI_Widget_HandleEvents() or f__B4DA_0AB8_002A_AAB2() (latter when no widgets).
 */
static uint16 GUI_Mentat_ShowInternal(char *stringBuffer, const char *wsaFilename, Widget *w,
	void **retainedWSA)
{
	uint16 ret;
	bool fadeIn = false;
	FILE_TRACE_BEGIN("mentat-dialog");
	ATARI_PACK_ADD(ATARI_PACK_BIT(ATARI_PACK_MENTAT));

	Sprites_UnloadTiles();

#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		fadeIn = GUI_Mentat_BeginPlanarRoom();
		if (!fadeIn) {
			if (wsaFilename != NULL) GUI_Mentat_PresentInstalledStill(wsaFilename);
			Video_Atari_PresentLeave();
			GUI_Mouse_Show_Safe();
		}
	}
#ifndef ATARI_ST_ONLY
	else
#endif
#endif
#ifndef ATARI_ST_ONLY
	{
		GUI_Mentat_Display(wsaFilename, g_playerHouseID);

		GFX_Screen_SetActive(SCREEN_1);

		Widget_SetAndPaintCurrentWidget(8);

		if (wsaFilename != NULL) {
			void *wsa;

			wsa = WSA_LoadFile(wsaFilename, GFX_Screen_Get_ByIndex(SCREEN_2), GFX_Screen_GetSize_ByIndex(SCREEN_2), false, false);
			WSA_DisplayFrame(wsa, 0, g_curWidgetXBase * 8, g_curWidgetYBase, SCREEN_1);
			WSA_Unload(wsa);
		}

		GUI_DrawSprite(SCREEN_1, g_sprites[397 + g_playerHouseID * 15], 397 + g_playerHouseID * 15, GUI_SPRITE_COLOUR_EMBEDDED, g_shoulderLeft, g_shoulderTop, 0, 0);
		GFX_Screen_SetActive(SCREEN_0);

		GUI_Mouse_Hide_Safe();
		GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, SCREEN_HEIGHT, SCREEN_1, SCREEN_0);
		GUI_Mouse_Show_Safe();
		GUI_SetPaletteAnimated(g_palette1, 15);
	}
#endif

#ifdef TOS
	GUI_Mentat_PreparePlanarFrames();
#endif
	ret = GUI_Mentat_LoopInternal(wsaFilename, NULL, stringBuffer, true, NULL, NULL, fadeIn, retainedWSA);

	if (w != NULL) {
#ifdef TOS
		GUI_Widget_PrepareSpriteDraws(w);
#else
		GUI_Widget_DrawAll(w);
#endif
		do {
			ret = GUI_Widget_HandleEvents(w);

			GUI_PaletteAnimate();
			GUI_Mentat_Animation(0);

			sleepIdle();
		} while ((ret & 0x8000) == 0);
#ifdef TOS
		GUI_Widget_FreeSpriteDraws();
#endif
	}

	Input_History_Clear();

#ifdef TOS
	if (retainedWSA == NULL) GUI_Mentat_FreePlanarFrames();
#endif
	if (w != NULL) {
		Load_Palette_Mercenaries();
#ifndef ATARI_ST_ONLY
		Sprites_LoadTiles();
#endif
	}

	ATARI_PACK_END();
	FILE_TRACE_END();
	return ret;
}

uint16 GUI_Mentat_Show(char *stringBuffer, const char *wsaFilename, Widget *w)
{
	return GUI_Mentat_ShowInternal(stringBuffer, wsaFilename, w, NULL);
}

#ifdef ATARI_ST_ONLY
void *GUI_Mentat_ShowHouseNarration(char *text, const char *wsaFilename)
{
	void *wsa = NULL;
	GUI_Mentat_ShowInternal(text, wsaFilename, NULL, &wsa);
	return wsa;
}

uint16 GUI_Mentat_ChooseHouse(void *wsa, Widget *w)
{
	uint16 result;

	do {
		result = GUI_Mentat_LoopInternal(NULL, NULL, NULL, true, w, NULL, false, &wsa);
		if ((result & 0x8000) == 0) sleepIdle();
	} while ((result & 0x8000) == 0);
	if (wsa != NULL) WSA_Unload(wsa);
	GUI_Mentat_FreePlanarFrames();
	return result;
}
#endif

/**
 * Show the briefing screen.
 */
void GUI_Mentat_ShowBriefing(void)
{
	GUI_Mentat_ShowDialog(g_playerHouseID, g_campaignID * 4 + 4, g_scenario.pictureBriefing, g_table_houseInfo[g_playerHouseID].musicBriefing);
}

/**
 * Show the win screen.
 */
void GUI_Mentat_ShowWin(void)
{
	GUI_Mentat_ShowDialog(g_playerHouseID, g_campaignID * 4 + 5, g_scenario.pictureWin, g_table_houseInfo[g_playerHouseID].musicWin);
}

/**
 * Show the lose screen.
 */
void GUI_Mentat_ShowLose(void)
{
	GUI_Mentat_ShowDialog(g_playerHouseID, g_campaignID * 4 + 6, g_scenario.pictureLose, g_table_houseInfo[g_playerHouseID].musicLose);
}

static void GUI_Mentat_SetupPortrait(uint8 houseID)
{
#ifdef ATARI_ST_ONLY
	AtariShape shape;
#else
	int i;

	memset(s_mentatSprites, 0, sizeof(s_mentatSprites));
#endif

	s_eyesLeft = s_eyesRight  = s_mentatSpritePositions[houseID][0];
	s_eyesTop  = s_eyesBottom = s_mentatSpritePositions[houseID][1];

#ifdef ATARI_ST_ONLY
	if (AtariMentatSprites_Get(GUI_Mentat_PortraitID(0), &shape)) {
		s_eyesRight += shape.logicalWidth;
		s_eyesBottom += shape.height;
	}
#else
	for (i = 0; i < 5; i++) {
		s_mentatSprites[MENTAT_EYES][i] = g_sprites[387 + houseID * 15 + i];
	}

	s_eyesRight  += Sprite_GetWidth(s_mentatSprites[MENTAT_EYES][0]);
	s_eyesBottom += Sprite_GetHeight(s_mentatSprites[MENTAT_EYES][0]);
#endif

	s_mouthLeft = s_mouthRight  = s_mentatSpritePositions[houseID][2];
	s_mouthTop  = s_mouthBottom = s_mentatSpritePositions[houseID][3];

#ifdef ATARI_ST_ONLY
	if (AtariMentatSprites_Get(GUI_Mentat_PortraitID(5), &shape)) {
		s_mouthRight += shape.logicalWidth;
		s_mouthBottom += shape.height;
	}
#else
	for (i = 0; i < 5; i++) {
		s_mentatSprites[MENTAT_MOUTH][i] = g_sprites[392 + houseID * 15 + i];
	}

	s_mouthRight  += Sprite_GetWidth(s_mentatSprites[MENTAT_MOUTH][0]);
	s_mouthBottom += Sprite_GetHeight(s_mentatSprites[MENTAT_MOUTH][0]);
#endif

	s_otherLeft = s_mentatSpritePositions[houseID][4];
	s_otherTop  = s_mentatSpritePositions[houseID][5];

#ifndef ATARI_ST_ONLY
	for (i = 0; i < 4; i++) {
		s_mentatSprites[MENTAT_OTHER][i] = g_sprites[398 + houseID * 15 + i];
	}
#endif

	g_shoulderLeft = s_mentatSpritePositions[houseID][6];
	g_shoulderTop  = s_mentatSpritePositions[houseID][7];
}

static bool GUI_Mentat_ComposeBackground(const char *wsaFilename, uint8 houseID)
{
	char textBuffer[16];
	Screen oldScreenID;
	bool loaded;

#ifdef TOS
	/* Some callers, notably security, enter without unloading the map tiles. */
	GUI_Widget_Viewport_ReleaseCursor();
#endif
	snprintf(textBuffer, sizeof(textBuffer), "MENTAT%c.CPS", g_table_houseInfo[houseID].name[0]);
	loaded = Sprites_LoadImage(textBuffer, SCREEN_1, g_palette_998A) == SCREEN_WIDTH * SCREEN_HEIGHT / 8000;

	oldScreenID = GFX_Screen_SetActive(SCREEN_1);

	if (houseID == HOUSE_MERCENARY) {
		File_ReadBlockFile("BENE.PAL", g_palette1, 256 * 3);
	}

	GUI_Mentat_SetupPortrait(houseID);

	Widget_SetAndPaintCurrentWidget(8);

#ifndef ATARI_ST_ONLY
	if (wsaFilename != NULL
#ifdef TOS
	    && !Video_Atari_CursorDirect()
#endif
	) {
		void *wsa;

		wsa = WSA_LoadFile(wsaFilename, GFX_Screen_Get_ByIndex(SCREEN_2), GFX_Screen_GetSize_ByIndex(SCREEN_2), false, false);
		WSA_DisplayFrame(wsa, 0, g_curWidgetXBase * 8, g_curWidgetYBase, SCREEN_1);
		WSA_Unload(wsa);
	}
#else
	VARIABLE_NOT_USED(wsaFilename);
#endif

	GUI_DrawSprite(SCREEN_1, g_sprites[397 + houseID * 15], 397 + houseID * 15, GUI_SPRITE_COLOUR_EMBEDDED, g_shoulderLeft, g_shoulderTop, 0, 0);
	GFX_Screen_SetActive(oldScreenID);
	return loaded;
}

void GUI_Mentat_Display(const char *wsaFilename, uint8 houseID)
{
	GUI_Mentat_ComposeBackground(wsaFilename, houseID);
}

/**
 * Draw sprites and handle mouse in a mentat screen.
 * @param speakingMode If \c 1, the mentat is speaking.
 */
void GUI_Mentat_Animation(uint16 speakingMode)
{
	static uint32 movingEyesTimer = 0;      /* Timer when to change the eyes sprite. */
	static uint16 movingEyesSprite = 0;     /* Index in _mentatSprites of the displayed moving eyes. */
	static uint16 movingEyesNextSprite = 0; /* If not 0, it decides the movingEyesNextSprite */

	static uint32 movingMouthTimer = 0;
	static uint16 movingMouthSprite = 0;

	static uint32 movingOtherTimer = 0;
	static int16 otherSprite = 0;

	bool partNeedsRedraw;
	uint16 i;

	if (movingOtherTimer < g_timerGUI && !g_disableOtherMovement) {
		if (movingOtherTimer != 0) {
#ifdef ATARI_ST_ONLY
			AtariShape shape;
			if (abs(otherSprite) >= 3 || !AtariMentatSprites_Get(GUI_Mentat_PortraitID(12 + abs(otherSprite)), &shape)) {
#else
			if (s_mentatSprites[MENTAT_OTHER][1 + abs(otherSprite)] == NULL) {
#endif
				otherSprite = 1 - otherSprite;
			} else {
				otherSprite++;
			}

			GUI_Mentat_DrawFrame(MENTAT_OTHER, abs(otherSprite), s_otherLeft, s_otherTop);
		}

		switch (g_playerHouseID) {
			case HOUSE_HARKONNEN:
				movingOtherTimer = g_timerGUI + 300 * 60;
				break;
			case HOUSE_ATREIDES:
				movingOtherTimer = g_timerGUI + 60 * Tools_RandomLCG_Range(1,3);
				break;
			case HOUSE_ORDOS:
				if (otherSprite != 0) {
					movingOtherTimer = g_timerGUI + 6;
				} else {
					movingOtherTimer = g_timerGUI + 60 * Tools_RandomLCG_Range(10, 19);
				}
				break;
			default:
				break;
		}
	}

	if (speakingMode == 1) {
		if (movingMouthTimer < g_timerGUI) {
			movingMouthSprite = Tools_RandomLCG_Range(0, 4);
			GUI_Mentat_DrawFrame(MENTAT_MOUTH, movingMouthSprite, s_mouthLeft, s_mouthTop);

			switch (movingMouthSprite) {
				case 0:
					movingMouthTimer = g_timerGUI + Tools_RandomLCG_Range(7, 30);
					break;
				case 1:
				case 2:
				case 3:
					movingMouthTimer = g_timerGUI + Tools_RandomLCG_Range(6, 10);
					break;
				case 4:
					movingMouthTimer = g_timerGUI + Tools_RandomLCG_Range(5, 6);
					break;
				default:
					break;
			}
		}
	} else {
		partNeedsRedraw = false;

		if (Input_Test(0x41) == 0 && Input_Test(0x42) == 0) {
			if (movingMouthSprite != 0) {
				movingMouthSprite = 0;
				movingMouthTimer = 0;
				partNeedsRedraw = true;
			}
		} else if (Mouse_InsideRegion(s_mouthLeft, s_mouthTop, s_mouthRight, s_mouthBottom) != 0) {
			if (movingMouthTimer != 0xFFFFFFFF) {
				movingMouthTimer = 0xFFFFFFFF;
				movingMouthSprite = Tools_RandomLCG_Range(1, 4);
				partNeedsRedraw = true;
			}
		} else {
			if (movingMouthSprite != 0) {
				movingMouthSprite = 0;
				movingMouthTimer = 0;
				partNeedsRedraw = true;
			}
		}

		if (partNeedsRedraw)
			GUI_Mentat_DrawFrame(MENTAT_MOUTH, movingMouthSprite, s_mouthLeft, s_mouthTop);
	}

	partNeedsRedraw = false;

	if (Input_Test(0x41) != 0 || Input_Test(0x42) != 0) {
		if (Mouse_InsideRegion(s_eyesLeft, s_eyesTop, s_eyesRight, s_eyesBottom) != 0) {
			if (movingEyesSprite != 0x4) {
				partNeedsRedraw = true;
				movingEyesSprite = (movingEyesSprite == 3) ? 4 : 3;
				movingEyesNextSprite = 0;
				movingEyesTimer = 0;
			}

			if (partNeedsRedraw)
				GUI_Mentat_DrawFrame(MENTAT_EYES, movingEyesSprite, s_eyesLeft, s_eyesTop);

			return;
		}
	}

	if (Mouse_InsideRegion((int16)s_eyesLeft - 16, (int16)s_eyesTop - 8, s_eyesRight + 16, s_eyesBottom + 24) != 0) {
		if (Mouse_InsideRegion((int16)s_eyesLeft - 8, s_eyesBottom, s_eyesRight + 8, SCREEN_HEIGHT - 1) != 0) {
			i = 3;
		} else {
			if (Mouse_InsideRegion(s_eyesRight, (int16)s_eyesTop - 8, s_eyesRight + 16, s_eyesBottom + 8) != 0) {
				i = 2;
			} else {
				i = (Mouse_InsideRegion((int16)s_eyesLeft - 16, (int16)s_eyesTop - 8, s_eyesLeft, s_eyesBottom + 8) == 0) ? 0 : 1;
			}
		}

		if (i != movingEyesSprite) {
			partNeedsRedraw = true;
			movingEyesSprite = i;
			movingEyesNextSprite = 0;
			movingEyesTimer = g_timerGUI;
		}
	} else {
		if (movingEyesTimer >= g_timerGUI) return;

		partNeedsRedraw = true;
		if (movingEyesNextSprite != 0) {
			movingEyesSprite = movingEyesNextSprite;
			movingEyesNextSprite = 0;

			if (movingEyesSprite != 4) {
				movingEyesTimer = g_timerGUI + Tools_RandomLCG_Range(20, 180);
			} else {
				movingEyesTimer = g_timerGUI + Tools_RandomLCG_Range(12, 30);
			}
		} else {
			i = 0;
			switch (speakingMode) {
				case 0:
					i = Tools_RandomLCG_Range(0, 7);
					if (i > 5) {
						i = 1;
					} else {
						if (i == 5) {
							i = 4;
						}
					}
					break;

				case 1:
					if (movingEyesSprite != ((!g_interrogation) ? 0 : 3)) {
						i = 0;
					} else {
						i = Tools_RandomLCG_Range(0, 17);
						if (i > 9) {
							i = 0;
						} else {
							if (i >= 5) {
								i = 4;
							}
						}
					}
					break;

				default:
					i = Tools_RandomLCG_Range(0, 15);
					if (i > 10) {
						i = 2;
					} else {
						if (i >= 5) {
							i = 4;
						}
					}
					break;
			}

			if ((i == 2 && movingEyesSprite == 1) || (i == 1 && movingEyesSprite == 2)) {
				movingEyesNextSprite = i;
				movingEyesSprite = 0;
				movingEyesTimer = g_timerGUI + Tools_RandomLCG_Range(1, 5);
			} else {
				if (i != movingEyesSprite && (i == 4 || movingEyesSprite == 4)) {
					movingEyesNextSprite = i;
					movingEyesSprite = 3;
					movingEyesTimer = g_timerGUI;
				} else {
					movingEyesSprite = i;
					if (i != 4) {
						movingEyesTimer = g_timerGUI + Tools_RandomLCG_Range(15, 180);
					} else {
						movingEyesTimer = g_timerGUI + Tools_RandomLCG_Range(6, 60);
					}
				}
			}

			if (g_interrogation && movingEyesSprite == 0) movingEyesSprite = 3;
		}
	}

	if (partNeedsRedraw)
		GUI_Mentat_DrawFrame(MENTAT_EYES, movingEyesSprite, s_eyesLeft, s_eyesTop);
}

/**
 * Select a new subject, move the list of help subjects displayed, if necessary.
 * @param difference Number of subjects to jump.
 */
void GUI_Mentat_SelectHelpSubject(int16 difference)
{
	if (difference > 0) {
		if (s_topHelpList + 11 >= s_numberHelpSubjects) return;
		if (difference + s_topHelpList + 11 > s_numberHelpSubjects) {
			difference = s_numberHelpSubjects - (s_topHelpList + 11);
		}
		s_topHelpList += difference;

		while (difference-- != 0) {
			s_helpSubjects = String_NextString(s_helpSubjects);
		}
		return;
	}

	if (difference < 0) {
		difference = -difference;

		if ((int16)s_topHelpList < difference) {
			difference = s_topHelpList;
		}

		s_topHelpList -= difference;

		while (difference-- != 0) {
			s_helpSubjects = String_PrevString(s_helpSubjects);
		}
		return;
	}
}

/** Create the widgets of the mentat help screen. */
void GUI_Mentat_Create_HelpScreen_Widgets(void)
{
	static char empty[2] = "";
	uint16 ypos;
	Widget *w;
	int i;

	if (g_widgetMentatScrollbar != NULL) {
		GUI_Widget_Free_WithScrollbar(g_widgetMentatScrollbar);
		g_widgetMentatScrollbar = NULL;
	}

	free(g_widgetMentatScrollUp); g_widgetMentatScrollUp = NULL;
	free(g_widgetMentatScrollDown); g_widgetMentatScrollDown = NULL;

	g_widgetMentatTail = NULL;
	ypos = 8;

#ifdef ATARI_ST_ONLY
	w = s_helpListWidgets;
#else
#ifdef TOS
	if (Video_Atari_CursorDirect()) w = s_helpListWidgets;
	else
#endif
		w = GFX_Screen_Get_ByIndex(SCREEN_2);
#endif

	memset(w, 0, MENTAT_HELP_WIDGET_COUNT * sizeof(*w));

	for (i = 0; i < MENTAT_HELP_WIDGET_COUNT; i++) {
		w->index = i + 2;

		memset(&w->flags, 0, sizeof(w->flags));
		w->flags.buttonFilterLeft = 9;
		w->flags.buttonFilterRight = 1;

		w->clickProc = &GUI_Mentat_List_Click;

		w->drawParameterDown.text     = empty;
		w->drawParameterSelected.text = empty;
		w->drawParameterNormal.text   = empty;

		w->drawModeNormal = DRAW_MODE_TEXT;

		memset(&w->state, 0, sizeof(w->state));

		w->offsetX        = 24;
		w->offsetY        = ypos;
		w->width          = 0x88;
		w->height         = 8;
		w->parentID       = 8;

		if (g_widgetMentatTail != NULL) {
			g_widgetMentatTail = GUI_Widget_Link(g_widgetMentatTail, w);
		} else {
			g_widgetMentatTail = w;
		}

		ypos += 8;
		w++;
	}

	GUI_Widget_MakeInvisible(g_widgetMentatTail);
	GUI_Widget_MakeInvisible(w - 1);

	g_widgetMentatScrollbar = GUI_Widget_Allocate_WithScrollbar(15, 8, HELP_SCROLLBAR_X, 24, 8, 72, &GUI_Mentat_ScrollBar_Draw);

	g_widgetMentatTail = GUI_Widget_Link(g_widgetMentatTail, g_widgetMentatScrollbar);

	g_widgetMentatScrollDown = GUI_Widget_AllocateScrollBtn(16, 0, HELP_SCROLLBAR_X, 96, g_sprites[385], g_sprites[386], GUI_Widget_Get_ByIndex(g_widgetMentatTail, 15), true);
	g_widgetMentatScrollDown->shortcut  = 0;
	g_widgetMentatScrollDown->shortcut2 = 0;
	g_widgetMentatScrollDown->parentID  = 8;
	g_widgetMentatTail = GUI_Widget_Link(g_widgetMentatTail, g_widgetMentatScrollDown);

	g_widgetMentatScrollUp = GUI_Widget_AllocateScrollBtn(17, 0, HELP_SCROLLBAR_X, 16, g_sprites[383], g_sprites[384], GUI_Widget_Get_ByIndex(g_widgetMentatTail, 15), false);
	g_widgetMentatScrollUp->shortcut  = 0;
	g_widgetMentatScrollUp->shortcut2 = 0;
	g_widgetMentatScrollUp->parentID  = 8;
	g_widgetMentatTail = GUI_Widget_Link(g_widgetMentatTail, g_widgetMentatScrollUp);
#ifdef ATARI_ST_ONLY
	Widget *arrows[] = {g_widgetMentatScrollDown, g_widgetMentatScrollUp};
	for (uint16 i = 0; i < 2; i++) {
		Widget *arrow = arrows[i];
		uint16 id = 385 - i * 2;
		AtariShape shape;
		arrow->drawModeNormal = arrow->drawModeSelected = arrow->drawModeDown = DRAW_MODE_MENTAT_SPRITE;
		arrow->drawParameterNormal.spriteID = arrow->drawParameterSelected.spriteID = id;
		arrow->drawParameterDown.spriteID = id + 1;
		if (AtariMentatSprites_Get(id, &shape)) {
			arrow->width = shape.logicalWidth * 8;
			arrow->height = shape.height;
		}
	}
#endif

	g_widgetMentatTail = GUI_Widget_Link(g_widgetMentatTail, g_widgetMentatFirst);

	GUI_Widget_Draw(g_widgetMentatFirst);
}

static bool GUI_Mentat_ReadTopic(uint32 offset)
{
#ifdef ATARI_ST_ONLY
	if (String_HelpReadTopic(s_mentatFilename, offset, g_readBuffer, g_readBufferSize)) return true;
	Warning("Mentat Help: cannot read prepared topic from %s; check INSTALL.TOS assets\n", s_mentatFilename);
	return false;
#else
	uint8 info[12], fileID;
	uint32 length, size;
	char *compressed = NULL;
	bool decoded = false;

	fileID = ChunkFile_Open(s_mentatFilename);
	if (fileID == FILE_INVALID) goto done;
	if (ChunkFile_Seek(fileID, HTOBE32(CC_INFO)) < sizeof(info)) goto close;
	File_Seek(fileID, 8, 1);
	if (File_Read(fileID, info, sizeof(info)) != sizeof(info)) goto close;
	length = READ_BE_UINT32(info + 8);
	size = File_GetSize(fileID);
	if (offset >= size || length == 0) goto close;
	/* INFO is a maximum; the final topic can end before that many bytes remain. */
	if (length > size - offset) length = size - offset;
	compressed = malloc(length);
	if (compressed == NULL) goto close;
	File_Seek(fileID, offset, 0);
	if (File_Read(fileID, compressed, length) != length) goto close;
	for (uint32 i = 0; i < length; i++) {
		if (compressed[i] == '\0') {
			String_DecompressAndTranslate(compressed, g_readBuffer, g_readBufferSize);
			decoded = true;
			break;
		}
		if (compressed[i] == '\x1b') i++; /* The decoder consumes the escaped byte as data. */
	}
close:
	ChunkFile_Close(fileID);
done:
	free(compressed);
	if (!decoded) Warning("Mentat Help: cannot read topic from %s\n", s_mentatFilename);
	return decoded;
#endif
}

static void GUI_Mentat_ShowHelp(void)
{
	uint8 *subject;
	uint16 i;
	bool noDesc;
	uint32 offset;
	char *desc;
	char *picture;
	char *text;
	bool loopAnimation;

	subject = s_helpSubjects;

	for (i = 0; i < s_selectedHelpSubject; i++) subject = String_NextString(subject);

	noDesc = (subject[5] == '0');	/* or no WSA file ? */
	/* subject + 1 is odd for half the entries : read the offset byte by byte,
	 * a misaligned uint32 access is an address error on 68000 */
	offset = READ_BE_UINT32(subject + 1);

	if (!GUI_Mentat_ReadTopic(offset)) return;

	/* skip WSA file name (or string index) */
	text = strpbrk(g_readBuffer, "*?");
	if (text == NULL) {
		Warning("Mentat Help: missing topic separator in %s\n", s_mentatFilename);
		return;
	}

	loopAnimation = (*text == '*') ? true : false;

	*text++ = '\0';

	if (noDesc) {
		uint16 index;

		picture = g_scenario.pictureBriefing;
		desc    = NULL;
		text    = (char *)g_readBuffer;

		index = *text - 44 + g_campaignID * 4 + STR_HOUSE_HARKONNENFROM_THE_DARK_WORLD_OF_GIEDI_PRIME_THE_SAVAGE_HOUSE_HARKONNEN_HAS_SPREAD_ACROSS_THE_UNIVERSE_A_CRUEL_PEOPLE_THE_HARKONNEN_ARE_RUTHLESS_TOWARDS_BOTH_FRIEND_AND_FOE_IN_THEIR_FANATICAL_PURSUIT_OF_POWER + g_playerHouseID * 40;

		strncpy(g_readBuffer, String_Get_ByIndex(index), g_readBufferSize);
	} else {
		picture = (char *)g_readBuffer;
		desc    = text;

		while (*text != '\0' && *text != 0xC) text++;
		if (*text != '\0') *text++ = '\0';
	}

#ifdef TOS
	/* A topic can replace more than just the picker pixels. */
	s_helpPageRoomIntact = false;
#ifdef ATARI_ST_ONLY
	/* The next picker redraw rebuilds these after topic playback frees its buffers. */
	GUI_Mentat_FreeHelpDrawingCaches();
#endif
#endif
	GUI_Mentat_Loop(picture, desc, text, loopAnimation, g_widgetMentatFirst);

	GUI_Widget_MakeNormal(g_widgetMentatFirst, false);

	GUI_Mentat_Create_HelpScreen_Widgets();

	GUI_Mentat_Draw(true);
}

/**
 * Handles Click event for list in mentat window.
 *
 * @param w The widget.
 */
bool GUI_Mentat_List_Click(Widget *w)
{
	uint16 index;
	Widget *w2;

	index = s_selectedHelpSubject + 3;

	if (w->index != index) {
		w2 = GUI_Widget_Get_ByIndex(g_widgetMentatTail, index);

		if (w2->stringID == 0x31) {
			w2->fgColourDown   = GUI_Mentat_HelpSubjectColour(false);
			w2->fgColourNormal = w2->fgColourDown;
		}

		if (w->stringID == 0x31) {
			w->fgColourDown   = GUI_Mentat_HelpSubjectColour(true);
			w->fgColourNormal = w->fgColourDown;
		}

		GUI_Widget_MakeNormal(w2, false);
		GUI_Widget_MakeNormal(w, false);

		s_selectedHelpSubject = w->index - 3;
		return true;
	}

	if ((w->state.buttonState & 0x11) == 0 && !s_selectMentatHelp) return true;

	if (w->stringID != 0x31) return true;

	GUI_Widget_MakeNormal(w, false);

	GUI_Mentat_ShowHelp();

	Input_HandleInput(0x841);
	Input_HandleInput(0x842);
	return false;
}

void GUI_Mentat_ScrollBar_Draw(Widget *w)
{
	GUI_Mentat_SelectHelpSubject(GUI_Get_Scrollbar_Position(w) - s_topHelpList);
	GUI_Mentat_Draw(false);
}

#ifndef ATARI_ST_ONLY
static bool GUI_Mentat_DrawInfo(char *text, uint16 left, uint16 top, uint16 height, uint16 skip, int16 lines, uint16 flags)
{
	Screen oldScreenID;

	if (lines <= 0) return false;

	oldScreenID = GFX_Screen_SetActive(SCREEN_2);

	while (skip-- != 0) text += strlen(text) + 1;

	while (lines-- != 0) {
		if (*text != '\0') GUI_DrawText_Wrapper(text, left, top, g_curWidgetFGColourBlink, 0, flags);
		top += height;
		text += strlen(text) + 1;
	}

	GFX_Screen_SetActive(oldScreenID);

	return true;
}
#endif

#ifdef TOS
typedef struct MentatPlanarOverlay {
	uint16 *pixels;
	uint16 *masks;
	uint16 width, height, lines;
	bool ready;
} MentatPlanarOverlay;

static void GUI_Mentat_FreePlanarOverlay(MentatPlanarOverlay *overlay)
{
	if (overlay == NULL) return;
	free(overlay->pixels);
	free(overlay->masks);
	free(overlay);
}

static bool GUI_Mentat_PreparePlanarShoulder(void)
{
#ifdef ATARI_ST_ONLY
	AtariShape shape;
	uint16 left = g_curWidgetXBase << 3, top = g_curWidgetYBase;
	int16 x = g_shoulderLeft - left, y = g_shoulderTop - top;
	uint16 width = g_curWidgetWidth << 3, height = g_curWidgetHeight;

	memset(&s_planarShoulder, 0, sizeof(s_planarShoulder));
	if (!AtariMentatSprites_Get(GUI_Mentat_PortraitID(10), &shape) ||
	    x + shape.logicalWidth <= 0 || y + shape.height <= 0 || x >= width || y >= height) return true;
	/* Stock shoulders are aligned and fit inside the Mentat WSA panel. */
	if (x < 0 || y < 0 || (x & 15) || x + shape.width > ((width + 15) & ~15) ||
	    y + shape.height > height) return false;
	s_planarShoulder.pixels = shape.pixels;
	s_planarShoulder.left = left;
	s_planarShoulder.top = top;
	s_planarShoulder.x = x;
	s_planarShoulder.y = y;
	s_planarShoulder.groups = shape.width / 16;
	s_planarShoulder.rows = shape.height;
	return true;
#else
	uint8 *sprite = g_sprites[397 + g_playerHouseID * 15];
	uint16 left = g_curWidgetXBase << 3, top = g_curWidgetYBase;
	uint16 width = g_curWidgetWidth << 3, height = g_curWidgetHeight;
	uint16 generation = Video_Atari_GetPaletteGeneration();
	int16 x = g_shoulderLeft - left, y = g_shoulderTop - top;
	int16 right = x + Sprite_GetWidth(sprite), bottom = y + Sprite_GetHeight(sprite);
	int16 clipX = x > 0 ? x : 0, clipY = y > 0 ? y : 0;
	uint16 first = clipX & ~15, firstRow = clipY & ~3;
	uint16 stride, rows, groups, row, col, cells;
	uint16 *pixels, *masks;
	uint8 *chunky;

	if (s_planarShoulder.sprite == sprite && s_planarShoulder.generation == generation &&
	    s_planarShoulder.left == left && s_planarShoulder.top == top &&
	    s_planarShoulder.width == width && s_planarShoulder.height == height &&
	    s_planarShoulder.shoulderX == x && s_planarShoulder.shoulderY == y) return true;

	free((void *)s_planarShoulder.pixels);
	memset(&s_planarShoulder, 0, sizeof(s_planarShoulder));
	if (right > (int16)width) right = width;
	if (bottom > (int16)height) bottom = height;
	if (right <= clipX || bottom <= clipY) return true;
	stride = ((right + 15) & ~15) - first;
	rows = bottom - firstRow;
	groups = stride >> 4;
	cells = groups * rows;
	chunky = calloc(stride, rows);
	pixels = malloc((size_t)cells * 5 * sizeof(*pixels));
	if (chunky == NULL || pixels == NULL) {
		free(chunky);
		free(pixels);
		return false;
	}

	GUI_DrawSpriteOpacity(chunky, stride, rows, sprite, x - first, y - firstRow);
	masks = pixels + cells * 4;
	for (row = 0; row < rows; row++) {
		for (col = 0; col < groups; col++) {
			const uint8 *src = chunky + (uint32)row * stride + col * 16;
			uint16 bit, mask = 0;
			for (bit = 0; bit < 16; bit++)
				mask = (mask << 1) | (first + col * 16 + bit < width && src[bit] != 0);
			*masks++ = mask;
		}
	}
	memset(chunky, 0, (size_t)stride * rows);
	GUI_DrawSpriteToBuffer(chunky, stride, rows, sprite, x - first, y - firstRow);
	/* Group/4-row alignment keeps the original panel-relative dither phase. */
	Video_Atari_EncodePlanar(chunky, pixels, stride, rows);
	free(chunky);

	s_planarShoulder.sprite = sprite;
	s_planarShoulder.pixels = pixels;
	s_planarShoulder.generation = generation;
	s_planarShoulder.left = left;
	s_planarShoulder.top = top;
	s_planarShoulder.width = width;
	s_planarShoulder.height = height;
	s_planarShoulder.shoulderX = x;
	s_planarShoulder.shoulderY = y;
	s_planarShoulder.x = first;
	s_planarShoulder.y = firstRow;
	s_planarShoulder.groups = groups;
	s_planarShoulder.rows = rows;
	return true;
#endif
}

static MentatPlanarOverlay *GUI_Mentat_CreatePlanarOverlay(void)
{
	MentatPlanarOverlay *overlay = calloc(1, sizeof(*overlay));
	uint32 size;

	if (overlay != NULL) {
		overlay->width = ((g_curWidgetWidth << 3) + 15) & ~15;
		overlay->height = g_curWidgetHeight;
		size = (uint32)overlay->width * overlay->height;
		#ifndef ATARI_ST_ONLY
		overlay->pixels = malloc(size / 2);
		#endif
		overlay->masks = calloc(1, size / 8);
		if (
		#ifndef ATARI_ST_ONLY
		    overlay->pixels != NULL &&
		#endif
		    overlay->masks != NULL &&
		    GUI_Mentat_PreparePlanarShoulder())
			return overlay;
	}
	GUI_Mentat_FreePlanarOverlay(overlay);
	Warning("Mentat planar overlay: out of memory\n");
	return NULL;
}

#ifndef ATARI_ST_ONLY
static bool GUI_Mentat_DrawPlanarDescription(MentatPlanarOverlay *overlay, const char *text, uint16 lines)
{
	GUITextState saved, style;
	uint16 y, groups = overlay->width >> 4, width = g_curWidgetWidth << 3;
	bool ok = true;

	GUI_TextState_Get(&saved);
	GUI_DrawText_Wrapper(NULL, 0, 0, g_curWidgetFGColourBlink, 0, 0x31);
	GUI_TextState_Get(&style);
	if (!GUI_Glyph_Usable(style.font)) ok = false;
	for (y = 3; ok && lines != 0 && y < overlay->height; y += 8, lines--) {
		const unsigned char *s = (const unsigned char *)text;
		uint16 x = 5, count = 0;

		for (; *s != '\0'; s++) {
			const FontChar *fc;
			int advance;

			if (*s >= style.font->count || *s == '\r' || *s == '\n') break;
			fc = &style.font->chars[*s];
			advance = fc->width + style.spacing;
			if (advance < 0 ||
			    (FONT_CHAR_PRESENT(fc) && x < width &&
			     (x + fc->width > overlay->width || ++count > GLYPH_MAX_CHARS))) break;
			x += advance;
		}
		if (*s != '\0' ||
		    GUI_Glyph_LineAtY(style.font, style.colours, text, 5, groups, overlay->height - y,
		                      overlay->pixels + y * groups * 4, groups * 4,
		                      overlay->masks + y * groups, groups, y) == GLYPH_LINE_UNSUPPORTED) {
			ok = false;
			break;
		}
		text = (const char *)s + 1;
	}
	GUI_TextState_Set(&saved);
	return ok;
}

/* -1 on failure, 0 if retained, 1 if rebuilt. */
static int GUI_Mentat_BuildPlanarOverlay(MentatPlanarOverlay *overlay, const char *text, uint16 lines)
{
	uint16 row, x, groups = overlay->width >> 4, width = g_curWidgetWidth << 3;

	if (overlay->ready && overlay->lines == lines) return 0;
	overlay->ready = false;
	memset(overlay->masks, 0, (uint32)groups * overlay->height * sizeof(*overlay->masks));
	memset(overlay->pixels, 0, (uint32)overlay->width * overlay->height / 2);
	if (lines != 0 && !GUI_Mentat_DrawPlanarDescription(overlay, text, lines)) {
		Warning("Mentat: cannot render planar topic description\n");
		return -1;
	}
	if (width & 15) {
		const uint16 clip = 0xFFFFu << (16 - (width & 15));
		for (row = 0; row < overlay->height; row++)
			overlay->masks[row * groups + groups - 1] &= clip;
	}
	if (s_planarShoulder.pixels != NULL) {
		uint16 shoulderGroups = s_planarShoulder.groups, rows = s_planarShoulder.rows;
		const uint16 *masks = s_planarShoulder.pixels + (uint32)shoulderGroups * rows * 4;
		uint16 *dst = overlay->masks + s_planarShoulder.y * groups + (s_planarShoulder.x >> 4);
		uint16 *pixels = overlay->pixels +
		    Video_Atari_PlanarOffset(groups * 4, s_planarShoulder.x, s_planarShoulder.y);
		Video_Atari_MergePlanarRows(pixels, groups * 4, s_planarShoulder.pixels,
		    shoulderGroups * 4, masks, shoulderGroups, shoulderGroups, rows);
		for (row = 0; row < rows; row++)
			for (x = 0; x < shoulderGroups; x++)
				dst[row * groups + x] |= masks[row * shoulderGroups + x];
	}
	overlay->lines = lines;
	overlay->ready = true;
	return 1;
}

static bool GUI_Mentat_PresentPlanarFrame(void *wsa, MentatPlanarOverlay *overlay, char *text, uint16 lines)
{
	int rebuilt = GUI_Mentat_BuildPlanarOverlay(overlay, text, lines);
	bool presented = true;

	if (rebuilt < 0) return false;
	if (wsa == NULL && rebuilt == 0) return true;
	GUI_Mouse_Hide_InWidget(g_curWidgetIndex);
	if (wsa != NULL)
		presented = WSA_PresentPlanar(wsa, g_curWidgetXBase << 3, g_curWidgetYBase,
		                            overlay->pixels, overlay->masks, rebuilt != 0);
	else {
		Video_Atari_PresentPlanarText(overlay->pixels, overlay->masks, overlay->width,
		                            overlay->height, g_curWidgetXBase << 3, g_curWidgetYBase);
		Video_Atari_DisplayListFlush();
	}
	GUI_Mouse_Show_InWidget();
	if (!presented) Warning("Mentat planar WSA presentation failed\n");
	return presented;
}
#else
static bool GUI_Mentat_PresentPlanarFrame(void *wsa, MentatPlanarOverlay *overlay, char *text, uint16 lines)
{
	VARIABLE_NOT_USED(wsa);
	uint16 groups = overlay->width / 16;
	uint16 x = g_curWidgetXBase << 3, y = g_curWidgetYBase;
	uint16 width = g_curWidgetWidth << 3;
	uint16 edge = (width & 15) ? 0xffffu << (16 - (width & 15)) : 0xffff;
	if (!overlay->ready) {
		const struct MentatPlanarShoulder *s = &s_planarShoulder;
		if (s->pixels != NULL) {
			const uint16 *mask = s->pixels + (uint32)s->groups * s->rows * 4;
			uint16 shoulderWidth = min(s->groups * 16, width - s->x);
			Video_Atari_PublishNativeRect(s->pixels, mask, s->groups * 16, 0,
			    shoulderWidth, s->rows, x + s->x, y + s->y);
			for (uint16 r = 0; r < s->rows; r++)
				for (uint16 g = 0; g < s->groups; g++)
					overlay->masks[(s->y + r) * groups + s->x / 16 + g] |= mask[r * s->groups + g];
		}
		for (uint16 row = 0; row < overlay->height; row++)
			overlay->masks[row * groups + groups - 1] |= (uint16)~edge;
		overlay->ready = true;
	}
	if (lines <= overlay->lines) return true;
	GUITextState saved, style;
	GUI_TextState_Get(&saved);
	GUI_DrawText_Wrapper(NULL, 0, 0, g_curWidgetFGColourBlink, 0, 0x31);
	GUI_TextState_Get(&style);
	bool ok = GUI_Glyph_Usable(style.font) && style.font->height <= 8;
	for (uint16 i = 0; ok && i < overlay->lines; i++) text += strlen(text) + 1;
	while (ok && overlay->lines < lines) {
		uint16 row = 3 + overlay->lines * 8;
		if (row >= overlay->height) break;
		uint16 rows = min(overlay->height - row, style.font->height);
		uint16 pixels[8 * SCREEN_WIDTH / 4], masks[8 * SCREEN_WIDTH / 16] = {0};
		ok = GUI_Glyph_LineAtY(style.font, style.colours, text, 5, groups, rows,
		    pixels, groups * 4, masks, groups, row) != GLYPH_LINE_UNSUPPORTED;
		if (!ok) break;
		for (uint16 r = 0; r < rows; r++) {
			masks[r * groups + groups - 1] &= edge;
			for (uint16 g = 0; g < groups; g++) {
				uint16 *protect = overlay->masks + (row + r) * groups + g;
				masks[r * groups + g] &= ~*protect;
				*protect |= masks[r * groups + g];
			}
		}
		Video_Atari_PublishNativeRect(pixels, masks, overlay->width, 0, width, rows, x, y + row);
		text += strlen(text) + 1;
		overlay->lines++;
	}
	GUI_TextState_Set(&saved);
	return ok;
}
#endif

enum {
	MENTAT_NARRATION_ROWS = 40,
	MENTAT_NARRATION_WORDS = SCREEN_WIDTH / 4,
	MENTAT_NARRATION_BYTES = MENTAT_NARRATION_ROWS * MENTAT_NARRATION_WORDS * sizeof(uint16)
};

/* Narration pages contain CR-separated lines, unlike picture descriptions. */
static bool GUI_Mentat_NarrationText(const char *text, const GUITextState *style, uint16 *pixels)
{
	const Font *font = style->font;
	uint16 y = 1;

	if (!GUI_Glyph_Usable(font) || font->height == 0 || style->colours[0] != 0) return false;
	while (*text != '\0' && y < MENTAT_NARRATION_ROWS) {
		char line[GLYPH_MAX_CHARS + 1];
		uint16 x = 4, length = 0;

		while (*text != '\0' && *text != '\r' && *text != '\n') {
			unsigned char c = (unsigned char)*text;
			int advance;

			if (c >= font->count) return false;
			advance = font->chars[c].width + style->spacing;
			if (advance < 0) return false;
			if (x + advance > SCREEN_WIDTH) break;
			if (length == GLYPH_MAX_CHARS) return false;
			line[length++] = *text++;
			x += advance;
		}
		line[length] = '\0';
		if (pixels != NULL && length != 0 &&
		    GUI_Glyph_LineAtY(font, style->colours, line, 4, SCREEN_WIDTH / 16,
		                      MENTAT_NARRATION_ROWS - y, pixels + y * MENTAT_NARRATION_WORDS,
		                      MENTAT_NARRATION_WORDS, NULL, 0, y) == GLYPH_LINE_UNSUPPORTED)
			return false;
		while (*text == '\r' || *text == '\n') text++;
		y += font->height;
	}
	return true;
}

void GUI_Mentat_EndNarration(MentatNarration *strip)
{
	if (strip->background == NULL) return;
	Video_Atari_PresentRestore(0, 0, SCREEN_WIDTH, MENTAT_NARRATION_ROWS, strip->background);
	free(strip->background);
	strip->background = NULL;
	if (strip->mouseRestricted) {
		Mouse_SetRegion(strip->mouseLeft, strip->mouseTop, strip->mouseRight, strip->mouseBottom);
		strip->mouseRestricted = false;
	}
}

bool GUI_Mentat_BeginNarration(MentatNarration *strip, GUITextState *style,
                                      const char *text, uint16 pages)
{
	GUITextState saved;
	uint16 top;
	uint8 *background;

	GUI_TextState_Get(&saved);
	GUI_DrawText_Wrapper(NULL, 0, 0, g_curWidgetFGColourBlink, 0, 0x32);
	GUI_TextState_Get(style);
	GUI_TextState_Set(&saved);
	while (pages-- != 0) {
		if (!GUI_Mentat_NarrationText(text, style, NULL)) return false;
		text += strlen(text) + 1;
	}

	background = malloc(
#ifndef ATARI_ST_ONLY
	    2 *
#endif
	    MENTAT_NARRATION_BYTES);
	if (background == NULL) {
		Warning("Mentat narration: out of memory for background\n");
		return false;
	}
	if (!Video_Atari_PresentSave(0, 0, SCREEN_WIDTH, MENTAT_NARRATION_ROWS, background)) {
		free(background);
		return false;
	}
	strip->background = background;
	/* The region limits the hotspot, not the top of the drawn sprite. */
	top = MENTAT_NARRATION_ROWS + g_mouseSpriteHotspotY;
	if (top > g_mouseRegionTop && top <= g_mouseRegionBottom) {
		strip->mouseLeft = g_mouseRegionLeft;
		strip->mouseTop = g_mouseRegionTop;
		strip->mouseRight = g_mouseRegionRight;
		strip->mouseBottom = g_mouseRegionBottom;
		strip->mouseRestricted = true;
		Mouse_SetRegion(strip->mouseLeft, top, strip->mouseRight, strip->mouseBottom);
		if (g_mouseY < top) GUI_Mouse_SetPosition(g_mouseX, top);
	}
	return true;
}

void GUI_Mentat_PresentNarration(const MentatNarration *strip, const GUITextState *style,
                                        const char *text)
{
	int8 spacing = g_fontCharOffset;
	bool drawn;

	if (text == NULL) {
		Video_Atari_PresentRestore(0, 0, SCREEN_WIDTH, MENTAT_NARRATION_ROWS, strip->background);
		return;
	}
#ifdef ATARI_ST_ONLY
	uint8 *work = (uint8 *)Video_Atari_LiveBegin(0, 0, SCREEN_WIDTH, MENTAT_NARRATION_ROWS);
#else
	uint8 *work = strip->background + MENTAT_NARRATION_BYTES;
#endif
	memcpy(work, strip->background, MENTAT_NARRATION_BYTES);
	g_fontCharOffset = style->spacing;
	drawn = GUI_Mentat_NarrationText(text, style, (uint16 *)work);
	g_fontCharOffset = spacing;
#ifdef ATARI_ST_ONLY
	if (!drawn) {
		Warning("Mentat planar narration: could not draw page\n");
		memcpy(work, strip->background, MENTAT_NARRATION_BYTES);
	}
	Video_Atari_LiveEnd(0, 0, SCREEN_WIDTH, MENTAT_NARRATION_ROWS);
#else
	if (drawn) {
		Video_Atari_PresentRestore(0, 0, SCREEN_WIDTH, MENTAT_NARRATION_ROWS, work);
	} else {
		Warning("Mentat planar narration: could not draw page\n");
		Video_Atari_PresentRestore(0, 0, SCREEN_WIDTH, MENTAT_NARRATION_ROWS, strip->background);
	}
#endif
}

bool GUI_Mentat_PresentInstalledStill(const char *filename)
{
	uint16 x = g_curWidgetXBase << 3, y = g_curWidgetYBase;
	bool presented;

	if (!GUI_Mentat_PreparePlanarShoulder()) return false;
	GUI_Mouse_Hide_InWidget(g_curWidgetIndex);
	presented = WSA_PresentInstalledPreview(filename, x, y,
	    g_curWidgetWidth << 3, g_curWidgetHeight);
	if (presented && s_planarShoulder.pixels != NULL) {
		uint16 groups = s_planarShoulder.groups, rows = s_planarShoulder.rows;
		Video_Atari_PresentPlanarText(s_planarShoulder.pixels,
		    s_planarShoulder.pixels + (uint32)groups * rows * 4,
		    groups << 4, rows, x + s_planarShoulder.x, y + s_planarShoulder.y);
	}
	GUI_Mouse_Show_InWidget();
	return presented;
}

#endif

static uint16 GUI_Mentat_LoopInternal(const char *wsaFilename, char *pictureDetails,
	char *text, bool loopAnimation, Widget *w, bool *installedOK, bool fadeIn, void **retainedWSA)
{
	Screen oldScreenID;
	uint16 oldWidgetID;
	void *wsa;
	uint16 descLines;
	bool dirty;
	bool done;
	bool textDone;
	uint16 frame;
	uint32 descTick;
	uint16 mentatSpeakingMode;
	uint16 result = 0;
	uint32 textTick;
	uint32 textDelay;
	uint16 lines;
	uint16 textLines;
	uint16 step;
	bool animationPlaying;
	Screen wsaScreen = SCREEN_1;
#ifdef TOS
	const bool native = Video_Atari_CursorDirect();
	MentatPlanarOverlay *overlay = NULL;
	MentatNarration narration = {0};
	GUITextState narrationStyle;
#else
	VARIABLE_NOT_USED(installedOK);
	VARIABLE_NOT_USED(fadeIn);
#endif

	dirty = false;
	textTick = 0;
	textDelay = 0;

	oldWidgetID = Widget_SetCurrentWidget(8);
#ifndef ATARI_ST_ONLY
#ifdef TOS
	if (!native)
#endif
		wsaScreen = SCREEN_2;
#endif
	oldScreenID = GFX_Screen_SetActive(
#ifdef TOS
	    native ? SCREEN_0 :
#endif
	    wsaScreen);

	wsa = retainedWSA != NULL ? *retainedWSA : NULL;

#ifdef TOS
	if (installedOK != NULL) *installedOK = false;
	if (installedOK != NULL && !native) goto cleanup;
	if (native) {
		if ((g_curWidgetXBase & 1) != 0)
			GUI_Atari_ArtworkError("Cannot display an unaligned Mentat preview pane.", NULL);
		if (wsa == NULL && wsaFilename != NULL) {
			wsa = WSA_LoadInstalled(wsaFilename, g_curWidgetWidth << 3, g_curWidgetHeight);
			if (wsa == NULL) {
				if (installedOK != NULL) goto cleanup;
		#ifndef ATARI_ST_ONLY
				GUI_Atari_ArtworkError("Missing or unusable installed Mentat animation for ", wsaFilename);
		#endif
			}
		} else if (installedOK != NULL) {
			goto cleanup;
		}
		overlay = GUI_Mentat_CreatePlanarOverlay();
		if (overlay == NULL) GUI_Atari_ArtworkError("Cannot prepare the Mentat preview pane.", NULL);
	}
#ifndef ATARI_ST_ONLY
	else
#endif
#endif
#ifndef ATARI_ST_ONLY
	if (wsaFilename != NULL) {
		wsa = WSA_LoadFile(wsaFilename, GFX_Screen_Get_ByIndex(SCREEN_1), GFX_Screen_GetSize_ByIndex(SCREEN_1), false, false);
	}
#endif
	animationPlaying = wsa != NULL;
	frame = 0;
#ifdef TOS
	if (native && wsa != NULL) {
		if (
		#ifdef ATARI_ST_ONLY
		    !GUI_Mentat_PresentPlanarFrame(wsa, overlay, NULL, 0) ||
		    !WSA_DisplayMaskedFrame(wsa, 0, g_curWidgetXBase << 3, g_curWidgetYBase, SCREEN_0, overlay->masks)
		#else
		    !WSA_DisplayFrame(wsa, 0, g_curWidgetXBase << 3, g_curWidgetYBase, wsaScreen) ||
		    !GUI_Mentat_PresentPlanarFrame(wsa, overlay, NULL, 0)
		#endif
		    ) {
			if (installedOK != NULL) goto cleanup;
#ifdef ATARI_ST_ONLY
			WSA_Unload(wsa);
			wsa = NULL;
			animationPlaying = false;
			overlay->ready = false;
#else
			GUI_Atari_ArtworkError("Cannot display the installed Mentat animation.", wsaFilename);
#endif
		} else {
			frame = 1;
		}
	}
#endif

	step = 0;
	if (wsa == NULL) {
#ifdef TOS
		if (native) GUI_Mouse_Hide_InWidget(g_curWidgetIndex);
#endif
		Widget_PaintCurrentWidget();
#ifdef TOS
		if (native) {
			GUI_Mouse_Show_InWidget();
			if (!GUI_Mentat_PresentPlanarFrame(NULL, overlay, NULL, 0))
				GUI_Atari_ArtworkError("Cannot display the Mentat preview pane.", NULL);
		}
#endif
		step = 1;
	}

	GUI_DrawText_Wrapper(NULL, 0, 0, 0, 0, 0x31);

	descLines = GUI_SplitText(pictureDetails, (g_curWidgetWidth << 3) + 10, '\0');

	GUI_DrawText_Wrapper(NULL, 0, 0, 0, 0, 0x32);

	textLines = GUI_Mentat_SplitText(text, 304);

#ifdef TOS
	if (fadeIn) {
		GUI_SetPaletteAnimated(g_palette1, 15);
		Video_Atari_PresentLeave();
		GUI_Mouse_Show_Safe();
	}
#endif

	mentatSpeakingMode = 2;
	lines = 0;
	g_timerTimeout = frame != 0 ? 7 : 0;
	descTick = g_timerGUI + 30;

	Input_History_Clear();

	textDone = false;
	for (done = false; !done; sleepIdle()) {
		uint16 key;

		GFX_Screen_SetActive(SCREEN_0);

		key = GUI_Widget_HandleEvents(w);

		GUI_PaletteAnimate();

		if (key != 0) {
			if ((key & 0x800) == 0) {
				if (w != NULL) {
					if ((key & 0x8000) != 0 && result == 0) result = key;
				} else {
					if (textDone) result = key;
				}
			} else {
				key = 0;
			}
		}

		switch (step) {
			case 0:
				if (key == 0) break;
				step = 1;
				/* FALL-THROUGH */

			case 1:
				if (key != 0) {
					if (result != 0) {
						step = 5;
						break;
					}
					lines = descLines;
					dirty = true;
				} else {
					if (g_timerGUI > descTick) {
						descTick = g_timerGUI + 15;
						lines++;
						dirty = true;
					}
				}

				if (lines < descLines && lines <= 12) break;

				step = (text != NULL) ? 2 : 4;
				lines = descLines;
				break;

			case 2:
#ifdef TOS
				if (native) {
					if (!GUI_Mentat_BeginNarration(&narration, &narrationStyle, text, textLines))
						GUI_Atari_ArtworkError("Cannot prepare the Mentat narration strip.", NULL);
				}
#ifndef ATARI_ST_ONLY
				else
#endif
#endif
#ifndef ATARI_ST_ONLY
				{
					GUI_Mouse_Hide_InRegion(0, 0, SCREEN_WIDTH, 40);
					GUI_Screen_Copy(0, 0, 0, 160, SCREEN_WIDTH / 8, 40, SCREEN_0, SCREEN_2);
					GUI_Mouse_Show_InRegion();
				}
#endif

				step = 3;
				key = 1;
				/* FALL-THROUGH */

			case 3:
				if (mentatSpeakingMode == 2 && textTick < g_timerGUI) key = 1;

				if ((key != 0 && textDone) || result != 0) {
#ifdef TOS
					if (native) GUI_Mentat_EndNarration(&narration);
#ifndef ATARI_ST_ONLY
					else
#endif
#endif
#ifndef ATARI_ST_ONLY
					{
						GUI_Mouse_Hide_InRegion(0, 0, SCREEN_WIDTH, 40);
						GUI_Screen_Copy(0, 160, 0, 0, SCREEN_WIDTH / 8, 40, SCREEN_2, SCREEN_0);
						GUI_Mouse_Show_InRegion();
					}
#endif

					step = 4;
					mentatSpeakingMode = 0;
					break;
				}

				if (key != 0) {
					const char *page = textLines != 0 ? text : NULL;

#ifdef TOS
					if (native)
						GUI_Mentat_PresentNarration(&narration, &narrationStyle, page);
#ifndef ATARI_ST_ONLY
					else
#endif
#endif
#ifndef ATARI_ST_ONLY
					{
						GUI_Screen_Copy(0, 160, 0, 0, SCREEN_WIDTH / 8, 40, SCREEN_2, SCREEN_2);
						if (page != NULL) {
							GFX_Screen_SetActive(SCREEN_2);
							GUI_DrawText_Wrapper(page, 4, 1, g_curWidgetFGColourBlink, 0, 0x32);
							GFX_Screen_SetActive(SCREEN_0);
						}
						GUI_Mouse_Hide_InRegion(0, 0, SCREEN_WIDTH, 40);
						GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, 40, SCREEN_2, SCREEN_0);
						GUI_Mouse_Show_InRegion();
					}
#endif
					if (page != NULL) {
						mentatSpeakingMode = 1;
						textDelay = (uint32)strlen(page) * 4;
						textTick = g_timerGUI + textDelay;
						if (--textLines != 0) text += strlen(page) + 1;
						else textDone = true;
					} else {
						textDone = true;
					}
					break;
				}

				if (mentatSpeakingMode == 0 || textTick > g_timerGUI) break;

				mentatSpeakingMode = 2;
				textTick += textDelay + textDelay / 2;
				break;

			case 4:
				if (result != 0 || w == NULL) step = 5;
				break;

			case 5:
				dirty = true;
				done = true;
				break;

			default: break;
		}

		GUI_Mentat_Animation(mentatSpeakingMode);

		if (animationPlaying && g_timerTimeout == 0) {
			g_timerTimeout = 7;

#ifdef ATARI_ST_ONLY
			if (step == 0 && frame > 4) step = 1;
			if (frame >= WSA_GetFrameCount(wsa)) {
				if (step == 0) step = 1;
				if (loopAnimation && WSA_GetFrameCount(wsa) > 1) frame = 0;
				else animationPlaying = false;
			}
			if (animationPlaying && !WSA_DisplayMaskedFrame(wsa, frame++,
			        g_curWidgetXBase << 3, g_curWidgetYBase, SCREEN_0, overlay->masks)) {
				if (step == 0) step = 1;
				animationPlaying = false;
				if (installedOK != NULL) goto cleanup;
			}
#else
			do {
				if (step == 0 && frame > 4) step = 1;

				if (!WSA_DisplayFrame(wsa, frame++, g_curWidgetXBase << 3, g_curWidgetYBase, wsaScreen)) {
					if (step == 0) step = 1;

					if (loopAnimation) {
						frame = 0;
					} else {
						animationPlaying = false;
#ifdef TOS
						/* Keep the final planar image for subsequent description updates. */
						if (overlay == NULL)
#endif
						{
							WSA_Unload(wsa);
							wsa = NULL;
						}
					}
				}
			} while (frame == 0);
#endif
			dirty = true;
		}

		if (!dirty) continue;

#ifdef TOS
		if (native) {
			if (!GUI_Mentat_PresentPlanarFrame(wsa, overlay, pictureDetails, lines)) {
				if (installedOK != NULL) goto cleanup;
				GUI_Atari_ArtworkError("Cannot render the Mentat preview pane.", NULL);
			}
			dirty = false;
			continue;
		}
#endif
#ifndef ATARI_ST_ONLY
		GUI_Mentat_DrawInfo(pictureDetails, (g_curWidgetXBase << 3) + 5, g_curWidgetYBase + 3, 8, 0, lines, 0x31);

		GUI_DrawSprite(SCREEN_2, g_sprites[397 + g_playerHouseID * 15], 397 + g_playerHouseID * 15, GUI_SPRITE_COLOUR_EMBEDDED, g_shoulderLeft, g_shoulderTop, 0, 0);
		GUI_Mouse_Hide_InWidget(g_curWidgetIndex);
		GUI_Screen_Copy(g_curWidgetXBase, g_curWidgetYBase, g_curWidgetXBase, g_curWidgetYBase, g_curWidgetWidth, g_curWidgetHeight, SCREEN_2, SCREEN_0);
		GUI_Mouse_Show_InWidget();
		dirty = false;
#endif
	}

#ifdef TOS
	if (native) {
		if (installedOK != NULL) *installedOK = true;
	}
#ifndef ATARI_ST_ONLY
	else
#endif
#endif
#ifndef ATARI_ST_ONLY
	{
		GFX_Screen_SetActive(SCREEN_2);
		GUI_DrawSprite(SCREEN_2, g_sprites[397 + g_playerHouseID * 15], 397 + g_playerHouseID * 15, GUI_SPRITE_COLOUR_EMBEDDED, g_shoulderLeft, g_shoulderTop, 0, 0);
		GUI_Mouse_Hide_InWidget(g_curWidgetIndex);
		GUI_Screen_Copy(g_curWidgetXBase, g_curWidgetYBase, g_curWidgetXBase, g_curWidgetYBase, g_curWidgetWidth, g_curWidgetHeight, SCREEN_2, SCREEN_0);
		GUI_Mouse_Show_InWidget();
	}
#endif
#ifdef TOS
cleanup:
	GUI_Mentat_EndNarration(&narration);
	GUI_Mentat_FreePlanarOverlay(overlay);
#endif
	if (retainedWSA != NULL) *retainedWSA = wsa;
	else if (wsa != NULL) WSA_Unload(wsa);
	Widget_SetCurrentWidget(oldWidgetID);
	GFX_Screen_SetActive(oldScreenID);

	Input_History_Clear();

	return result;
}

uint16 GUI_Mentat_Loop(const char *wsaFilename, char *pictureDetails, char *text, bool loopAnimation, Widget *w)
{
	return GUI_Mentat_LoopInternal(wsaFilename, pictureDetails, text, loopAnimation, w, NULL, false, NULL);
}

#ifdef TOS
bool GUI_Mentat_PlayInstalled(const char *filename, char *text)
{
	bool ok;
	GUI_Mentat_LoopInternal(filename, NULL, text, true, NULL, &ok, false, NULL);
	return ok;
}
#endif

uint16 GUI_Mentat_SplitText(char *str, uint16 maxWidth)
{
	uint16 lines = 0;
	uint16 height = 0;

	if (str == NULL) return 0;

	while (*str != '\0') {
		uint16 width = 0;

		while (width < maxWidth && *str != '.' && *str != '!' && *str != '?' && *str != '\0' && *str != '\r') {
			width += Font_GetCharWidth(*str++);
		}

		if (width >= maxWidth) {
			while (*str != ' ') width -= Font_GetCharWidth(*str--);
		}

		height++;

		if ((*str != '\0' && (*str == '.' || *str == '!' || *str == '?' || *str == '\r')) || height >= 3) {
			while (*str != '\0' && (*str == ' ' || *str == '.' || *str == '!' || *str == '?' || *str == '\r')) str++;

			if (*str != '\0') str[-1] = '\0';
			height = 0;
			lines++;
			continue;
		}

		if (*str == '\0') {
			lines++;
			height = 0;
			continue;
		}

		*str++ = '\r';
	}

	return lines;
}

uint16 GUI_Mentat_Tick(void)
{
	GUI_Mentat_Animation((g_interrogationTimer < g_timerGUI) ? 0 : 1);

	return 0;
}
