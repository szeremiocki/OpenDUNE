/** @file src/gui/mentat.c Mentat gui routines. */

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "multichar.h"
#include "types.h"
#include "../os/endian.h"
#include "../os/sleep.h"
#include "../os/strings.h"
#include "../os/error.h"

#include "mentat.h"

#include "font.h"
#include "gui.h"
#include "widget.h"
#include "../audio/driver.h"
#include "../audio/sound.h"
#include "../file.h"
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
#include "../video/video.h"
#endif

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


enum { MENTAT_EYES, MENTAT_MOUTH, MENTAT_OTHER, MENTAT_PARTS, MENTAT_FRAMES = 5 };
static uint8 *s_mentatSprites[MENTAT_PARTS][MENTAT_FRAMES];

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
static uint8 *s_helpSubjects = NULL;

static char s_mentatFilename[13];
static uint16 s_topHelpList;
static uint16 s_selectedHelpSubject;
static uint16 s_numberHelpSubjects;

#ifdef TOS
static GUI_PlanarSprite s_planarFrames[MENTAT_PARTS][MENTAT_FRAMES];
static uint16 s_framePaletteGeneration;
static struct MentatPlanarShoulder {
	const uint8 *sprite;
	uint16 *pixels;
	uint16 generation, left, top, width, height, x, y, groups, rows;
	int16 shoulderX, shoulderY;
} s_planarShoulder;

void GUI_Mentat_FreePlanarFrames(void)
{
	uint16 part, i;

	free(s_planarShoulder.pixels);
	memset(&s_planarShoulder, 0, sizeof(s_planarShoulder));
	for (part = 0; part < MENTAT_PARTS; part++)
		for (i = 0; i < MENTAT_FRAMES; i++) {
			free(s_planarFrames[part][i].pixels);
			s_planarFrames[part][i] = (GUI_PlanarSprite){0};
		}
}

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
#endif

static void GUI_Mentat_DrawFrame(uint16 part, uint16 frame, uint16 left, uint16 top)
{
	uint8 *sprite = s_mentatSprites[part][frame];

#ifdef TOS
	const GUI_PlanarSprite *native = &s_planarFrames[part][frame];
	if (native->pixels != NULL && !g_videoDisplayListActive &&
	    s_framePaletteGeneration == Video_Atari_GetPaletteGeneration()) {
		Video_Atari_PresentPlanarText(native->pixels,
		    native->pixels + (size_t)(native->width / 4) * native->height,
		    native->width, native->height, left & ~15, top);
		return;
	}
#endif
	GUI_Mouse_Hide_InRegion(left, top, left + Sprite_GetWidth(sprite), top + Sprite_GetHeight(sprite));
	GUI_DrawSprite(SCREEN_0, sprite, GUI_SPRITE_ID_UNKNOWN, GUI_SPRITE_COLOUR_EMBEDDED, left, top, 0, 0);
	GUI_Mouse_Show_InRegion();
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

static void GUI_Mentat_LoadHelpSubjects(bool init)
{
	static uint8 *helpDataList = NULL;

	uint8 fileID;
	uint32 length;
	uint32 counter;
	uint8 *helpSubjects;
	uint16 i;

	if (init) {
		helpDataList = GFX_Screen_Get_ByIndex(SCREEN_1);

		s_topHelpList = 0;
		s_selectedHelpSubject = 0;

		sprintf(s_mentatFilename, "MENTAT%c", g_table_houseInfo[g_playerHouseID].name[0]);
		strncpy(s_mentatFilename, String_GenerateFilename(s_mentatFilename), sizeof(s_mentatFilename));
	}

	fileID = ChunkFile_Open(s_mentatFilename);
	length = ChunkFile_Read(fileID, HTOBE32(CC_NAME), helpDataList, GFX_Screen_GetSize_ByIndex(SCREEN_1));
	ChunkFile_Close(fileID);

	s_numberHelpSubjects = 0;
	helpSubjects = helpDataList;

	counter = 0;
	while (counter < length) {
		uint8 size = *helpSubjects;

		counter += size;

		if (helpSubjects[size - 1] > g_campaignID + 1) {
			while (size-- != 0) *helpSubjects++ = '\0';
			continue;
		}

		helpSubjects[size - 1] = size;
		helpSubjects += size;
		s_numberHelpSubjects++;
	}

	helpSubjects = helpDataList;

	while (*helpSubjects == '\0') helpSubjects++;

	for (i = 0; i < s_topHelpList; i++) helpSubjects = String_NextString(helpSubjects);

	s_helpSubjects = helpSubjects;
}

static uint8 GUI_Mentat_HelpSubjectColour(bool highlighted)
{
	if (!highlighted) return 15; /* Opaque white. */
#ifdef TOS
	if (Video_Atari_Mono()) return 12; /* Opaque black, not the dithered red highlight. */
#endif
	return 8;
}

static void GUI_Mentat_Draw(bool force)
{
	static uint16 displayedHelpSubject = 0;

	Screen oldScreenID;
	Widget *line;
	Widget *w = g_widgetMentatTail;
	uint8 *helpSubjects = s_helpSubjects;
	uint16 copyX, copyY, copyWidth, copyHeight;
	bool full = true;
	uint16 i;

	if (!force && s_topHelpList == displayedHelpSubject) return;

	displayedHelpSubject = s_topHelpList;

	oldScreenID = GFX_Screen_SetActive(SCREEN_1);

#ifdef TOS
	full = force || !Video_Atari_CursorDirect();
#endif
	Widget_SetCurrentWidget(8);
	copyX = g_curWidgetXBase;
	copyY = g_curWidgetYBase;
	copyWidth = g_curWidgetWidth;
	copyHeight = g_curWidgetHeight;
	if (!full) {
		/* The first visible row and the top scrollbar arrow start at y+16.
		 * The category labels are the leftmost changing content, at x+16. */
		copyX += 2;
		copyY += 16;
		copyWidth -= 2;
		copyHeight -= 16;
	}
	GUI_DrawFilledRectangle(copyX << 3, copyY, ((copyX + copyWidth) << 3) - 1,
	                        copyY + copyHeight - 1, g_curWidgetFGColourNormal);

	/* Some shoulders extend behind the label rows, so restamp them in scratch. */
	GUI_DrawSprite(SCREEN_1, g_sprites[397 + g_playerHouseID * 15], 397 + g_playerHouseID * 15, GUI_SPRITE_COLOUR_EMBEDDED, g_shoulderLeft, g_shoulderTop, 0, 0);

	if (full)
		GUI_DrawText_Wrapper(String_Get_ByIndex(STR_SELECT_SUBJECT), (g_curWidgetXBase << 3) + 16, g_curWidgetYBase + 2, 12, 0, 0x12);
	GUI_DrawText_Wrapper(NULL, 0, 0, 0, 0, 0x11);

	line = GUI_Widget_Get_ByIndex(w, 3);
	for (i = 0; i < 11; i++) {
		line->drawParameterDown.text     = (char *)helpSubjects + 7;
		line->drawParameterSelected.text = (char *)helpSubjects + 7;
		line->drawParameterNormal.text   = (char *)helpSubjects + 7;

		if (helpSubjects[6] == '0') {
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

		GUI_Widget_MakeNormal(line, false);

		line = GUI_Widget_GetNext(line);
		helpSubjects = String_NextString(helpSubjects);
	}

	GUI_Widget_Scrollbar_Init(GUI_Widget_Get_ByIndex(w, 15), s_numberHelpSubjects, 11, s_topHelpList);

	GUI_Widget_Draw(GUI_Widget_Get_ByIndex(w, 16));
	GUI_Widget_Draw(GUI_Widget_Get_ByIndex(w, 17));

	GUI_Mouse_Hide_Safe();
	GUI_Screen_Copy(copyX, copyY, copyX, copyY, copyWidth, copyHeight, SCREEN_1, SCREEN_0);
	GUI_Mouse_Show_Safe();
	GFX_Screen_SetActive(oldScreenID);
}

static bool GUI_Mentat_ComposeBackground(const char *wsaFilename, uint8 houseID);

#ifdef TOS
typedef struct MentatBackgroundHeader {
	char magic[4];
	uint32 format, mapping;
	uint8 colours[32];
	uint16 bytes;
} MentatBackgroundHeader;

static void GUI_Mentat_SetupPortrait(uint8 houseID);

typedef struct MentatFrameHeader {
	char magic[4];
	uint32 mapping;
	uint8 colours[32];
	struct { uint16 width, height; } frames[MENTAT_PARTS][MENTAT_FRAMES];
} MentatFrameHeader;

static bool GUI_Mentat_ReadFrames(FILE *file)
{
	MentatFrameHeader header;
	uint16 part, i;
	const uint16 left[MENTAT_PARTS] = {s_eyesLeft, s_mouthLeft, s_otherLeft};
	const uint16 top[MENTAT_PARTS] = {s_eyesTop, s_mouthTop, s_otherTop};

	if (fread(&header, 1, sizeof(header), file) != sizeof(header) ||
	    memcmp(header.magic, "MTF1", 4) != 0 ||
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

static void GUI_Mentat_WriteFrames(const char *name, long offset, const uint8 colours[32])
{
	MentatFrameHeader header = {0};
	FILE *file = fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, name, "rb+");
	uint16 part, i;
	bool saved = false;

	if (file == NULL) goto done;
	/* Invalidate the old section first; publish the new header after the payload. */
	if (fseek(file, offset, SEEK_SET) != 0 || fwrite(&header, sizeof(header), 1, file) != 1 ||
	    fflush(file) != 0) goto done;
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
	memcpy(header.magic, "MTF1", 4);
	memcpy(header.colours, colours, sizeof(header.colours));
	header.mapping = Video_Atari_PlanarMappingHash(colours);
	saved = fflush(file) == 0 && fseek(file, offset, SEEK_SET) == 0 &&
	    fwrite(&header, sizeof(header), 1, file) == 1;
done:
	if (file != NULL && fclose(file) != 0) saved = false;
	if (!saved) Warning("Cannot write planar Mentat animation to %s\n", name);
}

static bool GUI_Mentat_PresentBackground(const uint16 *stream, uint16 bytes)
{
	bool shown;
	GUI_Mouse_Hide_Safe();
	shown = Video_Atari_PresentPlanarRlePage(stream, bytes);
	GUI_Mouse_Show_Safe();
	return shown;
}

static bool GUI_Mentat_LoadBackground(const char *name, uint32 format, long *frameOffset, bool *framesReady)
{
	MentatBackgroundHeader header;
	uint16 *stream = GFX_Screen_Get_ByIndex(SCREEN_1);
	FILE *file = fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, name, "rb");
	bool hit;

	if (file == NULL) return false;
	hit = fread(&header, sizeof(header), 1, file) == 1 &&
	    memcmp(header.magic, "MTR1", 4) == 0 && header.format == format &&
	    header.bytes > 0 && header.bytes <= ATARI_PLANAR_RLE_MAX_BYTES &&
	    header.mapping == Video_Atari_PlanarMappingHash(header.colours) &&
	    fread(stream, 1, header.bytes, file) == header.bytes;
	if (hit) hit = GUI_Mentat_PresentBackground(stream, header.bytes);
	if (hit) {
		*frameOffset = sizeof(header) + (long)header.bytes;
		GUI_Mentat_SetupPortrait(g_playerHouseID);
		Widget_SetCurrentWidget(8);
		if (!g_disableOtherMovement) *framesReady = GUI_Mentat_ReadFrames(file);
	} else {
		Warning("Rebuilding incompatible or incomplete %s\n", name);
	}
	fclose(file);
	return hit;
}

static bool GUI_Mentat_BuildBackground(const char *name, uint32 format, long *frameOffset)
{
	MentatBackgroundHeader header = {{'M', 'T', 'R', '1'}, format, 0, {0}, 0};
	const uint8 *raw = GFX_Screen_Get_ByIndex(SCREEN_1);
	uint16 *page, *stream;
	uint32 i;
	FILE *file;
	bool saved, shown;

	page = malloc((size_t)ATARI_PLANAR_PAGE_BYTES + ATARI_PLANAR_RLE_MAX_BYTES);
	if (page == NULL) {
		Warning("Cannot allocate planar Mentat background builder\n");
		return false;
	}
	stream = page + ATARI_PLANAR_PAGE_BYTES / 2;
	for (i = 0; i < (uint32)SCREEN_WIDTH * SCREEN_HEIGHT; i++)
		header.colours[raw[i] >> 3] |= 1u << (raw[i] & 7);
	header.mapping = Video_Atari_PlanarMappingHash(header.colours);
	Video_Atari_EncodePlanar(raw, page, SCREEN_WIDTH, SCREEN_HEIGHT);
	header.bytes = Video_Atari_PackPlanarRlePage(page, stream);
	file = fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, name, "wb");
	saved = file != NULL && fwrite(&header, sizeof(header), 1, file) == 1 &&
	    fwrite(stream, 1, header.bytes, file) == header.bytes;
	if (file != NULL) {
		if (fclose(file) != 0) saved = false;
		if (!saved) File_Delete_Personal(name);
	}
	if (saved) *frameOffset = sizeof(header) + (long)header.bytes;
	else Warning("Cannot write planar Mentat background %s\n", name);
	shown = GUI_Mentat_PresentBackground(stream, header.bytes);
	free(page);
	if (!shown) Warning("Cannot present newly built planar Mentat background %s\n", name);
	return shown;
}
#endif

/**
 * Shows the Help window.
 * @param proceed Display a "Proceed" button if true, "Exit" otherwise.
 * @param privatePage Whether Help already owns the alternate native target.
 */
static void GUI_Mentat_ShowHelpList(bool proceed, bool privatePage)
{
	Screen oldScreenID;
	bool nativeBackground = false;
#ifdef TOS
	char name[13];
	long frameOffset = 0;
	bool framesReady = false;
#else
	VARIABLE_NOT_USED(privatePage);
#endif

	oldScreenID = GFX_Screen_SetActive(SCREEN_1);

	/* ENHANCEMENT -- After visiting Mentat (the help) window, auto-repeat of keys gets disabled. */
	if (!g_dune2_enhanced) Input_Flags_SetBits(INPUT_FLAG_KEY_REPEAT);
	Input_History_Clear();

#ifdef TOS
	if (Video_Atari_CursorDirect() && g_playerHouseID <= HOUSE_ORDOS) {
		VideoAtariPlanarCacheInfo native;

		snprintf(name, sizeof(name), "MENTAT%c.%s", g_table_houseInfo[g_playerHouseID].name[0],
		    Video_Atari_Mono() ? "RLM" : "RLP");
		Video_Atari_GetPlanarCacheInfo(&native);
		nativeBackground = GUI_Mentat_LoadBackground(name, native.format, &frameOffset, &framesReady);
		if (!nativeBackground && GUI_Mentat_ComposeBackground(NULL, g_playerHouseID))
			nativeBackground = GUI_Mentat_BuildBackground(name, native.format, &frameOffset);
		/* Draw Exit over the published page, not into the compressed-stream scratch. */
		if (nativeBackground) GFX_Screen_SetActive(SCREEN_0);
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

	GUI_Mentat_LoadHelpSubjects(true);

	GUI_Mentat_Draw(true);

	GFX_Screen_SetActive(SCREEN_0);

#ifdef TOS
	if (!framesReady || s_framePaletteGeneration != Video_Atari_GetPaletteGeneration()) {
		if (frameOffset != 0 && !g_disableOtherMovement) {
			uint8 colours[32] = {0};
			if (GUI_Mentat_PrepareFrames(colours)) GUI_Mentat_WriteFrames(name, frameOffset, colours);
		} else {
			GUI_Mentat_PreparePlanarFrames();
		}
	}
	if (privatePage) Video_Atari_ShowModalPage();
#endif
	GUI_Mentat_HelpListLoop();
#ifdef TOS
	GUI_Mentat_FreePlanarFrames();
#endif

	free(g_widgetMentatFirst); g_widgetMentatFirst = NULL;

	Load_Palette_Mercenaries();

	GUI_Widget_Free_WithScrollbar(g_widgetMentatScrollbar);
	g_widgetMentatScrollbar = NULL;

	free(g_widgetMentatScrollUp); g_widgetMentatScrollUp = NULL;
	free(g_widgetMentatScrollDown); g_widgetMentatScrollDown = NULL;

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
#ifdef TOS
	uint8 palette[sizeof(g_paletteActive)];
	uint16 cursor = g_cursorSpriteID;
	uint16 widget = g_curWidgetIndex;
#else
	VARIABLE_NOT_USED(w);
#endif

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
		privatePage = Video_Atari_BeginModalPage();
		if (privatePage) memcpy(palette, g_paletteActive, sizeof(palette));
	}
#endif

	GUI_Mentat_ShowHelpList(false, privatePage);

#ifdef TOS
	if (privatePage) {
		if (memcmp(palette, g_paletteActive, sizeof(palette)) != 0) GFX_SetPalette(palette);
		Widget_SetCurrentWidget(widget);
		g_cursorSpriteID = cursor;
		Sprites_SetMouseSprite(0, 0, g_sprites[cursor]);
		Input_History_Clear();
		Video_Atari_EndModalPage();
	}
#endif

	Timer_SetTimer(TIMER_GAME, true);

	Driver_Sound_Play(1, 0xFF);

	if (!keepTiles) Sprites_LoadTiles();

	g_textDisplayNeedsUpdate = true;

	if (!privatePage) GUI_DrawInterfaceAndRadar(SCREEN_0);

	Music_Play(Tools_RandomLCG_Range(0, 5) + 8);

	return true;
}

/**
 * Show the Mentat screen.
 * @param spriteBuffer The buffer of the strings.
 * @param wsaFilename The WSA to show.
 * @param w The widgets to handle. Can be NULL for no widgets.
 * @return Return value of GUI_Widget_HandleEvents() or f__B4DA_0AB8_002A_AAB2() (latter when no widgets).
 */
uint16 GUI_Mentat_Show(char *stringBuffer, const char *wsaFilename, Widget *w)
{
	uint16 ret;
	bool paletteBeforeCopy = false;
#ifdef TOS
	paletteBeforeCopy = Video_Atari_Mono();
#endif

	Sprites_UnloadTiles();

	GUI_Mentat_Display(wsaFilename, g_playerHouseID);

	GFX_Screen_SetActive(SCREEN_1);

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
#endif

	GUI_DrawSprite(SCREEN_1, g_sprites[397 + g_playerHouseID * 15], 397 + g_playerHouseID * 15, GUI_SPRITE_COLOUR_EMBEDDED, g_shoulderLeft, g_shoulderTop, 0, 0);
	GFX_Screen_SetActive(SCREEN_0);

	GUI_Mouse_Hide_Safe();
	/* Mono bakes coverage into the background; palette changes cannot reveal it later. */
	if (paletteBeforeCopy) GUI_SetPaletteAnimated(g_palette1, 15);
	GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, SCREEN_HEIGHT, SCREEN_1, SCREEN_0);
#ifdef TOS
	if (wsaFilename != NULL
#ifndef ATARI_ST_ONLY
	    && Video_Atari_CursorDirect()
#endif
	)
		GUI_Mentat_PresentInstalledStill(wsaFilename);
#endif
	GUI_Mouse_Show_Safe();

	if (!paletteBeforeCopy) GUI_SetPaletteAnimated(g_palette1, 15);

#ifdef TOS
	GUI_Mentat_PreparePlanarFrames();
#endif
	ret = GUI_Mentat_Loop(wsaFilename, NULL, stringBuffer, true, NULL);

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
	GUI_Mentat_FreePlanarFrames();
#endif
	if (w != NULL) {
		/* reset palette and tiles */
		Load_Palette_Mercenaries();
		Sprites_LoadTiles();
	}

	return ret;
}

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
	int i;

	memset(s_mentatSprites, 0, sizeof(s_mentatSprites));

	s_eyesLeft = s_eyesRight  = s_mentatSpritePositions[houseID][0];
	s_eyesTop  = s_eyesBottom = s_mentatSpritePositions[houseID][1];

	for (i = 0; i < 5; i++) {
		s_mentatSprites[MENTAT_EYES][i] = g_sprites[387 + houseID * 15 + i];
	}

	s_eyesRight  += Sprite_GetWidth(s_mentatSprites[MENTAT_EYES][0]);
	s_eyesBottom += Sprite_GetHeight(s_mentatSprites[MENTAT_EYES][0]);

	s_mouthLeft = s_mouthRight  = s_mentatSpritePositions[houseID][2];
	s_mouthTop  = s_mouthBottom = s_mentatSpritePositions[houseID][3];

	for (i = 0; i < 5; i++) {
		s_mentatSprites[MENTAT_MOUTH][i] = g_sprites[392 + houseID * 15 + i];
	}

	s_mouthRight  += Sprite_GetWidth(s_mentatSprites[MENTAT_MOUTH][0]);
	s_mouthBottom += Sprite_GetHeight(s_mentatSprites[MENTAT_MOUTH][0]);

	s_otherLeft = s_mentatSpritePositions[houseID][4];
	s_otherTop  = s_mentatSpritePositions[houseID][5];

	for (i = 0; i < 4; i++) {
		s_mentatSprites[MENTAT_OTHER][i] = g_sprites[398 + houseID * 15 + i];
	}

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
			if (s_mentatSprites[MENTAT_OTHER][1 + abs(otherSprite)] == NULL) {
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

	w = (Widget *)GFX_Screen_Get_ByIndex(SCREEN_2);

	memset(w, 0, 13 * sizeof(Widget));

	for (i = 0; i < 13; i++) {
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

	g_widgetMentatScrollbar = GUI_Widget_Allocate_WithScrollbar(15, 8, 168, 24, 8, 72, &GUI_Mentat_ScrollBar_Draw);

	g_widgetMentatTail = GUI_Widget_Link(g_widgetMentatTail, g_widgetMentatScrollbar);

	g_widgetMentatScrollDown = GUI_Widget_AllocateScrollBtn(16, 0, 168, 96, g_sprites[385], g_sprites[386], GUI_Widget_Get_ByIndex(g_widgetMentatTail, 15), true);
	g_widgetMentatScrollDown->shortcut  = 0;
	g_widgetMentatScrollDown->shortcut2 = 0;
	g_widgetMentatScrollDown->parentID  = 8;
	g_widgetMentatTail = GUI_Widget_Link(g_widgetMentatTail, g_widgetMentatScrollDown);

	g_widgetMentatScrollUp = GUI_Widget_AllocateScrollBtn(17, 0, 168, 16, g_sprites[383], g_sprites[384], GUI_Widget_Get_ByIndex(g_widgetMentatTail, 15), false);
	g_widgetMentatScrollUp->shortcut  = 0;
	g_widgetMentatScrollUp->shortcut2 = 0;
	g_widgetMentatScrollUp->parentID  = 8;
	g_widgetMentatTail = GUI_Widget_Link(g_widgetMentatTail, g_widgetMentatScrollUp);

	g_widgetMentatTail = GUI_Widget_Link(g_widgetMentatTail, g_widgetMentatFirst);

	GUI_Widget_Draw(g_widgetMentatFirst);
}

static void GUI_Mentat_ShowHelp(void)
{
	struct {
		uint8  notused[8];
		uint32 length;
	} info;
	uint8 *subject;
	uint16 i;
	bool noDesc;
	uint8 fileID;
	uint32 offset;
	char *compressedText;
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

	fileID = ChunkFile_Open(s_mentatFilename);
	ChunkFile_Read(fileID, HTOBE32(CC_INFO), &info, 12);
	ChunkFile_Close(fileID);

	info.length = HTOBE32(info.length);

	text = g_readBuffer;
	compressedText = GFX_Screen_Get_ByIndex(SCREEN_1);

	fileID = File_Open(s_mentatFilename, FILE_MODE_READ);
	File_Seek(fileID, offset, 0);
	File_Read(fileID, compressedText, info.length);
	String_DecompressAndTranslate(compressedText, text, g_readBufferSize);
	File_Close(fileID);

	/* skip WSA file name (or string index) */
	while (*text != '*' && *text != '?') text++;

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

	GUI_Mentat_Loop(picture, desc, text, loopAnimation, g_widgetMentatFirst);

	GUI_Widget_MakeNormal(g_widgetMentatFirst, false);

	GUI_Mentat_LoadHelpSubjects(false);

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

	free(s_planarShoulder.pixels);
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
}

static MentatPlanarOverlay *GUI_Mentat_CreatePlanarOverlay(void)
{
	MentatPlanarOverlay *overlay = calloc(1, sizeof(*overlay));
	uint32 size;

	if (overlay != NULL) {
		overlay->width = ((g_curWidgetWidth << 3) + 15) & ~15;
		overlay->height = g_curWidgetHeight;
		size = (uint32)overlay->width * overlay->height;
		overlay->pixels = malloc(size / 2);
		overlay->masks = malloc(size / 8);
		if (overlay->pixels != NULL && overlay->masks != NULL &&
		    GUI_Mentat_PreparePlanarShoulder())
			return overlay;
	}
	GUI_Mentat_FreePlanarOverlay(overlay);
	Warning("Mentat planar overlay: out of memory\n");
	return NULL;
}

static bool GUI_Mentat_BuildPlanarOverlay(MentatPlanarOverlay *overlay, char *text, uint16 lines)
{
	uint16 row, x, groups = overlay->width >> 4;

	if (overlay->ready && overlay->lines == lines) return false;
	memset(overlay->masks, 0, (uint32)groups * overlay->height * sizeof(*overlay->masks));
	if (lines != 0) {
		uint8 *source = (uint8 *)GFX_Screen_Get_ByIndex(SCREEN_2) +
		    g_curWidgetYBase * SCREEN_WIDTH + (g_curWidgetXBase << 3);
		for (row = 0; row < overlay->height; row++)
			memset(source + row * SCREEN_WIDTH, 0, overlay->width);
		GUI_Mentat_DrawInfo(text, (g_curWidgetXBase << 3) + 5, g_curWidgetYBase + 3, 8, 0, lines, 0x31);
		for (row = 0; row < overlay->height; row++) {
			for (x = 0; x < (g_curWidgetWidth << 3); x++) {
				if (source[row * SCREEN_WIDTH + x] != 0)
					overlay->masks[row * groups + (x >> 4)] |= 0x8000u >> (x & 15);
			}
		}
		Video_Atari_EncodePlanarStrided(source, SCREEN_WIDTH, overlay->pixels, overlay->width, overlay->height);
	} else {
		memset(overlay->pixels, 0, (uint32)overlay->width * overlay->height / 2);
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
	return true;
}

static bool GUI_Mentat_PresentPlanarFrame(void *wsa, MentatPlanarOverlay *overlay, char *text, uint16 lines)
{
	bool force = GUI_Mentat_BuildPlanarOverlay(overlay, text, lines);
	bool presented;

	GUI_Mouse_Hide_InWidget(g_curWidgetIndex);
	presented = WSA_PresentPlanar(wsa, g_curWidgetXBase << 3, g_curWidgetYBase,
	                            overlay->pixels, overlay->masks, force);
	GUI_Mouse_Show_InWidget();
	if (!presented) Warning("Mentat planar WSA presentation failed\n");
	return presented;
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
	char *text, bool loopAnimation, Widget *w, bool *installedOK)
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
#ifdef TOS
	MentatPlanarOverlay *overlay = NULL;
#else
	VARIABLE_NOT_USED(installedOK);
#endif

	dirty = false;
	textTick = 0;
	textDelay = 0;

	oldWidgetID = Widget_SetCurrentWidget(8);
	oldScreenID = GFX_Screen_SetActive(SCREEN_2);

	wsa = NULL;

#ifdef TOS
#ifndef ATARI_ST_ONLY
	if (installedOK != NULL || Video_Atari_CursorDirect())
#endif
	{
		if (installedOK != NULL) *installedOK = false;
		if (wsaFilename != NULL) {
			if ((g_curWidgetXBase & 1) == 0) {
				wsa = WSA_LoadInstalled(wsaFilename, g_curWidgetWidth << 3, g_curWidgetHeight);
				if (wsa != NULL) overlay = GUI_Mentat_CreatePlanarOverlay();
			} else {
				Warning("Mentat planar WSA %s: unaligned preview pane\n", wsaFilename);
			}
			if (overlay == NULL) {
				if (installedOK != NULL) goto cleanup;
				WSA_Unload(wsa);
				wsa = NULL;
			}
		} else if (installedOK != NULL) {
			goto cleanup;
		}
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
	if (overlay != NULL &&
	    WSA_DisplayFrame(wsa, 0, g_curWidgetXBase << 3, g_curWidgetYBase, SCREEN_2) &&
	    GUI_Mentat_PresentPlanarFrame(wsa, overlay, NULL, 0))
		frame = 1;
	if (installedOK != NULL && frame == 0) goto cleanup;
#endif

	step = 0;
	if (wsa == NULL) {
		Widget_PaintCurrentWidget();
		step = 1;
	}

	GUI_DrawText_Wrapper(NULL, 0, 0, 0, 0, 0x31);

	descLines = GUI_SplitText(pictureDetails, (g_curWidgetWidth << 3) + 10, '\0');

	GUI_DrawText_Wrapper(NULL, 0, 0, 0, 0, 0x32);

	textLines = GUI_Mentat_SplitText(text, 304);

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
				GUI_Mouse_Hide_InRegion(0, 0, SCREEN_WIDTH, 40);
				GUI_Screen_Copy(0, 0, 0, 160, SCREEN_WIDTH / 8, 40, SCREEN_0, SCREEN_2);
				GUI_Mouse_Show_InRegion();

				step = 3;
				key = 1;
				/* FALL-THROUGH */

			case 3:
				if (mentatSpeakingMode == 2 && textTick < g_timerGUI) key = 1;

				if ((key != 0 && textDone) || result != 0) {
					GUI_Mouse_Hide_InRegion(0, 0, SCREEN_WIDTH, 40);
					GUI_Screen_Copy(0, 160, 0, 0, SCREEN_WIDTH / 8, 40, SCREEN_2, SCREEN_0);
					GUI_Mouse_Show_InRegion();

					step = 4;
					mentatSpeakingMode = 0;
					break;
				}

				if (key != 0) {
					GUI_Screen_Copy(0, 160, 0, 0, SCREEN_WIDTH / 8, 40, SCREEN_2, SCREEN_2);

					if (textLines-- != 0) {
						GFX_Screen_SetActive(SCREEN_2);
						GUI_DrawText_Wrapper(text, 4, 1, g_curWidgetFGColourBlink, 0, 0x32);
						mentatSpeakingMode = 1;
						textDelay = (uint32)strlen(text) * 4;
						textTick = g_timerGUI + textDelay;

						if (textLines != 0) {
							while (*text++ != '\0') {}
						} else {
							textDone = true;
						}

						GFX_Screen_SetActive(SCREEN_0);
					}

					GUI_Mouse_Hide_InRegion(0, 0, SCREEN_WIDTH, 40);
					GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, 40, SCREEN_2, SCREEN_0);
					GUI_Mouse_Show_InRegion();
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

			do {
				if (step == 0 && frame > 4) step = 1;

				if (!WSA_DisplayFrame(wsa, frame++, g_curWidgetXBase << 3, g_curWidgetYBase, SCREEN_2)) {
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
			dirty = true;
		}

		if (!dirty) continue;

#ifdef TOS
		if (overlay != NULL) {
			if (!GUI_Mentat_PresentPlanarFrame(wsa, overlay, pictureDetails, lines) &&
			    installedOK != NULL) goto cleanup;
			dirty = false;
			continue;
		}
#endif
		GUI_Mentat_DrawInfo(pictureDetails, (g_curWidgetXBase << 3) + 5, g_curWidgetYBase + 3, 8, 0, lines, 0x31);

		GUI_DrawSprite(SCREEN_2, g_sprites[397 + g_playerHouseID * 15], 397 + g_playerHouseID * 15, GUI_SPRITE_COLOUR_EMBEDDED, g_shoulderLeft, g_shoulderTop, 0, 0);
		GUI_Mouse_Hide_InWidget(g_curWidgetIndex);
		GUI_Screen_Copy(g_curWidgetXBase, g_curWidgetYBase, g_curWidgetXBase, g_curWidgetYBase, g_curWidgetWidth, g_curWidgetHeight, SCREEN_2, SCREEN_0);
		GUI_Mouse_Show_InWidget();
		dirty = false;
	}

	GFX_Screen_SetActive(SCREEN_2);
#ifdef TOS
	if (overlay != NULL) {
		bool presented;
		GUI_Mouse_Hide_InWidget(g_curWidgetIndex);
		presented = WSA_PresentPlanar(wsa, g_curWidgetXBase << 3, g_curWidgetYBase,
		    overlay->pixels, overlay->masks, true);
		if (!presented)
			Warning("Mentat final planar WSA presentation failed\n");
		GUI_Mouse_Show_InWidget();
		if (installedOK != NULL) *installedOK = presented;
	} else
#endif
	{
		GUI_DrawSprite(SCREEN_2, g_sprites[397 + g_playerHouseID * 15], 397 + g_playerHouseID * 15, GUI_SPRITE_COLOUR_EMBEDDED, g_shoulderLeft, g_shoulderTop, 0, 0);
		GUI_Mouse_Hide_InWidget(g_curWidgetIndex);
		GUI_Screen_Copy(g_curWidgetXBase, g_curWidgetYBase, g_curWidgetXBase, g_curWidgetYBase, g_curWidgetWidth, g_curWidgetHeight, SCREEN_2, SCREEN_0);
		GUI_Mouse_Show_InWidget();
	}
#ifdef TOS
cleanup:
	GUI_Mentat_FreePlanarOverlay(overlay);
#endif
	if (wsa != NULL) WSA_Unload(wsa);
	Widget_SetCurrentWidget(oldWidgetID);
	GFX_Screen_SetActive(oldScreenID);

	Input_History_Clear();

	return result;
}

uint16 GUI_Mentat_Loop(const char *wsaFilename, char *pictureDetails, char *text, bool loopAnimation, Widget *w)
{
	return GUI_Mentat_LoopInternal(wsaFilename, pictureDetails, text, loopAnimation, w, NULL);
}

#ifdef TOS
bool GUI_Mentat_PlayInstalled(const char *filename, char *text)
{
	bool ok;
	GUI_Mentat_LoopInternal(filename, NULL, text, true, NULL, &ok);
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
