"""Exercise resident projectile/impact construction, lookup and cache lifetime."""

import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

from tools.test_unit_smoke_damage import run_harness
from tools.test_viewport_sprite_cache import function, inactive_display_list, rocket_directions


ROOT = Path(__file__).resolve().parents[1]


class ViewportProjectileTest(unittest.TestCase):
    def harness(self):
        gui = (ROOT / "src/gui/gui.c").read_text()
        viewport = (ROOT / "src/gui/viewport.c").read_text()
        video = (ROOT / "src/video/video_atari.c").read_text()
        mask_type = gui[gui.index("typedef struct ViewportSpriteMask {"):
                        gui.index("enum { VIEWPORT_PLANAR_SPRITES")]
        cache = gui[gui.index("enum { VIEWPORT_PLANAR_SPRITES"):
                    gui.index("\nvoid GUI_FreeViewportSpriteCache")]
        directions = rocket_directions(viewport)
        cached = function(gui, "GUI_ViewportPlanarSprite")
        admission = cached[:cached.index("\tif (outline) key->main")].replace(
            "\tif (blitter) {\n\t\tGUI_ViewportBuildCompositeKeyBlitter",
            "\tif (key != &temporary) temporary = *key;\n\tkey = &temporary;\n"
            "\tif (blitter) {\n\t\tGUI_ViewportBuildCompositeKeyBlitter", 1) + """
    (void)entry; (void)position; (void)palette; (void)centreX; (void)centreY;
    compositeX = x;
    compositeKey = key->main;
    fallthroughs++;
    return;
""" + cached[cached.index("\npresent:"):]
        functions = inactive_display_list() + "\n".join(function(gui, name) for name in (
            "GUI_FreeViewportSpriteCache", "GUI_ViewportSpriteMaskSlot",
            "GUI_InitViewportSpriteMasks", "GUI_InitViewportSpriteCache", "GUI_ViewportDecodeLayer",
            "GUI_ViewportPrepareLayer",
            "GUI_ViewportResidentSpriteID", "GUI_InitViewportResidentSprites",
            "GUI_ViewportCpuRocketBounds", "GUI_CompileViewportCpuBullets",
            "GUI_InitViewportCpuResidents", "GUI_ViewportSubmitCpuBullet",
            "GUI_ReserveViewportEffects",
            "GUI_ViewportResidentSprite", "GUI_ViewportComposeResidentSmoke", "GUI_SetViewportPlanar",
            "GUI_ViewportBuildCompositeKey", "GUI_ViewportBuildCompositeKeyCPU",
            "GUI_ViewportBuildCompositeKeyBlitter",
        ))
        compile_code = function(video, "Video_Atari_CompileSpriteBlitCode").replace(
            "\n{", "\n{\n    compiles++;", 1)
        production_video = "\n".join(function(video, name) for name in (
            "Video_Atari_DisplayMoveLong", "Video_Atari_DisplayGeometry",
            "Video_Atari_BuildSpriteBlitPlan", "Video_Atari_BuildSpriteBlitPlans",
            "Video_Atari_BuildSpriteBlitGeometry",
            "Video_Atari_BuildSpriteBlitRecipe", "Video_Atari_CompileSpriteBlit",
            "Video_Atari_ExpandSpriteMasks", "Video_Atari_PlanarMergePlain",
            "Video_Atari_ComposePlanarSprite", "Video_Atari_ComposePlanarSpriteClipped",
            "Video_Atari_CompileCpuBullet",
        )) + "\n" + compile_code
        harness = r"""
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <stdarg.h>
#include <string.h>
#include "types.h"
#include "src/os/common.h"
#include "src/os/endian.h"
#include "src/gui/gui.h"
#include "src/gui/viewport_key.h"
#include "src/gui/widget.h"
#include "src/video/video.h"
#include "src/video/atari_mono.c"
#include "src/house.h"
#define min(a,b) ((a) < (b) ? (a) : (b))
#define max(a,b) ((a) > (b) ? (a) : (b))
#define UNIT_INDEX_MAX 1
#define Unit_Get_ByIndex(i) (i)
#define Unit_InvalidateSpriteAppearance(unit) ((void)(unit))
#define GUI_Sidebar_Free() ((void)0)
#define GFX_Screen_SetViewportPlanar(active) ((void)(active))
#define ST_PLANAR_LINE_BYTES 160
bool g_videoAtariMono;
uint16 g_viewportColumns = VIEWPORT_CLASSIC_COLUMNS;
#define Video_Atari_UnitOutlineEnabled() false
#define Debug(...) ((void)0)
uint16 endian_bswap16(uint16 value) { return (value >> 8) | (value << 8); }
static uint8 images[355][10 + 32 * 32], *sprites[355];
uint8 **g_sprites = sprites;
WidgetProperties g_widgetProperties[22];
bool g_videoViewportBlitter;
static bool s_blitterTileSetup, s_blitterDestinationWord;
static struct { void *pixels; } s_creditsCaptionPlanar;
uint8 *g_paletteMapping2;
static uint16 g_blinkEffect;
static unsigned allocations, encodes, compiles, fallthroughs, published, bulletTries, cpuSubmits;
static int16 capturedX, capturedY, compositeX, requestX = 15;
static uint32 compositeKey;
static size_t residentBytes;
static bool paletteReady, failAllocation;
static const ViewportPlanarImage *captured; /* forward replaced below */
/* MASKS */
/* CACHE */
static const uint16 s_blitterLeftMasks[16] = {
    0xffff,0x7fff,0x3fff,0x1fff,0xfff,0x7ff,0x3ff,0x1ff,
    0xff,0x7f,0x3f,0x1f,0xf,7,3,1};
static const uint16 s_blitterRightMasks[16] = {
    0xffff,0x8000,0xc000,0xe000,0xf000,0xf800,0xfc00,0xfe00,
    0xff00,0xff80,0xffc0,0xffe0,0xfff0,0xfff8,0xfffc,0xfffe};
bool Video_Atari_CursorDirect(void) { return true; }
static void Error(const char *format, ...) {
    va_list ap; va_start(ap, format); vfprintf(stderr, format, ap); va_end(ap);
}
static void *test_malloc(size_t bytes) {
    allocations++;
    if (s_viewportSpriteReady) {
        if (g_videoViewportBlitter ? s_viewportResidentStorage == NULL :
            s_viewportCpuResidentStorage == NULL) residentBytes = bytes;
        if (failAllocation) return NULL;
    }
    return malloc(bytes);
}
static void *test_calloc(size_t count, size_t bytes) {
    allocations++;
    return calloc(count, bytes);
}
#define malloc test_malloc
#define calloc test_calloc
static void GUI_DrawSpriteMask(uint8 *dst, uint16 stride, uint16 height,
                               const uint8 *sprite, int16 x, int16 y, int flags, ...) {
    unsigned width = READ_LE_UINT16(sprite + 3);
    const uint8 *mapping = NULL;
    assert(!x && !y && height == sprite[2]);
    if (flags & DRAWSPRITE_FLAG_REMAP) {
        va_list ap; va_start(ap, flags);
        mapping = va_arg(ap, const uint8 *);
        assert(va_arg(ap, int) == 1); va_end(ap);
    }
    for (unsigned row = 0; row < height; row++)
    for (unsigned col = 0; col < width; col++) {
        unsigned sx = flags & 1 ? width - 1 - col : col;
        unsigned sy = flags & 2 ? height - 1 - row : row;
        unsigned colour = sprite[10 + sy * width + sx];
        if (colour != 255) dst[row * stride + col] = mapping ? mapping[colour] : colour;
    }
}
static void GUI_ViewportEncodePlanar(const uint8 *src, uint16 *pixels, uint16 width,
                                      uint16 sourceWidth, uint16 height, int flags, bool unitContrast) {
    (void)sourceWidth; (void)flags; (void)unitContrast;
    assert(paletteReady && !((uintptr_t)src & 1));
    encodes++;
    memset(pixels, 0, width * height / 2);
    for (unsigned y = 0; y < height; y++) for (unsigned x = 0; x < width; x++) {
        unsigned pen = (src[y * width + x] + 5) & 15;
        unsigned group = y * (width / 16) + x / 16;
        if (g_videoAtariMono) {
            unsigned cell = x * 2, word = y * (width / 4) + cell / 16;
            pixels[word] |= (pen & 3) << (14 - (cell & 15));
            pixels[word + width / 8] |= (pen >> 2) << (14 - (cell & 15));
            continue;
        }
        for (unsigned plane = 0; plane < 4; plane++)
            if (pen & (1u << plane)) pixels[group * 4 + plane] |= 0x8000u >> (x & 15);
    }
}
static void GUI_ViewportSubmitBlitterSprite(const ViewportPlanarImage *image, int16 a, int16 b,
                                             int16 c, int16 d, int16 e, int16 f) {
    (void)image; (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; assert(false);
}
static void GUI_ViewportSubmitCpuSprite(const ViewportPlanarImage *image, int16 a, int16 b,
                                        int16 c, int16 d, int16 e, int16 f) {
    (void)image; (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; cpuSubmits++;
}
static bool allowCompiled;
bool Video_Atari_TryPresentCpuBullet(const uint16 *code, uint16 x, uint16 y, uint16 w, uint16 h) {
    assert(code && x == 16 && y == 50 && w == 16 && h == 3);
    bulletTries++;
    return allowCompiled;
}
/* VIDEO */
/* DIRECTIONS */
/* FLIPS */
/* FUNCTIONS */
static void GUI_ViewportPresentPlanarSprite(const ViewportPlanarImage *image,
                                           int16 x, int16 y, uint16 highlight) {
    assert(!highlight);
    assert(image->submit == GUI_ViewportSubmitCpuBullet ||
        image->submit == (g_videoViewportBlitter ?
        GUI_ViewportSubmitBlitterSprite : GUI_ViewportSubmitCpuSprite));
    captured = image; capturedX = x; capturedY = y; published++;
}
/* ADMISSION */
static void request(unsigned id, int flags, const GUI_SpriteLayers *layers, ViewportCompositeKey *key, ...) {
    va_list ap; va_start(ap, key);
    GUI_ViewportPlanarSprite(sprites[id], id, GUI_SPRITE_COLOUR_EMBEDDED,
        requestX, 50, flags, &ap, layers, key);
    va_end(ap);
}
static void shapes(void) {
    memset(sprites, 0, sizeof(sprites));
    for (unsigned slot = 0; slot < VIEWPORT_RESIDENT_WITH_UNIT_SMOKE; slot++) {
        unsigned id = GUI_ViewportResidentSpriteID(slot);
        unsigned size = slot < 2 ? slot + 3 : id < 268 ? 16 : 8;
        uint8 *sprite = sprites[id] = images[id];
        memset(sprite, 0, sizeof(images[id]));
        sprite[0] = 2; sprite[2] = size; sprite[3] = size;
        for (unsigned y = 0; y < size; y++) for (unsigned x = 0; x < size; x++)
            sprite[10 + y * size + x] = id == 270 || x == size - 1 ||
                (id >= 258 && id <= 277 && x < 2) ||
                (size > 4 && y < 2) ? 255 : (x * 3 + y) & 15;
    }
}
int main(int argc, char **argv) {
    (void)argv;
    shapes();
    GUI_InitViewportSpriteCache();
    assert(allocations == 4 && !s_viewportResidentsReady);
    g_videoViewportBlitter = argc <= 1 || strcmp(argv[1], "cpu-fail");
    failAllocation = argc > 1;
    GUI_ReserveViewportEffects();
    assert(allocations == 6 && encodes == 0 && compiles == 0);
    assert(s_viewportResidentStorage && s_viewportCpuResidentStorage);
    assert(!s_viewportResidentsReady && !s_viewportPlanar && !s_viewportCpuBulletStorage);
    GUI_ReserveViewportEffects();
    assert(allocations == 6);
    paletteReady = true;
    GUI_SetViewportPlanar(true);
    assert(allocations == 7 && encodes == 69 && compiles == 27);
    assert(s_viewportResidentsReady);
    assert(s_viewportCpuResidentStorage && s_viewportCpuBulletStorage);
    size_t expectedBytes = (VIEWPORT_RESIDENT_SPRITES - VIEWPORT_RESIDENT_BULLETS) *
        sizeof(Video_Atari_SpriteBlitCode);
    const Video_Atari_SpriteBlitGeometry *uniqueGeometry[VIEWPORT_RESIDENT_SPRITES * 2];
    unsigned geometryCount = 0;
    for (unsigned slot = VIEWPORT_RESIDENT_BULLETS; slot < VIEWPORT_RESIDENT_SPRITES; slot++)
        for (unsigned flags = 0; flags < 4; flags++) {
            const ViewportPlanarImage *image = s_viewportResidentSprites[slot][flags];
            if (!image) continue;
            expectedBytes += sizeof(*image) + image->width * image->height;
            if (!image->blitGeometry) continue;
            unsigned i = 0;
            while (i < geometryCount && uniqueGeometry[i] != image->blitGeometry) i++;
            if (i == geometryCount) {
                assert(geometryCount < VIEWPORT_RESIDENT_SPRITES * 2);
                uniqueGeometry[geometryCount++] = image->blitGeometry;
                expectedBytes += sizeof(Video_Atari_SpriteBlitGeometry) * 16;
            }
        }
    assert(residentBytes == expectedBytes);
    for (unsigned slot = VIEWPORT_RESIDENT_BULLETS; slot < VIEWPORT_RESIDENT_SPRITES; slot++) {
        unsigned id = GUI_ViewportResidentSpriteID(slot);
        uint8 *sprite = sprites[id];
        unsigned size = sprite[2];
        unsigned flips = slot < VIEWPORT_RESIDENT_PROJECTILES ?
            GUI_Widget_Viewport_ProjectileFlipMask(id) : 1;
        for (unsigned flags = 0; flags < 4; flags++) {
            const ViewportPlanarImage *image = GUI_ViewportResidentSprite(id,flags,0);
            assert((image != NULL) == !!(flips & (1u << flags)));
            if (!image) continue;
            assert(image->width == ((size + 15) & ~15) && image->height == size);
            assert(!memcmp(&image->bounds, GUI_ViewportSpriteBounds(id,flags), sizeof(image->bounds)));
            assert(image->blitCode == GUI_ViewportResidentSprite(id,0,0)->blitCode);
            for (unsigned y = 0; y < size; y++) for (unsigned x = 0; x < image->width; x++) {
                unsigned sx = flags & 1 ? size - 1 - x : x;
                unsigned sy = flags & 2 ? size - 1 - y : y;
                unsigned raw = x < size ? sprite[10 + sy * size + sx] : 255;
                unsigned word = (y * image->width / 16 + x / 16) * 4;
                unsigned bit = 0x8000u >> (x & 15), colour = 0;
                for (unsigned plane = 0; plane < 4; plane++) {
                    assert(!!(image->masks[word + plane] & bit) == (raw != 255));
                    if (image->pixels[word + plane] & bit) colour |= 1u << plane;
                }
                assert(colour == (raw == 255 ? 0 : (raw + 5) & 15));
            }
            if (flags & 2) {
                const ViewportPlanarImage *other = GUI_ViewportResidentSprite(id,flags & 1,0);
                assert(image->blitGeometry == other->blitGeometry);
            }
        }
    }
    assert(!GUI_ViewportResidentSprite(160,0,0) && !GUI_ViewportResidentSprite(278,0,0));
    assert(!GUI_ViewportResidentSprite(155,0,0) && !GUI_ViewportResidentSprite(159,0,0));
    assert(!GUI_ViewportResidentSprite(182,0,0));
    assert(!GUI_ViewportResidentSprite(185,0,0));
    static const unsigned impacts[] = {153,154,156,157,158,183,184};
    for (unsigned i = 0; i < sizeof(impacts) / sizeof(*impacts); i++) {
        assert(GUI_ViewportResidentSpriteID(22 + i) == impacts[i]);
        assert(GUI_ViewportResidentSprite(impacts[i],0,0) == s_viewportResidentSprites[22 + i][0]);
    }
    s_viewportPlanarClock = 17; s_viewportComponentClock = 19;
    ViewportCompositeKey key = {.main = 0x12345678};
    g_widgetProperties[2].yBase = 40;
    request(174,DRAWSPRITE_FLAG_CENTER | DRAWSPRITE_FLAG_WIDGETPOS,NULL,&key);
    assert(published == 1 && captured == GUI_ViewportResidentSprite(174,0,14));
    assert(capturedX == 0 && capturedY == 89 && captured->submit == GUI_ViewportSubmitCpuBullet);
    assert(!fallthroughs && key.main == 0x12345678);
    assert(s_viewportPlanarClock == 17 && s_viewportComponentClock == 19);
    for (unsigned i = 0; i < 64; i++)
        assert(!s_viewportPlanarSprites[i].key.main && !s_viewportPlanarComponents[i].key);
    request(174,DRAWSPRITE_FLAG_RTL,NULL,&key);
    assert(fallthroughs == 1);
    GUI_SpriteLayers layers = {.count = 1, .layer = {{
        .spriteID = 174, .colourHouse = GUI_SPRITE_COLOUR_EMBEDDED}}};
    request(174,0,&layers,&key);
    assert(fallthroughs == 2 && published == 1);
    request(153,0,&layers,&key);
    assert(fallthroughs == 3 && published == 1);
    g_widgetProperties[2].xBase = 3;
    for (unsigned slot = 0; slot < VIEWPORT_RESIDENT_SPRITES; slot++) {
        unsigned id = GUI_ViewportResidentSpriteID(slot);
        for (unsigned flags = 0; flags < 4; flags++) {
            if (!s_viewportResidentSprites[slot][flags]) continue;
            unsigned before = published;
            request(id,flags | DRAWSPRITE_FLAG_CENTER | DRAWSPRITE_FLAG_WIDGETPOS,NULL,&key);
            unsigned x = 39 - sprites[id][3] / 2;
            bool bullet = GUI_ViewportIsResidentBullet(id);
            assert(published == before + 1 &&
                captured == GUI_ViewportResidentSprite(id,flags,bullet ? x & 15 : 0));
            assert((unsigned)capturedX == (bullet ? x & ~15u : x));
            assert(captured->submit == (bullet ? GUI_ViewportSubmitCpuBullet : GUI_ViewportSubmitBlitterSprite));
            assert(capturedY == 90 - sprites[id][2] / 2);
        }
    }
    assert(published == 70 && fallthroughs == 3 && key.main == 0x12345678);
    for (unsigned i = 0; i < sizeof(impacts) / sizeof(*impacts); i++)
        for (unsigned flags = 1; flags < 4; flags++)
            request(impacts[i],flags,NULL,&key);
    assert(published == 70 && fallthroughs == 24);
    assert(s_viewportPlanarClock == 17 && s_viewportComponentClock == 19);
    for (unsigned i = 0; i < 64; i++)
        assert(!s_viewportPlanarSprites[i].key.main && !s_viewportPlanarComponents[i].key);
    for (unsigned i = 0; i < 100; i++) { GUI_SetViewportPlanar(false); GUI_SetViewportPlanar(true); }
    assert(allocations == 7 && encodes == 69 && compiles == 27);
    uint8 original[sizeof(images)]; memcpy(original,images,sizeof(images));
    GUI_InitViewportSpriteCache();
    assert(!s_viewportResidentsReady && !s_viewportResidentStorage &&
        !s_viewportCpuResidentStorage && !s_viewportCpuBulletStorage);
    for (unsigned slot = 0; slot < VIEWPORT_RESIDENT_SPRITES; slot++) for (unsigned flags = 0; flags < 4; flags++)
        assert(!s_viewportResidentSprites[slot][flags]);
    GUI_SetViewportPlanar(true);
    assert(encodes == 138 && compiles == 54 && !memcmp(original,images,sizeof(images)));
    GUI_FreeViewportSpriteCache();
    assert(!s_viewportResidentStorage && !s_viewportResidentsReady);
    g_videoViewportBlitter = false;
    GUI_InitViewportSpriteCache();
    paletteReady = false;
    unsigned beforeReserve = allocations;
    GUI_ReserveViewportEffects();
    assert(allocations == beforeReserve + 1 && encodes == 138 && compiles == 54);
    assert(s_viewportCpuResidentStorage && !s_viewportResidentStorage && !s_viewportResidentsReady);
    paletteReady = true;
    GUI_SetViewportPlanar(true);
    assert(allocations == beforeReserve + 2);
    assert(encodes == 203 && compiles == 54);
    assert(s_viewportCpuBulletStorage);
    assert(!GUI_ViewportResidentSprite(153,0,15));
    assert(!GUI_ViewportResidentSprite(174,1,15));
    for (unsigned mono = 0; mono <= 1; mono++) {
        if (mono) {
            GUI_InitViewportSpriteCache();
            g_videoAtariMono = true;
            GUI_SetViewportPlanar(true);
        }
        expectedBytes = 0;
        for (unsigned slot = 0; slot < VIEWPORT_RESIDENT_WITH_UNIT_SMOKE; slot++) {
            if (slot >= VIEWPORT_RESIDENT_PROJECTILES && slot < VIEWPORT_RESIDENT_SPRITES) continue;
            unsigned id = GUI_ViewportResidentSpriteID(slot), size = sprites[id][2];
            unsigned flips = slot < VIEWPORT_RESIDENT_PROJECTILES ? GUI_Widget_Viewport_ProjectileFlipMask(id) : 1;
            for (unsigned flags = 0; flags < 4; flags++)
            for (unsigned requested = 0; requested < 16; requested++) {
                bool projectile = slot < VIEWPORT_RESIDENT_PROJECTILES;
                unsigned phase = projectile ? requested & ~1u : requested;
                const ViewportPlanarImage *image = GUI_ViewportResidentSprite(id,flags,requested);
                assert((image != NULL) == !!(flips & (1u << flags)));
                if (!image) continue;
                assert(image == GUI_ViewportResidentSprite(id,flags,phase));
                assert((image->submit == GUI_ViewportSubmitCpuBullet) == (id == 174 || id == 175));
                const GUI_SpriteBounds *bounds = GUI_ViewportSpriteBounds(id,flags);
                bool cropped = id >= 258 && id <= 277 && id != 270;
                unsigned left = cropped ? bounds->left : 0, top = cropped ? bounds->top : 0;
                unsigned span = cropped ? bounds->right - left + 1 : size;
                unsigned height = cropped ? bounds->bottom - top + 1 : size;
                assert(image->height == height && image->width == ((span + phase + 15) & ~15));
                assert(image->bounds.left == bounds->left + phase - left);
                assert(image->bounds.right == bounds->right + phase - left);
                assert(image->bounds.top == bounds->top - top && image->bounds.bottom == bounds->bottom - top);
                if (requested == phase)
                    expectedBytes += sizeof(*image) + (image->width / 16) * height * 10;
                for (unsigned y = 0; y < height; y++) for (unsigned x = 0; x < image->width; x++) {
                    int ox = (int)x - (int)phase + (int)left;
                    unsigned oy = y + top;
                    int sx = (flags & 1) ? (int)size - 1 - ox : ox;
                    unsigned sy = (flags & 2) ? size - 1 - oy : oy;
                    unsigned raw = ox >= 0 && ox < (int)size && oy < size ?
                        sprites[id][10 + sy * size + sx] : 255;
                    unsigned word = y * image->width / 16 + x / 16;
                    unsigned bit = 0x8000u >> (x & 15), colour = 0;
                    assert(!!(image->masks[word] & bit) == (raw != 255));
                    if (mono) {
                        unsigned index = y * image->width / 4 + x / 8;
                        unsigned shift = 14 - 2 * (x & 7);
                        colour = ((image->pixels[index] >> shift) & 3) |
                            (((image->pixels[index + image->width / 8] >> shift) & 3) << 2);
                    } else {
                        for (unsigned plane = 0; plane < 4; plane++)
                            if (image->pixels[word * 4 + plane] & bit) colour |= 1u << plane;
                    }
                    assert(colour == (raw == 255 ? 0 : (raw + 5) & 15));
                }
            }
        }
        assert(residentBytes == expectedBytes);
        for (int x = -17; x <= 33; x++) {
            uint16 expected[32], actualMask[8], expectedMask[8];
            ViewportPlanarSprite entry = {.masks = actualMask};
            const ViewportPlanarImage *smoke = GUI_ViewportResidentSprite(180,0,0);
            for (unsigned i = 0; i < 32; i++) entry.pixels[i] = expected[i] = 0x1357 * i;
            for (unsigned i = 0; i < 8; i++) actualMask[i] = expectedMask[i] = 0x8888;
            assert(GUI_ViewportComposeResidentSmoke(&entry,32,4,180,0,x,-2));
            Video_Atari_ComposePlanarSpriteClipped(expected,expectedMask,32,4,
                smoke->pixels,smoke->masks,smoke->width,smoke->height,x,-2);
            assert(!memcmp(entry.pixels, expected, sizeof(expected)));
            assert(!memcmp(actualMask, expectedMask, sizeof(expectedMask)));
        }
    }
    g_widgetProperties[2].xBase = 0;
    request(174,DRAWSPRITE_FLAG_CENTER | DRAWSPRITE_FLAG_WIDGETPOS,NULL,&key);
    assert(published == 71 && captured == GUI_ViewportResidentSprite(174,0,14));
    assert(capturedX == 0 && capturedY == 89 && key.main == 0x12345678);
    request(258,DRAWSPRITE_FLAG_CENTER | DRAWSPRITE_FLAG_WIDGETPOS,NULL,&key);
    assert(published == 72 && captured == GUI_ViewportResidentSprite(258,0,9));
    assert(capturedX == 0 && capturedY == 84 && key.main == 0x12345678);
    assert(capturedX + captured->bounds.left == 8); /* original opaque left was 9 */
    request(174,0,NULL,&key);
    assert(published == 73 && captured == GUI_ViewportResidentSprite(174,0,14));
    assert(capturedX + captured->bounds.left == 14 && capturedY == 50);
    assert(!s_viewportPlanarClock && !s_viewportComponentClock);
    const ViewportPlanarImage *bullet = GUI_ViewportResidentSprite(174,0,0);
    int l = 16 + bullet->bounds.left, t = 50 + bullet->bounds.top;
    int r = 16 + bullet->bounds.right, b = 50 + bullet->bounds.bottom;
    allowCompiled = true;
    bullet->submit(bullet,16,50,l,t,r,b);
    assert(bulletTries == 1 && cpuSubmits == 0);
    bullet->submit(bullet,16,50,l,t+1,r,b);
    assert(bulletTries == 1 && cpuSubmits == 1);
    allowCompiled = false;
    bullet->submit(bullet,16,50,l,t,r,b);
    assert(bulletTries == 2 && cpuSubmits == 2);
    /* A layered non-resident draw rounds after centering, on both fresh
     * and retained keys. BLiTTER leaves its draw origin alone. */
    layers.layer[0].spriteID = 174;
    ViewportCompositeKey layeredKey = {0};
    requestX = 17;
    request(258,DRAWSPRITE_FLAG_CENTER,&layers,&layeredKey);
    assert(compositeX == 8 && ((compositeKey >> 15) & 15) == 8);
    uint32 samePhase = compositeKey;
    layeredKey.main = samePhase | (1u << 15);
    requestX = 16;
    request(258,DRAWSPRITE_FLAG_CENTER,&layers,&layeredKey);
    assert(compositeX == 8 && compositeKey == samePhase);
    requestX = 17;
    g_videoViewportBlitter = true;
    request(258,DRAWSPRITE_FLAG_CENTER,&layers,&layeredKey);
    assert(compositeX == 9 && ((compositeKey >> 15) & 15) == 0);
    GUI_FreeViewportSpriteCache();
    assert(!s_viewportCpuBulletStorage);
    return 0;
}
"""
        harness = harness.replace(
            "static const ViewportPlanarImage *captured; /* forward replaced below */", "")
        harness = harness.replace("/* MASKS */", mask_type).replace(
            "/* CACHE */", cache + "\nstatic const ViewportPlanarImage *captured;")
        return (harness.replace("/* VIDEO */", production_video)
                .replace("/* DIRECTIONS */", directions)
                .replace("/* FLIPS */", function(viewport, "GUI_Widget_Viewport_ProjectileFlipMask"))
                .replace("/* FUNCTIONS */", functions)
                .replace("/* ADMISSION */", admission))

    def test_residency_pixels_dispatch_and_reload(self):
        run_harness(self.harness())

    def test_single_publication_join(self):
        cached = function((ROOT / "src/gui/gui.c").read_text(), "GUI_ViewportPlanarSprite")
        self.assertEqual(cached.count("GUI_ViewportPresentPlanarSprite("), 1)
        self.assertLess(cached.index("goto present;"), cached.index("if (key == NULL)"))
        self.assertLess(cached.index("x += entry->offsetX;"), cached.index("\npresent:"))
        self.assertLess(cached.index("y += entry->offsetY;"), cached.index("\npresent:"))

    def test_allocation_failure_is_explicit(self):
        with tempfile.TemporaryDirectory(prefix="projectile-cache-") as directory:
            source = Path(directory) / "test.c"
            binary = Path(directory) / "test"
            source.write_text(self.harness())
            compiler = shlex.split(os.environ.get("CC", "cc"))
            flags = shlex.split(os.environ.get("TEST_CFLAGS", ""))
            subprocess.run([*compiler, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                            "-DTOS", *flags, "-I" + str(ROOT), "-iquote", str(ROOT / "src"),
                            "-I" + str(ROOT / "include"), str(source), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary), "fail"], capture_output=True, text=True)
            self.assertEqual(result.returncode, 1)
            self.assertIn("Out of memory for resident planar sprites", result.stderr)
            result = subprocess.run([str(binary), "cpu-fail"], capture_output=True, text=True)
            self.assertEqual(result.returncode, 1)
            self.assertIn("Out of memory for resident CPU effects", result.stderr)


if __name__ == "__main__":
    unittest.main()
