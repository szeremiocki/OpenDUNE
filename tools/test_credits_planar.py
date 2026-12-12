"""Check extracted planar credits rows against an independent pixel compositor."""

import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

from tools.test_viewport_sprite_cache import function
from tools.test_dither_preparation import run_harness


ROOT = Path(__file__).resolve().parents[1]


class CreditsPlanarTest(unittest.TestCase):
    def test_slide_grid_alignment_preserves_pane_bounds(self):
        source = (ROOT / "src/cutscene.c").read_text()
        production = function(source, "GameCredits_AlignPicture")
        run_harness(r"""
#include <assert.h>
#include "types.h"
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
/* PRODUCTION */
int main(void)
{
    assert(GameCredits_AlignPicture(16, 204, 204) == 192);
    assert(GameCredits_AlignPicture(24, 24, 60) == 32);
    assert(GameCredits_AlignPicture(24, 43, 62) == 48);
    assert(GameCredits_AlignPicture(24, 27, 30) == 27);
    return 0;
}
""".replace("/* PRODUCTION */", production))

    def test_load_single_shp_from_old_and_new_file_layouts(self):
        source = (ROOT / "src/sprites.c").read_text()
        production = function(source, "Sprite_LoadSingle")
        run_harness(r"""
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "../src/os/endian.h"
enum { FILE_MODE_READ = 1, SPRITE_DECODE_BUFFER_SIZE = 20000 };
static uint8 file[22];
static unsigned length, opened, closed;
static bool File_Exists(const char *name) { return strcmp(name, "missing") != 0; }
static uint8 File_Open(const char *name, uint8 mode)
{
    assert(File_Exists(name) && mode == FILE_MODE_READ);
    opened++;
    return 0;
}
static uint32 File_GetSize(uint8 id) { assert(id == 0); return length; }
static uint32 File_Read(uint8 id, void *dst, uint32 size)
{
    assert(id == 0 && size == length);
    memcpy(dst, file, size);
    return size;
}
static void File_Close(uint8 id) { assert(id == 0); closed++; }
/* PRODUCTION */
int main(void)
{
    /* One compressed sprite record, preserving the original payload. */
    const uint8 sprite[] = {0, 0, 2, 4, 0, 2, 11, 0, 8, 0, 0x80};
    uint8 *loaded;

    assert(Sprite_LoadSingle("missing") == NULL && opened == 0);
    for (unsigned offset = 4; offset <= 10; offset += 6) {
        memset(file, 0, sizeof(file));
        file[0] = 1;
        file[2] = offset == 10 ? 8 : 4;
        memcpy(file + offset, sprite, sizeof(sprite));
        length = offset + sizeof(sprite);
        loaded = Sprite_LoadSingle("CREDIT1.SHP");
        assert(loaded && memcmp(loaded, sprite, sizeof(sprite)) == 0);
        free(loaded);
        length--;
        assert(Sprite_LoadSingle("CREDIT1.SHP") == NULL);
    }
    assert(opened == 4 && closed == opened);
    return 0;
}
""".replace("/* PRODUCTION */", production))

    def test_modal_slide_preserves_render_target_and_excludes_scratch(self):
        source = (ROOT / "src/video/video_atari.c").read_text()
        production = "\n".join(function(source, name) for name in (
            "Video_Atari_ForgetModalPage", "Video_Atari_RetainModalPage",
            "Video_Atari_SlideModalPage", "Video_Atari_BorrowModalScratch",
            "Video_Atari_ReleaseModalScratch", "Video_Atari_BeginRetainedModalPage",
            "Video_Atari_BeginModalPage", "Video_Atari_PrepareModalReturn"))
        run_harness(r"""
#define GCC_OPTIMIZE_SIZE
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
typedef uint8_t uint8;
typedef uint16_t uint16;
typedef int16_t int16;
typedef uintptr_t uint32;
typedef enum { ATARI_MODAL_NONE, ATARI_MODAL_FACTORY, ATARI_MODAL_MENTAT } AtariModalPage;
enum { SCREEN_HEIGHT = 200, ST_PLANAR_LINE_BYTES = 160, ATARI_PLANAR_PAGE_BYTES = 32000 };
static uint8 pages[2 * ATARI_PLANAR_PAGE_BYTES], *s_planarBase = pages;
static uint8 *s_modalGameplayPage, *s_modalPage = pages + ATARI_PLANAR_PAGE_BYTES;
static uint32 s_stScreenBase;
static bool s_modalScratch, s_modalShown, s_monoWhiteIsOne, opening;
static AtariModalPage s_modalRetained;
static uint16 s_modalRetainedPalette, paletteGeneration;
static uint16 Video_Atari_GetPaletteGeneration(void) { return paletteGeneration; }
static unsigned writes, syncs;
static bool Video_Atari_Mono(void) { return false; }
static void Video_Tick(void) {}
static void Video_Atari_SelectModalTarget(uint8 *target) { s_planarBase = target; }
static void Vsync(void) { syncs++; }
static void Video_ST_SetBase(void)
{
    unsigned row = opening ? 8 * (writes + 1) : 192 - 8 * writes;
    assert(s_stScreenBase == (uintptr_t)(pages + row * 160));
    assert((s_stScreenBase - (uintptr_t)pages) % 256 == 0);
    assert(s_planarBase == (opening ? s_modalPage : pages) && syncs == writes + 1);
    writes++;
}
static void Atari_SupervisorExec(void (*fn)(void)) { fn(); }
/* PRODUCTION */
static void release_page(void)
{
    s_planarBase = s_modalGameplayPage;
    s_modalGameplayPage = NULL;
}
int main(void)
{
    bool reused;
    assert(Video_Atari_BorrowModalScratch() == s_modalPage);
    assert(!Video_Atari_BorrowModalScratch() && !Video_Atari_BeginModalPage());
    Video_Atari_ReleaseModalScratch();
    memset(pages, 0x5a, sizeof(pages));
    assert(Video_Atari_BeginModalPage() && !Video_Atari_BorrowModalScratch());
    assert(!s_modalShown && pages[31999] == 0x5a && pages[32000] == 0);
    opening = true;
    Video_Atari_SlideModalPage(true);
    assert(writes == 25 && syncs == 26 && s_stScreenBase == (uintptr_t)s_modalPage);
    opening = false;
    syncs = writes = 0;
    s_modalPage[100] = 0xa5;
    Video_Atari_RetainModalPage(ATARI_MODAL_FACTORY);
    Video_Atari_PrepareModalReturn();
    assert(s_planarBase == pages && writes == 0 && syncs == 0 && s_stScreenBase == (uintptr_t)s_modalPage);
    assert(!Video_Atari_BorrowModalScratch());
    Video_Atari_SlideModalPage(false);
    assert(writes == 25 && syncs == 26 && s_stScreenBase == (uintptr_t)pages);
    release_page();
    assert(Video_Atari_BeginRetainedModalPage(ATARI_MODAL_FACTORY, &reused) && reused);
    assert(s_modalPage[100] == 0xa5 && pages[31999] == 0x5a);
    Video_Atari_RetainModalPage(ATARI_MODAL_FACTORY);
    release_page();
    assert(Video_Atari_BeginRetainedModalPage(ATARI_MODAL_MENTAT, &reused) && !reused);
    assert(s_modalPage[100] == 0);
    Video_Atari_RetainModalPage(ATARI_MODAL_MENTAT);
    release_page();
    paletteGeneration++;
    assert(Video_Atari_BeginRetainedModalPage(ATARI_MODAL_MENTAT, &reused) && !reused);
    Video_Atari_RetainModalPage(ATARI_MODAL_FACTORY);
    release_page();
    assert(Video_Atari_BorrowModalScratch() == s_modalPage);
    Video_Atari_ReleaseModalScratch();
    assert(Video_Atari_BeginRetainedModalPage(ATARI_MODAL_FACTORY, &reused) && !reused);
    return 0;
}
""".replace("/* PRODUCTION */", production))

    def test_end_credits_reuses_alternate_page_and_flips_before_retargeting(self):
        source = (ROOT / "src/video/video_atari.c").read_text()
        production = "\n".join(function(source, name) for name in (
            "Video_Atari_FlipModalPage", "Video_Atari_BeginPageFlip", "Video_Atari_FlipPage"))
        run_harness(r"""
#define GCC_OPTIMIZE_SIZE
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
typedef uint8_t uint8;
typedef uintptr_t uint32;
enum { ATARI_PLANAR_PAGE_BYTES = 32000 };
static uint8 mainPage[ATARI_PLANAR_PAGE_BYTES], alternate[ATARI_PLANAR_PAGE_BYTES];
static uint8 *s_modalGameplayPage, *s_modalPage = alternate;
static uint8 *s_planarBase = mainPage, *front = mainPage, *pending = mainPage;
static uint32 s_stScreenBase;
static bool available, g_videoScrollPending;
static void Vsync(void) { front = pending; }
static void Video_ST_SetBase(void) { pending = (uint8 *)s_stScreenBase; }
static void Atari_SupervisorExec(void (*fn)(void)) { fn(); }
static bool Video_Atari_BeginModalPage(void)
{
    if (!available) return false;
    s_modalGameplayPage = mainPage;
    s_planarBase = alternate;
    return true;
}
static void Video_Atari_DisplayListFlush(void) { assert(s_planarBase != front); }
static void Video_Atari_FinishScroll(void) { g_videoScrollPending = false; }
static void Video_Atari_SelectModalTarget(uint8 *page)
{
    assert(!g_videoScrollPending && front == s_planarBase && page != front);
    s_planarBase = page;
}
/* PRODUCTION */
int main(void)
{
    assert(!Video_Atari_BeginPageFlip() && front == mainPage && s_planarBase == mainPage);
    available = true;
    memset(mainPage, 0x5a, sizeof(mainPage));
    assert(Video_Atari_BeginPageFlip() && front == mainPage && s_planarBase == alternate);
    assert(memcmp(mainPage, alternate, sizeof(mainPage)) == 0);
    alternate[0] = 0x42;
    g_videoScrollPending = true;
    Video_Atari_FlipPage();
    assert(front == alternate && front[0] == 0x42 && s_planarBase == mainPage);
    mainPage[0] = 0x12;
    Video_Atari_FlipPage();
    assert(front == mainPage && front[0] == 0x12 && s_planarBase == alternate);
    return 0;
}
""".replace("/* PRODUCTION */", production))

    def test_end_credits_fade_preserves_white(self):
        video = (ROOT / "src/video/video_atari.c").read_text()
        cutscene = (ROOT / "src/cutscene.c").read_text()
        production = "\n".join([*(function(video, name) for name in (
            "Video_Atari_InitHwPaletteTracking", "Video_Atari_HwColorWord",
            "Video_Atari_HwPaletteRamp", "Video_Atari_SetPaletteBrightness")),
            function(cutscene, "GameCredits_FadeStep")])
        run_harness(r"""
#define TOS
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "types.h"
#define min(a,b) ((a) < (b) ? (a) : (b))
enum { ATARI_CATALOG_WHITE_PEN = 4 };
static uint32 g_timerSleep;
static uint8 palette[768 * 10], *g_palette1 = palette;
static const uint8 s_palette4BitPC[16 * 4] = {
    [4] = 56, [5] = 32, [6] = 8, [16] = 60, [17] = 60, [18] = 60
};
static uint8 s_hwPalette[16 * 3];
static bool s_hwPaletteInit, mono, direct = true;
static unsigned writes;
static uint16 pen, white = 0x777;
static uint8 *legacyPalette;
static bool Video_Atari_CursorDirect(void) { return direct; }
static bool Video_Atari_Mono(void) { return mono; }
static void Setcolor(int i, uint16 rgb)
{
    assert(i == 1 || i == ATARI_CATALOG_WHITE_PEN);
    if (i == ATARI_CATALOG_WHITE_PEN) white = rgb;
    else pen = rgb;
    writes++;
}
static void sleepIdle(void) { g_timerSleep++; }
static void GFX_SetPalette(uint8 *p) { legacyPalette = p; }
/* PRODUCTION */
int main(void)
{
    GameCredits_FadeStep(8);
    assert(pen == 0 && white == 0x777 && writes == 1 && legacyPalette == NULL);
    GameCredits_FadeStep(4);
    assert(pen == 0x421 && writes == 2);
    GameCredits_FadeStep(4);
    assert(writes == 2);
    GameCredits_FadeStep(0);
    assert(pen == 0x741 && writes == 3);
    mono = true;
    GameCredits_FadeStep(8);
    assert(writes == 3 && legacyPalette == NULL);
    direct = false;
    GameCredits_FadeStep(4);
    assert(legacyPalette == palette + 4 * 768 && writes == 3);
    direct = true;
    mono = false;
    Video_Atari_SetPaletteBrightness(0, false);
    assert(pen == 0 && white == 0 && writes == 5);
    GameCredits_FadeStep(8);
    assert(pen == 0 && white == 0x777 && writes == 6);
    return 0;
}
""".replace("/* PRODUCTION */", production))

    def test_credits_text_ring_wrap_staging_and_shared_groups(self):
        source = (ROOT / "src/cutscene.c").read_text()
        start = source.index("enum { CREDITS_TEXT_GROUPS")
        production = source[start:source.index("\n#endif", start)]
        run_harness(r"""
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#define min(a,b) ((a) < (b) ? (a) : (b))
#define max(a,b) ((a) > (b) ? (a) : (b))
enum { SCREEN_WIDTH = 320, GLYPH_MAX_GROUPS = 20, GLYPH_LINE_UNSUPPORTED = 65535 };
typedef struct { uint16 height; } Font;
static const Font font = {2};
static uint16 expected[4];
static unsigned builds, presented;
static uint16 GUI_Glyph_Line(const Font *f, const uint8 *colours, const char *text,
     uint16 phase, uint16 groups, uint16 rows, uint16 *pixels, uint16 stride,
     uint16 *masks, uint16 maskStride)
{
    assert(f == &font && *text && phase < 16 && colours[1] == 255);
    assert(stride == groups * 4 && maskStride == groups);
    builds++;
    for (unsigned row = 0; row < rows; row++) {
        uint16 bit = 0x8000u >> phase;
        pixels[row * stride] = *text == 'a' ? bit : 0;
        masks[row * groups] = bit;
    }
    return 1;
}
static void Video_Atari_PresentPlanarText(const uint16 *pixels, const uint16 *masks,
    uint16 width, uint16 height, uint16 x, uint16 y)
{
    assert(x == 0 && y == 24 + presented && width == 320);
    for (unsigned row = 0; row < height; row++, presented++) {
        assert(presented < 4);
        assert(masks[row * 20] == expected[presented]);
        assert(pixels[row * 80] == (expected[presented] & 0x4000));
        assert(masks[row * 20 + 19] == (expected[presented] ? 0x4000 : 0));
    }
}
static uint32 Video_Atari_PlanarOffset(uint16 stride, uint16 x, uint16 y)
{
    return y * stride + x / 4;
}
static void Video_Atari_MergePlanarRows(uint16 *dst, uint16 dstStride, const uint16 *src,
    uint16 srcStride, const uint16 *masks, uint16 maskStride, uint16 groups, uint16 height)
{
    assert(height == 1 && dstStride == 80 && srcStride == maskStride * 4);
    for (unsigned g = 0; g < groups; g++)
        for (unsigned p = 0; p < 4; p++)
            dst[g * 4 + p] = (dst[g * 4 + p] & ~masks[g]) | (src[g * 4 + p] & masks[g]);
}
/* PRODUCTION */
int main(void)
{
    uint16 pixels[6 * 80] = {0}, masks[6 * 20] = {0};
    CreditsTextPane pane = {pixels, masks, 1, 6};
    GameCredits_StagePlanarLine(&pane, &font, "a", 1, 4);
    GameCredits_StagePlanarLine(&pane, &font, "b", 2, 4);
    GameCredits_StagePlanarLine(&pane, &font, "a", 305, 4);
    for (unsigned frame = 0; frame < 8; frame++) {
        for (unsigned row = 0; row < 4; row++)
            expected[row] = row + frame >= 4 && row + frame < 6 ? 0x6000 : 0;
        presented = 0;
        GameCredits_PresentTextPane(&pane, 24, 4);
        assert(presented == 4);
        GameCredits_ScrollTextPane(&pane);
    }
    assert(builds == 3);
    return 0;
}
""".replace("/* PRODUCTION */", production))

    def test_rows_and_masks(self):
        source = (ROOT / "src/gui/gui.c").read_text().replace("GCC_OPTIMIZE_SIZE ", "")
        start = source.index("enum {\n\tCREDITS_CACHE_WIDTH")
        declarations = source[start:source.index("\nvoid GUI_InitCreditsCache", start)]
        declarations = declarations.replace("static uint16 s_creditsPlanarDisplayX, s_creditsPlanarDisplayY;\n", "")
        gui_header = (ROOT / "src/gui/gui.h").read_text()
        field_colour = next(line for line in gui_header.splitlines() if line.startswith("enum { GUI_MONO_TEXT_FIELD_COLOUR"))
        declarations = field_colour + "\n" + declarations
        functions = []
        for name in ("GUI_BuildCreditsPlanarCache", "GUI_DrawCreditsPlanarRows",
                     "GUI_ComposeCreditsPlanar", "GUI_PresentCreditsPlanar"):
            extracted = function(source, name)
            if name == "GUI_DrawCreditsPlanarRows":
                extracted = extracted.replace("\n{", "\n{\n    digitCalls[position]++;", 1)
            functions.append(extracted)
        video = (ROOT / "src/video/video_atari.c").read_text()
        functions = [function(video, "Video_Atari_CopyColourRun"), r"""
static struct {
    void (*copyRun)(uint8 *, uint16, const uint8 *, uint16, uint16, uint16);
    uint8 xShift;
} rectangleBackend = {Video_Atari_CopyColourRun, 1}, *s_planarBackend = &rectangleBackend;
"""] + [function(video, name) for name in (
            "Video_Atari_PlanarOffset", "Video_Atari_MergePlanarRows", "Video_Atari_ShiftPlanarGroup",
            "Video_Atari_PublishPlanarRun", "Video_Atari_PublishPlanarRect",
            "Video_Atari_PresentRestore", "Video_Atari_PresentRestoreStrided")] + functions
        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "atari_mono.h"
typedef uint8_t uint8;
typedef uint16_t uint16;
typedef int16_t int16;
typedef uint32_t uint32;
#define lengthof(a) (sizeof(a) / sizeof((a)[0]))
#define min(a,b) ((a) < (b) ? (a) : (b))
#define max(a,b) ((a) > (b) ? (a) : (b))
static bool monoMode;
static bool whiteIsOne;
#define Video_Atari_Mono() monoMode
#define Video_Atari_GroupWords() 4
#define Video_Atari_PublishNativeRect(...) assert(false)
#define Video_Atari_DisplayListFlush() ((void)0)
#define Video_Atari_RestoreTileCursor() ((void)0)
static uint8 mapping[256];
static unsigned encodes;
static unsigned digitCalls[6], publications, publishedBytes;
enum { SCREEN_WIDTH = 320, SCREEN_HEIGHT = 200, ST_PLANAR_LINE_BYTES = 160 };
static uint8 screen[32000], savedScreen[32000];
static uint32 dirty[200];
static bool overlay;
static uint8 *Video_Atari_PlanarBase(void) { return screen; }
static void Video_Atari_PlanarFinishRun(uint8 *base, uint16 x, uint16 y,
                                      uint16 width, uint16 height) {
    assert(base == screen && !(x & 15) && !(width & 15) && width);
    assert(x + width <= 320 && y + height <= 200);
    publications++;
    publishedBytes += width * height / 2;
    /* Observable post-copy overlay hook, in the last credits group. */
    if (overlay && x <= 304 && x + width > 304 && y <= 4 && y + height > 4)
        base[4 * 160 + 152] = 0x5a;
}
static void GFX_Screen_ClearDirtyRect(uint16 left, uint16 top, uint16 right, uint16 bottom) {
    for (unsigned y = top; y < bottom; y++)
        for (unsigned group = left / 16; group < right / 16; group++)
            dirty[y] &= ~(1u << group);
}
static void Video_Atari_PlanarMergeGroup(uint8 *base, uint16 y, uint16 group,
                                       uint16 mask, const uint16 *src) {
    uint16 *dst = (uint16 *)base + y * 80 + group * 4;
    for (unsigned p = 0; p < 4; p++) dst[p] = (dst[p] & ~mask) | (src[p] & mask);
}
static bool Video_Atari_PresentRestoreStrided(int16, int16, uint16, uint16, const uint8 *, uint16);
#define Warning(...) assert(false)
void Video_Atari_MonoPenWords(uint8 pen, int16 x, int16 y, uint16 words[4]) {
    assert(monoMode && pen == 0 && x == 0 && y == 0);
    for (unsigned i = 0; i < 4; i++) words[i] = whiteIsOne ? 0 : 0xffff;
}
static void Video_Atari_EncodePlanar(const uint8 *src, uint16 *dst, uint16 width, uint16 height) {
    unsigned y, x, p;
    encodes++;
    memset(dst, 0, width * height / 2);
    if (monoMode) {
        /* Alternate the field by row so scrolling its dither fails the oracle. */
        for (y = 0; y < height; y++) {
            for (x = 0; x < width; x++) {
                uint8 colour = src[y * width + x];
                uint8 pen = colour == 12 ? 0 : mapping[colour] ^ ((y & 1) ? 5 : 0);
                unsigned shift = 14 - 2 * (x & 7);
                if (!whiteIsOne) pen ^= 15;
                dst[(2 * y) * (width / 8) + x / 8] |= ((pen >> 2) & 3u) << shift;
                dst[(2 * y + 1) * (width / 8) + x / 8] |= (pen & 3u) << shift;
            }
        }
        return;
    }
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            uint8 pen = mapping[src[y * width + x]];
            for (p = 0; p < 4; p++) {
                if (pen & (1u << p))
                    dst[y * (width / 4) + (x / 16) * 4 + p] |= 0x8000u >> (x & 15);
            }
        }
    }
}
/* PRODUCTION */
static uint16 storage[148], expected[144];
static uint8 logical[64 * 9];
static void pixel_reference(unsigned pos, unsigned lower, unsigned higher, int phase) {
    unsigned y, x, left = pos * 10 + 4;
    for (y = 0; y < 9; y++) {
        unsigned row, glyph;
        if (lower == higher) {
            if (y == 0) continue;
            row = y - 1;
            glyph = lower;
        } else {
            int lowerTop = (phase > 0 ? 1 : -7) - phase;
            int r = (int)y - lowerTop;
            assert(r >= 0 && r < 16);
            glyph = r < 8 ? lower : higher;
            row = (unsigned)r & 7;
        }
        for (x = 0; x < 8; x++) {
            uint8 colour = ((const uint8 *)s_creditsGlyphs[glyph])[row * 8 + x];
            if (!monoMode || colour == 31)
                logical[y * 64 + left + x] = monoMode ? 12 : colour;
        }
    }
}
static void compose(unsigned pos, unsigned lower, unsigned higher, int phase) {
    uint16 *dst = storage + 2;
    if (lower == higher) {
        GUI_DrawCreditsPlanarRows(dst, pos, lower, 0, 1, 8);
    } else {
        unsigned start = (phase + 7) & 7, count = 8 - start;
        GUI_DrawCreditsPlanarRows(dst, pos, lower, start, 0, count);
        GUI_DrawCreditsPlanarRows(dst, pos, higher, 0, count, 9 - count);
    }
    pixel_reference(pos, lower, higher, phase);
}
static void check(void) {
    unsigned before = encodes;
    Video_Atari_EncodePlanar(logical, expected, 64, 9);
    assert(encodes == before + 1);
    assert(!memcmp(storage + 2, expected, sizeof(expected)));
    assert(storage[0] == 0x1234 && storage[1] == 0x5678);
    assert(storage[146] == 0xabcd && storage[147] == 0xef01);
}
static void reference_background(void) {
    memcpy(logical, s_creditsBackground, sizeof(logical));
    if (monoMode)
        for (unsigned i = 0; i < sizeof(logical); i++)
            if (logical[i] == 81) logical[i] = 116;
}
static void reset(void) {
    memcpy(storage + 2, s_creditsPlanarBackground, sizeof(s_creditsPlanarBackground));
    reference_background();
}
static unsigned glyph_for(char ch) { return ch == ' ' ? 0 : ch - '0' + 1; }
static void frame(const char *old, const char *new, int phase, bool force,
                  unsigned expectedGroups, unsigned expectedDigits) {
    unsigned before = encodes, x, y, pos;
    uint16 retained[144];
    memcpy(retained, s_creditsPlanarDisplay, sizeof(retained));
    memset(digitCalls, 0, sizeof(digitCalls));
    uint16 groups = GUI_ComposeCreditsPlanar(old, new, phase, force);
    assert(groups == expectedGroups && encodes == before);
    reference_background();
    for (pos = 0; pos < 6; pos++) {
        assert(digitCalls[pos] == ((expectedDigits & (1u << pos)) ?
               (old[pos] == new[pos] ? 1u : 2u) : 0u));
        pixel_reference(pos, glyph_for(old[pos]), glyph_for(new[pos]), phase);
    }
    Video_Atari_EncodePlanar(logical, expected, 64, 9);
    assert(!memcmp(s_creditsPlanarDisplay, expected, sizeof(expected)));
    for (y = 0; y < 9; y++)
        for (x = 0; x < 4; x++)
            if (!(groups & (1u << x)))
                assert(!memcmp(retained + y * 16 + x * 4,
                               s_creditsPlanarDisplay + y * 16 + x * 4, 8));
    if (monoMode) return;
    memcpy(savedScreen, screen, sizeof(screen));
    for (y = 0; y < 200; y++) dirty[y] = 0xfffff;
    publications = publishedBytes = 0;
    GUI_PresentCreditsPlanar(groups, 256, 4);
    unsigned count = 0, runs = 0;
    for (x = 0; x < 4; x++) {
        if (groups & (1u << x)) {
            count++;
            if (x == 0 || !(groups & (1u << (x - 1)))) runs++;
        }
    }
    assert(publications == runs && publishedBytes == count * 72);
    for (y = 0; y < 200; y++) {
        assert(dirty[y] == (y >= 4 && y < 13 ? 0xfffff & ~((uint32)groups << 16) : 0xfffff));
        for (x = 0; x < 160; x++) {
            uint8 value = savedScreen[y * 160 + x];
            if (y >= 4 && y < 13 && x >= 128 && (groups & (1u << ((x - 128) / 8))))
                value = ((const uint8 *)s_creditsPlanarDisplay)[(y - 4) * 32 + x - 128];
            assert(screen[y * 160 + x] == value);
        }
    }
}
static void incremental(void) {
    memset(screen, 0xa5, sizeof(screen));
    frame(" 12345", " 12345", 0, true, 15, 63);
    frame(" 12346", " 12346", 0, false, 8, 32);
    frame(" 12346", " 12346", 3, false, 0, 0);
    for (int phase = 1; phase <= 7; phase++)
        frame(" 12346", " 12347", phase, false, 8, 32);
    frame(" 12347", " 12347", 0, false, 8, 32);
    for (int phase = -1; phase >= -7; phase--)
        frame(" 12346", " 12347", phase, false, 8, 32);
    frame(" 12346", " 12346", 0, false, 8, 32);
    /* Offset changes redraw rolling digits only; shared-group neighbors survive. */
    frame("    19", "    20", 0, true, 15, 63);
    for (int phase = 1; phase <= 7; phase++)
        frame("    19", "    20", phase, false, 12, 48);
    frame("    20", "    20", 0, false, 12, 48);
    for (int phase = -1; phase >= -7; phase--)
        frame("    19", "    20", phase, false, 12, 48);
    frame("    19", "    19", 0, false, 12, 48);
    frame(" 49999", " 49999", 0, true, 15, 63);
    frame(" 49999", " 59999", 1, false, 3, 2);
    frame(" 49999", " 59999", -1, false, 3, 2);
    frame(" 49999", " 49999", 0, false, 3, 2);
    frame("   999", "   999", 0, true, 15, 63);
    frame("   999", "  1000", 1, false, 14, 60);
    frame("   999", "  1000", -7, false, 14, 60);
    frame("   999", "   999", 0, false, 14, 60);
    frame("  9999", "  9999", 0, true, 15, 63);
    frame("  9999", " 10000", 1, false, 15, 62);
    frame(" 10000", " 10000", 0, false, 15, 62);
    frame(" 11001", " 11001", 0, false, 10, 36);
    assert(publications == 2);
    frame(" 11001", " 11001", 0, true, 15, 63);
    s_creditsPlanarDisplayReady = false; /* Re-entry after invalidation/fallback. */
    frame(" 11001", " 11001", 0, false, 15, 63);
    GUI_BuildCreditsPlanarCache(s_creditsPlanarPaletteGeneration);
    frame(" 11001", " 11001", 0, false, 15, 63);
}
static void publisher_contract(void) {
    uint8 packed[16];
    memset(packed, 0x33, sizeof(packed));
    publications = 0;
    assert(Video_Atari_PresentRestore(304, 4, 16, 2, packed));
    assert(publications == 1);
    assert(!memcmp(screen + 4 * 160 + 152, packed, 8));
    assert(!memcmp(screen + 5 * 160 + 152, packed + 8, 8));
    assert(Video_Atari_PresentRestore(305, 4, 1, 2, packed));
    assert(Video_Atari_PresentRestoreStrided(304, 4, UINT16_MAX, 1, packed, 8));
    /* Partial restore must invoke the same post-copy overlay hook. */
    overlay = true;
    assert(Video_Atari_PresentRestoreStrided(304, 4, 16, 1, packed, 32));
    assert(screen[4 * 160 + 152] == 0x5a);
    overlay = false;
    unsigned before = publications;
    memcpy(savedScreen, screen, sizeof(screen));
    assert(!Video_Atari_PresentRestoreStrided(304, 4, 16, 2, packed, 7));
    assert(!Video_Atari_PresentRestoreStrided(320, 4, 16, 2, packed, 32));
    assert(!Video_Atari_PresentRestoreStrided(-1, 4, 16, 2, packed, 32));
    assert(!Video_Atari_PresentRestoreStrided(304, 199, 16, 2, packed, 32));
    assert(!Video_Atari_PresentRestoreStrided(304, 4, 0, 2, packed, 32));
    assert(!Video_Atari_PresentRestoreStrided(304, 4, 16, 0, packed, 32));
    assert(!Video_Atari_PresentRestoreStrided(304, 4, 16, 2, NULL, 32));
    assert(publications == before && !memcmp(savedScreen, screen, sizeof(screen)));
}
int main(void) {
    unsigned pass, i, glyph, pos, low, high;
    int phase;
    s_creditsCacheReady = true;
    storage[0] = 0x1234; storage[1] = 0x5678;
    storage[146] = 0xabcd; storage[147] = 0xef01;
    for (i = 0; i < sizeof(s_creditsBackground); i++)
        ((uint8 *)s_creditsBackground)[i] = 1 + (i * 17) % 255;
    for (glyph = 0; glyph < 11; glyph++)
        for (i = 0; i < 64; i++) ((uint8 *)s_creditsGlyphs[glyph])[i] = 1 + (glyph * 43 + i * 7) % 255;
    for (pass = 0; pass < 5; pass++) {
        monoMode = pass >= 3;
        whiteIsOne = pass == 3;
        rectangleBackend.xShift = monoMode ? 2 : 1;
        for (i = 0; i < 256; i++) mapping[i] = (i * (pass * 2 + 1) + pass * 3) & 15;
        encodes = 0;
        GUI_BuildCreditsPlanarCache(pass);
        assert(s_creditsCacheReady && s_creditsPlanarReady);
        assert(s_creditsPlanarPaletteGeneration == pass && encodes == (monoMode ? 1 : 12));
        for (pos = 0; pos < 6; pos++)
            for (low = 0; low < 11; low++)
                for (high = 0; high < 11; high++)
                    for (phase = -7; phase <= 7; phase++) {
                        unsigned before;
                        if (phase == 0 && low != high) continue;
                        reset();
                        before = encodes;
                        compose(pos, low, high, phase);
                        assert(encodes == before);
                        check();
                    }
        for (phase = -7; phase <= 7; phase++) {
            reset();
            for (pos = 0; pos < 6; pos++) {
                low = pos == 0 ? 0 : 10;
                high = phase == 0 ? low : 1;
                compose(pos, low, high, phase);
            }
            check();
        }
        if (!monoMode) incremental();
        else {
            frame(" 12345", " 12345", 0, true, 15, 63);
            for (phase = 1; phase <= 7; phase++)
                frame(" 12345", " 12346", phase, false, 8, 32);
            frame(" 12346", " 12346", 0, false, 8, 32);
            for (phase = -1; phase >= -7; phase--)
                frame(" 12345", " 12346", phase, false, 8, 32);
            frame(" 12345", " 12345", 0, false, 8, 32);
        }
    }
    monoMode = false;
    rectangleBackend.xShift = 1;
    publisher_contract();
    return 0;
}
"""
        harness = harness.replace("/* PRODUCTION */", declarations + "\n\n" + "\n\n".join(functions))
        with tempfile.TemporaryDirectory(prefix="credits-planar-") as directory:
            test = Path(directory) / "test.c"
            binary = Path(directory) / "test"
            test.write_text(harness)
            compiler = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run([*compiler, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                            "-I", str(ROOT / "include"), "-I", str(ROOT / "src/video"),
                            str(ROOT / "src/video/atari_mono.c"), str(test),
                            "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
