/** @file atari_install.c Console installer for prepared Atari WSA assets. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <mint/osbind.h>
#include "types.h"
#include "os/error.h"
#include "os/strings.h"
#include "file.h"
#include "gfx.h"
#include "inifile.h"
#include "video/video.h"
#include "wsa.h"

typedef struct InstallState {
	uint8 palettes[3][768];
	bool available[3];
	bool monoWhiteIsOne;
	unsigned modes;
	unsigned total, failed;
} InstallState;

enum { PALETTE_GAME, PALETTE_INTRO, PALETTE_WESTWOOD };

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

int main(void)
{
	static const char *const paletteNames[] = {"IBM.PAL", "INTRO.PAL", "WESTWOOD.PAL"};
	InstallState state = {0};
	struct stat info;
	bool currentMono = Getrez() == 2;
	unsigned i;
	int result = EXIT_FAILURE;

	puts("OpenDUNE planar WSA installer");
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
	if (!File_ForEachGlobalWSA(Install_WSA, &state)) {
		puts("Cancelled. Installation is incomplete.");
		puts("Completed cache files were kept.");
		goto done;
	}
	printf("WSAs: %u installed, %u failed.\n", state.total - state.failed, state.failed);
	if (state.total == 0) {
		puts("No WSA files found in DATA or its PAKs.");
		goto done;
	}
	if (state.failed != 0) goto done;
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
	File_Uninit();
	if (g_errlog != NULL && fclose(g_errlog) != 0) puts("Error closing INSTALL.LOG.");
	puts("Press a key to exit.");
	fflush(stdout);
	while (Bconstat(BIOS_CONSOLE)) Bconin(BIOS_CONSOLE);
	Bconin(BIOS_CONSOLE);
	return result;
}
