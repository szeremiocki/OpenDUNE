"""Exercise factory scrolling without a maintained chunky SCREEN_0."""

import os
from pathlib import Path
import shlex
import struct
import subprocess
import tempfile
import unittest

from tools.test_viewport_sprite_cache import function
from tools.test_dither_preparation import run_harness
from tools.analyze_harvester_planes import decode_sprite, read_pak


ROOT = Path(__file__).resolve().parents[1]


def c_byte_string(data):
    return '"' + "".join(f"\\{b:03o}" for b in data) + '"'


class FactoryScrollTest(unittest.TestCase):
    def test_factory_button_source_decode_and_house_inks(self):
        cps = (ROOT / "src/video/atari_cps.c").read_text()
        widths = next(line for line in cps.splitlines() if line.startswith("static const uint8 s_factoryButtonWidths"))
        production = widths + "\n" + "\n".join(function(cps, name) for name in (
            "AtariCPS_FactoryStride", "AtariCPS_Decode", "AtariCPS_DecodeButton", "AtariCPS_DecodeFactoryButton",
        ))
        # Also exercise the legacy 16-bit directory without depending on local game data.
        width = 48
        payload = bytes([1, 2, 0, width - 2]) * 16
        palette = bytes([0, 0x91, 0x76] + [0] * 13)
        record = struct.pack("<HBHBHH", 3, 16, width, 16, 26 + len(payload), len(payload)) + palette + payload
        legacy = struct.pack("<19H", 18, *([38] * 18)) + record
        fixtures = [(legacy, 1)]
        for language, suffix in (("ENGLISH", "ENG"), ("FRENCH", "FRE"), ("GERMAN", "GER")):
            path = ROOT / "DATA" / f"{language}.PAK"
            if path.exists():
                stock = read_pak(path).get(f"CHOAM.{suffix}")
                if stock is not None:
                    fixtures.append((stock, 18))
        calls = []
        for shp, count in fixtures:
            modern = int.from_bytes(shp[2:6], "little") == 76
            step, fmt = (4, "<I") if modern else (2, "<H")
            records = []
            for i in range(count):
                offset, = struct.unpack_from(fmt, shp, 2 + i * step)
                sprite = decode_sprite(shp[offset + 2 * modern:])
                records.append(bytes(0 if p is None else
                                     p if sprite.palette is None else sprite.palette[p] for p in sprite.pixels))
            calls.append(f"check((const uint8 *){c_byte_string(shp)}, {len(shp)}, "
                         f"(const uint8 *){c_byte_string(b''.join(records))}, {count});")
        for language, suffix in (("ENGLISH", "ENG"), ("FRENCH", "FRE"), ("GERMAN", "GER")):
            path = ROOT / "DATA" / f"{language}.PAK"
            shp = read_pak(path).get(f"BTTN.{suffix}") if path.exists() else None
            if shp is None:
                continue
            modern = int.from_bytes(shp[2:6], "little") == 24
            records = []
            for i in range(4):
                offset, = struct.unpack_from("<I" if modern else "<H", shp, 2 + i * (4 if modern else 2))
                sprite = decode_sprite(shp[offset + 2 * modern:])
                records.append(bytes(p if sprite.palette is None else sprite.palette[p] for p in sprite.pixels))
            calls.append(f"check_header((const uint8 *){c_byte_string(shp)}, {len(shp)}, "
                         f"(const uint8 *){c_byte_string(b''.join(records))});")
        run_harness(r"""
#include <assert.h>
#include <string.h>
#define ATARI_ST_ONLY
#include "atari_cps.h"
#include "../src/os/endian.h"
/* PRODUCTION */
static void check(const uint8 *shp, uint32 bytes, const uint8 *reference, unsigned count)
{
    for (unsigned i = 0; i < count; i++) {
        unsigned width = s_factoryButtonWidths[i / 2], phase = width == 40 ? 8 : 0;
        unsigned stride = AtariCPS_FactoryStride(i);
        for (unsigned mode = 0; mode < 4; mode++) {
            uint8 output[128 * 16];
            assert(AtariCPS_DecodeFactoryButton(shp, bytes, i, output, stride, mode % 3, mode == 3));
            for (unsigned y = 0; y < 16; y++) {
                for (unsigned x = 0; x < stride; x++) {
                    unsigned ink = x >= phase && x < phase + width ? reference[y * width + x - phase] : 0;
                    if (ink >= 0x90 && ink <= 0x96) ink = mode == 3 ? 12 : ink + 16 * mode;
                    assert(output[y * stride + x] == ink);
                }
            }
        }
        reference += width * 16;
    }
    uint8 output[128 * 16];
    assert(!AtariCPS_DecodeFactoryButton(shp, 38, 0, output, 48, 0, false));
}
static void check_header(const uint8 *shp, uint32 bytes, const uint8 *reference)
{
    const unsigned width = ATARI_HEADER_BUTTON_WIDTH, height = ATARI_HEADER_BUTTON_HEIGHT;
    for (unsigned i = 0; i < 4; i++) {
        unsigned phase = i < 2 ? 0 : 8, stride = i < 2 ? 80 : 96;
        for (unsigned mode = 0; mode < 4; mode++) {
            uint8 output[96 * ATARI_HEADER_BUTTON_HEIGHT];
            assert(AtariCPS_DecodeButton(shp, bytes, 5, i, output, stride, width, phase, mode % 3, mode == 3, true));
            for (unsigned y = 0; y < height; y++)
                for (unsigned x = 0; x < stride; x++) {
                    unsigned ink = x >= phase && x < phase + width ? reference[y * width + x - phase] : 0;
                    if (ink >= 0x90 && ink <= 0x96) ink = mode == 3 ? 12 : ink + 16 * mode;
                    assert(output[y * stride + x] == ink);
                }
        }
        reference += width * height;
    }
}
int main(void)
{
    (void)check_header;
    /* CALLS */
    return 0;
}
""".replace("/* PRODUCTION */", production).replace("/* CALLS */", "\n".join(calls)))

    def test_planar_footprint_masks_preview_and_stamps_across_word_boundary(self):
        gui = (ROOT / "src/gui/gui.c").read_text()
        video = (ROOT / "src/video/video_atari.c").read_text()
        production = "\n".join((
            function(video, "Video_Atari_PlanarMergePlain"),
            function(video, "Video_Atari_BlitPlanarSprite"),
            function(gui, "GUI_FactoryWindow_DrawPlanarFootprint"),
        ))
        harness = r"""
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "atari_mono.h"
#include "atari_shapes.h"
#define max(a, b) ((a) > (b) ? (a) : (b))
enum { SCREEN_WIDTH = 320, SCREEN_HEIGHT = 200, STRIDE = SCREEN_WIDTH / 4 };
typedef struct { uint16 width, height; } XYSize;
typedef struct { uint16 layout; } StructureInfo;
typedef struct { uint16 objectType; } FactoryWindowItem;
typedef struct { uint16 *pixels, width, height; } GUI_PlanarSprite;
static const StructureInfo g_table_structureInfo[] = {{0}, {1}};
static const XYSize g_table_structure_layoutSize[] = {{1, 1}, {3, 3}};
static uint8 grid[] = {19, 19}, cell[] = {5, 5};
#ifndef ATARI_ST_ONLY
static uint8 *g_sprites[65] = {[64] = grid, [24] = cell};
#endif
static uint16 page[STRIDE * SCREEN_HEIGHT];
static unsigned prepared;
static bool mono;
static bool Video_Atari_Mono(void) { return mono; }
#ifndef ATARI_ST_ONLY
static uint16 Sprite_GetWidth(const uint8 *s) { return s[0]; }
static uint16 Sprite_GetHeight(const uint8 *s) { return s[1]; }
#endif
static bool border(unsigned x, unsigned y) {
    return x < 19 && y < 19 && (x % 6 == 0 || y % 6 == 0);
}
static bool GUI_PreparePlanarSprite(GUI_PlanarSprite *frame, uint8 *s, uint16 x, uint16 y,
                                    const uint8 *remap) {
    assert(!remap && ((s == grid && x == 288 && y == 136) || (s == cell && x == 0 && y == 0)));
    prepared++;
    uint16 width = (s[0] + 15) & ~15, height = s[1], groups = width / 16;
    frame->width = width;
    frame->height = height;
    frame->pixels = calloc(5 * groups * height, sizeof(uint16));
    assert(frame->pixels);
    uint16 *masks = frame->pixels + 4 * groups * height;
    for (unsigned row = 0; row < height; row++)
        for (unsigned col = 0; col < s[0]; col++) {
            if (s == grid && !border(col, row)) continue;
            masks[row * groups + col / 16] |= 0x8000u >> (col % 16);
            if (mono && s == cell) {
                for (unsigned subrow = 0; subrow < 2; subrow++)
                    frame->pixels[(2 * row + subrow) * (width / 8) + col / 8] |= 0xc000u >> (2 * (col % 8));
            } else if (!mono) {
                frame->pixels[row * groups * 4 + col / 16 * 4 + (s == cell)] |= 0x8000u >> (col % 16);
            }
        }
    return true;
}
#ifdef ATARI_ST_ONLY
static AtariShape preparedGrid, preparedCell;
bool AtariShapes_Get(uint16 id, AtariShape *shape) {
    if (id == 24) *shape = preparedCell;
    else if (id == 64) *shape = preparedGrid;
    else return false;
    return true;
}
static AtariShape prepare_fixture(uint8 *sprite, uint16 x, uint16 y) {
    GUI_PlanarSprite frame;
    assert(GUI_PreparePlanarSprite(&frame, sprite, x, y, NULL));
    return (AtariShape){.pixels = frame.pixels, .masks = frame.pixels + frame.width / 4 * frame.height,
        .width = frame.width, .height = frame.height, .logicalWidth = sprite[0]};
}
#endif
static void GUI_Atari_ArtworkError(const char *msg, const char *path) {
    (void)msg; (void)path;
    abort();
}
static uint16 *Video_Atari_LiveBegin(uint16 x, uint16 y, uint16 w, uint16 h) {
    assert(x == 288 && y == 136 && w == 32 && h == 19);
    return page + y * STRIDE + x / (mono ? 8 : 4);
}
static void Video_Atari_LiveEnd(uint16 x, uint16 y, uint16 w, uint16 h) {
    (void)Video_Atari_LiveBegin(x, y, w, h);
}
/* PRODUCTION */
int main(void) {
    for (unsigned mode = 0; mode < 2; mode++)
        for (unsigned type = 0; type < 2; type++) {
            mono = mode != 0;
            memset(page, 0xff, sizeof(page));
#ifdef ATARI_ST_ONLY
            preparedGrid = prepare_fixture(grid, 288, 136);
            preparedCell = prepare_fixture(cell, 0, 0);
#endif
            prepared = 0;
            GUI_FactoryWindow_DrawPlanarFootprint(&(FactoryWindowItem){type});
#ifdef ATARI_ST_ONLY
            assert(prepared == 0);
            free((void *)preparedGrid.pixels);
            free((void *)preparedCell.pixels);
#else
            assert(prepared == 2);
#endif
            for (unsigned y = 0; y < SCREEN_HEIGHT; y++)
                for (unsigned x = 0; x < SCREEN_WIDTH; x++) {
                    unsigned gx = x - 288u, gy = y - 136u;
                    unsigned size = type == 0 ? 6 : 18;
                    bool filled = gx < size && gy < size && gx % 6 != 0 && gy % 6 != 0;
                    if (mono) {
                        for (unsigned subrow = 0; subrow < 2; subrow++) {
                            uint16 bits = page[y * STRIDE + subrow * STRIDE / 2 + x / 8];
                            unsigned value = (bits >> (14 - 2 * (x % 8))) & 3;
                            assert(value == (filled || !border(gx, gy) ? 3u : 0u));
                        }
                    } else {
                        unsigned value = 0;
                        for (unsigned p = 0; p < 4; p++)
                            value |= ((page[y * STRIDE + x / 16 * 4 + p] >> (15 - x % 16)) & 1) << p;
                        assert(value == (filled ? 2u : border(gx, gy) ? 1u : 15u));
                    }
                }
        }
    return 0;
}
""".replace("/* PRODUCTION */", production)
        run_harness(harness)
        run_harness("#define ATARI_ST_ONLY\n" + harness)

    def test_retained_page_matches_factory_type_and_current_catalog(self):
        source = (ROOT / "src/gui/gui.c").read_text()
        start = source.index("typedef struct FactoryPageKey")
        match_page = function(source, "GUI_FactoryWindow_MatchPage")
        end = source.index(match_page, start)
        production = source[start:end] + match_page
        run_harness(r"""
#include <assert.h>
#include <string.h>
#include "types.h"
#define max(a, b) ((a) > (b) ? (a) : (b))
enum { UNIT_MAX = 8, STRUCTURE_MAX = 6, LIGHT = 3, HEAVY = 4 };
static uint16 g_factoryWindowUpgradeCost;
static uint8 g_playerHouseID;
static bool g_factoryWindowConstructionYard;
static struct { struct { int8 available; } o; }
    g_table_unitInfo[UNIT_MAX], g_table_structureInfo[STRUCTURE_MAX];
/* PRODUCTION */
int main(void)
{
    FactoryPageKey key = {0};
    g_table_unitInfo[1].o.available = 1;
    g_table_unitInfo[4].o.available = -1;
    g_factoryWindowUpgradeCost = 400;
    assert(!GUI_FactoryWindow_MatchPage(&key, LIGHT));
    s_factoryPageKey = key;
    assert(GUI_FactoryWindow_MatchPage(&key, LIGHT));
    assert(!GUI_FactoryWindow_MatchPage(&key, HEAVY));
    g_table_unitInfo[4].o.available = 1;
    assert(!GUI_FactoryWindow_MatchPage(&key, LIGHT));
    g_table_unitInfo[4].o.available = -1;
    g_factoryWindowUpgradeCost = 0;
    assert(!GUI_FactoryWindow_MatchPage(&key, LIGHT));
    return 0;
}
""".replace("/* PRODUCTION */", production))

    def test_caption_and_stock_notice_do_not_use_chunky_on_ste(self):
        source = (ROOT / "src/gui/gui.c").read_text()
        field = next(line for line in (ROOT / "src/gui/gui.h").read_text().splitlines()
                     if line.startswith("enum { GUI_MONO_TEXT_FIELD_COLOUR"))
        production = field + "\n" + "\n".join(function(source, name) for name in (
            "GUI_FactoryWindow_DrawMonoCaptionBackground",
            "GUI_FactoryWindow_DrawCaption", "GUI_FactoryWindow_UpdateDetails"))
        run_harness(r"""
#include <assert.h>
#include <stddef.h>
#include "types.h"
#define TOS
typedef enum { SCREEN_0, SCREEN_1, SCREEN_ACTIVE } Screen;
typedef struct { int stringID_full, available; } ObjectInfo;
typedef struct { ObjectInfo *objectInfo; int credits, amount; } FactoryWindowItem;
enum { STR_COST_999, STR_COST_3D, STR_QTY_99, STR_QTY_2D };
static Screen active;
static bool native, mono, restoreOK, s_factoryStatusBackgroundReady, g_factoryWindowStarport;
static int g_factoryWindowSelected, hidden, text, copies, redraws, notices, row, monoCaptions;
static ObjectInfo info = {0, 3};
static FactoryWindowItem item = {&info, 120, 2};
static uint16 s_factoryStatusBackground[1];
static bool Video_Atari_CursorDirect(void) { return native; }
static bool Video_Atari_Mono(void) { return mono; }
static bool GFX_Screen_IsActive(Screen screen) { return active == screen; }
static Screen GFX_Screen_SetActive(Screen screen) {
    Screen old = active;
    assert(!native || screen != SCREEN_1);
    active = screen;
    return old;
}
static void GUI_Mouse_Hide_Safe(void) { hidden++; }
static void GUI_Mouse_Show_Safe(void) { assert(hidden-- > 0); }
static FactoryWindowItem *GUI_FactoryWindow_GetItem(int i) { assert(!i); return &item; }
static const char *String_Get_ByIndex(int i) { (void)i; return "item"; }
static int Font_GetStringWidth(const char *s) { assert(s); return 20; }
static void GUI_DrawFilledRectangle(int x, int y, int r, int b, int c) {
    assert(!mono);
    assert(active == (native ? SCREEN_0 : SCREEN_1));
    assert(x == 128 && y == 21 && c == 116);
    assert(r == (native ? 309 : 310) && b == (native ? 34 : 35));
}
static void GUI_DrawText_Wrapper(const char *s, int x, int y, int fg, int bg, int flags, ...) {
    assert(s && x >= 128 && y == 23 && fg == 12 && !bg && flags == 0x12);
    assert(active == (native ? SCREEN_0 : SCREEN_1) && hidden == native);
    text++;
}
static void GFX_Screen_Copy2(int x, int y, int dx, int dy, int w, int h,
                            Screen src, Screen dst, bool skip) {
    assert(!native && hidden && x == dx && y == dy && w == 182 && h == 14);
    assert(src == SCREEN_1 && dst == SCREEN_0 && !skip);
    copies++;
}
static int GUI_FactoryWindow_StockNoticeRow(const FactoryWindowItem *i) { assert(i == &item); return row; }
static void Video_Atari_MonoColourWords(uint8 c, uint16 y, uint16 words[4]) {
    assert(c == 116 && y < 2);
    words[0] = words[1] = 0x1111u << y;
    words[2] = words[3] = 0x4444u << y;
}
static void GUI_Atari_ArtworkError(const char *message, const char *source) {
    (void)message; (void)source;
    assert(false);
}
static bool Video_Atari_PresentPlanarRect(const uint16 *src, int stride, int x, int y, int w, int h) {
    if (y == 21) {
        assert(mono && native && hidden && stride == 96 && x == 128 && w == 182 && h == 14);
        for (int r = 0; r < h; r++) {
            for (int i = 0; i < stride / 2; i++) {
                assert(src[r * stride / 2 + i] == ((i < stride / 4 ? 0x1111u : 0x4444u) << (r & 1)));
            }
        }
        monoCaptions++;
        return true;
    }
    assert(src == s_factoryStatusBackground && stride == 96 && x == 128 && y == 99);
    assert(w == 184 && h == 9 && hidden && native);
    return restoreOK;
}
static void GUI_FactoryWindow_DrawPlanarDetails(const FactoryWindowItem *i) {
    assert(native && hidden && i == &item);
    redraws++;
}
static void GUI_FactoryWindow_DrawStockNotice(int r) { assert(hidden && r == row); notices++; }
static void GUI_Screen_Copy(int x, int y, int dx, int dy, int w, int h, Screen src, Screen dst) {
    assert(!native && hidden && x == dx && y == row && dy == 99 && w == 23 && h == 9);
    assert(src == SCREEN_1 && dst == SCREEN_ACTIVE);
    copies++;
}
/* PRODUCTION */
int main(void) {
    native = true;
    GUI_FactoryWindow_DrawCaption(NULL);
    assert(text == 2 && !copies && !hidden);
    g_factoryWindowStarport = true;
    GUI_FactoryWindow_DrawCaption(NULL);
    GUI_FactoryWindow_DrawCaption("Invoice");
    assert(text == 6 && !copies && active == SCREEN_0 && !hidden);
    mono = true;
    GUI_FactoryWindow_DrawCaption(NULL);
    assert(monoCaptions == 1 && text == 9 && !copies && !hidden);
    mono = false;

    row = 169;
    GUI_FactoryWindow_UpdateDetails(&item);
    s_factoryStatusBackgroundReady = true;
    GUI_FactoryWindow_UpdateDetails(&item);
    restoreOK = true;
    GUI_FactoryWindow_UpdateDetails(&item);
    assert(redraws == 2 && notices == 1 && !copies && !hidden);
    native = false;
    GUI_FactoryWindow_DrawCaption(NULL);
    GUI_FactoryWindow_UpdateDetails(&item);
    assert(copies == 2 && active == SCREEN_0 && !hidden);
    return 0;
}
""".replace("/* PRODUCTION */", production))

    def test_scroll_source_and_arrow_navigation(self):
        gui = (ROOT / "src/gui/gui.c").read_text()
        clicks = (ROOT / "src/gui/widget_click.c").read_text()
        init = function(gui, "GUI_FactoryWindow_Init")
        capture = init.index("s_factoryWindowBackgroundColour = GFX_GetPixel(72, 23)")
        self.assertLess(init.index("GFX_Screen_SetActive(drawScreen)"), capture)
        self.assertLess(capture, init.index("GUI_FactoryWindow_PrepareScrollList()"))
        start = gui.rindex("enum {", 0, gui.index("FACTORY_SCROLL_X"))
        constants = gui[start:gui.index("};", start) + 2]
        production = "\n".join([
            function(gui, "GUI_FactoryWindow_GetItem"),
            function(gui, "GUI_FactoryWindow_PrepareScrollList"),
            "#ifdef TOS", constants, function(gui, "GUI_FactoryWindow_PreparePlanarIcon"),
            function(gui, "GUI_FactoryWindow_BuildPlanarScroll"), "#endif",
            function(gui, "GUI_FactoryWindow_DrawInitialIcons"),
            function(gui, "GUI_FactoryWindow_PresentScrollFrame"),
            function(gui, "GUI_FactoryWindow_B495_0F30"),
            function(clicks, "GUI_FactoryWindow_ScrollList"),
            function(clicks, "GUI_FactoryWindow_FailScrollList"),
            function(clicks, "GUI_Production_FinishNavigation"),
            function(clicks, "GUI_Production_Down_Click"),
            function(clicks, "GUI_Production_Up_Click"),
        ])
        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#define min(a, b) ((a) < (b) ? (a) : (b))
typedef uint8_t uint8;
typedef uint16_t uint16;
typedef int16_t int16;
#ifdef TOS
typedef uint32_t uint32;
#endif
enum { SCREEN_WIDTH = 320, SCREEN_HEIGHT = 200 };
typedef enum { SCREEN_0, SCREEN_1 } Screen;
enum { GUI_SPRITE_COLOUR_EMBEDDED = 0, DRAWSPRITE_FLAG_REMAP = 1 };
typedef struct { int available; uint16 spriteID; } ObjectInfo;
typedef struct { ObjectInfo *objectInfo; } FactoryWindowItem;
typedef struct { int unused; } Widget;
static uint8 screens[2][320 * 200], visible[320 * 200];
static uint8 before[320 * 200], spriteData[10][32 * 24];
static uint8 *g_sprites[10];
static ObjectInfo objects[10];
static FactoryWindowItem g_factoryWindowItems[10];
static uint16 g_factoryWindowBase, g_factoryWindowSelected, g_factoryWindowTotal;
static uint16 g_timerTimeout;
static uint8 s_factoryWindowGraymapTbl[256], s_factoryWindowBackgroundColour;
static Screen active;
static unsigned mouseHides, frames, detailsDraws;
static uint16 detailsTimeout;
static int animationStep, animationBase, bounceStep;
static bool native;

static uint8 *display(void) { return native ? visible : screens[SCREEN_0]; }
#ifdef TOS
static bool s_factoryScrollPlanarReady;
static uint16 s_factoryScrollBase;
typedef struct { uint16 *pixels, width, height; } GUI_PlanarSprite;
static uint32 g_timerSleep;
static uint16 paletteGeneration;
static unsigned encodes;
static const uint16 *planarBase;
static uint16 openingPixels[SCREEN_HEIGHT * SCREEN_WIDTH / 4];
static unsigned openingIcons;
static bool Video_Atari_CursorDirect(void) { return native; }
static uint16 Video_Atari_GetPaletteGeneration(void) { return paletteGeneration; }
static void Video_Atari_EncodePlanarStrided(const uint8 *src, uint16 stride, uint16 *pixels,
                                           uint16 width, uint16 height) {
    assert(native && width == 48 && height == 2 && stride == 48);
    encodes++;
    planarBase = pixels;
    for (unsigned i = 0; i < width * height; i++) {
        assert(src[i] == s_factoryWindowBackgroundColour);
        pixels[i / 4] = (s_factoryWindowBackgroundColour & 15) * 0x1111u;
    }
}
static bool GUI_PreparePlanarSprite(GUI_PlanarSprite *frame, const uint8 *sprite, uint16 x,
    uint16 y, const uint8 *remap) {
    unsigned item = 0;
    while (item < 10 && sprite != g_sprites[item]) ++item;
    assert(item < 10 && (x == 8 || x == 72) && y >= 8 && y + 24 <= 192);
    assert(remap == (objects[item].available == -1 ? s_factoryWindowGraymapTbl : NULL));
    *frame = (GUI_PlanarSprite){calloc(15 * 24, sizeof(uint16)), 48, 24};
    frame->pixels[0] = item;
    return true;
}
static void Video_Atari_BlitPlanarSprite(uint16 *dst, uint16 stride, uint16 groups,
    const uint16 *pixels, const uint16 *masks, uint16 w, uint16 h, int16 x) {
    assert((stride == 12 || stride == 80) && groups == 3 && w == 48 && h == 24 &&
           x == 0 && masks == pixels + 12 * 24);
    for (unsigned row = 0; row < h; row++)
        for (unsigned col = 0; col < 32; col++) {
            unsigned index = 8 + col, shift = 4 * (index % 4);
            uint8 value = spriteData[pixels[0]][row * 32 + col];
            uint16 *word = dst + row * stride + index / 4;
            if (!value) continue;
            if (objects[pixels[0]].available == -1) value = s_factoryWindowGraymapTbl[value];
            *word = (*word & ~(15u << shift)) | ((value & 15) << shift);
        }
}
static uint16 *Video_Atari_LiveBegin(uint16 x, uint16 y, uint16 width, uint16 height) {
    assert(native && mouseHides && x == 64 && y == 24 + openingIcons * 32 &&
           width == 48 && height == 24);
    return openingPixels + y * (SCREEN_WIDTH / 4) + x / 4;
}
static void Video_Atari_LiveEnd(uint16 x, uint16 y, uint16 width, uint16 height) {
    (void)Video_Atari_LiveBegin(x, y, width, height);
    openingIcons++;
}
#endif
static Screen GFX_Screen_SetActive(Screen screen) {
    Screen old = active; active = screen; return old;
}
static void GUI_Mouse_Hide_Safe(void) { mouseHides++; }
static void GUI_Mouse_Show_Safe(void) { assert(mouseHides); mouseHides--; }
static void GUI_DrawFilledRectangle(int left, int top, int right, int bottom, uint8 colour) {
    assert(active == SCREEN_1);
    assert(left == 72 && right == 103);
    assert(top == 0 && bottom == 199);
    for (int y = top; y <= bottom; y++)
        memset(screens[active] + y * 320 + left, colour, right - left + 1);
}
static void GUI_DrawSprite(Screen screen, const uint8 *sprite, uint16 spriteID,
                           int house, int x, int y, int window, int flags, ...) {
    assert(active == SCREEN_1 && screen == SCREEN_1 && sprite == g_sprites[spriteID]);
    assert(house == GUI_SPRITE_COLOUR_EMBEDDED && window == 0 && x == 72);
    assert(y >= 8 && y + 24 <= 192);
    const uint8 *remap = NULL;
    if (flags) {
        va_list args;
        va_start(args, flags);
        remap = va_arg(args, const uint8 *);
        assert(remap == s_factoryWindowGraymapTbl && va_arg(args, int) == 1);
        va_end(args);
    }
    assert((objects[spriteID].available == -1) == (flags == DRAWSPRITE_FLAG_REMAP));
    for (int row = 0; row < 24; row++)
        for (int col = 0; col < 32; col++) {
            uint8 value = sprite[row * 32 + col];
            if (value)
                screens[screen][(y + row) * 320 + x + col] = remap ? remap[value] : value;
        }
}
static uint8 icon_pixel(int item, int x, int y) {
    if (item < 0 || item >= g_factoryWindowTotal)
        return s_factoryWindowBackgroundColour;
    uint8 value = spriteData[item][y * 32 + x];
    if (!value) return s_factoryWindowBackgroundColour;
    return objects[item].available == -1 ? s_factoryWindowGraymapTbl[value] : value;
}
static uint8 strip_pixel(int base, int x, int y) {
    for (int slot = -1; slot <= 4; slot++) {
        int top = (slot + 1) * 32 + 8;
        if (y >= top && y < top + 24) return icon_pixel(base + slot, x, y - top);
    }
    return s_factoryWindowBackgroundColour;
}
#ifdef TOS
static bool Video_Atari_PresentPlanarSubRect(const uint16 *pixels, uint16 stride, uint16 srcX,
                                           uint16 x, uint16 y, uint16 width, uint16 height) {
    assert(native && stride == 24 && srcX == 8 && x == 72 && y == 16);
    assert(width == 32 && height == 136);
    assert((pixels - planarBase) % 12 == 0);
    unsigned sourceY = (pixels - planarBase) / 12;
    assert(sourceY <= 64);
    if (animationStep) {
        frames++;
        assert((int)sourceY == 32 + animationStep * 2 * (int)frames);
    } else if (bounceStep) {
        ++frames;
        assert((int)sourceY == 32 + bounceStep * (int)(frames <= 6 ? frames : 12 - frames));
    }
    for (unsigned row = 0; row < height; row++) {
        for (unsigned col = 0; col < width; col++) {
            unsigned index = srcX + col;
            uint8 pixel = (pixels[row * 12 + index / 4] >> (4 * (index % 4))) & 15;
            uint8 expected = strip_pixel(animationStep ? animationBase : g_factoryWindowBase,
                                          col, sourceY + row);
            assert(pixel == (expected & 15));
            display()[(y + row) * 320 + x + col] = expected;
        }
    }
    return true;
}
static void GUI_Atari_ArtworkError(const char *message, const char *source) {
    (void)message; (void)source; abort();
}
#endif
static void GFX_Screen_Copy2(int xs, int ys, int xd, int yd, int w, int h,
                             Screen source, Screen destination, bool skipNull) {
    assert(!native);
    assert(source == SCREEN_1 && destination == SCREEN_0 && !skipNull);
    assert(xs == 72 && xd == 72 && yd == 16 && w == 32 && h == 136);
    if (animationStep) {
        frames++;
        assert(ys == 32 + animationStep * (native ? 2 : 1) * (int)frames);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                assert(screens[source][(ys + y) * 320 + xs + x] ==
                       strip_pixel(animationBase, x, ys + y));
    } else if (bounceStep) {
        ++frames;
        assert(ys == 32 + bounceStep * (int)(frames <= 6 ? frames : 12 - frames));
    }
    for (int y = 0; y < h; y++)
        memcpy(display() + (yd + y) * 320 + xd,
               screens[source] + (ys + y) * 320 + xs, w);
}
static void GUI_DrawWiredRectangle(int left, int top, int right, int bottom, uint8 colour) {
    assert(active == SCREEN_0 && left == 71 && right == 104);
    for (int x = left; x <= right; x++)
        display()[top * 320 + x] = display()[bottom * 320 + x] = colour;
    for (int y = top; y <= bottom; y++)
        display()[y * 320 + left] = display()[y * 320 + right] = colour;
}
static void GUI_FactoryWindow_UpdateSelection(bool changed) {
    if (changed) {
        int y = g_factoryWindowSelected * 32 + 24;
        GUI_DrawWiredRectangle(71, y - 1, 104, y + 24, 255);
    }
}
static void GUI_FactoryWindow_DrawDetails(void) {
    assert(g_factoryWindowBase + g_factoryWindowSelected < g_factoryWindowTotal);
    detailsDraws++;
    detailsTimeout = g_timerTimeout;
}
static void GUI_Widget_MakeNormal(Widget *widget, bool draw) {
    assert(widget && !draw);
}
static void sleepIdle(void) {
#ifdef TOS
    g_timerSleep++;
#endif
    if (g_timerTimeout) g_timerTimeout--;
}
/* PRODUCTION */
static void check_source(void) {
    assert(active == SCREEN_0 && mouseHides == 0);
    for (int y = 0; y < 200; y++)
        for (int x = 0; x < 320; x++)
            if (!native && x >= 72 && x <= 103)
                assert(screens[SCREEN_1][y * 320 + x] == strip_pixel(g_factoryWindowBase, x - 72, y));
            else
                assert(screens[SCREEN_1][y * 320 + x] == before[y * 320 + x]);
    if (native)
        for (unsigned i = 0; i < sizeof(screens[SCREEN_0]); i++)
            assert(screens[SCREEN_0][i] == 0xa5);
}
static void check_display(void) {
    int top = g_factoryWindowSelected * 32 + 23;
    int bottom = top + 25;
    int left = 71, right = 104;
    for (int y = 16; y < 152; y++) {
        assert(display()[y * 320 + left - 1] == 0x5a);
        assert(display()[y * 320 + right + 1] == 0x5a);
        for (int x = left; x <= right; x++) {
            uint8 expected = s_factoryWindowBackgroundColour;
            if (x >= 72 && x <= 103)
                expected = strip_pixel(g_factoryWindowBase, x - 72, y + 16);
            if (x >= 71 && x <= 104 &&
                ((y == top || y == bottom) ||
                 ((x == 71 || x == 104) && y >= top && y <= bottom)))
                expected = 255;
            assert(display()[y * 320 + x] == expected);
        }
    }
    assert(display()[0] == 0x5a && display()[320 * 200 - 1] == 0x5a);
}
static void click(bool down) {
    Widget widget = {0};
    int oldBase = g_factoryWindowBase;
    int oldSelected = g_factoryWindowSelected;
    animationBase = oldBase;
    animationStep = 0;
    if (down && oldSelected == 3 && oldBase + 4 < g_factoryWindowTotal)
        animationStep = 1;
    if (!down && oldSelected == 0 && oldBase != 0)
        animationStep = -1;
    frames = 0;
    detailsDraws = 0;
#ifdef TOS
    unsigned beforeEncodes = encodes;
    bool needsBuild = !s_factoryScrollPlanarReady;
#endif
    assert(down ? GUI_Production_Down_Click(&widget) : GUI_Production_Up_Click(&widget));
#ifdef TOS
    assert(encodes == beforeEncodes + (native && animationStep != 0 && needsBuild));
#endif
    assert(frames == (animationStep ? (native ? 16u : 32u) : 0u));
    assert((int)g_factoryWindowBase == oldBase + animationStep);
    int expected = oldSelected;
    if (!animationStep) {
        if (down && oldSelected < 3 && oldBase + oldSelected + 1 < g_factoryWindowTotal)
            expected++;
        if (!down && oldSelected > 0) expected--;
    }
    assert(g_factoryWindowSelected == expected);
    assert(detailsDraws == 1);
    if (!animationStep && expected != oldSelected)
        assert(native ? detailsTimeout > 0 : detailsTimeout == 0);
    assert(g_timerTimeout == 0);
    check_source();
    check_display();
}
int main(void) {
#if defined(TOS) && !defined(NO_DIRECT)
    native = true;
#endif
    s_factoryWindowBackgroundColour = 17;
    for (int i = 0; i < 256; i++) s_factoryWindowGraymapTbl[i] = 255 - i;
    for (int item = 0; item < 10; item++) {
        objects[item] = (ObjectInfo){ item % 3 == 1 ? -1 : 1, item };
        g_factoryWindowItems[item].objectInfo = &objects[item];
        g_sprites[item] = spriteData[item];
        for (int y = 0; y < 24; y++)
            for (int x = 0; x < 32; x++)
                spriteData[item][y * 32 + x] =
                    (x == 0 || x == 31 || (x + y + item) % 7 == 0) ? 0 :
                    20 + (item * 13 + x + y * 2) % 200;
    }
    const unsigned totals[] = {1, 4, 5, 9};
    for (unsigned test = 0; test < sizeof(totals) / sizeof(totals[0]); test++) {
        g_factoryWindowTotal = totals[test];
        g_factoryWindowBase = g_factoryWindowSelected = 0;
        active = SCREEN_0;
        memset(screens[SCREEN_0], 0xa5, sizeof(screens[SCREEN_0]));
        memset(screens[SCREEN_1], 0x6b, sizeof(screens[SCREEN_1]));
        memcpy(before, screens[SCREEN_1], sizeof(before));
#ifdef TOS
        if (native) {
            memset(openingPixels, 0x55, sizeof(openingPixels));
            openingIcons = 0;
            GUI_FactoryWindow_DrawInitialIcons(SCREEN_0);
            assert(!mouseHides && openingIcons == (totals[test] < 4 ? totals[test] : 4));
            for (unsigned y = 0; y < SCREEN_HEIGHT; y++) {
                for (unsigned x = 0; x < SCREEN_WIDTH; x++) {
                    unsigned expected = 5;
                    if (y >= 24 && x >= 72 && x < 104) {
                        unsigned slot = (y - 24) / 32, row = (y - 24) % 32;
                        if (slot < openingIcons && row < 24) {
                            uint8 value = spriteData[slot][row * 32 + x - 72];
                            if (value) expected = (objects[slot].available == -1 ?
                                s_factoryWindowGraymapTbl[value] : value) & 15;
                        }
                    }
                    assert(((openingPixels[y * 80 + x / 4] >> (4 * (x % 4))) & 15u) == expected);
                }
            }
            assert(!memcmp(before, screens[SCREEN_1], sizeof(before)));
        } else
#endif
        {
            active = SCREEN_1;
            GUI_FactoryWindow_DrawInitialIcons(SCREEN_1);
            assert(screens[SCREEN_1][24 * 320 + 73] == spriteData[0][1]);
            memcpy(screens[SCREEN_1], before, sizeof(before));
            active = SCREEN_0;
        }
        memset(display(), 0x5a, sizeof(visible));
        for (int y = 16; y < 152; y++)
            memset(display() + y * 320 + 71, s_factoryWindowBackgroundColour, 34);
        animationStep = 0;
        GUI_FactoryWindow_PrepareScrollList();
        GUI_FactoryWindow_PresentScrollFrame(32);
#ifdef TOS
        if (native) {
            unsigned beforeEncodes = encodes;
            GUI_FactoryWindow_PresentScrollFrame(32);
            assert(encodes == beforeEncodes);
            paletteGeneration++;
            GUI_FactoryWindow_PresentScrollFrame(32);
            assert(encodes == beforeEncodes + 1);
            GUI_FactoryWindow_PrepareScrollList();
        }
#endif
        GUI_FactoryWindow_UpdateSelection(true);
        bounceStep = -1;
        frames = 0;
        GUI_FactoryWindow_FailScrollList(bounceStep);
        assert(frames == 12);
        bounceStep = 0;
        check_source();
        check_display();
        for (unsigned i = 0; i < g_factoryWindowTotal + 3u; i++) click(true);
        for (unsigned i = 0; i < g_factoryWindowTotal + 3u; i++) click(false);
        assert(g_factoryWindowBase == 0 && g_factoryWindowSelected == 0);
    }
    return 0;
}
"""
        harness = harness.replace("/* PRODUCTION */", production)
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "factory.c"
            source.write_text(harness)
            compiler = shlex.split(os.environ.get("HOST_CC", "cc"))
            for name, flags in (
                ("factory", []),
                ("factory-tos", ["-DTOS"]),
                ("factory-tos-chunky", ["-DTOS", "-DNO_DIRECT"]),
            ):
                binary = Path(directory) / name
                subprocess.run(
                    compiler + ["-std=c17", "-DGCC_OPTIMIZE_SIZE=", "-O1", "-g", "-Wall", "-Wextra",
                                "-Werror", "-fsanitize=address,undefined",
                                "-fno-pie", "-no-pie"] +
                    flags + [str(source), "-o", str(binary)],
                    check=True,
                )
                subprocess.run([str(binary)], check=True)
