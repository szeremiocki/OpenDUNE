#ifndef VIDEO_ATARI_CPS_H
#define VIDEO_ATARI_CPS_H

#include "types.h"

/* Decode into scratch. A non-NULL 256-entry remap applies only to CPS2 ink. */
bool AtariCPS_Name(const char *source, bool mono, char name[13]);
/* Leaves the supplied default intact if the prepared file has no palette. */
bool AtariCPS_ReadPalette(const char *source, uint8 palette[768]);
bool AtariCPS_Load(const char *source, uint16 legacyVariant, uint16 *page, const uint8 *remap, uint8 *sample);
bool AtariCPS_LoadMasked(const char *source, uint16 *page, const uint8 *remap);

#ifdef ATARI_ST_ONLY
enum { ATARI_FACTORY_BUTTON_FIRST = 355, ATARI_FACTORY_BUTTON_COUNT = 18, ATARI_FACTORY_BUTTON_HEIGHT = 16 };
enum { ATARI_HEADER_BUTTON_WIDTH = 80, ATARI_HEADER_BUTTON_HEIGHT = 16 };
bool AtariCPS_LoadHeaderButtons(const char *source, uint8 house);
void AtariCPS_FreeHeaderButtons(void);
bool AtariCPS_DrawHeaderButton(uint16 button, bool pressed, uint16 x, uint16 y);
#define ATARI_FACTORY_BUTTON_FALLBACK "CHOAMSHP.SHP"
uint16 *AtariCPS_LoadFactoryButtons(const char *source, uint8 house);
const uint16 *AtariCPS_FactoryButton(const uint16 *bank, uint16 index, uint16 *stride);
#ifdef ATARI_WSA_INSTALLER
bool AtariCPS_FactoryButtonsName(const char *source, bool mono, char name[13]);
bool AtariCPS_InstallFactoryButtons(const char *source, const uint8 *palette, bool mono, bool monoWhiteIsOne);
bool AtariCPS_InstallHeaderButtons(const char *source, const uint8 *palette, bool mono, bool monoWhiteIsOne);
#endif
#endif

void AtariCPS_SetCreditsWhite(uint8 palette[768]);
enum { ATARI_CREDITS_PANE_TOP = 24, ATARI_CREDITS_PANE_HEIGHT = 152 };
bool AtariCPS_CreditsPictureSize(const char *source, uint16 *width, uint16 *height);
bool AtariCPS_LoadCreditsPicture(const char *source, uint16 *dst, uint16 stride,
    uint16 width, uint16 height, uint16 originY);
bool AtariCPS_CreditsPictureName(const char *source, bool mono, char name[13]);

#define ATARI_REGION_CLICK_FILE "RGNCLK.RLE"
enum { ATARI_REGION_ID_MAX = 31 };
uint16 *AtariCPS_LoadRegionClick(void);
uint8 AtariCPS_RegionAt(const uint16 *map, uint16 x, uint16 y);

#ifdef ATARI_WSA_INSTALLER
bool AtariCPS_Install(const char *source, const uint8 *palette, bool mono,
    bool monoWhiteIsOne, bool useEmbeddedPalette, uint8 maskFirst, uint8 maskCount, int32 sampleOffset);
bool AtariCPS_InstallRegionClick(const char *source);
bool AtariCPS_InstallCreditsPicture(const char *source, const uint8 palette[768], bool mono, bool monoWhiteIsOne);
#endif

#endif
