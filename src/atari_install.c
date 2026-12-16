/** @file atari_install.c Console installer for prepared Atari assets. */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <mint/osbind.h>
#include "types.h"
#include "audio/atari_pcm.h"
#include "os/common.h"
#include "os/error.h"
#include "os/strings.h"
#include "file.h"
#include "atari_pack.h"
#include "gfx.h"
#include "gui/font.h"
#include "inifile.h"
#include "string.h"
#include "video/atari_cps.h"
#include "video/atari_tiles.h"
#include "video/atari_shapes.h"
#include "video/video.h"
#include "wsa.h"

enum { PALETTE_GAME, PALETTE_INTRO, PALETTE_WESTWOOD, PALETTE_MENTAT, PALETTE_COUNT };

typedef struct InstallState {
	uint8 palettes[PALETTE_COUNT][768];
	bool available[PALETTE_COUNT];
	bool monoWhiteIsOne;
	unsigned modes;
	unsigned total, failed;
	unsigned cpsTotal, cpsFailed;
	unsigned pictureTotal, pictureFailed;
	unsigned voiceTotal, voiceFailed;
	unsigned buttonTotal, buttonFailed;
} InstallState;

enum { BIOS_CONSOLE = 2 };
enum { INSTALL_COLOUR = 1, INSTALL_MONO = 2, INSTALL_BOTH = 3 };

static unsigned Install_SelectModes(bool currentMono)
{
	puts("C: colour  M: mono  B: both");
	printf("Enter: %s  Esc: cancel\n", currentMono ? "mono" : "colour");
	fflush(stdout);
	for (;;) {
		switch (Bconin(BIOS_CONSOLE) & 0xFF) {
			case 'c': case 'C': return INSTALL_COLOUR;
			case 'm': case 'M': return INSTALL_MONO;
			case 'b': case 'B': return INSTALL_BOTH;
			case '\r': return currentMono ? INSTALL_MONO : INSTALL_COLOUR;
			case 3: case 27: return 0;
		}
	}
}

static bool Install_StopRequested(void)
{
	/* Poll the raw keyboard queue, not the cooked GEMDOS console. */
	while (Bconstat(BIOS_CONSOLE)) {
		unsigned char key = Bconin(BIOS_CONSOLE) & 0xFF;
		if (key == 3 || key == 27) return true;
	}
	return false;
}

static bool Install_WSA(const char *name, void *context)
{
	static const char *const seven[] = {"INTRO7A.WSA"};
	static const char *const eight[] = {"INTRO8A.WSA", "INTRO8B.WSA"};
	static const char *const harkonnenFinale[] = {"HFINALB.WSA"};
	static const char *const ordosFinale[] = {"OFINALA.WSA", "OFINALB.WSA"};
	static const char *const campaign[] = {
		"MEANWHIL.WSA", "EFINALB.WSA", "AFINALA.WSA", "AFINALB.WSA",
		"HFINALA.WSA", "HFINALB.WSA", "HFINALC.WSA",
		"OFINALA.WSA", "OFINALB.WSA", "OFINALC.WSA", "OFINALD.WSA"
	};
	InstallState *state = context;
	const char *const *parents = NULL;
	uint16 count = 0;
	unsigned palette = PALETTE_GAME, mode;
	int16 x = -1;
	bool ok = true;

	if (Install_StopRequested()) return false;
	if (!strcasecmp(name, "WESTWOOD.WSA")) {
		palette = PALETTE_WESTWOOD;
		x = 0;
	} else if ((!strncasecmp(name, "INTRO", 5) && name[5] >= '0' && name[5] <= '9') ||
	    !strcasecmp(name, "EFINALA.WSA")) {
		palette = PALETTE_INTRO;
		x = !strcasecmp(name, "INTRO1.WSA") ? 0 : 8;
		if (!strcasecmp(name, "INTRO7B.WSA")) {
			parents = seven;
			count = 1;
		} else if (!strcasecmp(name, "INTRO8B.WSA") || !strcasecmp(name, "INTRO8C.WSA")) {
			parents = eight;
			count = !strcasecmp(name, "INTRO8B.WSA") ? 1 : 2;
		}
	} else if (!strcasecmp(name, "OFINALB.WSA") || !strcasecmp(name, "OFINALC.WSA")) {
		parents = ordosFinale;
		count = !strcasecmp(name, "OFINALB.WSA") ? 1 : 2;
	} else if (!strcasecmp(name, "HFINALC.WSA")) {
		parents = harkonnenFinale;
		count = 1;
	}
	for (unsigned i = 0; i < sizeof(campaign) / sizeof(*campaign); i++) {
		if (strcasecmp(name, campaign[i])) continue;
		palette = PALETTE_INTRO;
		x = 8;
		break;
	}

	state->total++;
	if (!state->available[palette]) {
		printf("%.12s: missing palette\n", name);
		state->failed++;
		return true;
	}
	for (mode = INSTALL_COLOUR; mode <= INSTALL_MONO; mode <<= 1) {
		bool mono = mode == INSTALL_MONO;
		if ((state->modes & mode) == 0) continue;
		printf("%.12s (%s)... ", name, mono ? "mono" : "colour");
		fflush(stdout);
		Video_Atari_SetOfflinePlanarPalette(state->palettes[palette], mono, state->monoWhiteIsOne);
		bool installed = WSA_Install(name, x, parents, count);
		bool stop = Install_StopRequested();
		puts(installed ? "OK" : (g_errlog != NULL ? "FAILED (see log)" : "FAILED"));
		if (!installed && g_errlog != NULL) {
			fprintf(g_errlog, "%.12s (%s): conversion failed\n", name, mono ? "mono" : "colour");
			fflush(g_errlog);
		}
		if (stop) return false;
		if (!installed) ok = false;
	}
	if (!ok) state->failed++;
	return true;
}

static bool Install_CreditsPicture(const char *name, InstallState *state)
{
	uint8 palette[768];
	bool ok = true;

	if (Install_StopRequested()) return false;
	state->pictureTotal++;
	if (!state->available[PALETTE_GAME]) {
		printf("%.12s: missing IBM.PAL\n", name);
		state->pictureFailed++;
		return true;
	}
	memcpy(palette, state->palettes[PALETTE_GAME], sizeof(palette));
	AtariCPS_SetCreditsWhite(palette);
	for (unsigned mode = INSTALL_COLOUR; mode <= INSTALL_MONO; mode <<= 1) {
		bool mono = mode == INSTALL_MONO, installed;
		if ((state->modes & mode) == 0) continue;
		printf("%.12s (%s)... ", name, mono ? "mono" : "colour");
		fflush(stdout);
		installed = AtariCPS_InstallCreditsPicture(name, palette, mono, state->monoWhiteIsOne);
		puts(installed ? "OK" : "FAILED");
		if (!installed && g_errlog != NULL)
			fprintf(g_errlog, "%.12s (%s): credits picture conversion failed\n", name, mono ? "mono" : "colour");
		ok = ok && installed;
		if (Install_StopRequested()) return false;
	}
	if (!ok) state->pictureFailed++;
	return true;
}

#ifdef ATARI_ST_ONLY
static bool Install_MatchesVoice(const char *stem, const char *const *names, unsigned count)
{
	for (unsigned i = 0; i < count; i++) {
		size_t len = strlen(names[i]);
		if (!strncasecmp(names[i], stem, len) && stem[len] == '.') return true;
	}
	return false;
}

static unsigned Install_BattleVoicePacks(const char *name)
{
	static const char *const effects[] = {
		"VSCREAM1", "EXSAND", "ROCKET", "BUTTON", "VSCREAM5", "CRUMBLE",
		"EXSMALL", "EXMED", "EXLARGE", "EXCANNON", "GUNMULTI", "GUN",
		"EXGAS", "EXDUD", "VSCREAM2", "VSCREAM3", "VSCREAM4", "STATICP",
		"WORMET3P", "MISLTINP", "SQUISH2", "FILLER", "DROPEQ2P"
	};
	static const char *const replies[] = {"AFFIRM", "REPORT1", "REPORT2", "REPORT3", "OVEROUT", "MOVEOUT"};
	static const char *const announcements[] = {
		"ENEMY", "HARK", "ATRE", "ORDOS", "FREMEN", "SARD", "UNIT", "STRUCT",
		"ONE", "TWO", "THREE", "FOUR", "FIVE", "CONST", "RADAR", "OFF", "ON",
		"FRIGATE", "WARNING", "SABOT", "MISSILE", "BLOOM", "DESTROY", "DEPLOY",
		"APPRCH", "LOCATED", "NORTH", "EAST", "SOUTH", "WEST", "LAUNCH", "ATTACK",
		"VEHICLE", "REPAIR", "HARVEST", "WORMY", "CAPTURE", "NEXT", "NEXT2"
	};
	if (Install_MatchesVoice(name, effects, lengthof(effects))) return ATARI_PACK_BIT(ATARI_PACK_BATTLE_SFX);
	if (Install_MatchesVoice(name, replies, lengthof(replies)) ||
	    (!strncasecmp(name, "Z", 1) && Install_MatchesVoice(name + 1, replies, lengthof(replies))))
		return ATARI_PACK_BIT(ATARI_PACK_SPEECH_A) | ATARI_PACK_BIT(ATARI_PACK_SPEECH_H) |
		    ATARI_PACK_BIT(ATARI_PACK_SPEECH_O);
	bool announcement = Install_MatchesVoice(name + 1, announcements, lengthof(announcements));
	int prefix = toupper((unsigned char)name[0]);
	switch (prefix) {
		case 'A': return announcement ? ATARI_PACK_BIT(ATARI_PACK_SPEECH_A) : 0;
		case 'H': return announcement ? ATARI_PACK_BIT(ATARI_PACK_SPEECH_H) : 0;
		case 'O': return announcement ? ATARI_PACK_BIT(ATARI_PACK_SPEECH_O) : 0;
		case 'F':
		case 'G':
			if (announcement || Install_MatchesVoice(name + 1, replies, lengthof(replies)))
				return ATARI_PACK_BIT(prefix == 'F' ? ATARI_PACK_SPEECH_F : ATARI_PACK_SPEECH_G);
			break;
	}
	return 0;
}
#endif

static bool Install_WriteVoice(const char *name, const uint8 *pcm, uint32 samples)
{
	uint8 size[4] = {0, 0, samples >> 8, samples & 0xFF};
	FILE *file = AtariPack_InstallOpen(name);
	if (file == NULL) return false;
	bool ok = fwrite(ATARI_PCM_MAGIC, 1, 4, file) == 4 &&
	    fwrite(size, 1, sizeof(size), file) == sizeof(size) &&
	    fwrite(pcm, 1, samples, file) == samples;
	return AtariPack_InstallClose(name, file, ok);
}

static bool Install_ConvertVoice(const char *name)
{
	static const char signature[] = "Creative Voice File\x1a";
	char output[13];
	uint32 len, offset, count, rate, samples, i, phase;
	uint8 *voc, *pcm, *dst;
	uint8 input;
	bool silence, ok = false;

	if (!AtariPCM_Name(name, output)) return false;
	input = File_Open(name, FILE_MODE_READ);
	if (input == FILE_INVALID) return false;
	len = File_GetSize(input);
	voc = len >= 32 ? malloc(len) : NULL;
	if (voc == NULL || File_Read(input, voc, len) != len) {
		File_Close(input);
		goto done;
	}
	File_Close(input);
	offset = voc[20] | (voc[21] << 8);
	if (memcmp(voc, signature, sizeof(signature) - 1) != 0 ||
	    offset < 26 || offset > len - 6) goto done;
	count = voc[offset + 1] | ((uint32)voc[offset + 2] << 8) | ((uint32)voc[offset + 3] << 16);
	if (count <= 2 || count > len - offset - 4) goto done;
	silence = voc[offset] == 3;
	if (silence) {
		if (count != 3) goto done;
		/* VOC silence stores the number of source samples minus one. */
		count = 1u + (voc[offset + 4] | (voc[offset + 5] << 8));
		rate = 1000000UL / (256 - voc[offset + 6]);
	} else {
		if (voc[offset] != 1 || voc[offset + 5] != 0) goto done;
		count -= 2;
		rate = 1000000UL / (256 - voc[offset + 4]);
	}
	/* Bound the multiplication before sizing DMA-visible output. */
	if (count > (0xffffffffUL - rate) / ATARI_PCM_RATE) goto done;
	samples = ((count * ATARI_PCM_RATE + rate - 1) / rate + 1) & ~1UL;
	if (samples > ATARI_PCM_MAX) goto done;
	pcm = silence ? calloc(samples, 1) : malloc(samples);
	if (pcm == NULL) goto done;
	if (!silence) {
		dst = pcm;
		for (i = phase = 0; i < count; i++) {
			uint32 end = (i + 1) * ATARI_PCM_RATE;
			uint8 sample = voc[offset + 6 + i] ^ 0x80;
			for (; phase < end; phase += rate) *dst++ = sample;
		}
		if (dst != pcm + samples) *dst = 0;
	}
	ok = Install_WriteVoice(output, pcm, samples);
#ifdef ATARI_ST_ONLY
	unsigned packs = Install_BattleVoicePacks(output);
	for (unsigned group = ATARI_PACK_BATTLE_SFX; ok && group < ATARI_PACK_COUNT; group++) {
		if (packs & ATARI_PACK_BIT(group)) {
			AtariPack_InstallGroup(group);
			ok = Install_WriteVoice(output, pcm, samples);
		}
	}
#endif
	free(pcm);
done:
	free(voc);
	return ok;
}

static unsigned Install_PackGroup(const char *name, const char *pak)
{
	if (!strcasecmp(name, "EFINALA.WSA")) return ATARI_PACK_COMMON;
	if (!strncasecmp(name, "INTRO", 5) || !strncasecmp(name, "AND.", 4) ||
	    !strcasecmp(name, "WESTWOOD.WSA") || !strcasecmp(name, "VIRGIN.CPS") ||
	    !strcasecmp(name, "INTTITLE.CPS")) return ATARI_PACK_INTRO;
	if (!strncasecmp(name, "TITLE.", 6) || !strncasecmp(name, "HERALD.", 7) ||
	    !strncasecmp(name, "MISC.", 5) || !strcasecmp(name, "FAME.CPS")) return ATARI_PACK_MENU;
	if (!strncasecmp(name, "MENTAT", 6) || !strcasecmp(name, "CHOAM.CPS")) return ATARI_PACK_MENTAT;
	if (!strcasecmp(name, "SCREEN.CPS") || !strcasecmp(name, "STATIC.WSA")) return ATARI_PACK_BATTLE;
	if (!strcasecmp(name, "RGNCLK.CPS") || !strcasecmp(name, "DUNERGN.CPS") ||
	    !strcasecmp(name, "MAPMACH.CPS") || !strcasecmp(name, "MAPPLAN.CPS") ||
	    !strcasecmp(name, "PLANET.CPS") || !strcasecmp(name, "DUNEMAP.CPS") ||
	    !strcasecmp(name, "BIGPLAN.CPS") || !strcasecmp(name, "MEANWHIL.WSA") ||
	    !strncasecmp(name, "CREDIT", 6) || !strncasecmp(name + 1, "FINAL", 5) ||
	    (pak != NULL && !strcasecmp(pak, "FINALE.PAK"))) return ATARI_PACK_CAMPAIGN;
	if (pak != NULL && !strcasecmp(pak, "INTRO.PAK")) return ATARI_PACK_INTRO;
	if ((pak != NULL && !strcasecmp(pak, "MENTAT.PAK")) ||
	    !strcasecmp(strrchr(name, '.'), ".WSA")) return ATARI_PACK_MENTAT;
	return ATARI_PACK_COMMON;
}

static bool Install_Asset(const char *name, const char *pak, void *context)
{
	static const char *const localized[] = {"AND", "HERALD", "MISC", "TITLE"};
	InstallState *state = context;
	const char *extension = strrchr(name, '.');
	unsigned palette = PALETTE_GAME;
	bool cps, factory, map, creditsMap, ok = true;
	uint8 creditsPalette[768];
	char pictureName[13];

	if (extension == NULL) return true;
	AtariPack_InstallGroup(Install_PackGroup(name, pak));
#ifdef ATARI_ST_ONLY
	if (extension - name == 7 && !strncasecmp(name, "MENTAT", 6) &&
	    strchr("AHO", toupper((uint8)name[6])) != NULL) {
		for (unsigned i = 0; i < LANGUAGE_MAX; i++) {
			if (strcasecmp(extension + 1, g_languageSuffixes[i])) continue;
			AtariPack_InstallGroup(ATARI_PACK_MENTAT);
			bool installed = String_InstallHelp(name);
			printf("%.12s (Help text)... %s\n", name, installed ? "OK" : "FAILED");
			return installed && !Install_StopRequested();
		}
	}
	if ((!strncasecmp(name, "BTTN.", 5) && AtariCPS_Name(name, false, pictureName)) ||
	    !strcasecmp(name, "SHAPES.SHP")) {
		if (!strncasecmp(name, "BTTN.", 5)) {
			AtariPack_InstallGroup(ATARI_PACK_COMMON);
			if (!AtariUI_InstallButtons(name)) {
				printf("%.12s (sprite records): FAILED\n", name);
				return false;
			}
		}
		AtariPack_InstallGroup(ATARI_PACK_BATTLE);
		for (unsigned mode = INSTALL_COLOUR; mode <= INSTALL_MONO; mode <<= 1) {
			bool mono = mode == INSTALL_MONO;
			if (!(state->modes & mode)) continue;
			if (!state->available[PALETTE_GAME] ||
			    !AtariCPS_InstallHeaderButtons(name, state->palettes[PALETTE_GAME], mono, state->monoWhiteIsOne)) {
				printf("%.12s (battle header buttons, %s): FAILED\n", name, mono ? "mono" : "colour");
				return false;
			}
			if (Install_StopRequested()) return false;
		}
		return true;
	}
	if (AtariCPS_FactoryButtonsName(name, false, pictureName)) {
		AtariPack_InstallGroup(ATARI_PACK_MENTAT);
		state->buttonTotal++;
		for (unsigned mode = INSTALL_COLOUR; mode <= INSTALL_MONO; mode <<= 1) {
			bool mono = mode == INSTALL_MONO;
			if (!(state->modes & mode)) continue;
			if (Install_StopRequested()) return false;
			printf("%.12s (Factory buttons, %s)... ", name, mono ? "mono" : "colour");
			fflush(stdout);
			bool installed = state->available[PALETTE_GAME] &&
			    AtariCPS_InstallFactoryButtons(name, state->palettes[PALETTE_GAME], mono, state->monoWhiteIsOne);
			puts(installed ? "OK" : "FAILED");
			if (!installed && g_errlog != NULL)
				fprintf(g_errlog, "%.12s (%s): Factory buttons conversion failed\n", name, mono ? "mono" : "colour");
			ok = ok && installed;
		}
		if (!ok) state->buttonFailed++;
		return !Install_StopRequested();
	}
#endif
	if (!strcasecmp(extension, ".VOC")) {
		if (Install_StopRequested()) return false;
		printf("%.12s (STE audio)... ", name);
		fflush(stdout);
		ok = Install_ConvertVoice(name);
		puts(ok ? "OK" : "FAILED");
		state->voiceTotal++;
		if (!ok) {
			state->voiceFailed++;
			if (g_errlog != NULL) fprintf(g_errlog, "%.12s: audio conversion failed\n", name);
		}
		return !Install_StopRequested();
	}
	if (!strcasecmp(extension, ".WSA")) return Install_WSA(name, context);
	if (AtariCPS_CreditsPictureName(name, false, pictureName)) return Install_CreditsPicture(name, state);
	cps = !strcasecmp(extension, ".CPS");
	if (!cps && (!strcasecmp(extension, ".ENG") || !strcasecmp(extension, ".FRE") ||
	    !strcasecmp(extension, ".GER") || !strcasecmp(extension, ".ITA") ||
	    !strcasecmp(extension, ".SPA"))) {
		for (unsigned i = 0; i < sizeof(localized) / sizeof(*localized); i++) {
			if (strlen(localized[i]) == (size_t)(extension - name) &&
			    !strncasecmp(name, localized[i], extension - name)) cps = true;
		}
	}
	if (!cps) return true;
	if (Install_StopRequested()) return false;
	if (!strcasecmp(name, "RGNCLK.CPS")) {
		printf("%.12s (click map)... ", name);
		fflush(stdout);
		ok = AtariCPS_InstallRegionClick(name);
		puts(ok ? "OK" : "FAILED");
		state->cpsTotal++;
		if (!ok) {
			state->cpsFailed++;
			if (g_errlog != NULL) fprintf(g_errlog, "%.12s: click map conversion failed\n", name);
		}
		return !Install_StopRequested();
	}
	factory = !strcasecmp(name, "CHOAM.CPS");
	map = !strcasecmp(name, "MAPMACH.CPS");
	creditsMap = !strcasecmp(name, "MAPPLAN.CPS");
	if (!strncasecmp(name, "AND.", 4) || !strcasecmp(name, "VIRGIN.CPS")) palette = PALETTE_WESTWOOD;
	else if (!strcasecmp(name, "INTTITLE.CPS") || !strcasecmp(name, "BIGPLAN.CPS")) palette = PALETTE_INTRO;
	else if (!strncasecmp(name, "MISC.", 5) || !strcasecmp(name, "MENTATM.CPS")) palette = PALETTE_MENTAT;
	state->cpsTotal++;
	if (!state->available[palette]) {
		printf("%.12s: missing palette\n", name);
		state->cpsFailed++;
		return true;
	}
	if (creditsMap) {
		memcpy(creditsPalette, state->palettes[PALETTE_GAME], sizeof(creditsPalette));
		AtariCPS_SetCreditsWhite(creditsPalette);
	}
	for (unsigned mode = INSTALL_COLOUR; mode <= INSTALL_MONO; mode <<= 1) {
		bool mono = mode == INSTALL_MONO, installed;
		bool mask = factory || map || creditsMap || (!mono && !strcasecmp(name, "SCREEN.CPS"));
		if ((state->modes & mode) == 0) continue;
		printf("%.12s (%s)... ", name, mono ? "mono" : "colour");
		fflush(stdout);
		installed = AtariCPS_Install(name, creditsMap ? creditsPalette : state->palettes[palette],
		    mono, state->monoWhiteIsOne,
		    !creditsMap && palette != PALETTE_MENTAT && strncasecmp(name, "MENTAT", 6) != 0, 0x90, mask ? 7 : 0,
		    factory ? 23L * SCREEN_WIDTH + 72 : map ? 165L * SCREEN_WIDTH + 64 : -1);
		puts(installed ? "OK" : (g_errlog != NULL ? "FAILED (see log)" : "FAILED"));
		if (!installed && g_errlog != NULL) {
			fprintf(g_errlog, "%.12s (%s): CPS conversion failed\n", name, mono ? "mono" : "colour");
			fflush(g_errlog);
		}
		if (!installed) ok = false;
		if (Install_StopRequested()) return false;
	}
	if (!ok) state->cpsFailed++;
	return true;
}

int main(void)
{
	static const char *const paletteNames[PALETTE_COUNT] = {"IBM.PAL", "INTRO.PAL", "WESTWOOD.PAL", "BENE.PAL"};
	InstallState state = {0};
	struct stat info;
	bool currentMono = Getrez() == 2;
	unsigned i;
	int result = EXIT_FAILURE;

	puts("OpenDUNE planar asset installer");
	state.modes = Install_SelectModes(currentMono);
	if (state.modes == 0) {
		puts("Cancelled. No files changed.");
		return EXIT_FAILURE;
	}
	printf("Preparing %s caches.\n", state.modes == INSTALL_BOTH ? "colour and mono" :
	    state.modes == INSTALL_MONO ? "mono" : "colour");
	puts("Esc or Ctrl+C: stop after current file.");
	g_errlog = fopen("INSTALL.LOG", "w");
	if (g_errlog != NULL) {
		g_consoleActive = false;
		puts("Diagnostics: INSTALL.LOG");
	} else {
		puts("Could not open INSTALL.LOG.");
	}
	/* In colour modes the standard ST-High polarity is used. */
	state.monoWhiteIsOne = !currentMono || (Setcolor(0, -1) & 1) == 0;
	Load_IniFile();
	if (!File_Init()) goto done;
	for (i = 0; i < sizeof(paletteNames) / sizeof(paletteNames[0]); i++) {
		state.available[i] = File_Exists(paletteNames[i]) &&
		    File_ReadBlockFile(paletteNames[i], state.palettes[i], sizeof(state.palettes[i])) ==
		    sizeof(state.palettes[i]);
	}
#ifdef ATARI_ST_ONLY
	AtariPack_InstallGroup(ATARI_PACK_BATTLE);
	for (unsigned mode = INSTALL_COLOUR; mode <= INSTALL_MONO; mode <<= 1) {
		if (!(state.modes & mode)) continue;
		bool mono = mode == INSTALL_MONO;
		printf("ICON.ICN (%s terrain)... ", mono ? "mono" : "colour");
		fflush(stdout);
		bool installed = state.available[PALETTE_GAME] &&
		    GFX_InstallPlanarTiles(state.palettes[PALETTE_GAME], mono, state.monoWhiteIsOne);
		puts(installed ? "OK" : "FAILED (check ICON.ICN, ICON.MAP and IBM.PAL)");
		if (!installed || Install_StopRequested()) goto done;
		printf("Battlefield sprites (%s)... ", mono ? "mono" : "colour");
		installed = AtariBattleSprites_Install(state.palettes[PALETTE_GAME], mono, state.monoWhiteIsOne);
		puts(installed ? "OK" : "FAILED (check UNITS*.SHP and IBM.PAL)");
		if (!installed || Install_StopRequested()) goto done;
	}
	AtariPack_InstallGroup(ATARI_PACK_CAMPAIGN);
	printf("Strategic map pieces... ");
	bool piecesInstalled = AtariPieces_Install();
	puts(piecesInstalled ? "OK" : "FAILED (check PIECES.SHP)");
	if (!piecesInstalled || Install_StopRequested()) goto done;
	AtariPack_InstallGroup(ATARI_PACK_COMMON);
	printf("Common UI sprites... ");
	bool uiInstalled = AtariUI_Install();
	puts(uiInstalled ? "OK" : "FAILED (check SHAPES.SHP and ARROWS.SHP)");
	if (!uiInstalled || Install_StopRequested()) goto done;
	printf("Cursor shapes... ");
	bool cursorsInstalled = AtariCursor_Install();
	puts(cursorsInstalled ? "OK" : "FAILED (check MOUSE.SHP)");
	if (!cursorsInstalled || Install_StopRequested()) goto done;
	printf("Planar fonts... ");
	bool fontsInstalled = Font_Install();
	puts(fontsInstalled ? "OK" : "FAILED (check FNT files)");
	if (!fontsInstalled || Install_StopRequested()) goto done;
	printf("Localized game text... ");
	bool textInstalled = String_Install();
	puts(textInstalled ? "OK" : "FAILED (check localized text files)");
	if (!textInstalled || Install_StopRequested()) goto done;
	for (unsigned mode = INSTALL_COLOUR; mode <= INSTALL_MONO; mode <<= 1) {
		if (!(state.modes & mode)) continue;
		bool mono = mode == INSTALL_MONO;
		printf("SHAPES.SHP (%s)... ", mono ? "mono" : "colour");
		bool installed = state.available[PALETTE_GAME] &&
		    AtariShapes_Install(state.palettes[PALETTE_GAME], mono, state.monoWhiteIsOne);
		puts(installed ? "OK" : "FAILED");
		if (!installed || Install_StopRequested()) goto done;
	}
	AtariPack_InstallGroup(ATARI_PACK_MENTAT);
	for (unsigned mode = INSTALL_COLOUR; mode <= INSTALL_MONO; mode <<= 1) {
		if (!(state.modes & mode)) continue;
		bool mono = mode == INSTALL_MONO;
		printf("Mentat sprites (%s)... ", mono ? "mono" : "colour");
		bool installed = state.available[PALETTE_GAME] && state.available[PALETTE_MENTAT] &&
		    AtariMentatSprites_Install(state.palettes[PALETTE_GAME], state.palettes[PALETTE_MENTAT],
		        mono, state.monoWhiteIsOne);
		puts(installed ? "OK" : "FAILED (check MENTAT controls, MENSH*.SHP and palettes)");
		if (!installed || Install_StopRequested()) goto done;
	}
#endif
	if (!File_ForEachGlobalAsset(Install_Asset, &state)) {
		puts("Cancelled. Installation is incomplete.");
		goto done;
	}
	printf("WSAs: %u installed, %u failed.\n", state.total - state.failed, state.failed);
	printf("CPS artwork: %u installed, %u failed.\n", state.cpsTotal - state.cpsFailed, state.cpsFailed);
	printf("Credits pictures: %u installed, %u failed.\n", state.pictureTotal - state.pictureFailed, state.pictureFailed);
	printf("STE audio: %u installed, %u failed.\n", state.voiceTotal - state.voiceFailed, state.voiceFailed);
	if (state.buttonTotal != 0)
		printf("Factory button banks: %u installed, %u failed.\n", state.buttonTotal - state.buttonFailed, state.buttonFailed);
	if (state.total == 0) {
		puts("No WSA files found in DATA or its PAKs.");
		goto done;
	}
	if (state.failed != 0 || state.cpsFailed != 0 || state.pictureFailed != 0 || state.voiceFailed != 0 ||
	    state.buttonFailed != 0) goto done;
	if (!AtariPack_InstallFinish(true)) {
		puts("Cannot publish prepared packs. See INSTALL.LOG.");
		goto done;
	}
	if (stat("OPENDUNE.STE", &info) == 0) {
		if (stat("OPENDUNE.TOS", &info) == 0) {
			puts("Existing OPENDUNE.TOS left unchanged.");
		} else if (rename("OPENDUNE.STE", "OPENDUNE.TOS") != 0) {
			perror("Renaming OPENDUNE.STE");
			goto done;
		} else {
			puts("Installed OPENDUNE.TOS.");
		}
	}
	result = EXIT_SUCCESS;
done:
	AtariPack_InstallFinish(false);
	File_Uninit();
	if (g_errlog != NULL && fclose(g_errlog) != 0) puts("Error closing INSTALL.LOG.");
	puts("Press a key to exit.");
	fflush(stdout);
	while (Bconstat(BIOS_CONSOLE)) Bconin(BIOS_CONSOLE);
	Bconin(BIOS_CONSOLE);
	return result;
}
