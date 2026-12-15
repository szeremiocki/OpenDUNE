"""Run the installer writer and game reader against the same prepared packs."""

import os
from pathlib import Path
import shlex
import struct
import subprocess
import tempfile
import unittest

from tools.analyze_harvester_planes import decode_sprite, read_pak
from tools.test_viewport_sprite_cache import function


ROOT = Path(__file__).resolve().parents[1]


class AtariPackTest(unittest.TestCase):
    def test_resident_audio_aliases_without_battle_fallback(self):
        dsp = (ROOT / "src/audio/dsp_atari.c").read_text()
        production = "\n".join(function(dsp, name) for name in (
            "DSP_FreeSample", "DSP_ValidInstalled", "DSP_LoadInstalled",
        ))
        harness = r"""
#include <assert.h>
#include <stdlib.h>
static int failAllocation;
static void *packMalloc(size_t size) { return failAllocation ? NULL : malloc(size); }
#define malloc packMalloc
#include "file.c"
#undef malloc
#include "audio/atari_pcm.h"

void Warning(const char *fmt, ...) { (void)fmt; }
void Error(const char *fmt, ...) { (void)fmt; assert(false); }

static const void *s_playingSample;
static void DSP_Stop(void) { s_playingSample = NULL; }
static unsigned allocated;
static void *DSP_AllocSample(uint32 bytes) { allocated++; return malloc(bytes); }
/* PRODUCTION */

int main(void)
{
    uint32 size;
    strcpy(g_personal_data_dir, ".");
    AtariPack_Select(ATARI_PACK_SCENE(ATARI_PACK_BATTLE));
    assert(AtariPack_LoadAudio(ATARI_PACK_BATTLE_SFX));
    assert(AtariPack_LoadAudio(ATARI_PACK_BATTLE_SFX));
    uint8 *first = DSP_LoadInstalled("sample.VOC", &size, true);
    assert(first && size == 8 && READ_BE_UINT32(first) == 4 && !memcmp(first + 4, "test", 4));
    assert(DSP_LoadInstalled("ALIAS.VOC", &size, true) == first && size == 8);
    assert(allocated == 0);
    s_playingSample = first;
    DSP_FreeSample(first);
    assert(!s_playingSample && DSP_LoadInstalled("ALIAS.VOC", &size, true) == first);
    assert(DSP_LoadInstalled("BROKEN.VOC", &size, true) == NULL && size == 0);
    failAllocation = 1;
    assert(!AtariPack_LoadAudio(ATARI_PACK_SPEECH_F));
    failAllocation = 0;
    assert(DSP_LoadInstalled("SPEECH.VOC", &size, true) == NULL && size == 0);
    assert(DSP_LoadInstalled("SAMPLE.VOC", &size, true) == first);
    assert(AtariPack_LoadAudio(ATARI_PACK_SPEECH_F));
    uint8 *speech = DSP_LoadInstalled("SPEECH.VOC", &size, true);
    assert(speech && AtariPack_OwnsAudio(speech) && size == 8);
    DSP_FreeSample(speech);
    assert(DSP_LoadInstalled("SPEECH.VOC", &size, true) == speech && allocated == 0);
    AtariPack_UnloadAudio();

    /* A failed mount must not turn a battle lookup into a disk read. */
    FILE *f = fopen("BTSFXX.PAK", "r+b");
    assert(f && fseek(f, -8 - 21 + 13, SEEK_END) == 0 && fputc(1, f) == 1 && fclose(f) == 0);
    assert(!AtariPack_LoadAudio(ATARI_PACK_BATTLE_SFX));
    assert(AtariPack_FindAudio("SAMPLE.S6P", &size) == NULL);
    assert(DSP_LoadInstalled("SAMPLE.VOC", &size, true) == NULL && size == 0 && allocated == 0);
    /* Nonbattle audio can still load an individual sample. */
    first = DSP_LoadInstalled("SAMPLE.VOC", &size, false);
    assert(first && allocated == 1 && size == 8 && READ_BE_UINT32(first) == 4 &&
           !memcmp(first + 4, "menu", 4));
    DSP_FreeSample(first);
    File_Uninit();
}
""".replace("/* PRODUCTION */", production)
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            sample = b"S6P1" + struct.pack(">I", 4) + b"test"
            index = b"".join(struct.pack("<13sII", name, offset, length) for name, offset, length in (
                (b"SAMPLE.S6P", 0, len(sample)),
                (b"ALIAS.S6P", 0, len(sample)),
                (b"BROKEN.S6P", 0, 4),
            ))
            (work / "BTSFXX.PAK").write_bytes(sample + index + struct.pack("<4sI", b"APK1", 3))
            (work / "BTSVFX.PAK").write_bytes(
                sample[:8] + b"voix" + struct.pack("<13sII4sI", b"SPEECH.S6P", 0, len(sample), b"APK1", 1)
            )
            (work / "AUDIOX.PAK").write_bytes(
                sample[:8] + b"menu" + index[:21] + struct.pack("<4sI", b"APK1", 1)
            )
            binary = work / "game"
            subprocess.run(shlex.split(os.environ.get("CC", "cc")) + [
                "-std=gnu17", "-DATARI_ST_ONLY", "-ffunction-sections", "-fdata-sections",
                "-iquote", str(ROOT / "src"), f"-I{ROOT / 'include'}",
                "-x", "c", "-", "-Wl,--gc-sections", "-o", str(binary),
            ], input=harness, text=True, check=True)
            subprocess.run([binary], cwd=work, check=True)

    def test_prepared_shapes_round_trip(self):
        pak = ROOT / "DATA" / "DUNE.PAK"
        if not pak.is_file():
            self.skipTest("stock SHAPES.SHP fixture not installed")
        assets = read_pak(pak)
        shp = assets["SHAPES.SHP"]
        count, = struct.unpack_from("<H", shp)
        wide = int.from_bytes(shp[2:6], "little") == 4 + 4 * count
        references = bytearray()
        for id in range(24, 106):
            if 59 <= id <= 62:
                continue
            i = id - 12
            pos, = struct.unpack_from("<I" if wide else "<H", shp, 2 + i * (4 if wide else 2))
            sprite = decode_sprite(shp[pos + 2 * wide:])
            references.extend((sprite.width, sprite.height))
            for pixel in sprite.pixels:
                colour = 0 if pixel is None else pixel if sprite.palette is None else sprite.palette[pixel]
                references.extend((pixel is not None, colour))
        harness = r"""
#include <assert.h>
#include "file.c"
#include "os/endian.c"
#define TOS
#include "codec/format80.c"
#include "video/atari_shapes.c"

bool g_videoAtariMono;
void Warning(const char *fmt, ...) { (void)fmt; }
void Error(const char *fmt, ...) { (void)fmt; }
void Video_Atari_GetPlanarCacheInfo(VideoAtariPlanarCacheInfo *info) {
    info->format = g_videoAtariMono ? 0x20004 : 0x10004;
}
#ifdef ATARI_WSA_INSTALLER
void Video_Atari_SetOfflinePlanarPalette(const uint8 *pal, bool mono, bool polarity) {
    (void)pal; (void)polarity;
    g_videoAtariMono = mono;
}
void Video_Atari_EncodePlanar(const uint8 *src, uint16 *dst, uint16 w, uint16 h) {
    /* A reversible stub isolates record decoding from palette quantization. */
    for (unsigned i = 0; i < w * h; i += 4) {
        dst[i / 4] = src[i] | (src[i + 1] & 15) << 8 |
            (src[i + 2] & 3) << 12 | (src[i + 3] & 3) << 14;
    }
}
#endif

int main(void) {
    strcpy(g_personal_data_dir, ".");
    strcpy(g_dune_data_dir, ".");
    assert(_File_Init_AddFileInRootDir("IBM.PAL", 768));
#ifdef ATARI_WSA_INSTALLER
    uint8 pal[768];
    assert(_File_Init_AddFileInRootDir("SHAPES.SHP", 0));
    assert(File_ReadBlockFile("IBM.PAL", pal, sizeof(pal)) == sizeof(pal));
    AtariPack_InstallGroup(ATARI_PACK_COMMON);
    assert(AtariShapes_Install(pal, false, true));
    assert(AtariShapes_Install(pal, true, true));
    assert(AtariPack_InstallFinish(true));
#else
    for (unsigned mono = 0; mono < 2; mono++) {
        FILE *reference = fopen("reference", "rb");
        assert(reference);
        g_videoAtariMono = mono;
        assert(AtariShapes_Load());
        for (unsigned id = 24; id <= 105; id++) {
            AtariShape shape;
            if (id >= 59 && id <= 62) {
                assert(!AtariShapes_Get(id, &shape));
                continue;
            }
            unsigned w = fgetc(reference), h = fgetc(reference);
            unsigned stride = (w + 15) & ~15;
            uint16 size;
            const uint8 *radar = AtariShapes_GetRadar(id, &size);
            if (id >= 31 && id <= 58) {
                assert(radar && size == w && size == h);
            } else {
                assert(!radar && AtariShapes_Get(id, &shape));
                assert(shape.width == stride && shape.logicalWidth == w && shape.height == h);
            }
            for (unsigned y = 0; y < h; y++)
                for (unsigned x = 0; x < (radar ? 3 : stride); x++) {
                    int opaque = x < w ? fgetc(reference) : 0;
                    int pen = x < w ? fgetc(reference) : 0;
                    if (radar) {
                        assert(!!(radar[y * 4] & (0x80 >> x)) == opaque);
                        assert(radar[y * 4 + 1 + x] == pen);
                    } else {
                        static const unsigned shift[] = {0, 8, 12, 14};
                        static const unsigned mask[] = {255, 15, 3, 3};
                        if (x < w && (id <= 26 || (w == 32 && h == 24 &&
                                ((id >= 28 && id <= 30) || id >= 65)))) opaque = 1;
                        assert(!!(shape.masks[(y * stride + x) / 16] & (0x8000 >> (x & 15))) == opaque);
                        assert(((shape.pixels[(y * stride + x) / 4] >> shift[x & 3]) & mask[x & 3]) ==
                            (pen & mask[x & 3]));
                    }
                }
        }
        assert(fgetc(reference) == EOF);
        fclose(reference);
        AtariShapes_Free();
    }
#endif
    File_Uninit();
}
"""
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            for name in ("IBM.PAL", "SHAPES.SHP"):
                (work / name).write_bytes(assets[name])
            (work / "reference").write_bytes(references)
            for name, defines in (("installer", ["-DATARI_WSA_INSTALLER"]), ("game", [])):
                binary = work / name
                subprocess.run(shlex.split(os.environ.get("CC", "cc")) + [
                    "-std=gnu17", "-DATARI_ST_ONLY", "-ffunction-sections",
                    "-fdata-sections", *defines, "-iquote", str(ROOT / "src"),
                    f"-I{ROOT / 'include'}", "-x", "c", "-", "-Wl,--gc-sections", "-o", str(binary),
                ], input=harness, text=True, check=True)
                subprocess.run([binary], cwd=work, check=True)

    def test_prepared_battle_sprites_round_trip(self):
        pak = ROOT / "DATA" / "DUNE.PAK"
        if not pak.is_file():
            self.skipTest("stock battlefield SHP fixtures not installed")
        assets = read_pak(pak)
        bank_names = ("UNITS2.SHP", "UNITS1.SHP", "UNITS.SHP")
        reference = bytearray()
        for name in bank_names:
            shp = assets[name]
            count, = struct.unpack_from("<H", shp)
            wide = int.from_bytes(shp[2:6], "little") == 4 + 4 * count
            for i in range(count):
                pos, = struct.unpack_from("<I" if wide else "<H", shp, 2 + i * (4 if wide else 2))
                sprite = decode_sprite(shp[pos + 2 * wide:])
                reference.extend((sprite.width, sprite.height, sprite.palette is not None))
                for pixel in sprite.pixels:
                    colour = 0 if pixel is None else pixel if sprite.palette is None else sprite.palette[pixel]
                    reference.extend((pixel is not None, colour))
        harness = r"""
#include <assert.h>
#include "file.c"
#include "os/endian.c"
#define TOS
#include "codec/format80.c"
#include "video/atari_shapes.c"

bool g_videoAtariMono;
void Warning(const char *fmt, ...) { (void)fmt; }
void Error(const char *fmt, ...) { (void)fmt; }
void Video_Atari_GetPlanarCacheInfo(VideoAtariPlanarCacheInfo *info) {
    info->format = g_videoAtariMono ? 0x10101 : 0x10004;
}
static unsigned pen(unsigned colour, unsigned x, unsigned y, bool contrast) {
    /* Asymmetric dither makes wrong origins and physical mono flips visible. */
    return colour ? (colour * 19 + (colour >> 4) + (x & 3) + 2 * (y & 3) + contrast * 5) & 15 : 0;
}
#ifdef ATARI_WSA_INSTALLER
void Video_Atari_SetOfflinePlanarPalette(const uint8 *pal, bool mono, bool polarity) {
    (void)pal; (void)polarity;
    g_videoAtariMono = mono;
}
static void pack(const AtariDitherSource *src, uint16 *dst, bool contrast) {
    unsigned stride = src->width / 4;
    memset(dst, 0, stride * src->height * 2);
    for (unsigned y = 0; y < src->height; y++)
    for (unsigned x = 0; x < src->width; x++) {
        unsigned value = pen(src->pixels[y * src->stride + x], x, y, contrast);
        for (unsigned p = 0; p < 4; p++) {
            unsigned index = g_videoAtariMono ? p / 2 * stride / 2 + x / 8 : x / 16 * 4 + p;
            unsigned shift = g_videoAtariMono ? 15 - (x & 7) * 2 - p % 2 : 15 - (x & 15);
            if (value & (1u << p)) dst[y * stride + index] |= 1u << shift;
        }
    }
}
void Video_Atari_PreparePlanar(const AtariDitherSource *src, const AtariDitherLookup *lookup, uint16 *dst) {
    (void)lookup;
    pack(src, dst, false);
}
void Video_Atari_PrepareUnitPlanar(const AtariDitherSource *src, uint16 *dst) {
    pack(src, dst, true);
}
#endif

int main(void) {
    strcpy(g_personal_data_dir, ".");
    strcpy(g_dune_data_dir, ".");
    assert(_File_Init_AddFileInRootDir("IBM.PAL", 768));
#ifdef ATARI_WSA_INSTALLER
    uint8 pal[768];
    assert(_File_Init_AddFileInRootDir("UNITS2.SHP", 0));
    assert(_File_Init_AddFileInRootDir("UNITS1.SHP", 0));
    assert(_File_Init_AddFileInRootDir("UNITS.SHP", 0));
    assert(File_ReadBlockFile("IBM.PAL", pal, sizeof(pal)) == sizeof(pal));
    AtariPack_InstallGroup(ATARI_PACK_BATTLE);
    assert(AtariBattleSprites_Install(pal, false, true));
    assert(AtariBattleSprites_Install(pal, true, true));
    assert(AtariPack_InstallFinish(true));
#else
    AtariPack_Select(ATARI_PACK_SCENE(ATARI_PACK_BATTLE));
    for (unsigned mono = 0; mono < 2; mono++) {
        FILE *input = fopen("reference", "rb");
        assert(input);
        g_videoAtariMono = mono;
        assert(AtariBattleSprites_Load());
        for (unsigned id = 111; id <= 354; id++) {
            unsigned w = fgetc(input), h = fgetc(input), local = fgetc(input);
            unsigned groups = (w + 15) / 16, stride = groups * 4;
            uint8 opaque[1024], colours[1024];
            uint16 masks[128], actual[256];
            const uint8 *record = AtariBattleSprites_Record(id);
            assert(record && record[0] == w && record[1] == h && record[2] == local);
            for (unsigned i = 0; i < w * h; i++) {
                opaque[i] = fgetc(input);
                colours[i] = fgetc(input);
            }
            AtariBattleSprites_Masks(record, masks);
            for (unsigned flags = 0; flags < 4; flags++)
            for (unsigned contrast = 0; contrast <= mono; contrast++)
            for (unsigned house = 0; house <= (local ? 5 : 0); house++) {
                AtariBattleSprites_Read(record, house, contrast, flags, actual);
                for (unsigned y = 0; y < h; y++)
                for (unsigned x = 0; x < w; x++) {
                    unsigned sx = (flags & 1) ? w - 1 - x : x;
                    unsigned sy = (flags & 2) ? h - 1 - y : y;
                    unsigned c = colours[sy * w + sx];
                    if (c >= 0x90 && c <= 0x98) c += house << 4;
                    unsigned expected = pen(c, sx, sy, contrast);
                    assert(!!(masks[((flags & 1) * h + sy) * groups + x / 16] & (0x8000 >> (x & 15)))
                        == opaque[sy * w + sx]);
                    for (unsigned p = 0; p < 4; p++) {
                        unsigned index = mono ? p / 2 * stride / 2 + x / 8 : x / 16 * 4 + p;
                        unsigned shift = mono ? 15 - (x & 7) * 2 - p % 2 : 15 - (x & 15);
                        unsigned source = mono ? p ^ (flags & 3) : p;
                        assert(((actual[y * stride + index] >> shift) & 1) == ((expected >> source) & 1));
                    }
                }
            }
        }
        assert(fgetc(input) == EOF);
        fclose(input);
        AtariBattleSprites_Free();
        assert(!AtariBattleSprites_Record(111));
    }
#endif
    File_Uninit();
}
"""
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            for name in ("IBM.PAL", *bank_names):
                (work / name).write_bytes(assets[name])
            (work / "reference").write_bytes(reference)
            for name, defines in (("installer", ["-DATARI_WSA_INSTALLER"]), ("game", [])):
                binary = work / name
                subprocess.run(shlex.split(os.environ.get("CC", "cc")) + [
                    "-std=gnu17", "-DATARI_ST_ONLY", "-ffunction-sections",
                    "-fdata-sections", *defines, "-iquote", str(ROOT / "src"),
                    f"-I{ROOT / 'include'}", "-x", "c", "-", "-Wl,--gc-sections", "-o", str(binary),
                ], input=harness, text=True, check=True)
                subprocess.run([binary], cwd=work, check=True)

    def test_prepared_tile_bank_round_trip(self):
        # Use stock asset structure and a deterministic encoder here; the native
        # colour and mono encoders are exercised by their dedicated tests.
        pak = ROOT / "DATA" / "DUNE.PAK"
        if not pak.is_file():
            self.skipTest("stock ICON.ICN and ICON.MAP fixture not installed")
        data = pak.read_bytes()
        assets = {}
        offset = 0
        while start := struct.unpack_from("<I", data, offset)[0]:
            end = data.index(0, offset + 4)
            next_offset = struct.unpack_from("<I", data, end + 1)[0]
            assets[data[offset + 4:end].decode().upper()] = data[start:next_offset or len(data)]
            offset = end + 1
        harness = r"""
#include <assert.h>
#include "file.c"
#include "os/endian.c"
#define TOS
#include "video/video.h"
#include "video/atari_tiles.h"

void Warning(const char *fmt, ...) { (void)fmt; }
void Error(const char *fmt, ...) { (void)fmt; }
bool g_videoAtariMono;
void Video_Atari_GetPlanarCacheInfo(VideoAtariPlanarCacheInfo *info) { info->format = 0x10004; }

#ifdef ATARI_WSA_INSTALLER
int IniFile_GetInteger(const char *name, int def) { (void)name; return def; }
void Video_Atari_SetOfflinePlanarPalette(const uint8 *pal, bool mono, bool polarity) {
    (void)pal; (void)mono; (void)polarity;
}
void Video_Atari_InitTileMapping(const uint8 *pal) { (void)pal; }
void Video_Atari_DecodePlanarTile(const uint8 *src, const uint8 *pal, uint16 *dst) {
    for (unsigned i = 0; i < 64; i++)
        dst[i] = (uint16)pal[src[i * 2] >> 4] << 8 | pal[src[i * 2 + 1] & 15];
}
void Video_Atari_DecodePlanarBuildingTile(const uint8 *src, const uint8 *pal, uint16 *dst) {
    Video_Atari_DecodePlanarTile(src, pal, dst);
}
#else
uint16 *g_iconMap;
bool g_dune2_enhanced = true;
extern uint16 *s_planarTiles, *s_planarTileHouse[6];
extern uint8 *s_planarTileReady;
extern bool GFX_LoadPlanarTiles(uint32 words);
extern void GFX_FreePlanarTiles(void);
void Video_Atari_DisplayListFlush(void) {}
void Video_Atari_ResetViewportProtection(void) {}
#endif

int main(void) {
    strcpy(g_personal_data_dir, ".");
    strcpy(g_dune_data_dir, ".");
    assert(_File_Init_AddFileInRootDir("IBM.PAL", 768));
    assert(_File_Init_AddFileInRootDir("ICON.ICN", 0));
    assert(_File_Init_AddFileInRootDir("ICON.MAP", 0));
#ifdef ATARI_WSA_INSTALLER
    uint8 pal[768];
    assert(File_ReadBlockFile("IBM.PAL", pal, sizeof(pal)) == sizeof(pal));
    AtariPack_InstallGroup(ATARI_PACK_BATTLE);
    assert(GFX_InstallPlanarTiles(pal, false, true));
    assert(AtariPack_InstallFinish(true));
#else
    uint32 words;
    g_iconMap = File_ReadWholeFileLE16("ICON.MAP", &words);
    assert(g_iconMap);
    AtariPack_Select(ATARI_PACK_SCENE(ATARI_PACK_BATTLE));
    assert(GFX_LoadPlanarTiles(words));
    assert(s_planarTileHouse[0][19] == 19);
    assert(s_planarTileHouse[5][19] != 19);
    assert(s_planarTileHouse[0][154] == s_planarTileHouse[5][154]);
    assert(s_planarTileReady[19] != 0);
    g_dune2_enhanced = false;
    assert(!GFX_LoadPlanarTiles(words) && s_planarTiles == NULL);
    free(g_iconMap);
    File_Uninit();
#endif
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            for name in ("IBM.PAL", "ICON.ICN", "ICON.MAP"):
                (work / name).write_bytes(assets[name])
            for name, defines in (("installer", ["-DATARI_WSA_INSTALLER"]), ("game", [])):
                common = shlex.split(os.environ.get("CC", "cc")) + [
                    "-std=gnu17", "-DATARI_ST_ONLY", "-ffunction-sections", "-fdata-sections",
                    *defines, "-iquote", str(ROOT / "src"), f"-I{ROOT / 'include'}",
                ]
                gfx = work / "gfx.o"
                subprocess.run(common + ["-DTOS", "-c", str(ROOT / "src/gfx.c"),
                                         "-o", str(gfx)], check=True)
                binary = work / name
                subprocess.run(common + ["-x", "c", "-", "-x", "none", str(gfx),
                                         "-Wl,--gc-sections", "-o", str(binary)],
                               input=harness, text=True, check=True)
                subprocess.run([binary], cwd=work, check=True)

    def test_round_trip_scene_switch_cancellation_and_fallback(self):
        harness = r"""
#include <assert.h>
#include "file.c"

void Warning(const char *fmt, ...) { (void)fmt; }
void Error(const char *fmt, ...) { (void)fmt; assert(false); }

#ifdef ATARI_WSA_INSTALLER
static void stage(const char *name, const char *payload)
{
    FILE *f = AtariPack_InstallOpen(name);
    assert(f != NULL && fputc('?', f) != EOF && fputs(payload + 1, f) >= 0);
    assert(fseek(f, 0, SEEK_SET) == 0 && fputc(payload[0], f) != EOF);
    assert(AtariPack_InstallClose(name, f, true));
}

int main(void)
{
    strcpy(g_personal_data_dir, ".");
    AtariPack_InstallGroup(ATARI_PACK_INTRO);
    stage("intro.PWS", "first");
    stage("second.PWS", "second");
    stage("intro.PWM", "mono");
    assert(AtariPack_InstallFinish(true));
    stage("intro.PWS", "cancelled");
    assert(AtariPack_InstallFinish(false));
    FILE *f = fopen("INTROC.PAK", "rb");
    char buf[5];
    assert(f != NULL && fread(buf, 1, sizeof(buf), f) == sizeof(buf) &&
           !memcmp(buf, "first", sizeof(buf)) && fclose(f) == 0);
    stage("intro.PWS", "new");
    stage("second.PWS", "second");
    AtariPack_InstallGroup(ATARI_PACK_BATTLE);
    stage("TILES.PCT", "colour tiles");
    stage("TILES.PMT", "mono tiles");
    stage("SAMPLE.S6P", "general");
    AtariPack_InstallGroup(ATARI_PACK_BATTLE_SFX);
    stage("SAMPLE.S6P", "battle");
    AtariPack_InstallGroup(ATARI_PACK_SPEECH_G);
    stage("SPEECH.S6P", "German");
    assert(AtariPack_InstallFinish(true));
    return 0;
}
#else
int main(void)
{
    char buf[16] = {0};
    strcpy(g_personal_data_dir, ".");
    assert(AtariAsset_Open("intro.PWS", false) == ATARI_ASSET_INVALID);
    assert(AtariAsset_Open("TILES.PCT", false) == ATARI_ASSET_INVALID);
    AtariPack_Select(ATARI_PACK_SCENE(ATARI_PACK_BATTLE));
    uint32 audioSize;
    assert(AtariPack_LoadAudio(ATARI_PACK_BATTLE_SFX));
    const uint8 *battleAudio = AtariPack_FindAudio("SAMPLE.S6P", &audioSize);
    assert(battleAudio != NULL && audioSize == 6 && !memcmp(battleAudio, "battle", 6));
    assert(AtariPack_LoadAudio(ATARI_PACK_SPEECH_G));
    const uint8 *speech = AtariPack_FindAudio("SPEECH.S6P", &audioSize);
    assert(speech != NULL && audioSize == 6 && !memcmp(speech, "German", 6));
    assert(AtariAsset_Open("SPEECH.S6P", false) == ATARI_ASSET_INVALID);
    AtariPack_UnloadAudio();
    AtariAsset audio = AtariAsset_Open("SAMPLE.S6P", false);
    assert(audio != ATARI_ASSET_INVALID && AtariAsset_Read(buf, 1, sizeof(buf), audio) == 7 &&
           !memcmp(buf, "general", 7));
    AtariAsset_Close(audio);
    AtariAsset terrain = AtariAsset_Open("TILES.PCT", false);
    assert(terrain != ATARI_ASSET_INVALID);
    assert(AtariAsset_Read(buf, 1, sizeof(buf), terrain) == 12 && !memcmp(buf, "colour tiles", 12));
    AtariAsset_Close(terrain);
    terrain = AtariAsset_Open("TILES.PMT", true);
    assert(terrain != ATARI_ASSET_INVALID);
    assert(AtariAsset_Read(buf, 1, sizeof(buf), terrain) == 10 && !memcmp(buf, "mono tiles", 10));
    AtariAsset_Close(terrain);
    AtariPack_Select(ATARI_PACK_SCENE(ATARI_PACK_INTRO));
    AtariAsset first = AtariAsset_Open("INTRO.PWS", false);
    AtariAsset second = AtariAsset_Open("second.PWS", false);
    AtariAsset mono = AtariAsset_Open("intro.PWM", true);
    assert(first != ATARI_ASSET_INVALID && second != ATARI_ASSET_INVALID &&
           mono != ATARI_ASSET_INVALID);
    assert(AtariAsset_Size(first) == 3 && AtariAsset_Size(second) == 6);
    assert(AtariAsset_Read(buf, 1, sizeof(buf), first) == 3 && !memcmp(buf, "new", 3));
    assert(AtariAsset_Read(buf, 1, 2, second) == 2 && !memcmp(buf, "se", 2));
    assert(AtariAsset_Seek(first, -1, SEEK_END) && !AtariAsset_Seek(first, 2, SEEK_CUR));
    assert(!AtariAsset_Seek(first, -1, SEEK_SET));
    assert(AtariAsset_Read(buf, 1, sizeof(buf), first) == 1 && buf[0] == 'w');
    assert(AtariAsset_Read(buf, 1, sizeof(buf), mono) == 4 && !memcmp(buf, "mono", 4));
    AtariPack_Select(ATARI_PACK_SCENE(ATARI_PACK_MENU));
    assert(s_prepared[ATARI_PACK_INTRO][PACK_COLOUR].entries == NULL);
    assert(AtariAsset_Open("intro.PWS", false) == ATARI_ASSET_INVALID);
    assert(AtariAsset_Read(buf, 1, sizeof(buf), second) == 4 && !memcmp(buf, "cond", 4));
    AtariAsset_Close(first);
    AtariAsset_Close(second);
    AtariAsset_Close(mono);

    FILE *fp = fopen("INTRO.PWS", "wb");
    assert(fp != NULL && fputs("loose", fp) >= 0 && fclose(fp) == 0);
    fp = fopen("INTROC.PAK", "rb+");
    /* Corrupt the first member's length while leaving the footer intact. */
    assert(fp != NULL && fseek(fp, -8 - 2 * 21 + 17, SEEK_END) == 0 &&
           fputc(255, fp) != EOF && fclose(fp) == 0);
    AtariPack_Select(ATARI_PACK_SCENE(ATARI_PACK_INTRO));
    assert(AtariAsset_Open("second.PWS", false) == ATARI_ASSET_INVALID);
    first = AtariAsset_Open("intro.PWS", false);
    assert(first != ATARI_ASSET_INVALID && AtariAsset_Read(buf, 1, sizeof(buf), first) == 5 &&
           !memcmp(buf, "loose", 5));
    AtariAsset_Close(first);
    File_Uninit();
    return 0;
}
#endif
"""
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            for name, defines in (("installer", ["-DATARI_WSA_INSTALLER"]), ("game", [])):
                binary = work / name
                subprocess.run(shlex.split(os.environ.get("CC", "cc")) + [
                    "-std=gnu17", "-DATARI_ST_ONLY", "-ffunction-sections", "-fdata-sections",
                    *defines, "-iquote", str(ROOT / "src"), f"-I{ROOT / 'include'}",
                    "-x", "c", "-", "-Wl,--gc-sections", "-o", str(binary),
                ], input=harness, text=True, check=True)
                subprocess.run([binary], cwd=work, check=True)


if __name__ == "__main__":
    unittest.main()
