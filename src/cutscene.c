/** @file src/cutscene.c Introduction movie and cutscenes routines. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "os/common.h"
#include "os/endian.h"
#include "os/error.h"
#include "os/math.h"
#include "os/sleep.h"
#include "os/strings.h"

#include "cutscene.h"

#include "audio/driver.h"
#include "audio/sound.h"
#include "config.h"
#include "file.h"
#include "atari_pack.h"
#include "gfx.h"
#include "gui/font.h"
#include "gui/glyph.h"
#include "gui/gui.h"
#include "gui/widget.h"
#include "house.h"
#include "input/input.h"
#include "opendune.h"
#include "sprites.h"
#include "string.h"
#include "table/strings.h"
#include "timer.h"
#include "wsa.h"
#ifdef TOS
#include "video/atari_cps.h"
#include "video/video.h"
#endif


static const HouseAnimation_Subtitle    *s_houseAnimation_subtitle = NULL;    /*!< Subtitle part of animation data. */
static const HouseAnimation_SoundEffect *s_houseAnimation_soundEffect = NULL; /*!< Soundeffect part of animation data. */
static uint16 s_feedback_base_index = 0xFFFF; /*!< base index in g_feedback - used in Intro animation.*/
static uint16 s_subtitleIndex = 0xFFFF; /*!< Unknown animation data. */
static uint16 s_subtitleWait = 0xFFFF; /*!< Unknown animation data. */
static uint16 s_houseAnimation_currentSubtitle = 0; /*!< Current subtitle (index) part of animation. */
static uint16 s_houseAnimation_currentSoundEffect = 0; /* Current voice (index) part of animation. */
static bool s_subtitleActive = false; /* Unknown animation data. */

/** Direction of change in the #GameLoop_PalettePart_Update function. */
typedef enum PalettePartDirection {
	PPD_STOPPED,        /*!< Not changing. */
	PPD_TO_NEW_PALETTE, /*!< Modifying towards #s_palettePartTarget */
	PPD_TO_BLACK        /*!< Modifying towards all black. */
} PalettePartDirection;

static PalettePartDirection s_palettePartDirection;    /*!< Direction of change. @see PalettePartDirection */
static uint32               s_paletteAnimationTimeout; /*!< Timeout value for the next palette change. */
static uint16               s_palettePartCount;        /*!< Number of steps left before the target palette is reached. */
static uint8                s_palettePartTarget[18];   /*!< Target palette part (6 colours). */
static uint8                s_palettePartCurrent[18];  /*!< Current value of the palette part (6 colours, updated each call to #GameLoop_PalettePart_Update). */
static uint8                s_palettePartChange[18];   /*!< Amount of change of each RGB colour of the palette part with each step. */
static bool                 s_staticSubtitlePalette = false;

bool g_canSkipIntro = false; /*!< When true, you can skip the intro by pressing a key or clicking. */

static void GameLoop_CopySubtitlePalette(uint8 *palette)
{
	if (!s_staticSubtitlePalette) {
		memcpy(&palette[215 * 3], s_palettePartCurrent, 18);
	} else if (palette != g_palette1) {
		memcpy(&palette[215 * 3], &g_palette1[215 * 3], 18);
	}
}

static void GameLoop_PrepareAnimation(const HouseAnimation_Subtitle *subtitle, uint16 feedback_base_index, const HouseAnimation_SoundEffect *soundEffect, bool staticSubtitlePalette)
{
	uint8 i;
	uint8 colors[16];

#ifdef ATARI_ST_ONLY
	Voice_UnloadVoices();
	for (i = 0; i < 90 && soundEffect[i].voiceID != 0xFF; i++)
		Voice_PreloadEffect(soundEffect[i].voiceID);
	if (feedback_base_index != 0xFFFF && g_config.language == LANGUAGE_ENGLISH) {
		for (i = 1; i < 32 && subtitle[i].stringID != 0xFFFF; i++)
			Voice_PreloadFeedback(feedback_base_index + i, HOUSE_INVALID);
	}
#endif
	s_staticSubtitlePalette = false;
#ifdef TOS
	s_staticSubtitlePalette = staticSubtitlePalette && Video_Atari_CursorDirect();
#else
	VARIABLE_NOT_USED(staticSubtitlePalette);
#endif
	s_houseAnimation_subtitle    = subtitle;
	s_houseAnimation_soundEffect = soundEffect;

	s_houseAnimation_currentSubtitle    = 0;
	s_houseAnimation_currentSoundEffect = 0;

	g_fontCharOffset = 0;

	s_feedback_base_index = feedback_base_index;
	s_subtitleIndex = 0;
	s_subtitleWait = 0xFFFF;
	s_subtitleActive = false;

	s_palettePartDirection    = PPD_STOPPED;
	s_palettePartCount        = 0;
	s_paletteAnimationTimeout = 0;

	GFX_ClearScreen(SCREEN_ACTIVE);

	File_ReadBlockFile("INTRO.PAL", g_palette1, 256 * 3);

	memcpy(g_palette_998A, g_palette1, 256 * 3);

	Font_Select(g_fontIntro);

	GFX_Screen_SetActive(SCREEN_0);

	memcpy(s_palettePartTarget, &g_palette1[(144 + s_houseAnimation_subtitle->colour * 16) * 3], 6 * 3);

	if (!s_staticSubtitlePalette) memset(&g_palette1[215 * 3], 0, 6 * 3);

	memcpy(s_palettePartCurrent, s_palettePartTarget, 6 * 3);

	memset(s_palettePartChange, 0, 6 * 3);


	colors[0] = 0;
	for (i = 0; i < 6; i++) colors[i + 1] = 215 + i;

	GUI_InitColors(colors, 0, 15);
}

static void GameLoop_FinishAnimation(void)
{
	GUI_DrawText_Wrapper(NULL, 0, 0, 0, 0, 0x1);
	GUI_DrawText_Wrapper(NULL, 0, 0, 0, 0, 0x2);

	GUI_SetPaletteAnimated(g_palette2, 60);

	GUI_ClearScreen(SCREEN_0);

	Input_History_Clear();

#ifdef ATARI_ST_ONLY
	Voice_UnloadVoices();
#else
	GFX_ClearBlock(SCREEN_3);
#endif
}

static void GameLoop_PlaySoundEffect(uint8 animation)
{
	const HouseAnimation_SoundEffect *soundEffect = &s_houseAnimation_soundEffect[s_houseAnimation_currentSoundEffect];

	if (soundEffect->animationID > animation || soundEffect->wait > s_subtitleIndex) return;

	Voice_Play(soundEffect->voiceID);

	s_houseAnimation_currentSoundEffect++;
}

/**
 * Used to print subtitles during cutscenes :
 * one or two lines separated by a CR
 *
 * Warning : \xE1 is translated to \x01 in the source string
 */
static void GameLoop_DrawText(char *string, uint16 top)
{
	char *s;

	/* replace all \xE1 with \x01 */
	for (s = string; *s != 0; s++) if (*s == '\xE1') *s = '\x01';

	/* look for either null terminator or CR */
	s = string;
	while (*s != 0 && *s != '\r') s++;

	if (*s != 0) {
		/* replace CR with a null terminator and let s point to the 2nd line */
		*s++ = 0;
	} else {
		s = NULL;
	}

	Debug("GameLoop_DrawText() 1st line : %s\n", string);;
	GUI_DrawText_Wrapper(string, 160, top, 215, 0, 0x100);

	if (s != NULL) {
		/* there is a second line to draw */
		Debug("GameLoop_DrawText() 2nd line : %s\n", s);;
		GUI_DrawText_Wrapper(s, 160, top + 18, 215, 0, 0x100);
		s[-1] = '\r';	/* put the CR character back in place */
	}
}


static void GameLoop_PlaySubtitle(uint8 animation)
{
	const HouseAnimation_Subtitle *subtitle;
	uint8 i;
	uint8 colors[16];

	s_subtitleIndex++;

	GameLoop_PlaySoundEffect(animation);

	subtitle = &s_houseAnimation_subtitle[s_houseAnimation_currentSubtitle];

	if (subtitle->stringID == 0xFFFF || subtitle->animationID > animation) return;

	if (s_subtitleActive) {
		if (s_subtitleWait == 0xFFFF) s_subtitleWait = subtitle->waitFadeout;
		if (s_subtitleWait-- != 0) return;

		s_subtitleActive = false;
		s_houseAnimation_currentSubtitle++;
		s_palettePartDirection = PPD_TO_BLACK;

		if (subtitle->paletteFadeout != 0) {
			s_palettePartCount = subtitle->paletteFadeout;

			for (i = 0; i < 18; i++) {
				s_palettePartChange[i] = s_palettePartTarget[i] / s_palettePartCount;
				if (s_palettePartChange[i] == 0) s_palettePartChange[i] = 1;
			}

			return;
		}

		memcpy(s_palettePartChange, s_palettePartTarget, 18);
		s_palettePartCount = 1;
		return;
	}

	if (s_subtitleWait == 0xFFFF) s_subtitleWait = subtitle->waitFadein;
	if (s_subtitleWait-- != 0) return;

	memcpy(s_palettePartTarget, &g_palette1[(144 + (subtitle->colour * 16)) * 3], 18);
#ifdef TOS
	if (Video_Atari_PresentActive() && !s_staticSubtitlePalette)
		Video_Atari_PresentPaletteRange(s_palettePartTarget, 215, 6);
#endif

	s_subtitleActive = true;

	GUI_DrawFilledRectangle(0, subtitle->top == 85 ? 0 : subtitle->top, SCREEN_WIDTH - 1, SCREEN_HEIGHT - 1, 0);

	if (g_enableVoices != 0 && s_feedback_base_index != 0xFFFF && s_houseAnimation_currentSubtitle != 0 && g_config.language == LANGUAGE_ENGLISH) {
		/* specific code for Intro
		 * @see GameLoop_GameIntroAnimation() */
		uint16 feedback_index = s_feedback_base_index + s_houseAnimation_currentSubtitle;

		Sound_Output_Feedback(feedback_index);

		if (g_feedback[feedback_index].messageId != 0) {
			/* force drawing of subtitle */
			GameLoop_DrawText(String_Get_ByIndex(subtitle->stringID), subtitle->top);
		}
	} else {
		if (subtitle->stringID != STR_NULL) {
			GameLoop_DrawText(String_Get_ByIndex(subtitle->stringID), subtitle->top);
		}
	}

	s_palettePartDirection = PPD_TO_NEW_PALETTE;

	if (subtitle->paletteFadein != 0) {
		s_palettePartCount = subtitle->paletteFadein;

		for (i = 0; i < 18; i++) {
			s_palettePartChange[i] = s_palettePartTarget[i] / s_palettePartCount;
			if (s_palettePartChange[i] == 0) s_palettePartChange[i] = 1;
		}
	} else {
		memcpy(s_palettePartChange, s_palettePartTarget, 18);
		s_palettePartCount = 1;
	}

	if (g_playerHouseID == HOUSE_INVALID && s_houseAnimation_currentSubtitle == 2) {
		GUI_DrawText_Wrapper(NULL, 0, 0, 0, 0, 0x21);

		GUI_DrawText_Wrapper("Copyright (c) 1992 Westwood Studios, Inc.", 160, 189, 215, 0, 0x112);

		g_fontCharOffset = 0;

		colors[0] = 0;
		for (i = 0; i < 6; i++) colors[i + 1] = 215 + i;

		GUI_InitColors(colors, 0, 15);

		Font_Select(g_fontIntro);
	}

}

/**
 * Update part of the palette one step.
 * @param finishNow Finish all steps now.
 * @return Direction of change for the next call.
 * @note If \a finishNow, the new palette is not written to the screen.
 * @see PalettePartDirection
 */
static uint16 GameLoop_PalettePart_Update(bool finishNow)
{
	Sound_StartSpeech();

	if (s_palettePartDirection == PPD_STOPPED) return 0;

	if (s_paletteAnimationTimeout >= g_timerGUI && !finishNow) return s_palettePartDirection;

	s_paletteAnimationTimeout = g_timerGUI + 7;
	if (--s_palettePartCount == 0 || finishNow) {
		if (s_palettePartDirection == PPD_TO_NEW_PALETTE) {
			memcpy(s_palettePartCurrent, s_palettePartTarget, 18);
		} else {
			memset(s_palettePartCurrent, 0, 18);
		}

		s_palettePartDirection = PPD_STOPPED;
	} else {
		uint8 i;

		for (i = 0; i < 18; i++) {
			if (s_palettePartDirection == PPD_TO_NEW_PALETTE) {
				s_palettePartCurrent[i] = min(s_palettePartCurrent[i] + s_palettePartChange[i], s_palettePartTarget[i]);
			} else {
				s_palettePartCurrent[i] = max(s_palettePartCurrent[i] - s_palettePartChange[i], 0);
			}
		}
	}

	if (finishNow) return s_palettePartDirection;

	GameLoop_CopySubtitlePalette(g_palette_998A);

#if !defined(TOS)
	GFX_SetPalette(g_palette_998A);
#endif

	return s_palettePartDirection;
}

static void GameLoop_PlayAnimation(const HouseAnimation_Animation *animation, bool intro)
{
	uint8 animationStep = 0;
#ifdef ATARI_ST_ONLY
	const bool native = true;
#elif defined(TOS)
	bool native = Video_Atari_CursorDirect();
#endif
#ifdef TOS
	if (native && !intro) {
		if (!Video_Atari_PresentEnter()) {
			Warning("Campaign: cannot enter planar presentation mode\n");
			return;
		}
		Video_Atari_PresentPalette(g_palette1);
	}
#else
	VARIABLE_NOT_USED(intro);
#endif

	while (animation->duration != 0) {
		uint16 frameCount;
		uint16 posX;
		uint16 posY;
		uint32 timeout = g_timerGUI + animation->duration * 6;
		uint32 timeout2 = timeout + 30;	/* timeout + 0.5 s */
		uint32 timeLeftForFrame;
		uint32 timeLeft;
		uint16 mode = animation->flags & 0x3;
		uint16 addFrameCount;	/* additional frame count */
		uint16 frame;
		void *wsa;

		if ((animation->flags & HOUSEANIM_FLAGS_POS0_0) != 0) {
			posX = 0;
			posY = 0;
		} else {
			posX = 8;
			posY = 24;
		}

		s_subtitleIndex = 0;

		Debug("GameLoop_PlayAnimation() %2d %-8.8s mode=%d flags=%03x\n", animationStep, animation->string, mode, animation->flags & ~3);
		if (mode == 0) {
			wsa = NULL;
			frame = 0;
		} else {
			char filenameBuffer[16];
#ifndef ATARI_ST_ONLY
			uint32 wsaSize;
			bool wsaReservedDisplayFrame;
#endif

			snprintf(filenameBuffer, sizeof(filenameBuffer), "%.8s.WSA", animation->string);
			frame = mode == 3 ? animation->frameCount : 0;
#ifndef ATARI_ST_ONLY
			if (mode == 3) {
				wsaReservedDisplayFrame = true;
			} else {
				wsaReservedDisplayFrame = ((animation->flags & HOUSEANIM_FLAGS_DISPLAYFRAME) != 0) ? true : false;
			}
#endif

#ifdef TOS
#ifndef ATARI_ST_ONLY
			if (native)
#endif
			{
				Video_Atari_PresentPalette(g_palette1);
				wsa = WSA_LoadInstalledCutscene(filenameBuffer, posX, intro);
				if (wsa == NULL) return;
				/* Cache loading must not consume narration/playback time. */
				sleepIdle();
				timeout = g_timerGUI + animation->duration * 6;
				timeout2 = timeout + 30;
			}
#ifndef ATARI_ST_ONLY
			else
#endif
#endif
#ifndef ATARI_ST_ONLY
			{
				if ((animation->flags & (HOUSEANIM_FLAGS_FADEIN2 | HOUSEANIM_FLAGS_FADEIN)) != 0) {
					GUI_ClearScreen(SCREEN_1);

					wsa = GFX_Screen_Get_ByIndex(SCREEN_2);

					wsaSize = GFX_Screen_GetSize_ByIndex(SCREEN_2) + GFX_Screen_GetSize_ByIndex(SCREEN_3);
					wsaReservedDisplayFrame = false;
				} else {
					wsa = GFX_Screen_Get_ByIndex(SCREEN_1);

					wsaSize = GFX_Screen_GetSize_ByIndex(SCREEN_1) + GFX_Screen_GetSize_ByIndex(SCREEN_2) + GFX_Screen_GetSize_ByIndex(SCREEN_3);
				}

				wsa = WSA_LoadFile(filenameBuffer, wsa, wsaSize, wsaReservedDisplayFrame, false);
			}
#endif
			if (wsa == NULL) return;
		}

		addFrameCount = 0;
		if ((animation->flags & HOUSEANIM_FLAGS_FADEOUTTEXT) != 0) {
			timeout -= 45;
			addFrameCount++;
		} else if ((animation->flags & HOUSEANIM_FLAGS_FADETOWHITE) != 0) {
			timeout -= 15;
			addFrameCount++;
		}

		if ((animation->flags & HOUSEANIM_FLAGS_FADEINTEXT) != 0) {
			GameLoop_PlaySubtitle(animationStep);
			WSA_DisplayFrame(wsa, frame++, posX, posY, SCREEN_0);
			GameLoop_PalettePart_Update(true);

			GameLoop_CopySubtitlePalette(g_palette1);

			GUI_SetPaletteAnimated(g_palette1, 45);

			addFrameCount++;
		} else if ((animation->flags & (HOUSEANIM_FLAGS_FADEIN2 | HOUSEANIM_FLAGS_FADEIN)) != 0) {
			GameLoop_PlaySubtitle(animationStep);
			WSA_DisplayFrame(wsa, frame++, posX, posY, SCREEN_1);
			addFrameCount++;

#ifdef TOS
#ifndef ATARI_ST_ONLY
			if (native)
#endif
			{
				uint32 dissolveTick, dissolveTicks;
				sleepIdle();
				dissolveTick = g_timerGUI;
				if (!GUI_Screen_FadeInPlanar(wsa, posX >> 3, posY, 38, 120)) {
					WSA_Unload(wsa);
					return;
				}
				/* Include the final unpumped patch work before extending the budget. */
				sleepIdle();
				dissolveTicks = g_timerGUI - dissolveTick;
				timeout += dissolveTicks;
				timeout2 += dissolveTicks;
			}
#ifndef ATARI_ST_ONLY
			else
#endif
#endif
#ifndef ATARI_ST_ONLY
			if ((animation->flags & (HOUSEANIM_FLAGS_FADEIN2 | HOUSEANIM_FLAGS_FADEIN)) == HOUSEANIM_FLAGS_FADEIN2) {
				GUI_Screen_FadeIn2(8, 24, 304, 120, SCREEN_1, SCREEN_0, 1, false);
			} else if ((animation->flags & (HOUSEANIM_FLAGS_FADEIN2 | HOUSEANIM_FLAGS_FADEIN)) == HOUSEANIM_FLAGS_FADEIN) {
				GUI_Screen_FadeIn(1, 24, 1, 24, 38, 120, SCREEN_1, SCREEN_0);
			}
#endif
		}

		/* On a machine too slow to set the step up within its own time
		 * budget, g_timerGUI has already passed timeout : the unsigned
		 * subtraction would wrap to ~4 billion. Modes 0/1/3 get away with
		 * it (the frame loop below is skipped anyway), but mode 2 then does
		 * timeout -= timeLeftForFrame, wrapping timeout forward so the loop
		 * never ends. Drop the overdue step instead. */
		timeLeft = (timeout > g_timerGUI) ? (timeout - g_timerGUI) : 0;
		timeLeftForFrame = 0;
		frameCount = 1;

		switch (mode) {
			case 0:
				frameCount = animation->frameCount - addFrameCount;
				timeLeftForFrame = timeLeft / frameCount;
				break;

			case 1:
				frameCount = WSA_GetFrameCount(wsa);
				timeLeftForFrame = timeLeft / animation->frameCount;
				break;

			case 2:
				frameCount = WSA_GetFrameCount(wsa) - addFrameCount;
				timeLeftForFrame = timeLeft / frameCount;
				timeout -= timeLeftForFrame;
				break;

			case 3:
				frame = animation->frameCount;
				frameCount = 1;
				timeLeftForFrame = timeLeft / 20;
				break;

			default:
				PrepareEnd();
				Error("Bad mode in animation #%i.\n", animationStep);
				exit(0);
		}

#ifdef TOS
		if (native) {
			if (mode == 2 && timeLeftForFrame == 0) {
				Warning("Cutscene %.8s: playback budget exhausted; using nominal frame delay\n",
				    animation->string);
				timeLeftForFrame = max(1, (uint32)animation->duration * 6 / frameCount);
			}
			g_timerTimeout = 0;
		}
#endif
		while (timeout > g_timerGUI) {
			bool displayed;
			g_timerTimeout = timeLeftForFrame;

			GameLoop_PlaySubtitle(animationStep);
			displayed = WSA_DisplayFrame(wsa, frame++, posX, posY, SCREEN_0);
#ifndef TOS
			VARIABLE_NOT_USED(displayed);
#endif

			if (mode == 1 && frame == frameCount) {
				frame = 0;
			} else if (mode == 3) {
				frame--;
			}

			if (Input_Keyboard_NextKey() != 0 && g_canSkipIntro) {
				WSA_Unload(wsa);
				return;
			}

			GameLoop_PalettePart_Update(false);
			sleepIdle();
#ifdef TOS
			/* A frame whose render exhausted its delay still needs visible hold time. */
			if (native && displayed && g_timerTimeout == 0) g_timerTimeout = timeLeftForFrame;
#endif
			while (g_timerTimeout != 0 && timeout > g_timerGUI) {
				GameLoop_PalettePart_Update(false);
				sleepIdle();
			}
		}

		if (mode == 2) {
			bool displayed;
#ifdef TOS
			while (native && g_timerTimeout != 0) {
				GameLoop_PalettePart_Update(false);
				sleepIdle();
			}
#endif
			do {
#ifdef TOS
				if (native && frame < WSA_GetFrameCount(wsa)) g_timerTimeout = timeLeftForFrame;
#endif
				GameLoop_PlaySubtitle(animationStep);
				displayed = WSA_DisplayFrame(wsa, frame++, posX, posY, SCREEN_0);
#ifdef TOS
				if (native && displayed && Input_Keyboard_NextKey() != 0 && g_canSkipIntro) {
					WSA_Unload(wsa);
					return;
				}
#endif
				/* This tail loop drains the remaining WSA frames after the
				 * timed loop above has ended. Unlike that loop it never ran
				 * GameLoop_PalettePart_Update(), which is the only thing that
				 * pumps Sound_StartSpeech() and advances the subtitle colour
				 * fade. On original hardware each frame was fast enough that
				 * nobody noticed; on a 68000 a single frame costs a large
				 * fraction of a second, so the queued speech fragments simply
				 * stopped being started for the whole duration of this loop
				 * (measured: an 8.6 s silence in the middle of a sentence
				 * during INTRO9, which is a mode 2 step). */
				GameLoop_PalettePart_Update(false);
				sleepIdle();
#ifdef TOS
				if (native && displayed && g_timerTimeout == 0) g_timerTimeout = timeLeftForFrame;
				while (native && displayed && g_timerTimeout != 0) {
					GameLoop_PalettePart_Update(false);
					sleepIdle();
				}
#endif
			} while (displayed);
		}

		if ((animation->flags & HOUSEANIM_FLAGS_FADETOWHITE) != 0) {
			memset(&g_palette_998A[3 * 1], 63, 255 * 3);

			GameLoop_CopySubtitlePalette(g_palette_998A);


			GUI_SetPaletteAnimated(g_palette_998A, 15);

			memcpy(g_palette_998A, g_palette1, 256 * 3);
		}

		if ((animation->flags & HOUSEANIM_FLAGS_FADEOUTTEXT) != 0) {
			GameLoop_PalettePart_Update(true);

			GameLoop_CopySubtitlePalette(g_palette_998A);

			GUI_SetPaletteAnimated(g_palette_998A, 45);
		}

		WSA_Unload(wsa);

		animationStep++;
		animation++;

		while (timeout2 > g_timerGUI) sleepIdle();
	}
}

void GameLoop_LevelEndAnimation(void)
{
	const HouseAnimation_Animation *animation;
	const HouseAnimation_Subtitle *subtitle;
	const HouseAnimation_SoundEffect *soundEffect;

	Input_History_Clear();

	switch (g_campaignID) {
		case 4:
			switch (g_playerHouseID) {
				case HOUSE_HARKONNEN:
					animation   = g_table_houseAnimation_animation[HOUSEANIMATION_LEVEL4_HARKONNEN];
					subtitle    = g_table_houseAnimation_subtitle[HOUSEANIMATION_LEVEL4_HARKONNEN];
					soundEffect = g_table_houseAnimation_soundEffect[HOUSEANIMATION_LEVEL4_HARKONNEN];
					break;

				case HOUSE_ATREIDES:
					animation   = g_table_houseAnimation_animation[HOUSEANIMATION_LEVEL4_ARTREIDES];
					subtitle    = g_table_houseAnimation_subtitle[HOUSEANIMATION_LEVEL4_ARTREIDES];
					soundEffect = g_table_houseAnimation_soundEffect[HOUSEANIMATION_LEVEL4_ARTREIDES];
					break;

				case HOUSE_ORDOS:
					animation   = g_table_houseAnimation_animation[HOUSEANIMATION_LEVEL4_ORDOS];
					subtitle    = g_table_houseAnimation_subtitle[HOUSEANIMATION_LEVEL4_ORDOS];
					soundEffect = g_table_houseAnimation_soundEffect[HOUSEANIMATION_LEVEL4_ORDOS];
					break;

				default: return;
			} break;

		case 8:
			switch (g_playerHouseID) {
				case HOUSE_HARKONNEN:
					animation   = g_table_houseAnimation_animation[HOUSEANIMATION_LEVEL8_HARKONNEN];
					subtitle    = g_table_houseAnimation_subtitle[HOUSEANIMATION_LEVEL8_HARKONNEN];
					soundEffect = g_table_houseAnimation_soundEffect[HOUSEANIMATION_LEVEL8_HARKONNEN];
					break;

				case HOUSE_ATREIDES:
					animation   = g_table_houseAnimation_animation[HOUSEANIMATION_LEVEL8_ARTREIDES];
					subtitle    = g_table_houseAnimation_subtitle[HOUSEANIMATION_LEVEL8_ARTREIDES];
					soundEffect = g_table_houseAnimation_soundEffect[HOUSEANIMATION_LEVEL8_ARTREIDES];
					break;

				case HOUSE_ORDOS:
					animation   = g_table_houseAnimation_animation[HOUSEANIMATION_LEVEL8_ORDOS];
					subtitle    = g_table_houseAnimation_subtitle[HOUSEANIMATION_LEVEL8_ORDOS];
					soundEffect = g_table_houseAnimation_soundEffect[HOUSEANIMATION_LEVEL8_ORDOS];
					break;

				default: return;
			}
			break;

		default: return;
	}

	GameLoop_PrepareAnimation(subtitle, 0xFFFF, soundEffect, false);

	Music_Play(0x22);

	GameLoop_PlayAnimation(animation, false);

	Driver_Music_FadeOut();

	GameLoop_FinishAnimation();
#ifdef TOS
	Video_Atari_PresentLeave();
#endif
}

static void GameCredits_SwapScreen(uint16 top, uint16 height, Screen srcScreenID, uint16 *previous)
{
	const uint16 *screen1 = (uint16 *)GFX_Screen_Get_ByIndex(srcScreenID) + top * SCREEN_WIDTH / 2;	/* source */
	uint16 *screen2 = (uint16 *)GFX_Screen_Get_ByIndex(SCREEN_0) + top * SCREEN_WIDTH / 2;	/* secondary destination : Video RAM*/
	uint16 count;

	for (count = height * SCREEN_WIDTH / 2; count > 0; count--) {
		if (*previous != *screen1) {
			*previous = *screen1;
			*screen2 = *screen1;
		}
		previous++;
		screen1++;
		screen2++;
	}
}

enum { CREDITS_PICTURE_COUNT = 11 };

#ifndef ATARI_ST_ONLY
typedef struct CreditsPicture {
	uint8 *sprite;
	uint16 x, y;
} CreditsPicture;
#endif

#ifdef TOS
static uint16 GameCredits_AlignPicture(uint16 origin, uint16 position, uint16 limit)
{
	uint16 first = (origin + 15) & ~15;
	uint16 last = limit & ~15;

	/* Keep the picture uncut if a tall image cannot fit on the grid. */
	if (last < first) return max(origin, min(limit, position));
	return max(first, min(last, (position + 8) & ~15));
}

static void GameCredits_PrepareBlank(uint16 *blank, uint16 left, uint16 top, uint16 width)
{
	/* Four rows cover all phases of the colour and mono conversion tables. */
	uint16 zero[SCREEN_WIDTH * 2] = {0};
	const AtariDitherSource source = {(const uint8 *)zero, width, 4, width, left, top, 1, 1};

	Video_Atari_PreparePlanar(&source, NULL, blank);
}

static void GameCredits_ClearPicturePane(uint16 *previous, const uint16 *blank,
	uint16 left, uint16 width, uint16 height)
{
	for (uint16 row = 0; row < height; row += 4)
		Video_Atari_CopyPlanar(previous, SCREEN_WIDTH / 4, left, row,
		    blank, width / 4, 0, 0, width, min(4, height - row));
}

static void GameCredits_LoadPlanarPicture(uint16 index, uint16 *previous, const uint16 *blank,
	uint16 left, uint16 top, uint16 width, uint16 height, uint16 *anchorWidth, uint16 *anchorHeight)
{
	char source[13], name[13];
	uint16 w, h;

	if (index >= CREDITS_PICTURE_COUNT) return;
	snprintf(source, sizeof(source), "CREDIT%u.SHP", (unsigned)(index + 1));
	if (AtariCPS_CreditsPictureSize(source, &w, &h)) {
		uint16 right = width - min(width, *anchorWidth == 0 ? w : *anchorWidth);
		uint16 bottom = height - min(height, *anchorHeight == 0 ? h : *anchorHeight);
		uint16 x = GameCredits_AlignPicture(left, left + ((index & 1) == 0 ? right : 0),
		    left + width - min(width, w));
		uint16 y = GameCredits_AlignPicture(top, top + (index % 3) * bottom / 2,
		    top + height - min(height, h));
		uint16 *dst = previous + Video_Atari_PlanarOffset(SCREEN_WIDTH / 4, x, y - top);

		if (AtariCPS_LoadCreditsPicture(source, dst, SCREEN_WIDTH / 4, (w + 15) & ~15,
		    min(h, top + height - y), y)) {
			if (*anchorWidth == 0) {
				*anchorWidth = w;
				*anchorHeight = h;
			}
			return;
		}
		GameCredits_ClearPicturePane(previous, blank, left, width, height);
	}
	AtariCPS_CreditsPictureName(source, Video_Atari_Mono(), name);
	Warning("Credits: cannot load %s; rerun INSTALL.TOS for this mode\n", name);
}
#endif

#ifndef ATARI_ST_ONLY
static void GameCredits_LoadPictures(CreditsPicture pictures[CREDITS_PICTURE_COUNT])
{
	uint16 width = g_curWidgetWidth << 3, height = g_curWidgetHeight;
	uint16 right = 0, bottom = 0, i;
	bool haveAnchor = false;
	static const bool rightSide[] = {true, false, true, false, true, false};

	for (i = 0; i < CREDITS_PICTURE_COUNT; i++) {
		CreditsPicture *picture = &pictures[i];
		char filename[13];
		uint16 position = i % lengthof(rightSide);

		snprintf(filename, sizeof(filename), "CREDIT%u.SHP", (unsigned)(i + 1));
		picture->sprite = Sprite_LoadSingle(filename);
		if (picture->sprite == NULL || Sprite_GetWidth(picture->sprite) == 0 ||
		    Sprite_GetHeight(picture->sprite) == 0) {
			Warning("Credits: cannot load %s\n", filename);
			free(picture->sprite);
			picture->sprite = NULL;
			continue;
		}
		if (!haveAnchor) {
			right = width - min(width, Sprite_GetWidth(picture->sprite));
			bottom = height - min(height, Sprite_GetHeight(picture->sprite));
			haveAnchor = true;
		}
		picture->x = rightSide[position] ? right : 0;
		picture->y = (position % 3) * bottom / 2;

	}
}

static void GameCredits_FreePictures(CreditsPicture pictures[CREDITS_PICTURE_COUNT])
{
	uint16 i;

	for (i = 0; i < CREDITS_PICTURE_COUNT; i++) {
		free(pictures[i].sprite);
	}
}
#endif

#ifdef TOS
enum { CREDITS_TEXT_GROUPS = SCREEN_WIDTH / 16, CREDITS_TEXT_WORDS = SCREEN_WIDTH / 4 };

typedef struct CreditsTextPane {
	uint16 *pixels, *masks;
	uint16 first, rows;
} CreditsTextPane;

static void GameCredits_StagePlanarLine(CreditsTextPane *pane, const Font *font,
	const char *text, int16 x, int16 y)
{
	uint16 scratch[GLYPH_MAX_GROUPS * 16 * 5], *masks;
	static const uint8 colours[16] = {0, 255, 12};
	uint16 first, groups, used, cells, row, ringRow;

	x = max(x, 0);
	if (*text == '\0' || x >= SCREEN_WIDTH || y + font->height <= 0 ||
	    y + font->height > pane->rows) return;
	first = x & ~15;
	groups = (SCREEN_WIDTH - first) / 16;
	cells = groups * font->height;
	masks = scratch + cells * 4;
	memset(scratch, 0, (size_t)cells * 5 * sizeof(*scratch));
	used = GUI_Glyph_Line(font, colours, text, x & 15, groups, font->height,
	    scratch, groups * 4, masks, groups);
	if (used == 0 || used == GLYPH_LINE_UNSUPPORTED) return;

	row = max(0, -y);
	ringRow = pane->first + y + row;
	if (ringRow >= pane->rows) ringRow -= pane->rows;
	for (; row < font->height; row++) {
		uint16 group, *dstMasks = pane->masks + ringRow * CREDITS_TEXT_GROUPS + first / 16;
		const uint16 *srcMasks = masks + row * groups;
		uint16 *dst = pane->pixels + Video_Atari_PlanarOffset(CREDITS_TEXT_WORDS, first, ringRow);

		/* Two strings can share a row, and even a 16-pixel group. */
		Video_Atari_MergePlanarRows(dst, CREDITS_TEXT_WORDS, scratch + row * groups * 4,
		    groups * 4, srcMasks, groups, used, 1);
		for (group = 0; group < used; group++) dstMasks[group] |= srcMasks[group];
		if (++ringRow == pane->rows) ringRow = 0;
	}
}

static void GameCredits_PresentTextPane(const CreditsTextPane *pane, uint16 top, uint16 height)
{
	uint16 firstRun = min(height, pane->rows - pane->first);

	Video_Atari_PresentPlanarText(pane->pixels + pane->first * CREDITS_TEXT_WORDS,
	    pane->masks + pane->first * CREDITS_TEXT_GROUPS, SCREEN_WIDTH, firstRun, 0, top);
	if (firstRun < height)
		Video_Atari_PresentPlanarText(pane->pixels, pane->masks, SCREEN_WIDTH,
		    height - firstRun, 0, top + firstRun);
}

static void GameCredits_ScrollTextPane(CreditsTextPane *pane)
{
	memset(pane->pixels + pane->first * CREDITS_TEXT_WORDS, 0, CREDITS_TEXT_WORDS * sizeof(uint16));
	memset(pane->masks + pane->first * CREDITS_TEXT_GROUPS, 0, CREDITS_TEXT_GROUPS * sizeof(uint16));
	if (++pane->first == pane->rows) pane->first = 0;
}
#endif

static void GameCredits_FadeStep(uint16 counter)
{
#ifdef TOS
	if (Video_Atari_CursorDirect()) {
		/* ST-High has no programmable brightness. Keep its original coverage. */
		Video_Atari_SetPaletteBrightness(8 - counter, true);
		return;
	}
#endif
	GFX_SetPalette(g_palette1 + 256 * 3 * counter);
}

static bool GameCredits_Play(char *data, uint16 *previous, uint16 windowID, Screen spriteScreenID,
	Screen backScreenID, uint16 delay
#ifndef ATARI_ST_ONLY
	, const CreditsPicture pictures[CREDITS_PICTURE_COUNT]
#endif
	)
{
	uint16 i;
	uint16 stringCount = 0;
	uint32 timetoWait;
	uint16 pictureIndex = 0;
	bool textEnd = false;
	struct {
		uint16 x;
		int16 y;
		char *text;
		uint8  separator;
		uint8  charHeight;
		uint8  type;
#ifdef TOS
		bool staged;
#endif
	} strings[33];
	uint16 stage = 4;
	uint16 counter = 60;
#ifdef TOS
	const bool native = Video_Atari_CursorDirect();
	CreditsTextPane pane = {0};
	uint16 blank[SCREEN_WIDTH];
	uint16 anchorWidth = 0, anchorHeight = 0;
	bool flipping = false;
#endif

	Widget_SetCurrentWidget(windowID);

#ifdef TOS
	const uint16 left = g_curWidgetXBase << 3, width = g_curWidgetWidth << 3;
	const uint16 top = g_curWidgetYBase, height = g_curWidgetHeight;
#endif

	/* initialize */
#ifdef TOS
	if (native) {
		if (!GUI_Glyph_Usable(g_fontNew6p) || !GUI_Glyph_Usable(g_fontNew8p)) {
			Warning("Credits: planar fonts unavailable\n");
			return false;
		}
		/* The text can extend beyond the picture pane into either side margin. */
		if (!Video_Atari_PresentSave(0, top, SCREEN_WIDTH, height, (uint8 *)previous)) {
			Warning("Credits: cannot save the planar background\n");
			return false;
		}
		pane.rows = height + max(g_fontNew6p->height, g_fontNew8p->height);
		pane.pixels = calloc(pane.rows, (CREDITS_TEXT_WORDS + CREDITS_TEXT_GROUPS) * sizeof(uint16));
		if (pane.pixels == NULL) {
			Warning("Credits: cannot allocate the planar text pane\n");
			return false;
		}
		pane.masks = pane.pixels + pane.rows * CREDITS_TEXT_WORDS;
		GameCredits_PrepareBlank(blank, left, top, width);
		flipping = Video_Atari_BeginPageFlip();
		if (!flipping) Warning("Credits: alternate page unavailable; drawing on the visible page\n");
	} else
#endif
	{
		GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, SCREEN_HEIGHT, SCREEN_0, spriteScreenID);
		GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, SCREEN_HEIGHT, spriteScreenID, backScreenID);
		GameCredits_SwapScreen(g_curWidgetYBase, g_curWidgetHeight, spriteScreenID, previous);
	}

	GFX_Screen_SetActive(SCREEN_0);
	timetoWait = g_timerSleep;

	Input_History_Clear();

	while ((!textEnd || stage != 0) && (Input_Keyboard_NextKey() == 0)) {
		while (timetoWait > g_timerSleep) sleepIdle();

		timetoWait = g_timerSleep + delay;

		while ((g_curWidgetHeight / 6) + 2 > stringCount && *data != 0) {
			char *text;
			uint16 y;

			if (stringCount != 0) {
				/* below or next to the previous string */
				y = strings[stringCount - 1].y;
				if (strings[stringCount - 1].separator != 5) {
					y += strings[stringCount - 1].charHeight + strings[stringCount - 1].charHeight / 8;
				}
			} else {
				y = g_curWidgetHeight;
			}

			text = data;

			data = strpbrk(data, "\x05\r");
			if (data == NULL) data = strchr(text, '\0');

			strings[stringCount].separator = *data;
			*data = '\0';
			if (strings[stringCount].separator != 0) data++;
			strings[stringCount].type = 0;

			switch(*text) {
			case 1:
				text++;
				Font_Select(g_fontNew6p);
				break;
			case 2:
				text++;
				Font_Select(g_fontNew8p);
				break;
			case 3:
			case 4:
				strings[stringCount].type = *text++;
				break;
			}

			strings[stringCount].charHeight = g_fontCurrent->height;

			switch (strings[stringCount].type) {
				case 3:		/* "xxx by:" text : on the left */
					strings[stringCount].x = 157 - Font_GetStringWidth(text);
					break;

				case 4:		/* names on the right */
					strings[stringCount].x = 161;
					break;

				default:	/* centered strings */
					strings[stringCount].x = 1 + (SCREEN_WIDTH - Font_GetStringWidth(text)) / 2;
					break;
			}

			strings[stringCount].y = y;
			strings[stringCount].text = text;
#ifdef TOS
			strings[stringCount].staged = false;
#endif

			stringCount++;
		}

		switch (stage) {
			case 0:	/* 0 : clear */
#ifdef TOS
				if (native) {
					GameCredits_ClearPicturePane(previous, blank, left, width, height);
				} else
#endif
				{
					GUI_ClearScreen(spriteScreenID);
					if (pictureIndex == 0) GUI_ClearScreen(backScreenID);
				}

				stage++;
				counter = 2;
				break;

			case 1: case 4:	/* 1, 4 : Wait */
				if (counter == 0) {
					counter = 0;
					stage++;
				} else {
					counter--;
				}
				break;

			case 2: {	/* 2 : display new picture */
#ifdef TOS
				if (native) {
					GameCredits_LoadPlanarPicture(pictureIndex, previous, blank, left, top,
					    width, height, &anchorWidth, &anchorHeight);
				}
#ifndef ATARI_ST_ONLY
				else
#endif
#endif
#ifndef ATARI_ST_ONLY
				{
					const CreditsPicture *picture = &pictures[pictureIndex];
					if (picture->sprite != NULL)
						GUI_DrawSprite(spriteScreenID, picture->sprite, GUI_SPRITE_ID_UNKNOWN,
						    GUI_SPRITE_COLOUR_EMBEDDED, picture->x, picture->y,
						    windowID, DRAWSPRITE_FLAG_WIDGETPOS);
				}
#endif

				counter = 8;
				stage++;
				if (++pictureIndex == CREDITS_PICTURE_COUNT) pictureIndex = 0;
				break;
			}

			case 3:	/* 3 : fade from black */
				if (counter < 8) GameCredits_FadeStep(counter);

				if (counter-- == 0) {
					stage++;
					counter = 20;
				}
				break;

			case 5:	/* 5 : fade to black */
				if (counter > 0) GameCredits_FadeStep(counter);

				if (counter++ >= 8) stage = 0;
				break;

			default: break;
		}

		/* copy sprite (image) to back buffer */
#ifdef TOS
		if (!native)
#endif
			GUI_Screen_Copy(g_curWidgetXBase, g_curWidgetYBase, g_curWidgetXBase, g_curWidgetYBase, g_curWidgetWidth, g_curWidgetHeight, spriteScreenID, backScreenID);

		/* draw all strings on back buffer and scroll them 1 pixel up */
		for (i = 0; i < stringCount; i++) {
#ifdef TOS
			if (native && !strings[i].staged && strings[i].y <= height) {
				const Font *font = strings[i].charHeight == g_fontNew8p->height ? g_fontNew8p : g_fontNew6p;
				GameCredits_StagePlanarLine(&pane, font, strings[i].text, strings[i].x, strings[i].y);
				strings[i].staged = true;
			}
#endif
			if ((int16)strings[i].y < g_curWidgetHeight) {
				Font_Select(g_fontNew8p);
				if (strings[i].charHeight != g_fontCurrent->height) Font_Select(g_fontNew6p);

#ifdef TOS
				if (!native)
#endif
				{
					GFX_Screen_SetActive(backScreenID);
					GUI_DrawText(strings[i].text, strings[i].x, strings[i].y + g_curWidgetYBase, 255, 0);
					GFX_Screen_SetActive(SCREEN_0);
				}
			}

			strings[i].y--;
		}

		/* display what we just draw on back buffer */
#ifdef TOS
		if (native) {
			Video_Atari_PresentRestore(0, top, SCREEN_WIDTH, height, (const uint8 *)previous);
			GameCredits_PresentTextPane(&pane, top, height);
			if (flipping) Video_Atari_FlipPage();
			GameCredits_ScrollTextPane(&pane);
		} else
#endif
			GameCredits_SwapScreen(g_curWidgetYBase, g_curWidgetHeight, backScreenID, previous);

		if (stringCount != 0 && (int16)strings[0].y < -10) {
			/* remove 1st string and shift the other */
			strings[0].text += strlen(strings[0].text);
			*strings[0].text = strings[0].separator;
			stringCount--;
			memmove(&strings[0], &strings[1], stringCount * sizeof(*strings));
		}

		if (stringCount == 0) {
			textEnd = *data == '\0';
		} else if ((g_curWidgetHeight / 6 + 2) > stringCount) {
			if (strings[stringCount - 1].y + strings[stringCount - 1].charHeight < g_curWidgetYBase + g_curWidgetHeight) textEnd = true;
		}
	}

	/* fade to black */
	GUI_SetPaletteAnimated(g_palette2, 120);

#ifdef TOS
	free(pane.pixels);
	if (flipping) Video_Atari_EndModalPage();
#endif
	GUI_ClearScreen(SCREEN_0);
#ifdef TOS
	if (!native)
#endif
	{
		GUI_ClearScreen(spriteScreenID);
		GUI_ClearScreen(backScreenID);
		memset(previous, 0, (uint32)g_curWidgetHeight * SCREEN_WIDTH);
	}
	return true;
}

static void GameCredits_LoadPalette(void)
{
	uint16 i;
	uint8 *p;
	bool native = false;

#ifdef TOS
	native = Video_Atari_CursorDirect();
#endif

	if (g_palette1) Warning("g_palette1 already allocated\n");
	else g_palette1 = malloc(256 * 3 * (native ? 1 : 10));
	if (g_palette2) Warning("g_palette2 already allocated\n");
	else g_palette2 = calloc(1, 256 * 3);

#ifdef TOS
	if (native) {
		if (g_palette1 == NULL || g_palette2 == NULL)
			GUI_Atari_ArtworkError("Cannot allocate the credits palettes.", NULL);
		if (!File_Exists("IBM.PAL") || File_ReadBlockFile("IBM.PAL", g_palette1, 768) != 768)
			GUI_Atari_ArtworkError("Missing or unusable credits palette: IBM.PAL", NULL);
		/* Match the legacy credits palettes' white text entry. */
		AtariCPS_SetCreditsWhite(g_palette1);
		return;
	}
#endif

	File_ReadBlockFile("IBM.PAL", g_palette1, 256 * 3);

	/* Create 10 fadein/fadeout palettes */
	p = g_palette1;
	for (i = 0; i < 10; i++) {
		uint16 j;
		uint8 *pr = g_palette1;

		for (j = 0; j < 255 * 3; j++) *p++ = *pr++ * (9 - i) / 9;

		*p++ = 0x3F;
		*p++ = 0x3F;
		*p++ = 0x3F;
	}
}

#ifdef TOS
static void GameCredits_PresentBigPlanet(void)
{
	uint16 *page;
	bool loaded;
	uint16 left = g_curWidgetXBase * 8, top = g_curWidgetYBase;
	uint16 right = left + g_curWidgetWidth * 8, bottom = top + g_curWidgetHeight;

	if (!Video_Atari_Mono()) GUI_SetPaletteAnimated(g_palette2, 0);
	if (!File_Exists("INTRO.PAL") || File_ReadBlockFile("INTRO.PAL", g_palette_998A, 768) != 768)
		GUI_Atari_ArtworkError("Missing or unusable credits palette: INTRO.PAL", NULL);
	if (!AtariCPS_ReadPalette("BIGPLAN.CPS", g_palette_998A))
		GUI_Atari_ArtworkError("Missing or unusable artwork: ", "BIGPLAN.CPS");
	Video_Atari_PresentPalette(g_palette_998A);
	page = Video_Atari_LiveBegin(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
	loaded = AtariCPS_Load("BIGPLAN.CPS", 0, page, NULL, NULL);
	Video_Atari_LiveEnd(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
	if (!loaded) GUI_Atari_ArtworkError("Missing or unusable artwork: ", "BIGPLAN.CPS");
	Video_Atari_PresentFill(0, 0, SCREEN_WIDTH, top, 0);
	Video_Atari_PresentFill(0, bottom, SCREEN_WIDTH, SCREEN_HEIGHT - bottom, 0);
	Video_Atari_PresentFill(0, top, left, g_curWidgetHeight, 0);
	Video_Atari_PresentFill(right, top, SCREEN_WIDTH - right, g_curWidgetHeight, 0);
}

static void GameCredits_PresentMapPlanet(const uint8 remap[256])
{
	uint16 *page = (uint16 *)Video_Atari_BorrowModalScratch();
	bool shown;

	if (page == NULL) GUI_Atari_ArtworkError("Credits staging page unavailable.", NULL);
	GameCredits_LoadPalette();
	Video_Atari_PresentPalette(g_palette1);
	memcpy(g_paletteActive, g_palette1, 768);
	if (!AtariCPS_LoadMasked("MAPPLAN.CPS", page, remap)) {
		Video_Atari_ReleaseModalScratch();
		GUI_Atari_ArtworkError("Missing or unusable artwork: ", "MAPPLAN.CPS");
	}
	shown = GUI_Screen_DissolvePlanarPage(page, g_curWidgetXBase * 8, g_curWidgetYBase,
	    g_curWidgetWidth * 8, g_curWidgetHeight, Video_Atari_Mono() ? 8 : 16);
	Video_Atari_ReleaseModalScratch();
	if (!shown) GUI_Atari_ArtworkError("Cannot display credits map artwork.", NULL);
}
#endif

/**
 * Shows the game credits.
 */
static void GameLoop_GameCredits(void)
{
	static const uint8 colours[] = {0, 0, 12, 0, 0, 0, 0, 0, 0, 0, 0, 0};

	uint16 i;
	uint8 remap[256];
	uint16 *previous;
	bool native = false;
#ifdef TOS
	native = Video_Atari_PresentEnter();
#endif

	GUI_Mouse_Hide_Safe();

	Widget_SetCurrentWidget(20);

#ifdef TOS
	if (native) GameCredits_PresentBigPlanet();
#ifndef ATARI_ST_ONLY
	else
#endif
#endif
#ifndef ATARI_ST_ONLY
	{
		Sprites_LoadImage("BIGPLAN.CPS", SCREEN_1, g_palette_998A);
		GUI_ClearScreen(SCREEN_0);
		GUI_Screen_Copy(g_curWidgetXBase, g_curWidgetYBase, g_curWidgetXBase, g_curWidgetYBase,
		    g_curWidgetWidth, g_curWidgetHeight, SCREEN_1, SCREEN_0);
	}
#endif

	GUI_SetPaletteAnimated(g_palette_998A, 60);

	Music_Play(0);

	GameLoop_Uninit();

	Music_Play(33);

	for (i = 0; i < 256; i++) {
		uint8 high, low;	/* high / low nibble */

		remap[i] = (uint8)i;

		high = i >> 4;
		low = i & 15;

		/* map colors 144-150 to the one of the player House */
		if (high == 9 && low <= 6) {
			remap[i] = ((g_playerHouseID + 9) << 4) + low;
			Debug("GameLoop_GameCredits() remap color %d to %d\n", i, remap[i]);
		}
	}

#ifdef TOS
	if (native) GameCredits_PresentMapPlanet(remap);
#ifndef ATARI_ST_ONLY
	else
#endif
#endif
#ifndef ATARI_ST_ONLY
	{
		Sprites_LoadImage("MAPPLAN.CPS", SCREEN_1, g_palette_998A);
		GUI_Palette_RemapScreen(g_curWidgetXBase << 3, g_curWidgetYBase,
		    g_curWidgetWidth << 3, g_curWidgetHeight, SCREEN_1, remap);
		GUI_Screen_FadeIn2(g_curWidgetXBase << 3, g_curWidgetYBase, g_curWidgetWidth << 3,
		    g_curWidgetHeight, SCREEN_1, SCREEN_0, 1, false);
		GameCredits_LoadPalette();
	}
#endif

	GUI_Mouse_Hide_Safe();

	GUI_InitColors(colours, 0, lengthof(colours) - 1);

	g_fontCharOffset = -1;

#ifdef TOS
	if (!native)
#endif
		GFX_SetPalette(g_palette1);

	previous = calloc(g_curWidgetHeight,
#ifdef TOS
	    native ? SCREEN_WIDTH / 2 :
#endif
	    SCREEN_WIDTH);
	if (previous == NULL) {
		Warning("Credits: cannot allocate image scratch\n");
	} else {
#ifndef ATARI_ST_ONLY
		CreditsPicture pictures[CREDITS_PICTURE_COUNT] = {0};

		if (!native) GameCredits_LoadPictures(pictures);
#endif
		for (;; sleepIdle()) {
			const char *filename = String_GenerateFilename("CREDITS");
			char *text = File_ReadWholeFile(filename);
			bool completed;

			if (text == NULL || *text == '\0') {
				Warning("Credits: cannot read text from %s\n", filename);
				free(text);
				break;
			}

#ifdef TOS
			if (native) {
				Video_Atari_SetPaletteBrightness(8, false);
				completed = GameCredits_Play(text, previous, 20, SCREEN_ACTIVE, SCREEN_ACTIVE, 6
#ifndef ATARI_ST_ONLY
				    , NULL
#endif
				    );
			}
#ifndef ATARI_ST_ONLY
			else
#endif
#endif
#ifndef ATARI_ST_ONLY
				completed = GameCredits_Play(text, previous, 20, SCREEN_1, SCREEN_2, 6, pictures);
#endif
			free(text);

			if (!completed || Input_Keyboard_NextKey() != 0) break;

			Music_Play(33);
		}
#ifndef ATARI_ST_ONLY
		GameCredits_FreePictures(pictures);
#endif
		free(previous);
	}

	GUI_SetPaletteAnimated(g_palette2, 60);

	Driver_Music_FadeOut();

	GFX_ClearScreen(SCREEN_ACTIVE);
#ifdef TOS
	if (native) Video_Atari_PresentLeave();
#endif
}

/**
 * Shows the end game "movie"
 */
void GameLoop_GameEndAnimation(void)
{
	const HouseAnimation_Animation *animation;
	const HouseAnimation_Subtitle *subtitle;
	const HouseAnimation_SoundEffect *soundEffect;
	uint16 sound;

#ifndef ATARI_ST_ONLY
	Voice_LoadVoices(0xFFFE);
#endif

	switch (g_playerHouseID) {
		case HOUSE_HARKONNEN:
			animation   = g_table_houseAnimation_animation[HOUSEANIMATION_LEVEL9_HARKONNEN];
			subtitle    = g_table_houseAnimation_subtitle[HOUSEANIMATION_LEVEL9_HARKONNEN];
			soundEffect = g_table_houseAnimation_soundEffect[HOUSEANIMATION_LEVEL9_HARKONNEN];
			sound       = 0x1E;
			break;

		default:
		case HOUSE_ATREIDES:
			animation   = g_table_houseAnimation_animation[HOUSEANIMATION_LEVEL9_ARTREIDES];
			subtitle    = g_table_houseAnimation_subtitle[HOUSEANIMATION_LEVEL9_ARTREIDES];
			soundEffect = g_table_houseAnimation_soundEffect[HOUSEANIMATION_LEVEL9_ARTREIDES];
			sound       = 0x1F;
			break;

		case HOUSE_ORDOS:
			animation   = g_table_houseAnimation_animation[HOUSEANIMATION_LEVEL9_ORDOS];
			subtitle    = g_table_houseAnimation_subtitle[HOUSEANIMATION_LEVEL9_ORDOS];
			soundEffect = g_table_houseAnimation_soundEffect[HOUSEANIMATION_LEVEL9_ORDOS];
			sound       = 0x20;
			break;
	}

	GameLoop_PrepareAnimation(subtitle, 0xFFFF, soundEffect, false);

	Music_Play(sound);

	GameLoop_PlayAnimation(animation, false);

	Driver_Music_FadeOut();

	GameLoop_FinishAnimation();
#ifdef TOS
	Video_Atari_PresentLeave();
#endif

	GameLoop_GameCredits();
}

#ifdef TOS
static bool GameLoop_HasInstalledLogo(const char *filename)
{
	char name[13];
	bool mono = Video_Atari_Mono();
	AtariAsset asset;

	if (!AtariCPS_Name(filename, mono, name)) return false;
	asset = AtariAsset_Open(name, mono);
	if (asset == ATARI_ASSET_INVALID) return false;
	AtariAsset_Close(asset);
	return true;
}

static void GameLoop_PresentPlanarLogo(const char *filename, const uint8 westwoodPalette[768])
{
	uint16 *page;
	bool loaded;

	if (!GameLoop_HasInstalledLogo(filename) && !File_Exists(filename)) {
		Warning("Logo: cannot display %s\n", filename);
		return;
	}
	memcpy(g_palette_998A, westwoodPalette, 768);
	if (!AtariCPS_ReadPalette(filename, g_palette_998A))
		GUI_Atari_ArtworkError("Missing or unusable artwork: ", filename);
	Video_Atari_PresentPalette(g_palette_998A);
	page = Video_Atari_LiveBegin(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
	loaded = AtariCPS_Load(filename, 0, page, NULL, NULL);
	Video_Atari_LiveEnd(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
	if (!loaded) GUI_Atari_ArtworkError("Missing or unusable artwork: ", filename);
}
#endif

#ifndef ATARI_ST_ONLY
static void GameLoop_PresentLogo(const char *filename)
{
	if (Sprites_LoadImage(filename, SCREEN_1, g_palette_998A) != SCREEN_WIDTH * SCREEN_HEIGHT / 8000) {
		Warning("Logo: cannot display %s\n", filename);
		return;
	}
#ifdef TOS
	Video_Atari_PresentPalette(g_palette_998A);
#endif
	GUI_Screen_Copy(0, 0, 0, 0, SCREEN_WIDTH / 8, SCREEN_HEIGHT, SCREEN_1, SCREEN_0);
}
#endif

/**
 * Logos at begin of intro.
 */
static void Gameloop_Logos(void)
{
	Screen oldScreenID;
	void *wsa = NULL;
	uint16 frame;
	bool native = false;
	const char *andLogo;
#ifdef TOS
	uint8 westwoodPalette[768];
#endif

	oldScreenID = GFX_Screen_SetActive(SCREEN_0);

#ifdef TOS
	native = Video_Atari_PresentEnter();
#endif

	GFX_SetPalette(g_palette2);
	GFX_ClearScreen(SCREEN_0);

	File_ReadBlockFile("WESTWOOD.PAL", g_palette_998A, 256 * 3);
#ifdef TOS
	memcpy(westwoodPalette, g_palette_998A, sizeof(westwoodPalette));
#endif

	frame = 0;
#ifdef TOS
	if (native) {
		/* Install the logo mapping before playback. */
		Video_Atari_PresentPalette(g_palette_998A);
		wsa = WSA_LoadInstalledCutscene("WESTWOOD.WSA", 0, true);
	}
#ifndef ATARI_ST_ONLY
	else
#endif
#endif
#ifndef ATARI_ST_ONLY
		wsa = WSA_LoadFile("WESTWOOD.WSA", GFX_Screen_Get_ByIndex(SCREEN_1),
		    GFX_Screen_GetSize_ByIndex(SCREEN_1) + GFX_Screen_GetSize_ByIndex(SCREEN_2) +
		    GFX_Screen_GetSize_ByIndex(SCREEN_3), true, false);
#endif
	if (wsa != NULL) {
		WSA_DisplayFrame(wsa, frame++, 0, 0, SCREEN_0);

		GUI_SetPaletteAnimated(g_palette_998A, 60);

		Music_Play(0x24);

		g_timerTimeout = 360;

		while (WSA_DisplayFrame(wsa, frame++, 0, 0, SCREEN_0)) Timer_Sleep(6);

		WSA_Unload(wsa);

		if (Input_Keyboard_NextKey() != 0 && g_canSkipIntro) goto logos_exit;
	} else {
		g_timerTimeout = 0;
	}
#ifndef ATARI_ST_ONLY
	Voice_LoadVoices(0xFFFF);
#endif

	for (; g_timerTimeout != 0; sleepIdle()) {
		if (Input_Keyboard_NextKey() != 0 && g_canSkipIntro) goto logos_exit;
	}

	GUI_SetPaletteAnimated(g_palette2, 60);

	while (Driver_Music_IsPlaying()) sleepIdle();

	GUI_SetPaletteAnimated(g_palette2, 60);

	GFX_ClearScreen(SCREEN_ACTIVE);

	andLogo = File_Exists("AND.CPS") ? "AND.CPS" : String_GenerateFilename("AND");
#ifdef TOS
	if (native) {
		if (!File_Exists(andLogo) && GameLoop_HasInstalledLogo("AND.CPS")) andLogo = "AND.CPS";
		GameLoop_PresentPlanarLogo(andLogo, westwoodPalette);
	}
#ifndef ATARI_ST_ONLY
	else
#endif
#endif
#ifndef ATARI_ST_ONLY
		GameLoop_PresentLogo(andLogo);
#endif

	GUI_SetPaletteAnimated(g_palette_998A, 30);

	for (g_timerTimeout = 60; g_timerTimeout != 0; sleepIdle()) {
		if (Input_Keyboard_NextKey() != 0 && g_canSkipIntro) goto logos_exit;
	}

	GUI_SetPaletteAnimated(g_palette2, 30);

	GUI_ClearScreen(SCREEN_0);

#ifdef TOS
	if (native) GameLoop_PresentPlanarLogo("VIRGIN.CPS", westwoodPalette);
#ifndef ATARI_ST_ONLY
	else
#endif
#endif
#ifndef ATARI_ST_ONLY
		GameLoop_PresentLogo("VIRGIN.CPS");
#endif

	GUI_SetPaletteAnimated(g_palette_998A, 30);

	for (g_timerTimeout = 180; g_timerTimeout != 0; sleepIdle()) {
		if (Input_Keyboard_NextKey() != 0 && g_canSkipIntro) goto logos_exit;
	}

logos_exit:
	GUI_SetPaletteAnimated(g_palette2, 30);

	GUI_ClearScreen(SCREEN_0);

#ifdef TOS
	Video_Atari_PresentLeave();
#endif

	GFX_Screen_SetActive(oldScreenID);
}

/**
 * The Intro.
 */
void GameLoop_GameIntroAnimation(void)
{
#ifdef ATARI_ST_ONLY
	const HouseAnimation_Animation *scene = g_table_houseAnimation_animation[HOUSEANIMATION_INTRO];
	uint32 largest = WSA_InstalledSize("WESTWOOD.WSA");
	for (; scene->duration != 0; scene++) {
		if ((scene->flags & 3) == 0) continue;
		uint32 size = WSA_InstalledSize(scene->string);
		if (size > largest) largest = size;
	}
	if (!WSA_BeginIntro(largest)) return;
#endif
#ifdef TOS
	const bool native = Video_Atari_CursorDirect();

	if (native) Timer_Change(Timer_Tick, 1000000 / 60);
#endif
	GUI_ChangeSelectionType(SELECTIONTYPE_INTRO);

	Gameloop_Logos();

	if (Input_Keyboard_NextKey() == 0 || !g_canSkipIntro) {
		const HouseAnimation_Animation   *animation   = g_table_houseAnimation_animation[HOUSEANIMATION_INTRO];
		const HouseAnimation_Subtitle    *subtitle    = g_table_houseAnimation_subtitle[HOUSEANIMATION_INTRO];
		const HouseAnimation_SoundEffect *soundEffect = g_table_houseAnimation_soundEffect[HOUSEANIMATION_INTRO];

		Music_Play(0x1B);

		/* 0x4A = 74 = Intro feedback base index */
		GameLoop_PrepareAnimation(subtitle, 0x4A, soundEffect, true);

#ifdef TOS
		if (Video_Atari_PresentEnter()) {
			Video_Atari_PresentPalette(g_palette1);
			/* Undo the logo blackout before the text-only "Presents" step. */
			if (!Video_Atari_Mono()) GUI_SetPaletteAnimated(g_palette1, 0);
		}
#endif

		GameLoop_PlayAnimation(animation, true);

		Driver_Music_FadeOut();

		GameLoop_FinishAnimation();

#ifdef TOS
		Video_Atari_PresentLeave();
#endif
	}

	GUI_ChangeSelectionType(SELECTIONTYPE_MENTAT);
#ifdef ATARI_ST_ONLY
	WSA_EndIntro();
#endif
#ifdef TOS
	if (native) Timer_Change(Timer_Tick, 1000000 / 50);
#endif
}
