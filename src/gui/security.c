/** @file src/security.c Security routines. */

#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#ifdef TOS
#include <mint/osbind.h>
#endif
#include "types.h"
#include "../os/strings.h"
#include "../os/sleep.h"
#include "../os/error.h"

#include "security.h"
#include "../file.h"
#include "../gfx.h"
#include "../gui/gui.h"
#include "../gui/mentat.h"
#include "../gui/widget.h"
#include "../house.h"
#include "../input/input.h"
#include "../load.h"
#include "../opendune.h"
#include "../sprites.h"
#include "../string.h"
#include "../table/strings.h"
#include "../timer.h"
#include "../tools.h"
#ifdef TOS
#include "../video/video.h"
#endif
#include "../wsa.h"

#ifdef TOS
static void GUI_Security_InstalledAssetError(const char *filename)
{
	char asset[13];

	strncpy(asset, filename, sizeof(asset) - 1);
	asset[sizeof(asset) - 1] = '\0';
	Error("Security: cannot use installed planar asset for %s. Run INSTALL.TOS.\n", asset);
	GUI_Mentat_FreePlanarFrames();
	PrepareEnd();
	Cconws("\r\nUnusable security asset:\r\n");
	Cconws(asset);
	Cconws("\r\nRun INSTALL.TOS for this video mode.\r\nPress a key to exit.\r\n");
	while (Cconis()) Crawcin();
	Crawcin();
	exit(EXIT_FAILURE);
}

static void GUI_Security_DrawPlanarText(MentatNarration *strip, char *text)
{
	GUITextState style;

	GUI_Mentat_SplitText(text, 304);
	if (!GUI_Mentat_BeginNarration(strip, &style, text, 1))
		GUI_Atari_ArtworkError("Cannot prepare the security question text.", NULL);
	GUI_Mentat_PresentNarration(strip, &style, text);
}

typedef struct SecurityAnswerBackup {
	uint8 *pixels;
	uint16 x, y, width, height;
} SecurityAnswerBackup;

static void GUI_Security_SaveAnswerBox(SecurityAnswerBackup *box)
{
	uint16 right;

	box->x = (g_curWidgetXBase - 1) << 3;
	box->y = g_curWidgetYBase - 8;
	box->width = (g_curWidgetWidth + 2) << 3;
	box->height = g_curWidgetHeight + 16;
	right = (box->x + box->width + 15) & ~15;
	box->pixels = malloc((size_t)(right - (box->x & ~15)) * box->height / 2);
	if (box->pixels == NULL ||
	    !Video_Atari_PresentSave(box->x, box->y, box->width, box->height, box->pixels))
		GUI_Atari_ArtworkError("Cannot save the security answer box background.", NULL);
}

static void GUI_Security_RestoreAnswerBox(SecurityAnswerBackup *box)
{
	if (!Video_Atari_PresentRestore(box->x, box->y, box->width, box->height, box->pixels))
		GUI_Atari_ArtworkError("Cannot restore the security answer box background.", NULL);
	free(box->pixels);
}
#endif

#ifndef ATARI_ST_ONLY
static void GUI_Security_DrawText(char *text)
{
	Screen oldScreenID;

	oldScreenID = GFX_Screen_SetActive(SCREEN_2);

	GUI_Mouse_Hide_InRegion(0, 0, SCREEN_WIDTH, 40);
	GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, 40, SCREEN_0, SCREEN_2);
	GUI_Mouse_Show_InRegion();

	GUI_Screen_Copy(0, 0, 0, 160, SCREEN_WIDTH / 8, 40, SCREEN_2, SCREEN_2);

	GUI_Mentat_SplitText(text, 304);

	GUI_DrawText_Wrapper(text, 4, 1, g_curWidgetFGColourBlink, 0, 0x32);

	GUI_Mouse_Hide_InRegion(0, 0, SCREEN_WIDTH, 40);
	GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, 40, SCREEN_2, SCREEN_0);
	GUI_Mouse_Show_InRegion();

	GFX_Screen_SetActive(oldScreenID);
}

static void GUI_Security_UndrawText(void)
{
	GUI_Mouse_Hide_Safe();
	GUI_Screen_Copy(0, 160, 0, 0, SCREEN_WIDTH / 8, 40, SCREEN_2, SCREEN_0);
	GUI_Mouse_Show_Safe();
}
#endif

static void GUI_Security_NormaliseText(char *str)
{
	char *s = str;

	while (*s != '\0') {
		if (isalnum((uint8)*s)) {
			if (islower((uint8)*s)) {
				*s = toupper(*s);
			}
			*str++ = *s;
		}
		s++;
	}

	*str = '\0';
}

/**
 * Ask the security question to the user. Give him 3 times. If he fails,
 *  return false, otherwise true.
 * @return True if and only if the user answered one of the three questions
 *   correct.
 */
bool GUI_Security_Show(void)
{
	const char *wsaHouseFilename;
	uint16 questionsCount;
	uint16 oldCurrentWidget;
	Screen oldScreenID;
	uint16 i;
	bool valid;
#ifdef ATARI_ST_ONLY
	const bool native = true;
#elif defined(TOS)
	bool native = Video_Atari_CursorDirect();
#endif

	g_disableOtherMovement = true;
	g_interrogation = true;

	wsaHouseFilename = House_GetWSAHouseFilename(g_playerHouseID);
	if (wsaHouseFilename == NULL) return true;

#ifdef ATARI_ST_ONLY
	if (!Sprites_LoadMentat(g_playerHouseID))
		GUI_Atari_ArtworkError("Cannot load security Mentat sprites. See error.log.", NULL);
#endif
#ifdef TOS
#ifndef ATARI_ST_ONLY
	if (native)
#endif
	{
		Screen previous = GFX_Screen_SetActive(SCREEN_0);
		bool fadeIn = GUI_Mentat_BeginPlanarRoom();

		if (!GUI_Mentat_PresentInstalledStill(wsaHouseFilename))
			GUI_Security_InstalledAssetError(wsaHouseFilename);
		if (fadeIn) GUI_SetPaletteAnimated(g_palette1, 15);
		Video_Atari_PresentLeave();
		GUI_Mouse_Show_Safe();
		GFX_Screen_SetActive(previous);
	}
#ifndef ATARI_ST_ONLY
	else
#endif
#endif
#ifndef ATARI_ST_ONLY
	{
		GUI_SetPaletteAnimated(g_palette2, 15);
		GUI_Mentat_Display(wsaHouseFilename, g_playerHouseID);
		GUI_Mouse_Hide_Safe();
		GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, SCREEN_HEIGHT, SCREEN_1, SCREEN_0);
		GUI_Mouse_Show_Safe();
		GUI_SetPaletteAnimated(g_palette1, 15);
	}
#endif

#ifdef TOS
	GUI_Mentat_PreparePlanarFrames();
#endif
	strncpy(g_readBuffer, String_Get_ByIndex(STR_SECURITY_TEXT_HARKONNEN + g_playerHouseID * 3), g_readBufferSize);
#ifdef TOS
#ifndef ATARI_ST_ONLY
	if (native)
#endif
	{
		if (!GUI_Mentat_PlayInstalled(wsaHouseFilename, g_readBuffer))
			GUI_Security_InstalledAssetError(wsaHouseFilename);
	}
#ifndef ATARI_ST_ONLY
	else
#endif
#endif
#ifndef ATARI_ST_ONLY
		GUI_Mentat_Loop(wsaHouseFilename, NULL, g_readBuffer, true, NULL);
#endif

	questionsCount = atoi(String_Get_ByIndex(STR_SECURITY_COUNT));

	oldCurrentWidget = Widget_SetCurrentWidget(8);

	oldScreenID = GFX_Screen_SetActive(
#if defined(ATARI_ST_ONLY)
	    SCREEN_0
#elif defined(TOS)
	    native ? SCREEN_0 : SCREEN_2
#else
	    SCREEN_2
#endif
	);

	for (i = 0, valid = false; i < 3 && !valid; i++) {
		const char *filename;
		uint16 questionIndex;
		uint32 tickWaitTill;
		char buffer[81];
#ifdef TOS
		MentatNarration strip = {0};
		SecurityAnswerBackup answerBox;
#endif

		questionIndex = Tools_RandomLCG_Range(0, questionsCount - 1) * 3 + STR_SECURITY_QUESTIONS;

		Widget_SetCurrentWidget(8);

		filename = String_Get_ByIndex(questionIndex + 1);
#ifdef TOS
#ifndef ATARI_ST_ONLY
		if (native)
#endif
		{
			if (!GUI_Mentat_PresentInstalledStill(filename))
				GUI_Security_InstalledAssetError(filename);
		}
#ifndef ATARI_ST_ONLY
		else
#endif
#endif
#ifndef ATARI_ST_ONLY
		{
			void *wsa = WSA_LoadFile(filename, GFX_Screen_Get_ByIndex(SCREEN_1), GFX_Screen_GetSize_ByIndex(SCREEN_1), false, false);
			WSA_DisplayFrame(wsa, 0, g_curWidgetXBase << 3, g_curWidgetYBase, SCREEN_2);
			WSA_Unload(wsa);

			GUI_DrawSprite(SCREEN_2, g_sprites[397 + g_playerHouseID * 15], 397 + g_playerHouseID * 15, GUI_SPRITE_COLOUR_EMBEDDED, g_shoulderLeft, g_shoulderTop, 0, 0);

			GUI_Mouse_Hide_InWidget(g_curWidgetIndex);
			GUI_Screen_Copy(g_curWidgetXBase, g_curWidgetYBase, g_curWidgetXBase, g_curWidgetYBase, g_curWidgetWidth, g_curWidgetHeight, SCREEN_2, SCREEN_0);
			GUI_Mouse_Show_InWidget();
		}
#endif

		strncpy(g_readBuffer, String_Get_ByIndex(questionIndex), g_readBufferSize);
#ifdef TOS
		if (native) GUI_Security_DrawPlanarText(&strip, g_readBuffer);
#ifndef ATARI_ST_ONLY
		else
#endif
#endif
#ifndef ATARI_ST_ONLY
			GUI_Security_DrawText(g_readBuffer);
#endif

		g_interrogationTimer = g_timerGUI + (uint32)strlen(g_readBuffer) * 4;

		Widget_SetCurrentWidget(9);

#ifdef TOS
		if (native) GUI_Security_SaveAnswerBox(&answerBox);
#ifndef ATARI_ST_ONLY
		else
#endif
#endif
#ifndef ATARI_ST_ONLY
		{
			GUI_Mouse_Hide_Safe();
			GUI_Screen_Copy(g_curWidgetXBase - 1, g_curWidgetYBase - 8, 0, 0, g_curWidgetWidth + 2, g_curWidgetHeight + 16, SCREEN_0, SCREEN_2);
			GUI_Mouse_Show_Safe();
		}
#endif

		GFX_Screen_SetActive(SCREEN_0);

		GUI_Mouse_Hide_Safe();
		GUI_DrawBorder((g_curWidgetXBase << 3) - 6, g_curWidgetYBase - 6, (g_curWidgetWidth << 3) + 12, g_curWidgetHeight + 12, 1, true);
		GUI_DrawBorder((g_curWidgetXBase << 3) - 2, g_curWidgetYBase - 2, (g_curWidgetWidth << 3) + 4, g_curWidgetHeight + 4, 2, false);
		GUI_Mouse_Show_Safe();

		Input_History_Clear();

		buffer[0] = 0;

		GUI_DrawText_Wrapper(NULL, 0, 0, 0, 0, 0x22);

		Debug("Answer : %s\n", String_Get_ByIndex(questionIndex + 2));
		GUI_EditBox(buffer, sizeof(buffer) - 1, 9, NULL, &GUI_Mentat_Tick, false,
#ifdef ATARI_ST_ONLY
		    native
#else
		    false
#endif
		);

#ifdef TOS
		if (native) {
			GUI_Mentat_EndNarration(&strip);
			GUI_Security_RestoreAnswerBox(&answerBox);
		}
#ifndef ATARI_ST_ONLY
		else
#endif
#endif
#ifndef ATARI_ST_ONLY
		{
			GUI_Security_UndrawText();
			GUI_Mouse_Hide_Safe();
			GUI_Screen_Copy(0, 0, g_curWidgetXBase - 1, g_curWidgetYBase - 8, g_curWidgetWidth + 2, g_curWidgetHeight + 16, SCREEN_2, SCREEN_0);
			GUI_Mouse_Show_Safe();
		}
#endif

		GUI_Security_NormaliseText(buffer);

		strncpy(g_readBuffer, String_Get_ByIndex(questionIndex + 2), g_readBufferSize);
		GUI_Security_NormaliseText(g_readBuffer);

		if (strcasecmp(g_readBuffer, buffer) != 0) {
			strncpy(g_readBuffer, String_Get_ByIndex(STR_SECURITY_WRONG_HARKONNEN + g_playerHouseID * 3), g_readBufferSize);
		} else {
			strncpy(g_readBuffer, String_Get_ByIndex(STR_SECURITY_CORRECT_HARKONNEN + g_playerHouseID * 3), g_readBufferSize);

			valid = true;
		}

#ifdef TOS
		if (native) GUI_Security_DrawPlanarText(&strip, g_readBuffer);
#ifndef ATARI_ST_ONLY
		else
#endif
#endif
#ifndef ATARI_ST_ONLY
			GUI_Security_DrawText(g_readBuffer);
#endif

		tickWaitTill = g_timerGUI + (uint32)strlen(g_readBuffer) * 4;

		Input_History_Clear();

		/* ENHANCEMENT -- In Dune2, the + 120 is on the other side, causing the 'You are wrong! / Well done.' screen to appear very short (close to invisible, so to say) */
		while (g_timerGUI + (g_dune2_enhanced ? 0 : 120) < tickWaitTill + (g_dune2_enhanced ? 120 : 0)) {
			if (Input_Keyboard_NextKey() != 0) break;

			if (g_timerGUI < tickWaitTill) {
				GUI_Mentat_Animation(1);
			} else {
				GUI_Mentat_Animation(0);
			}
			sleepIdle();
		}

#ifdef TOS
		if (native) GUI_Mentat_EndNarration(&strip);
#ifndef ATARI_ST_ONLY
		else
#endif
#endif
#ifndef ATARI_ST_ONLY
			GUI_Security_UndrawText();
#endif
	}

	Widget_SetCurrentWidget(oldCurrentWidget);

	GFX_Screen_SetActive(oldScreenID);

	Input_History_Clear();

#ifdef TOS
	GUI_Mentat_FreePlanarFrames();
#endif
#ifdef ATARI_ST_ONLY
	Sprites_UnloadMentat();
#endif
	Load_Palette_Mercenaries();

	g_disableOtherMovement = false;
	g_interrogation = false;

	return valid;
}
