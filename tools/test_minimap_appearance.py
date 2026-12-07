"""Exercise the production minimap classifier/cache with small rendering stubs."""

import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


def function(source, name):
    start = re.search(r"^(?:static (?:inline )?)?(?:bool|void|uint8) " + name + r"\([^;]*?\)\n\{", source, re.M).start()
    return source[start:source.index("\n}", start) + 2]


class MinimapAppearanceTest(unittest.TestCase):
    def test_rendering_and_invalidation(self):
        source = (ROOT / "src/gui/viewport.c").read_text()
        start = source.index("static uint8 s_minimapAppearance[")
        invalidate = function(source, "GUI_Widget_Viewport_InvalidateMinimap")
        end = source.index(invalidate, start) + len(invalidate)
        cache = "#ifdef TOS\n" + source[start:end] + "\n#endif\n"
        patterns = source[source.index("typedef enum MinimapMonoPattern"):
                          source.index("static void Minimap_PaintMono")]
        renderer = patterns + "\n".join(function(source, name) for name in (
            "Minimap_Merge", "Minimap_Put", "Minimap_PaintMono", "Minimap_DrawMonoTile", "Minimap_PrepareOutlineMasks",
            "Minimap_MarkOutlineBand", "Minimap_Publish",
            "GUI_Widget_Viewport_DrawTileInternal", "GUI_Widget_Viewport_DrawTile",
            "GUI_Widget_Viewport_DrawTileForce"))
        renderer = "#ifdef TOS\n" + renderer.replace("static bool GUI_Widget_Viewport_DrawTileInternal",
            "#endif\nstatic bool GUI_Widget_Viewport_DrawTileInternal", 1)
        renderer += "\n#ifdef TOS\n" + "\n".join(function(source, name) for name in (
            "Viewport_RadarPan", "GUI_Widget_Viewport_CaptureMinimapRim", "Minimap_Rim", "Minimap_Rebuild", "Minimap_UpdatePalette",
            "GUI_Widget_Viewport_SetMinimapOutline", "GUI_Widget_Viewport_RefreshMinimapPalette",
            "GUI_Widget_Viewport_RepublishMinimap", "GUI_Widget_Viewport_MinimapLayoutChanged",
            "GUI_Widget_Viewport_ShowMinimap")) + "\n#endif\n"
        bits = "\n".join(re.findall(
            r"^#define BitArray_(?:Test|Set|Clear)\(.*$",
            (ROOT / "src/tools.h").read_text(), re.M))
        video = (ROOT / "src/video/video_atari.c").read_text()
        writer = "\n".join(function(video, name) for name in (
            "Video_Atari_MonoWhiteIsOne", "Video_Atari_CopyRadarWords",
            "Video_Atari_PublishRadarRows",
            "Video_Atari_MergePlanarRows"))
        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#define lengthof(a) (sizeof(a) / sizeof((a)[0]))
typedef uint8_t uint8;
typedef uint16_t uint16;
typedef int16_t int16;
typedef uint32_t uint32;
#include "src/viewport_layout.h"
#ifdef TOS
uint16 g_viewportColumns = VIEWPORT_CLASSIC_COLUMNS;
#endif
#define SCREEN_0 0
#define SCREEN_1 1
#define SCREEN_ACTIVE 2
#define SCREEN_WIDTH 320
#define DRAWSPRITE_FLAG_WIDGETPOS 1
#define UNIT_SANDWORM 3
#define LST_NORMAL_SAND 0
#define LST_ENTIRELY_DUNE 2
#define LST_PARTIAL_DUNE 3
#define LST_ENTIRELY_MOUNTAIN 6
#define LST_SPICE 8
#define LST_THICK_SPICE 9
#define LST_STRUCTURE 12
#define Tile_GetPackedX(p) ((p) & 63)
#define Tile_GetPackedY(p) ((p) >> 6)
#define min(a,b) ((a) < (b) ? (a) : (b))
#define max(a,b) ((a) > (b) ? (a) : (b))
typedef struct { struct { uint16 type, houseID; } o; } Unit;
typedef struct { struct { uint16 houseID; } o; } Structure;
typedef struct {
    bool isUnveiled, hasUnit, hasStructure;
    uint16 houseID, type;
} Tile;
static Tile g_map[4096];
static uint8 g_displayedMinimap[512];
static struct { uint16 mapScale; } g_scenario;
typedef struct { uint16 minX, minY, sizeX, sizeY; } MapInfo;
static MapInfo g_mapInfos[3] = {{0, 0, 62, 62}, {0, 0, 32, 32}, {0, 0, 21, 21}};
static struct { struct { bool radarActivated; } flags; } house, *g_playerHouse = &house;
static uint16 g_playerHouseID;
static bool g_debugScenario, direct = true, iconsReady = true;
static struct { uint16 spriteID, radarColour; } g_table_landscapeInfo[] = {
    {40, 88}, {44, 0xffff}, [LST_ENTIRELY_MOUNTAIN] = {48, 12}
};
static struct { uint16 minimapColor; } g_table_houseInfo[] = {
    {144}, {160}, {176}, {192}, {208}, {224}
};
static Unit unit;
static Structure structure;
static uint8 spriteBytes[512], *g_sprites[512], screens[2][64000];
static unsigned writes;
static int active = SCREEN_1;
bool Tile_IsOutOfMap(uint16 p) { return p >= 4096; }
bool Map_IsValidPosition(uint16 p) {
    return Tile_GetPackedX(p) < 20 && Tile_GetPackedY(p) < 20;
}
uint16 Map_GetLandscapeType(uint16 p) { return g_map[p].type; }
Unit *Unit_Get_ByPackedTile(uint16 p) { return g_map[p].hasUnit ? &unit : 0; }
uint16 Unit_GetHouseID(Unit *u) { return u->o.houseID; }
Structure *Structure_Get_ByPackedTile(uint16 p) {
    return g_map[p].hasStructure ? &structure : 0;
}
bool Video_Atari_CursorDirect(void) { return direct; }
void GFX_PutPixel(uint16 x, uint16 y, uint8 c) {
    assert(x < 320 && y < 200);
    screens[active][y * 320 + x] = c;
    writes++;
}
void icon(uint16 id, uint16 x, uint16 y) {
    unsigned r, c, size = g_scenario.mapScale + 1;
    for (r = 0; r < size; r++)
        for (c = 0; c < size; c++)
            GFX_PutPixel(256 + x + c, 136 + y + r, id);
}
#ifdef TOS
static bool mono, s_monoWhiteIsOne = true;
static uint16 generation, g_minimapPosition, g_viewportPosition;
static uint8 changedColour, changedPen;
static unsigned classifications;
static bool Video_Atari_Mono(void) { return mono; }
static uint8 Video_Atari_GetPalettePen(uint8 c) { return c == changedColour ? changedPen : c & 15; }
static uint16 Video_Atari_GetPaletteGeneration(void) { return generation; }
static void Video_Atari_MonoMaskWords(uint16 mask, uint16 words[4]) {
    unsigned b;
    words[0] = words[1] = 0;
    for (b = 0; b < 16; b++)
        if (mask & (0x8000u >> b)) words[b / 8] |= 0xc000u >> (2 * (b & 7));
    words[2] = words[0]; words[3] = words[1];
}
static uint16 shown[64][16];
static uint16 frame[200][80];
static void Video_Atari_CopyPlanar(uint16 *dst, uint16 ds, uint16 dx, uint16 dy,
    const uint16 *src, uint16 ss, uint16 x, uint16 y, uint16 w, uint16 h) {
    assert(!dx && !dy && ds == 16 && ss == 80 && x == 256 && y == 136 && w == 64 && h == 64);
    for (unsigned r = 0; r < h; r++) {
        memcpy(dst + r * ds, src + (y + r) * ss + (mono ? 32 : 64), mono ? 16 : 32);
        if (mono) memcpy(dst + r * ds + 8, src + (y + r) * ss + 72, 16);
    }
}
static unsigned presentations, groups, lastY;
typedef struct VideoAtariRadarMask { uint16 keep[16], set[16]; } VideoAtariRadarMask;
#define ST_PLANAR_LINE_BYTES 160
static uint8 *Video_Atari_PlanarBase(void) { return (uint8 *)frame; }
static void Video_Atari_DisplayListFlush(void) {}
static void Video_Atari_RestoreTileCursor(void) {}
static bool Video_Atari_CursorRectOverlap(uint8 *base, uint16 first, uint16 end, uint16 y, uint16 height) {
    (void)base; (void)first; (void)end; (void)y; (void)height;
    return false;
}
static void Video_Atari_CursorEraseFull(void) { assert(false); }
static void GFX_Screen_ClearDirtyRect(unsigned x, unsigned y, unsigned right, unsigned bottom) {
    assert(x == 256 && right == 320 && y >= 136 && bottom <= 200);
}
static void Video_Atari_PlanarFinishRun(uint8 *base, uint16 x, uint16 y, uint16 width, uint16 height) {
    unsigned row;
    assert(base == (uint8 *)frame && x == 256 && width == 64 && y >= 136 && y + height <= 200);
    for (row = 0; row < height; row++) {
        memcpy(shown[y - 136 + row], &frame[y + row][mono ? 32 : 64], (mono ? 8 : 16) * 2);
        if (mono) memcpy(shown[y - 136 + row] + 8, &frame[y + row][72], 8 * 2);
    }
    presentations++;
    groups += width / 16 * height;
    lastY = y - 136;
}
/* WRITER */
static const uint8 *GUI_GetMinimapIcon(uint16 id, uint16 *size, uint16 *mask) {
    static uint8 pixels[9];
    if (!iconsReady) return 0;
    classifications++;
    *size = g_scenario.mapScale + 1;
    *mask = (1u << (*size * *size)) - 1;
    memset(pixels, id, sizeof(pixels));
    return pixels;
}
#endif
#define GUI_SPRITE_COLOUR_EMBEDDED 0xfe
void GUI_DrawSprite(int screen, uint8 *sprite, uint16 id, uint8 house, uint16 x, uint16 y, int w, int f) {
    (void)screen; (void)id; (void)house; (void)w; (void)f;
    icon(*sprite, x, y);
}
/* BITS */
/* CACHE */
/* RENDERER */
#ifdef TOS
static uint8 pen_at(const uint16 *row, unsigned x) {
    unsigned p, value = 0;
    for (p = 0; p < 4; p++)
        if (row[(x / 16) * 4 + p] & (0x8000u >> (x & 15))) value |= 1u << p;
    return value;
}
static void check_rim(void) {
    for (unsigned mode = 0; mode < 2; mode++) {
        for (unsigned scale = 0; scale < 3; scale++) {
            unsigned width = g_mapInfos[scale].sizeX * (scale + 1);
            mono = mode;
            g_scenario.mapScale = scale;
            memset(frame, 0xff, sizeof(frame));
            GUI_Widget_Viewport_CaptureMinimapRim(frame[0]);
            memset(frame, 0, sizeof(frame)); /* Borrowed page has been reused. */
            Minimap_Rebuild();
            for (unsigned y = 0; y < 64; y++) {
                for (unsigned x = 0; x < 64; x++) {
                    if (x < width && y < width) continue;
                    if (mono) {
                        unsigned shift = 14 - 2 * (x & 7);
                        assert(((s_minimapPlanar[y][x / 8] >> shift) & 3) == 3);
                        assert(((s_minimapPlanar[y][8 + x / 8] >> shift) & 3) == 3);
                    } else {
                        assert(pen_at(s_minimapPlanar[y], x) == 15);
                    }
                }
            }
        }
    }
    s_minimapRimReady = false;
    mono = false;
}
static void check_shifted_outline(void) {
    GUI_Widget_Viewport_InvalidateMinimap();
    memset(s_minimapPlanar, 0, sizeof(s_minimapPlanar));
    g_scenario.mapScale = 1;
    s_minimapOutline = 17; /* x = 34, right edge exactly at 63. */
    Minimap_MarkOutlineBand(17, 17);
    Minimap_Publish();
    assert(pen_at(shown[0], 33) == 0 && pen_at(shown[0], 34) == 15);
    assert(pen_at(shown[0], 48) == 15 && pen_at(shown[1], 48) == 0);
    assert(pen_at(shown[1], 62) == 0 && pen_at(shown[1], 63) == 15);

    GUI_Widget_Viewport_InvalidateMinimap();
    g_scenario.mapScale = 2;
    s_minimapOutline = 19; /* A loaded position can put the right side offscreen. */
    Minimap_MarkOutlineBand(19, 19);
    Minimap_Publish();
    assert(pen_at(shown[0], 63) == 15 && pen_at(shown[1], 63) == 0);
    assert(pen_at(shown[1], 57) == 15);
    Minimap_MarkOutlineBand(19, 6);
    s_minimapOutline = 6;
    Minimap_Publish();
    assert(pen_at(shown[1], 57) == 0);
    assert(pen_at(shown[1], 18) == 15 && pen_at(shown[1], 62) == 15);
    g_scenario.mapScale = 0;
}
static void check_solid_mono_outline(void) {
    unsigned polarity, half, row;
    mono = true;
    changedColour = 15; changedPen = 0; /* The outline must ignore the palette. */
    for (polarity = 0; polarity < 2; polarity++) {
        s_monoWhiteIsOne = polarity;
        GUI_Widget_Viewport_InvalidateMinimap();
        memset(s_minimapPlanar, polarity ? 0 : 0xff, sizeof(s_minimapPlanar));
        s_minimapOutline = 7; /* A 15-pixel outline crosses physical word boundaries. */
        Minimap_MarkOutlineBand(7, 7);
        Minimap_Publish();
        for (row = 0; row < 2; row++) {
            for (half = 0; half <= 8; half += 8) {
                uint16 bits = shown[row][half + 1]; /* Logical pixels 8..15. */
                assert(bits == ((row == 0) == polarity ? 0xffff : 0));
                bits = shown[row][half];
                assert((bits & 3) == (polarity ? 3 : 0)); /* The left side. */
                assert((bits & 12) == (polarity ? 0 : 12)); /* Background. */
            }
        }
    }
    changedColour = 0;
    mono = false;
}
static void check_layout_switch(void) {
    GUI_Widget_Viewport_InvalidateMinimap();
    g_scenario.mapScale = 0;
    memset(s_minimapPlanar, 0, sizeof(s_minimapPlanar));
    s_minimapReady = true;
    s_minimapPalette = generation;
    g_viewportPosition = g_minimapPosition = 3;
    s_minimapOutline = 3;
    Minimap_MarkOutlineBand(3, 3);
    Minimap_Publish();
    assert(pen_at(shown[1], 17) == 15 && pen_at(shown[1], 22) == 0);

    g_viewportColumns = VIEWPORT_MAX_COLUMNS;
    GUI_Widget_Viewport_MinimapLayoutChanged();
    assert(pen_at(shown[1], 17) == 0 && pen_at(shown[1], 22) == 15);
    s_radarCursorX = 30;
    s_radarCursorY = 20;
    s_radarCursorSize = 1;
    s_minimapDirty[20] = true;
    Minimap_Publish();
    assert(pen_at(shown[20], 30) == 15);

    g_viewportColumns = VIEWPORT_CLASSIC_COLUMNS;
    GUI_Widget_Viewport_MinimapLayoutChanged();
    assert(pen_at(shown[1], 17) == 15 && pen_at(shown[1], 22) == 0);
    assert(pen_at(shown[20], 30) == 0);
}
static void check_radar_gestures(void) {
    assert(!Viewport_RadarPan(0x10, true, true, false));
    assert(s_radarMode == RADAR_ARMED);
    assert(!Viewport_RadarPan(0x20, true, true, false));
    assert(!Viewport_RadarPan(0x40, true, true, false));
    assert(!Viewport_RadarPan(0x01, true, true, false));
    assert(s_radarMode == RADAR_ARMED);
    assert(Viewport_RadarPan(0x10, true, true, false));
    assert(Viewport_RadarPan(0x20, true, true, false));
    assert(!Viewport_RadarPan(0x40, true, true, false));
    assert(!Viewport_RadarPan(0x00, true, false, false));
    assert(s_radarMode == RADAR_UNARMED);
    assert(!Viewport_RadarPan(0x10, true, true, true));
    assert(s_radarMode == RADAR_UNARMED);
    assert(Viewport_RadarPan(0x10, false, true, false));
    assert(Viewport_RadarPan(0x20, false, true, false));
    assert(!Viewport_RadarPan(0x01, false, true, false));
}
static void check_paint(void) {
    unsigned backend;
    for (backend = 0; backend < 2; backend++) {
        mono = backend;
        GUI_Widget_Viewport_InvalidateMinimap();
        memset(shown, 0, sizeof(shown));
        memset(s_minimapPlanar, 0, sizeof(s_minimapPlanar));
        s_minimapOutline = 0;
        Minimap_MarkOutlineBand(0, 0);
        Minimap_Publish();
        if (mono) Minimap_PaintMono(0, 0, 1, MINIMAP_MONO_OBJECT);
        else Minimap_Put(0, 0, 0); /* Edit under the outline. */
        presentations = groups = 0;
        Minimap_Publish();
        assert(presentations == 1 && groups == 4);
        assert(mono ? (shown[0][0] & 0xc000) == 0xc000 : pen_at(shown[0], 0) == 15);
        Minimap_MarkOutlineBand(0, 0xffff);
        s_minimapOutline = 0xffff;
        Minimap_Publish();
        assert(mono ? (shown[0][0] & 0xc000) == 0 : pen_at(shown[0], 0) == 0);
        presentations = groups = 0;
        if (mono) Minimap_PaintMono(15, 3, 2, MINIMAP_MONO_SAND);
        else {
            Minimap_Put(15, 3, 7);
            Minimap_Put(16, 3, 7);
        }
        Minimap_Publish();
        assert(presentations == 1 && groups == (mono ? 8 : 4));
        assert(mono ? (shown[3][1] & 3) == 3 && (shown[3][2] & 0xc000) == 0xc000 :
               pen_at(shown[3], 15) == 7 && pen_at(shown[3], 16) == 7);
    }
    mono = false;
}
static void check_mono_tiles(void) {
    const uint16 p = 5;
    const uint8 top[] = {3, 1, 2, 0, 0}, bottom[] = {3, 3, 1, 1, 0};
    mono = true;
    for (unsigned polarity = 0; polarity < 2; polarity++) {
        s_monoWhiteIsOne = polarity;
        for (unsigned size = 1; size <= 3; size++) {
            unsigned x = 5 * size; /* At 3x, the tile spans a 16-pixel group boundary. */
            g_scenario.mapScale = size - 1;
            GUI_Widget_Viewport_InvalidateMinimap();
            memset(s_minimapPlanar, 0x96, sizeof(s_minimapPlanar));
            memset(&g_map[p], 0, sizeof(g_map[p]));
            g_playerHouse->flags.radarActivated = true;
            for (unsigned pattern = 0; pattern < 5; pattern++) {
                g_map[p].type = pattern == 1 ? LST_SPICE : pattern == 2 ? LST_ENTIRELY_MOUNTAIN : LST_NORMAL_SAND;
                g_map[p].isUnveiled = pattern != 3;
                g_map[p].hasUnit = pattern == 4;
                assert(GUI_Widget_Viewport_DrawTile(p));
                assert(!GUI_Widget_Viewport_DrawTile(p));
                for (unsigned y = 0; y < size; y++) {
                    for (unsigned i = x; i < x + size; i++) {
                        unsigned shift = 14 - 2 * (i & 7), invert = polarity ? 0 : 3;
                        assert(((s_minimapPlanar[y][i / 8] >> shift) & 3) == (top[pattern] ^ invert));
                        assert(((s_minimapPlanar[y][8 + i / 8] >> shift) & 3) == (bottom[pattern] ^ invert));
                    }
                }
                unsigned shift = 14 - 2 * ((x - 1) & 7);
                assert(((s_minimapPlanar[0][(x - 1) / 8] >> shift) & 3) == ((0x9696u >> shift) & 3));
            }
            unit.o.type = UNIT_SANDWORM;
            assert(!GUI_Widget_Viewport_DrawTile(p));
            g_map[p].hasUnit = false;
            g_map[p].type = LST_STRUCTURE;
            assert(!GUI_Widget_Viewport_DrawTile(p));
            g_map[p].isUnveiled = false;
            g_map[p].hasStructure = true;
            structure.o.houseID = g_playerHouseID;
            assert(!GUI_Widget_Viewport_DrawTile(p));
            structure.o.houseID = g_playerHouseID + 1;
            assert(GUI_Widget_Viewport_DrawTile(p));
        }
    }
    mono = false;
    memset(g_map, 0, sizeof(g_map));
}
static void check_color_publication(void) {
    GUI_Widget_Viewport_InvalidateMinimap();
    g_scenario.mapScale = 1;
    g_minimapPosition = 3 * 64 + 3;
    GUI_Widget_Viewport_ShowMinimap();
    presentations = classifications = 0;
    GUI_Widget_Viewport_ShowMinimap(); /* Factory return with resident radar. */
    assert(presentations == 1 && classifications == 0);
    {
        uint8 background = pen_at(s_minimapPlanar[6], 6);
        presentations = groups = 0;
        GUI_Widget_Viewport_SetMinimapOutline(g_minimapPosition + 1);
        assert(presentations == 1 && groups == 20 * 4 && lastY == 6);
        assert(pen_at(shown[6], 6) == background && pen_at(shown[6], 8) == 15);
    }
    Minimap_Put(0, 40, 7); /* A sparse tile update outside the scrolling band. */
    presentations = groups = 0;
    GUI_Widget_Viewport_SetMinimapOutline(g_minimapPosition + 1 + 64);
    assert(presentations == 2 && groups == 22 * 4 + 4);
    assert(pen_at(shown[6], 8) == pen_at(s_minimapPlanar[6], 8));
    assert(pen_at(shown[8], 8) == 15 && pen_at(shown[40], 0) == 7);
    generation++;
    changedColour = 255; changedPen = 4;
    GUI_Widget_Viewport_RefreshMinimapPalette();
    assert(classifications == 0);
    generation++;
    changedColour = 48; changedPen = 2;
    GUI_Widget_Viewport_RefreshMinimapPalette();
    assert(classifications > 0 && pen_at(shown[0], 0) == 2);
    changedPen = changedColour = 0;
}
#endif
static bool expectSkip(void) {
#ifdef TOS
    return true;
#else
    return false;
#endif
}
static void reset(void) {
    memset(g_map, 0, sizeof(g_map));
    memset(g_displayedMinimap, 0, sizeof(g_displayedMinimap));
    g_scenario.mapScale = 0;
    active = SCREEN_1;
    direct = iconsReady = true;
    g_playerHouse->flags.radarActivated = false;
    g_debugScenario = false;
    writes = 0;
#ifdef TOS
    GUI_Widget_Viewport_InvalidateMinimap();
#endif
}
static void repeated(uint16 p) {
    unsigned before = writes;
    assert(GUI_Widget_Viewport_DrawTile(p) == !expectSkip());
    if (expectSkip()) assert(writes == before);
}
int main(void) {
    const uint16 p = 3 * 64 + 3;
    unsigned scale, i;
    for (i = 0; i < 512; i++) {
        spriteBytes[i] = i;
        g_sprites[i] = &spriteBytes[i];
    }
#ifdef TOS
    check_paint();
    check_color_publication();
    check_shifted_outline();
    check_layout_switch();
    check_radar_gestures();
    check_solid_mono_outline();
    check_rim();
    check_mono_tiles();
#endif
    for (scale = 0; scale < 3; scale++) {
        reset();
        g_scenario.mapScale = scale;
        assert(GUI_Widget_Viewport_DrawTile(p));
        repeated(p);
        /* A concealed moving unit does not change the hidden icon. */
        g_map[p].isUnveiled = g_map[p].hasUnit = true;
        unit.o.houseID = 1; unit.o.type = 0;
        repeated(p);
        g_playerHouse->flags.radarActivated = true;
        assert(GUI_Widget_Viewport_DrawTile(p));
        repeated(p);
        unit.o.houseID = 2;
        assert(GUI_Widget_Viewport_DrawTile(p));
        repeated(p);
        unit.o.type = UNIT_SANDWORM;
        assert(GUI_Widget_Viewport_DrawTile(p));
        if (scale == 0) {
#ifdef TOS
            assert(pen_at(s_minimapPlanar[3], 3) == 15);
#else
            assert(screens[SCREEN_1][139 * 320 + 259] == 255);
#endif
        }
        repeated(p); /* Includes opaque logical colour 255 at scale 0. */
        g_map[p].hasUnit = false;
        assert(GUI_Widget_Viewport_DrawTile(p));
        repeated(p);
        g_map[p].type = 1; g_map[p].houseID = 1;
        assert(GUI_Widget_Viewport_DrawTile(p));
        repeated(p);
        g_playerHouse->flags.radarActivated = false;
        g_map[p].hasStructure = true; structure.o.houseID = g_playerHouseID;
        assert(GUI_Widget_Viewport_DrawTile(p));
        repeated(p);
        structure.o.houseID = 1;
        assert(GUI_Widget_Viewport_DrawTile(p));
        repeated(p);
        g_debugScenario = true;
        assert(GUI_Widget_Viewport_DrawTile(p));
        repeated(p);
        /* The outline can overwrite an otherwise unchanged icon. */
        BitArray_Set(g_displayedMinimap, p);
        assert(!GUI_Widget_Viewport_DrawTile(p));
        BitArray_Clear(g_displayedMinimap, p);
        i = writes;
        assert(GUI_Widget_Viewport_DrawTileForce(p));
        assert(writes == i || !expectSkip());
        repeated(p);
#ifdef TOS
        GUI_Widget_Viewport_InvalidateMinimap();
        assert(GUI_Widget_Viewport_DrawTile(p));
        repeated(p);
#endif
        active = SCREEN_0;
#ifdef TOS
        repeated(p);
#else
        assert(GUI_Widget_Viewport_DrawTile(p));
        assert(GUI_Widget_Viewport_DrawTile(p));
#endif
        active = SCREEN_1;
        repeated(p);
    }
    reset();
    assert(GUI_Widget_Viewport_DrawTile(p));
    g_scenario.mapScale = 1;
    assert(GUI_Widget_Viewport_DrawTile(p));
    repeated(p);
    g_scenario.mapScale = 0;
    assert(GUI_Widget_Viewport_DrawTile(p));
    repeated(p);
    reset();
    direct = false;
    assert(GUI_Widget_Viewport_DrawTile(p));
    assert(GUI_Widget_Viewport_DrawTile(p));
    reset();
    g_scenario.mapScale = 1; iconsReady = false;
#ifdef TOS
    assert(!GUI_Widget_Viewport_DrawTile(p));
#else
    assert(GUI_Widget_Viewport_DrawTile(p));
    repeated(p);
#endif
    assert(!GUI_Widget_Viewport_DrawTile(4096));
    assert(!GUI_Widget_Viewport_DrawTile(63));
    reset();
    g_map[p].isUnveiled = g_playerHouse->flags.radarActivated = true;
    g_table_landscapeInfo[0].radarColour = 0;
    assert(GUI_Widget_Viewport_DrawTile(p));
#ifdef TOS
    assert(pen_at(s_minimapPlanar[3], 3) == 0);
#else
    assert(screens[SCREEN_1][139 * 320 + 259] == 0);
#endif
    repeated(p);
    reset();
    g_scenario.mapScale = 1;
    g_map[p].isUnveiled = g_playerHouse->flags.radarActivated = true;
    assert(GUI_Widget_Viewport_DrawTile(p));
    g_table_landscapeInfo[0].spriteID = 300;
    assert(GUI_Widget_Viewport_DrawTile(p));
    assert(GUI_Widget_Viewport_DrawTile(p));
    g_table_landscapeInfo[0].spriteID = 40;
    assert(GUI_Widget_Viewport_DrawTile(p));
    repeated(p);
    return 0;
}
"""
        harness = harness.replace("/* BITS */", bits).replace("/* CACHE */", cache)
        harness = harness.replace("/* WRITER */", writer).replace("/* RENDERER */", renderer)
        with tempfile.TemporaryDirectory(prefix="minimap-appearance-") as directory:
            test = Path(directory) / "test.c"
            test.write_text(harness)
            compiler = shlex.split(os.environ.get("CC", "cc"))
            for tos in (False, True):
                with self.subTest(tos=tos):
                    binary = Path(directory) / ("atari" if tos else "generic")
                    subprocess.run([*compiler, "-std=c99", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT),
                                    *(["-DTOS"] if tos else []),
                                    str(test), "-o", str(binary)], check=True)
                    subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
