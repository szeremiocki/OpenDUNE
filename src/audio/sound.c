/** @file src/audio/sound.c Sound routines. */

#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "../os/common.h"
#include "../os/strings.h"
#include "../os/sleep.h"
#include "../os/error.h"

#include "sound.h"

#include "driver.h"
#include "dsp.h"
#include "mt32mpu.h"
#include "../config.h"
#include "../atari_pack.h"
#include "../file.h"
#include "../gui/gui.h"
#include "../house.h"
#include "../opendune.h"
#include "../string.h"
#include "../tile.h"
#include "../timer.h"
#ifdef TOS
#include "../video/video.h"
#endif


static void *g_voiceData[NUM_VOICES];            /*!< Preloaded Voices sound data */
static uint32 g_voiceDataSize[NUM_VOICES];       /*!< Preloaded Voices sound data size in byte */
static const char *s_currentMusic = NULL;        /*!< Currently loaded music file. */
static uint16 s_spokenWords[NUM_SPEECH_PARTS];   /*!< Buffer with speech to play. */
static int16 s_currentVoicePriority;            /*!< Priority of the currently playing Speech */

static void *Sound_LoadVoc(const char *filename, uint32 *retFileSize);
#ifdef ATARI_ST_ONLY
static void *s_onDemandVoice;
static uint16 s_battleVoiceHouse = HOUSE_INVALID;
static bool s_battleSpeechReady;
#endif

static void Driver_Music_Play(int16 index, uint16 volume)
{
	Driver *music = g_driverMusic;
	MSBuffer *musicBuffer = g_bufferMusic;

	if (index < 0 || index > 120 || g_gameConfig.music == 0) return;

	if (music->index == 0xFFFF) return;

	if (musicBuffer->index != 0xFFFF) {
		MPU_Stop(musicBuffer->index);
		MPU_ClearData(musicBuffer->index);
		musicBuffer->index = 0xFFFF;
	}

	musicBuffer->index = MPU_SetData(music->content, index, musicBuffer->buffer);

	MPU_Play(musicBuffer->index);
	MPU_SetVolume(musicBuffer->index, ((volume & 0xFF) * 90) / 256, 0);
}

static void Driver_Music_LoadFile(const char *musicName)
{
	Driver *music = g_driverMusic;
	Driver *sound = g_driverSound;

	Driver_Music_Stop();

	if (music->index == 0xFFFF) return;

	if (music->content == sound->content) {
		music->content         = NULL;
		music->filename[0]     = '\0';
		music->contentMalloced = false;
	} else {
		Driver_UnloadFile(music);
	}

	if (sound->filename[0] != '\0' && musicName != NULL && strcasecmp(Drivers_GenerateFilename(musicName, music), sound->filename) == 0) {
		g_driverMusic->content         = g_driverSound->content;
		memcpy(g_driverMusic->filename, g_driverSound->filename, sizeof(g_driverMusic->filename));
		g_driverMusic->contentMalloced = g_driverSound->contentMalloced;

		return;
	}

	Driver_LoadFile(musicName, music);
}

/**
 * Plays a music.
 * @param index The index of the music to play.
 */
void Music_Play(uint16 musicID)
{
	static uint16 currentMusicID = 0;

	if (musicID == 0xFFFF || musicID >= 38 || musicID == currentMusicID) return;

	currentMusicID = musicID;

	if (g_table_musics[musicID].string != s_currentMusic) {
		s_currentMusic = g_table_musics[musicID].string;

		Driver_Music_Stop();
		Driver_Voice_Play(NULL, 0xFF);
		Driver_Music_LoadFile(NULL);
		Driver_Sound_LoadFile(NULL);
		Driver_Music_LoadFile(s_currentMusic);
		Driver_Sound_LoadFile(s_currentMusic);
	}

	Driver_Music_Play(g_table_musics[musicID].index, 0xFF);
}

/**
 * Initialises the MT-32.
 * @param index The index of the music to play.
 */
void Music_InitMT32(void)
{
	uint16 left = 0;

	Driver_Music_LoadFile("DUNEINIT");

	Driver_Music_Play(0, 0xFF);

	GUI_DrawText(String_Get_ByIndex(15), 0, 0, 15, 12); /* "Initializing the MT-32" */

	while (Driver_Music_IsPlaying()) {
		Timer_Sleep(60);

		left += 6;
		GUI_DrawText(".", left, 10, 15, 12);
	}
}

#ifdef TOS
int16 Sound_EffectPriority(int16 effect, uint16 voice)
{
	if (Video_Atari_CursorDirect()) {
		switch (effect) {
			case 50: return 10; /* EXSMALL.VOC */
			case 58: return  9; /* GUN.VOC */
			case 59: return  8; /* GUNMULTI.VOC */
			case 64: return  9; /* MISLTINP.VOC */
		}
	}
	return voice == 0xFFFF ? 0 : g_table_voices[voice].priority;
}
#endif

/**
 * Play a voice. Volume is based on distance to position.
 * @param voiceID Which voice to play.
 * @param position Which position to play it on.
 */
void Voice_PlayAtTile(int16 voiceID, tile32 position)
{
	uint16 index;
	uint16 volume;
	int16 priority;
	bool sampleAvailable;

	if (voiceID < 0 || voiceID >= 120) return;
	if (!g_gameConfig.sounds) return;

	index = g_table_voiceMapping[voiceID];
	sampleAvailable = g_enableVoices != 0 && index != 0xFFFF && g_voiceData[index] != NULL;
#ifdef TOS
	if (sampleAvailable && DSP_IsSamplePlaying(g_voiceData[index])) return;
	priority = sampleAvailable ? Sound_EffectPriority(voiceID, index) : 0;
	if (g_atariDropPriorityMidi && sampleAvailable && priority < s_currentVoicePriority) return;
#else
	priority = sampleAvailable ? g_table_voices[index].priority : 0;
#endif

	volume = 255;
	if (position.x != 0 || position.y != 0) {
		volume = Tile_GetDistancePacked(g_minimapPosition, Tile_PackTile(position));
		if (volume > 64) volume = 64;

		volume = 255 - (volume * 255 / 80);
	}

	if (sampleAvailable && priority >= s_currentVoicePriority) {
		s_currentVoicePriority = priority;

#ifdef TOS
		Driver_Voice_Play(g_voiceData[index], s_currentVoicePriority);
#else
		/* g_readBuffer is a fixed READ_BUFFER_SIZE scratch buffer (see
		 * opendune.h), sized to hold the largest sample this game can
		 * produce. This bound is purely defensive: without it an
		 * oversized sample would silently overrun the buffer and corrupt
		 * the heap, which is exactly what used to happen on TOS when
		 * upsampled effects outgrew the old 28000-byte intro buffer. */
		if (g_voiceDataSize[index] > g_readBufferSize) {
			Warning("Voice_PlayAtTile: voice %d is %u bytes, exceeds %u-byte read buffer; skipping\n",
			        (int)voiceID, (unsigned int)g_voiceDataSize[index],
			        (unsigned int)g_readBufferSize);
			return;
		}

		memmove(g_readBuffer, g_voiceData[index], g_voiceDataSize[index]);

		Driver_Voice_Play(g_readBuffer, s_currentVoicePriority);
#endif
	} else {
		Driver_Sound_Play(voiceID, volume);
	}
}

/**
 * Play a voice.
 * @param voiceID The voice to play.
 */
void Voice_Play(int16 voiceID)
{
	tile32 tile;

	tile.x = 0;
	tile.y = 0;
	Voice_PlayAtTile(voiceID, tile);
}

/**
 * Free a voice
 */
static void Voice_UnloadVoice(uint16 voice)
{
	if (g_voiceData[voice] != NULL) {
#ifdef TOS
		DSP_FreeSample(g_voiceData[voice]);
#else
		free(g_voiceData[voice]);
#endif
		g_voiceData[voice] = NULL;
		g_voiceDataSize[voice] = 0;
	}
}

#ifdef ATARI_ST_ONLY
static void Voice_PreloadSample(uint16 voice, uint16 houseID)
{
	char filename[16];
	const char *name;
	int prefix;

	if (voice >= NUM_VOICES || g_voiceData[voice] != NULL) return;
	name = g_table_voices[voice].string;
	switch (*name) {
		case '%':
		case '+':
			if (g_config.language == LANGUAGE_FRENCH) prefix = 'F';
			else if (g_config.language == LANGUAGE_GERMAN) prefix = 'G';
			else if (*name == '+') prefix = 'Z';
			else if (houseID < HOUSE_MAX) prefix = g_table_houseInfo[houseID].prefixChar;
			else return;

			snprintf(filename, sizeof(filename), *name == '+' ? name + 1 : name, prefix);
			if (*name == '+' && name[1] == '%' && !File_Exists(filename)) {
				/* Some 1.07 US files omit the language prefix. */
				memmove(filename, filename + 1, strlen(filename));
			}
			name = filename;
			break;
		case '?':
			name++;
			if (*name == '%') {
				if (houseID >= HOUSE_MAX) return;
				snprintf(filename, sizeof(filename), name, g_table_houseInfo[houseID].prefixChar);
				name = filename;
			}
			break;
		case '-':
		case '/':
			name++;
			break;
		default: break;
	}
	g_voiceData[voice] = Sound_LoadVoc(name, &g_voiceDataSize[voice]);
}

void Voice_PreloadEffect(uint16 effect)
{
	if (g_enableVoices != 0 && effect < 120)
		Voice_PreloadSample(g_table_voiceMapping[effect], HOUSE_INVALID);
}

void Voice_PreloadFeedback(uint16 feedback, uint16 houseID)
{
	const uint16 *words = g_config.language == LANGUAGE_ENGLISH ?
	    g_feedback[feedback].voiceId : g_translatedVoice[feedback];

	if (g_enableVoices == 0) return;
	for (uint16 i = 0; i < NUM_SPEECH_PARTS; i++) Voice_PreloadSample(words[i], houseID);
}

static void Voice_PreloadBattle(uint16 houseID)
{
	for (uint16 voice = 0; voice < NUM_VOICES; voice++) {
		char prefix = g_table_voices[voice].string[0];
		if (prefix == '-' || prefix == '/' || prefix == '?') continue;
		Voice_PreloadSample(voice, houseID);
		sleepIdle();
	}
	/* Unit/carryall scripts also use this effect from the intro set. */
	Voice_PreloadEffect(24);
}

bool Voice_SuspendBattleEffects(void)
{
	if (!AtariPack_HasBattleSfx()) return false;
	Driver_Voice_Stop();
	s_currentVoicePriority = 0;
	for (uint16 voice = 0; voice < NUM_VOICES; voice++)
		if (AtariPack_OwnsBattleSfx(g_voiceData[voice])) Voice_UnloadVoice(voice);
	if (AtariPack_OwnsBattleSfx(s_onDemandVoice)) {
		DSP_FreeSample(s_onDemandVoice);
		s_onDemandVoice = NULL;
	}
	AtariPack_UnloadBattleSfx();
	return true;
}

void Voice_ResumeBattleEffects(bool suspended)
{
	if (suspended && s_battleVoiceHouse < HOUSE_MAX && AtariPack_LoadAudio(ATARI_PACK_BATTLE_SFX))
		Voice_PreloadBattle(s_battleVoiceHouse);
}

void Voice_LoadVoices(uint16 houseID)
{
	unsigned speech;
	if (g_enableVoices == 0 || houseID >= HOUSE_MAX || s_battleVoiceHouse == houseID) return;
	Voice_UnloadVoices();
	/* Keep battle lookups resident-only even if either mount fails. */
	s_battleVoiceHouse = houseID;
	if (g_driverVoice->index == 0xFFFF) return;
	AtariPack_LoadAudio(ATARI_PACK_BATTLE_SFX);
	if (g_config.language == LANGUAGE_FRENCH) speech = ATARI_PACK_SPEECH_F;
	else if (g_config.language == LANGUAGE_GERMAN) speech = ATARI_PACK_SPEECH_G;
	else {
		switch (g_table_houseInfo[houseID].prefixChar) {
			case 'A': speech = ATARI_PACK_SPEECH_A; break;
			case 'H': speech = ATARI_PACK_SPEECH_H; break;
			case 'O': speech = ATARI_PACK_SPEECH_O; break;
			default: speech = ATARI_PACK_COUNT; break;
		}
	}
	s_battleSpeechReady = speech != ATARI_PACK_COUNT && AtariPack_LoadAudio(speech);
	Voice_PreloadBattle(houseID);
}
#else
/**
 * Load voices.
 * voiceSet 0xFFFE is for Game Intro.
 * voiceSet 0xFFFF is for Game End.
 * @param voiceSet Voice set to load : either a HouseID, or special values 0xFFFE or 0xFFFF.
 */
void Voice_LoadVoices(uint16 voiceSet)
{
	static uint16 currentVoiceSet = 0xFFFE;
	int prefixChar = ' ';
	uint16 voice;

	if (g_enableVoices == 0) return;

	for (voice = 0; voice < NUM_VOICES; voice++) {
		/* unload if necessary */
		switch (g_table_voices[voice].string[0]) {
			case '%':
				if (g_config.language != LANGUAGE_ENGLISH || currentVoiceSet == voiceSet) {
					if (voiceSet != 0xFFFF && voiceSet != 0xFFFE) break;
				}

				Voice_UnloadVoice(voice);
				break;

			case '+':
				if (voiceSet != 0xFFFF && voiceSet != 0xFFFE) break;

				Voice_UnloadVoice(voice);
				break;

			case '-':
				if (voiceSet == 0xFFFF) break;

				Voice_UnloadVoice(voice);
				break;

			case '/':
				if (voiceSet != 0xFFFE) break;

				Voice_UnloadVoice(voice);
				break;

			case '?':
				if (voiceSet == 0xFFFF) break;

				/* Theses are not supposed to be preloaded. check anyway */
				Voice_UnloadVoice(voice);
				break;

			default:
				break;
		}
	}

	if (currentVoiceSet == voiceSet) return;

	for (voice = 0; voice < NUM_VOICES; voice++) {
		char filename[16];
		const char *str = g_table_voices[voice].string;
		sleepIdle();	/* let a chance to update screen, etc. */
		switch (*str) {
			case '%':
				if (g_voiceData[voice] != NULL ||
						currentVoiceSet == voiceSet || voiceSet == 0xFFFF || voiceSet == 0xFFFE) break;

				switch (g_config.language) {
					case LANGUAGE_FRENCH: prefixChar = 'F'; break;
					case LANGUAGE_GERMAN: prefixChar = 'G'; break;
					default: prefixChar = g_table_houseInfo[voiceSet].prefixChar;
				}
				snprintf(filename, sizeof(filename), str, prefixChar);

				g_voiceData[voice] = Sound_LoadVoc(filename, &g_voiceDataSize[voice]);
				break;

			case '+':
				if (voiceSet == 0xFFFF || g_voiceData[voice] != NULL) break;

				switch (g_config.language) {
					case LANGUAGE_FRENCH:  prefixChar = 'F'; break;
					case LANGUAGE_GERMAN:  prefixChar = 'G'; break;
					default: prefixChar = 'Z'; break;
				}
				snprintf(filename, sizeof(filename), str + 1, prefixChar);

				/* XXX - In the 1.07us datafiles, a few files are named differently:
				 *
				 *  moveout.voc
				 *  overout.voc
				 *  report1.voc
				 *  report2.voc
				 *  report3.voc
				 *
				 * They come without letter in front of them. To make things a bit
				 *  easier, just check if the file exists, then remove the first
				 *  letter and see if it works then.
				 */
				if (!File_Exists(filename)) {
					memmove(filename, filename + 1, strlen(filename));
				}

				g_voiceData[voice] = Sound_LoadVoc(filename, &g_voiceDataSize[voice]);
				break;

			case '-':
				if (voiceSet != 0xFFFF || g_voiceData[voice] != NULL) break;

				g_voiceData[voice] = Sound_LoadVoc(str + 1, &g_voiceDataSize[voice]);
				break;

			case '/':
				if (voiceSet != 0xFFFE) break;

				g_voiceData[voice] = Sound_LoadVoc(str + 1, &g_voiceDataSize[voice]);
				break;

			case '?':
				/* Do not preload */
				break;

			default:
				if (g_voiceData[voice] != NULL) break;

				g_voiceData[voice] = Sound_LoadVoc(str, &g_voiceDataSize[voice]);
				break;
		}
	}
	currentVoiceSet = voiceSet;
}
#endif

/**
 * Unload voices.
 */
void Voice_UnloadVoices(void)
{
	uint16 voice;

#ifdef ATARI_ST_ONLY
	for (voice = 0; voice < NUM_SPEECH_PARTS; voice++) s_spokenWords[voice] = 0xFFFF;
	Driver_Voice_Stop();
	s_currentVoicePriority = 0;
	DSP_FreeSample(s_onDemandVoice);
	s_onDemandVoice = NULL;
	s_battleVoiceHouse = HOUSE_INVALID;
	s_battleSpeechReady = false;
#endif
	for (voice = 0; voice < NUM_VOICES; voice++) {
		Voice_UnloadVoice(voice);
	}
#ifdef ATARI_ST_ONLY
	AtariPack_UnloadAudio();
#endif
}

/**
 * Start playing a sound sample.
 * @param index Sample to play.
 */
void Sound_StartSound(uint16 index)
{
	if (index == 0xFFFF || g_gameConfig.sounds == 0 || (int16)g_table_voices[index].priority < (int16)s_currentVoicePriority) return;

	s_currentVoicePriority = g_table_voices[index].priority;

	if (g_voiceData[index] != NULL) {
		Driver_Voice_Play(g_voiceData[index], 0xFF);
	} else {
		char filenameBuffer[16];
		const char *filename;

		filename = g_table_voices[index].string;
		if (filename[0] == '?') {
			const void *loaded;
			uint32 loadedLength;

			snprintf(filenameBuffer, sizeof(filenameBuffer), filename + 1, g_playerHouseID < HOUSE_MAX ? g_table_houseInfo[g_playerHouseID].prefixChar : ' ');

#ifdef ATARI_ST_ONLY
			DSP_FreeSample(s_onDemandVoice);
			s_onDemandVoice = Sound_LoadVoc(filenameBuffer, &loadedLength);
			loaded = s_onDemandVoice;
#else
			/* Not preloaded/resident: play directly out of
			 * Driver_Voice_LoadFile()'s own scratch buffer(s)
			 * instead of copying through g_readBuffer first. */
			loaded = Driver_Voice_LoadFile(filenameBuffer, &loadedLength);
#endif
			if (loaded != NULL) Driver_Voice_Play((const uint8 *)loaded, 0xFF);
		}
	}
}

/**
 * Output feedback about events of the game.
 * @param index Feedback to provide (\c 0xFFFF means do nothing, \c 0xFFFE means stop, otherwise a feedback code).
 * @note If sound is disabled, the main viewport is used to display a message.
 */
void Sound_Output_Feedback(uint16 index)
{
	if (index == 0xFFFF) return;

	if (index == 0xFFFE) {
		uint8 i;

		/* Clear spoken audio. */
		for (i = 0; i < lengthof(s_spokenWords); i++) {
			s_spokenWords[i] = 0xFFFF;
		}

		Driver_Voice_Stop();

		g_viewportMessageText = NULL;
		if ((g_viewportMessageCounter & 1) != 0) {
			GUI_InvalidateViewportMessage();
			g_viewportMessageCounter = 0;
		}
		s_currentVoicePriority = 0;

		return;
	}

	if (g_enableVoices == 0 || g_gameConfig.sounds == 0
#ifdef ATARI_ST_ONLY
	    || (s_battleVoiceHouse != HOUSE_INVALID && !s_battleSpeechReady)
#endif
	) {
		Driver_Sound_Play(g_feedback[index].soundId, 0xFF);

		g_viewportMessageText = String_Get_ByIndex(g_feedback[index].messageId);
		/* Most feedback entries have an empty message; nothing to draw or invalidate for those. */
		if (*g_viewportMessageText == '\0') g_viewportMessageText = NULL;

		if ((g_viewportMessageCounter & 1) != 0) {
			GUI_InvalidateViewportMessage();
		}

		g_viewportMessageCounter = 4;

		return;
	}

	/* If nothing is being said currently, load new words. */
	if (s_spokenWords[0] == 0xFFFF) {
		uint8 i;

		for (i = 0; i < lengthof(s_spokenWords); i++) {
			s_spokenWords[i] = (g_config.language == LANGUAGE_ENGLISH) ? g_feedback[index].voiceId[i] : g_translatedVoice[index][i];
		}
	}

	Sound_StartSpeech();
}

/**
 * Start speech.
 * Start a new speech fragment if possible.
 * @return Sound is produced.
 */
bool Sound_StartSpeech(void)
{
	if (g_gameConfig.sounds == 0) return false;

	if (Driver_Voice_IsPlaying()) return true;

	s_currentVoicePriority = 0;

	if (s_spokenWords[0] == 0xFFFF) return false;

	Sound_StartSound(s_spokenWords[0]);
	/* Move speech parts one place. */
	memmove(&s_spokenWords[0], &s_spokenWords[1], sizeof(s_spokenWords) - sizeof(s_spokenWords[0]));
	s_spokenWords[lengthof(s_spokenWords) - 1] = 0xFFFF;

	return true;
}

/**
 * Load a voice file to an owned buffer (DMA-visible ST RAM on TOS), sized
 * to fit the actual loaded data (which, on TOS, is the resampled+signed result from
 * Driver_Voice_LoadFile() -- usually smaller than the original file; a
 * few short low-rate sound effects are slightly larger). This keeps
 * every preloaded voice's permanent, resident allocation as small as
 * its actual playback data, instead of the original VOC file size.
 * @param filename The name of the file to load.
 * @return Where the file is loaded.
 */
static void *Sound_LoadVoc(const char *filename, uint32 *retFileSize)
{
#ifdef ATARI_ST_ONLY
	*retFileSize = 0;
	if (filename == NULL || g_driverVoice->index == 0xFFFF) return NULL;
	return DSP_LoadInstalled(filename, retFileSize, s_battleVoiceHouse != HOUSE_INVALID);
#else
	const void *loaded;
	void *res;

	if (filename == NULL) return NULL;

	loaded = Driver_Voice_LoadFile(filename, retFileSize);
	if (loaded == NULL) return NULL;

#ifdef TOS
	res = DSP_AllocSample(*retFileSize);
#else
	res = malloc(*retFileSize);
#endif
	if (res == NULL) {
		*retFileSize = 0;
		return NULL;
	}
	memcpy(res, loaded, *retFileSize);

	return res;
#endif
}
