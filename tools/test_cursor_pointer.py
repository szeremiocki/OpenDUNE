"""Check pointer recoloring and the real 68000 cursor loops without Hatari."""

from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
import unittest

from tools.test_viewport_sprite_cache import function
from tools.analyze_harvester_planes import decode_sprite, read_pak


ROOT = Path(__file__).resolve().parents[1]


class CursorPointerTest(unittest.TestCase):
    def test_cached_and_fallback_colours(self):
        video = (ROOT / "src/video/video_atari.c").read_text()
        end = video.index("} CursorIcon;") + len("} CursorIcon;")
        icon = video[video.rfind("typedef struct {", 0, end):end]
        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t uint8;
typedef uint16_t uint16;
typedef uint32_t uint32;
#define CURSOR_PHASES 16
#define CURSOR_MAX_GROUPS 6
#define CURSOR_MAX_H 32
#define Video_Atari_Mono() false
#define Video_Atari_MonoPenWords(p,x,y,out) ((void)(p), (void)(x), (void)(y), (void)(out), assert(false))
static uint8 s_palette4BitMap[256];
static bool s_curPointer;
static uint16 s_curH, s_curW, s_curShift, s_curGroups;
static uint16 s_curData[32][24], s_curMask[32][6];
/* PRODUCTION */
int main(void) {
    const uint8 chunky[] = {0, 12, 232, 233, 234, 236, 0};
    for (unsigned c = 0; c < 256; c++) s_palette4BitMap[c] = c & 15;
    for (unsigned pointer = 0; pointer < 2; pointer++)
    for (unsigned phase = 0; phase < 16; phase++) {
        CursorIcon icon = {0};
        icon.w = sizeof(chunky); icon.h = 1;
        assert(Video_Atari_CursorBuildPhase(&icon, phase, chunky, sizeof(chunky), pointer));
        s_curPointer = pointer;
        s_curW = icon.w; s_curH = 1; s_curShift = phase; s_curGroups = icon.groups[phase];
        Video_Atari_CursorBuild(chunky, sizeof(chunky));
        for (unsigned g = 0; g < icon.groups[phase]; g++) {
            assert(icon.mask[phase][g] == s_curMask[0][g]);
            for (unsigned p = 0; p < 4; p++)
                assert(icon.data[phase][g * 4 + p] == s_curData[0][g * 4 + p]);
        }
        for (unsigned x = 0; x < sizeof(chunky); x++) {
            unsigned pos = x + phase, pen = 0;
            uint16 bit = 0x8000u >> (pos & 15);
            assert(!!(icon.mask[phase][pos / 16] & bit) == (chunky[x] != 0));
            for (unsigned p = 0; p < 4; p++)
                if (icon.data[phase][pos / 16 * 4 + p] & bit) pen |= 1u << p;
            unsigned want = !chunky[x] ? 0 : pointer ?
                (chunky[x] == 232 || chunky[x] == 233 ? 4 : 0) : s_palette4BitMap[chunky[x]];
            assert(pen == want);
        }
        free(icon.data[phase]); free(icon.mask[phase]);
    }
    return 0;
}
"""
        production = icon + "\n" + "\n".join(function(video, name) for name in (
            "Video_Atari_CursorPen", "Video_Atari_CursorBuild",
            "Video_Atari_CursorFillPhase", "Video_Atari_CursorBuildPhase"))
        with tempfile.TemporaryDirectory(prefix="cursor-pointer-colours-") as directory:
            source, binary = Path(directory) / "check.c", Path(directory) / "check"
            source.write_text(harness.replace("/* PRODUCTION */", production))
            subprocess.run(["cc", "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                            str(source), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)
        preload = function(video, "Video_Atari_CursorPreloadIcons")
        self.assertIn("w, i == 0)", preload)
        self.assertIn("s_curPointer = iconIndex == 0", function(video, "Video_Atari_CursorUseIcon"))
        self.assertIn("s_curDrawnPointer = s_curPointer", function(video, "Video_Atari_CursorDraw"))
        self.assertIn("if (s_curDrawnPointer)", function(video, "Video_Atari_RefreshViewportCursor"))

    def test_prepared_sprite_banks(self):
        if not all((ROOT / name).exists() for name in ("DUNE.PAK", "ENGLISH.PAK")):
            self.skipTest("Local DUNE.PAK and ENGLISH.PAK required for stock artwork")
        read = lambda path: (ROOT / "src" / path).read_text()
        video = read("video/video_atari.c")
        end = video.index("} CursorIcon;") + len("} CursorIcon;")
        icon = video[video.rfind("typedef struct {", 0, end):end]
        production = "\n".join([
            function(read("video/atari_shapes.c"), "AtariShapes_Decode"),
            function(read("video/atari_shapes.c"), "AtariCursor_Install"),
            function(read("video/atari_shapes.c"), "AtariPieces_Install"),
            *(function(read("video/atari_shapes.c"), name) for name in (
                "AtariUI_ShpRecord", "AtariUI_WriteRecord", "AtariUI_ReadShp",
                "AtariUI_InstallButtons", "AtariUI_Install")),
            *(function(read("sprites.c"), name) for name in (
                "Sprites_GetCursorRecord", "Sprites_PrepareSelectionMarker", "Sprites_LoadCursorBank")),
            function(read("sprites.c"), "Sprites_LoadStrategicPieces"),
            function(read("sprites.c"), "Sprites_GetStrategicPiece"),
            function(read("sprites.c"), "Sprites_UnloadStrategicPieces"),
            function(read("sprites.c"), "Sprites_LoadPreparedUI"),
            function(read("sprites.c"), "Sprites_PreparedUIRecord"),
            *(function(video, name) for name in (
                "Video_Atari_CursorPen", "Video_Atari_CursorFillPhase",
                "Video_Atari_CursorShiftPhase", "Video_Atari_CursorBuildActive")),
        ])
        harness = r"""
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "os/endian.h"
#include "codec/format80.h"
#define ATARI_ST_ONLY
#include "video/atari_shapes.h"
enum { SPRITE_DECODE_BUFFER_SIZE = 20000, CURSOR_PHASES = 16, FILE_INVALID = 255,
       FILE_MODE_READ = 0, ATARI_ASSET_INVALID = FILE_INVALID };
typedef uint8 AtariAsset;
static FILE *input;
static uint8 *s_cursorBank, *s_regionSprites, **g_sprites;
static uint8 s_selectionMarker[10 + 2 * ATARI_CURSOR_EDGE * ATARI_CURSOR_EDGE];
#define SCREEN_HEIGHT 200
static uint16 s_spritesCount, *s_curPhases, s_curCachedIndex;
static uint16 s_curIconPaletteGeneration, s_paletteGeneration;
static uint8 s_palette4BitMap[256];
static bool mono;
static bool Video_Atari_Mono(void) { return mono; }
static void Video_Atari_MonoPenWords(uint16 pen, uint16 x, uint16 y, uint16 *out) {
    /* A position-sensitive pattern in each physical row. */
    out[0] = ((pen + x + y) & 3) << 14;
    out[2] = ((pen + 2*x + y) & 3) << 14;
}
static bool File_Exists(const char *name) { return !strcmp(name, "MOUSE.SHP"); }
static uint8 File_Open(const char *name, int mode) {
    assert(mode == FILE_MODE_READ);
    input = fopen(name, "rb");
    return input == NULL ? FILE_INVALID : 0;
}
static uint32 File_GetSize(uint8 file) {
    assert(file == 0 && !fseek(input, 0, SEEK_END));
    long size = ftell(input);
    assert(size >= 0);
    rewind(input);
    return size;
}
static uint32 File_Read(uint8 file, void *dst, uint32 size) {
    assert(file == 0);
    return fread(dst, 1, size, input);
}
static void File_Close(uint8 file) { assert(file == 0 && fclose(input) == 0); }
static FILE *AtariPack_InstallOpen(const char *name) { return fopen(name, "wb"); }
static bool AtariPack_InstallClose(const char *name, FILE *out, bool ok) {
    assert(name && ok);
    return fclose(out) == 0 && ok;
}
static AtariAsset AtariAsset_Open(const char *name, bool monoBank) {
    assert(!monoBank);
    return File_Open(name, FILE_MODE_READ);
}
static size_t AtariAsset_Read(void *dst, size_t size, size_t n, AtariAsset file) {
    return File_Read(file, dst, size * n) / size;
}
#define AtariAsset_Size File_GetSize
#define AtariAsset_Close File_Close
/* ICON */
static CursorIcon s_curActiveIcon;
/* PRODUCTION */
int main(void) {
    assert(AtariCursor_Install() && Sprites_LoadCursorBank());
    assert(s_spritesCount == ATARI_CURSOR_COUNT);
    uint32 mouseSize;
    uint8 *mouse = AtariUI_ReadShp("MOUSE.SHP", &mouseSize);
    const uint8 *original = AtariUI_ShpRecord(mouse, mouseSize, ATARI_CURSOR_COUNT, 6);
    uint8 expectedMarker[16 * 16] = {0}, actualMarker[16 * 16] = {0};
    uint8 *decoded = malloc(SPRITE_DECODE_BUFFER_SIZE);
    assert(original && decoded);
    assert(AtariShapes_Decode(original, READ_LE_UINT16(original + 6), 16, 16, expectedMarker, NULL, decoded));
    assert(AtariShapes_Decode(g_sprites[6], READ_LE_UINT16(g_sprites[6] + 6), 16, 16, actualMarker, NULL, decoded));
    assert(!memcmp(expectedMarker, actualMarker, sizeof(actualMarker)));
    free(decoded);
    free(mouse);
    uint16 maxCells = 0;
    for (unsigned i = 0; i < s_spritesCount; i++) {
        const uint8 *r = Sprites_GetCursorRecord(i);
        uint16 cells = r[1] * (15 + r[0]);
        if (cells > maxCells) maxCells = cells;
    }
    s_curPhases = malloc(10u * maxCells);
    assert(s_curPhases != NULL);
    for (int mode = 0; mode < 2; mode++) {
        mono = mode != 0;
        s_paletteGeneration++;
        for (unsigned n = 0; n < 256; n++) s_palette4BitMap[n] = (n + mode) & 15;
        for (unsigned i = 0; i < s_spritesCount; i++) {
            const uint8 *r = Sprites_GetCursorRecord(i);
            Video_Atari_CursorBuildActive(i);
            assert(s_curCachedIndex == i && s_curIconPaletteGeneration == s_paletteGeneration);
            for (unsigned p = 0; p < CURSOR_PHASES; p++) {
                CursorIcon direct = s_curActiveIcon;
                uint16 data[16*8], mask[16*2];
                unsigned cells = direct.groups[p] * direct.h;
                direct.data[p] = data;
                direct.mask[p] = mask;
                Video_Atari_CursorFillPhase(&direct, p, r + 4, r[0], i == 0);
                assert(!memcmp(data, s_curActiveIcon.data[p], cells * 8));
                assert(!memcmp(mask, s_curActiveIcon.mask[p], cells * 2));
            }
        }
    }
    free(s_curPhases); free(g_sprites); free(s_cursorBank);
    assert(AtariPieces_Install() && Sprites_LoadStrategicPieces());
    for (unsigned i = 0; i < ATARI_PIECES_COUNT; i++) {
        const uint8 *piece = Sprites_GetStrategicPiece(i);
        assert(piece && ((size_t)piece & 3) == 0);
    }
    Sprites_UnloadStrategicPieces();
    assert(Sprites_GetStrategicPiece(1) == NULL);
    assert(AtariUI_Install() && AtariUI_InstallButtons("BTTN.ENG"));
    uint8 *ui = Sprites_LoadPreparedUI(ATARI_UI_BANK_NAME, ATARI_UI_COUNT,
        ATARI_UI_TABLE + ATARI_CREDITS_BYTES, ATARI_UI_SCROLL_COUNT + ATARI_UI_ARROW_COUNT);
    assert(ui != NULL);
    for (unsigned i = 0; i < ATARI_UI_SCROLL_COUNT + ATARI_UI_ARROW_COUNT; i++) {
        uint8 *record = Sprites_PreparedUIRecord(ui, i);
        assert(record && ((size_t)record & 3) == 0 && (record[0] & 2));
    }
    for (unsigned i = ATARI_UI_SCROLL_COUNT + ATARI_UI_ARROW_COUNT; i < ATARI_UI_COUNT; i++)
        assert(!Sprites_PreparedUIRecord(ui, i));
    free(ui);
    ui = Sprites_LoadPreparedUI("BTTNE.SRB", ATARI_UI_BUTTON_COUNT, 16, ATARI_UI_BUTTON_COUNT);
    assert(ui != NULL);
    free(ui);
}
"""
        with tempfile.TemporaryDirectory(prefix="cursor-bank-") as directory:
            path = Path(directory)
            assets = read_pak(ROOT / "DUNE.PAK")
            assets.update(read_pak(ROOT / "ENGLISH.PAK"))
            for name in ("MOUSE.SHP", "PIECES.SHP", "SHAPES.SHP", "ARROWS.SHP", "BTTN.ENG"):
                (path / name).write_bytes(assets[name])
            source = path / "check.c"
            source.write_text(harness.replace("/* ICON */", icon).replace("/* PRODUCTION */", production))
            subprocess.run(["cc", "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                            "-I", str(ROOT / "include"), "-iquote", str(ROOT / "src"),
                            str(source), str(ROOT / "src/codec/format80.c"), "-o", str(path / "check")],
                           check=True)
            subprocess.run([str(path / "check")], check=True, cwd=path)
            bank = (path / "MOUSE.MCB").read_bytes()
            self.assertLess(len(bank), 1024)
            pieces = (path / "PIECES.PRB").read_bytes()
            shp = assets["PIECES.SHP"]
            count, = struct.unpack_from("<H", shp)
            wide = struct.unpack_from("<I", shp, 2)[0] == 4 + 4 * count
            for i in range(count):
                old, = struct.unpack_from("<I" if wide else "<H", shp, 2 + i * (4 if wide else 2))
                sprite = decode_sprite(shp[old + 2 * wide:])
                offset, = struct.unpack_from("<I", pieces, 4 + 4 * i)
                self.assertEqual(pieces[offset:offset + 2], bytes((sprite.width, sprite.height)))
                pixels = bytes(0 if p is None else sprite.palette[p] if sprite.palette else p
                               for p in sprite.pixels)
                self.assertEqual(pieces[offset + 4:offset + 4 + len(pixels)], pixels)
            ui = (path / "UIART.SRB").read_bytes()
            logical = bytearray()
            shp = assets["SHAPES.SHP"]
            for i in range(12):
                offset, = struct.unpack_from("<I", shp, 2 + i * 4)
                sprite = decode_sprite(shp[offset + 2:])
                width = 64 if i == 0 else 8
                for y in range(sprite.height):
                    logical += bytes(sprite.pixels[y * sprite.width:y * sprite.width + width])
            self.assertEqual(ui[40:40 + len(logical)], logical)

    def test_68000_composition_refresh_and_restore(self):
        try:
            import unicorn
            from unicorn import m68k_const as registers
        except ImportError:
            self.skipTest("CPU-only execution requires the optional unicorn package")
        tools = ("vasmm68k_mot", "m68k-atari-mint-nm", "m68k-atari-mint-objcopy")
        if any(shutil.which(tool) is None for tool in tools):
            self.skipTest("Atari assembler and object tools required")
        with tempfile.TemporaryDirectory(prefix="cursor-pointer-68000-") as directory:
            obj, binary = Path(directory) / "cursor.o", Path(directory) / "cursor.bin"
            subprocess.run([tools[0], "-m68000", "-Faout", "-quiet", "-o", str(obj),
                            str(ROOT / "src/video/atari_cursor.s")], check=True)
            subprocess.run([tools[2], "-O", "binary", "-j", ".text", str(obj), str(binary)],
                           check=True)
            listing = subprocess.check_output([tools[1], str(obj)], text=True)
            symbols = {name: 0x10000 + int(address, 16) for address, name in
                       re.findall(r"^([0-9a-f]+)\s+[Tt]\s+(\S+)$", listing, re.M)}
            cpu = unicorn.Uc(unicorn.UC_ARCH_M68K, unicorn.UC_MODE_BIG_ENDIAN)
            cpu.ctl_set_cpu_model(registers.UC_CPU_M68K_M68000)
            cpu.mem_map(0, 0x100000)
            cpu.mem_write(0x10000, binary.read_bytes())
            preserved = [getattr(registers, "UC_M68K_REG_" + name)
                         for name in ("D2", "D3", "D4", "D5", "D6", "D7",
                                      "A2", "A3", "A4", "A5", "A6")]

            def call(name, arguments):
                cpu.mem_write(0x20000, struct.pack(">" + "I" * len(arguments), *arguments))
                cpu.mem_write(0xf0000, struct.pack(">II", 0x1000, 0x20000))
                cpu.reg_write(registers.UC_M68K_REG_A7, 0xf0000)
                for i, reg in enumerate(preserved):
                    cpu.reg_write(reg, 0xabc000 + i)
                steps = [0]

                def count_instruction(cpu, address, size, data):
                    steps[0] += 1

                hook = cpu.hook_add(unicorn.UC_HOOK_CODE, count_instruction)
                cpu.emu_start(symbols[name], 0x1000, count=100000)
                cpu.hook_del(hook)
                self.assertEqual(cpu.reg_read(registers.UC_M68K_REG_PC), 0x1000)
                for i, reg in enumerate(preserved):
                    self.assertEqual(cpu.reg_read(reg), 0xabc000 + i)
                return steps[0]

            def word(data, offset):
                return struct.unpack_from(">H", data, offset)[0]

            def put(data, offset, value):
                struct.pack_into(">H", data, offset, value & 0xffff)

            for mono in (False, True):
                for groups in (1, 2):
                    for lines in range(1, 17):
                        background = bytes((i * 113 + 17) & 255 for i in range(lines * 160))
                        expected = bytearray(background)
                        want_save = bytearray([0xa5] * (lines * 48))
                        want_data = bytearray([0x5a] * (lines * 48))
                        want_masks = bytearray([0xcc] * (lines * 12))
                        data, masks = bytearray(), bytearray()
                        for y in range(lines):
                            for g in range(groups):
                                mask = (0, 0xffff, 0x9186, 0x4081)[(y + g) % 4]
                                masks += struct.pack(">H", mask)
                                put(want_masks, y * 12 + g * 2, mask)
                                for p in range(4):
                                    if mono:
                                        start = 8 * (p & 1)
                                        opacity = sum(3 << (14 - 2 * x) for x in range(8)
                                                      if mask & (0x8000 >> (start + x)))
                                        dst = y * 160 + (p // 2) * 80 + g * 4 + (p & 1) * 2
                                    else:
                                        opacity = mask
                                        dst = y * 160 + g * 8 + p * 2
                                    source = (0x9ca5 * (y + g + p + 1)) & opacity
                                    data += struct.pack(">H", source)
                                    backup = y * 48 + g * 8 + p * 2
                                    original = word(background, dst)
                                    put(want_save, backup, original)
                                    put(want_data, backup, source)
                                    put(expected, dst, (original & ~opacity) | source)
                        for addr, value in ((0x30000, background), (0x40000, b"\xa5" * len(want_save)),
                                            (0x50000, b"\x5a" * len(want_data)),
                                            (0x60000, b"\xcc" * len(want_masks)),
                                            (0x70000, masks), (0x80000, data)):
                            cpu.mem_write(addr, bytes(value))
                        call("_Video_Atari_CursorCompose" + ("High" if mono else "Low") + str(groups),
                             [0x30000, 0x40000, 0x50000, 0x60000, 0x80000, 0x70000,
                              lines, groups, 160 - groups * (4 if mono else 8),
                              48 - groups * 8, 12 - groups * 2, 0, 0])
                        for addr, want in ((0x30000, expected), (0x40000, want_save),
                                           (0x50000, want_data), (0x60000, want_masks)):
                            self.assertEqual(bytes(cpu.mem_read(addr, len(want))), bytes(want),
                                             (mono, groups, lines, hex(addr)))

            for phase in range(16):
                for lines in (1, 14):
                    for clipped in (False, True):
                        groups = (phase + 13 + 15) // 16
                        source_groups = groups + 1
                        data = bytearray(lines * source_groups * 8)
                        masks = bytearray(lines * source_groups * 2)
                        for y in range(lines):
                            for x in range(13):
                                if (x + y) % 5 == 0:
                                    continue
                                pos = x + phase
                                offset = y * source_groups * 2 + pos // 16 * 2
                                bit = 0x8000 >> (pos & 15)
                                put(masks, offset, word(masks, offset) | bit)
                                if (x + y) & 1:
                                    offset = y * source_groups * 8 + pos // 16 * 8 + 4
                                    put(data, offset, word(data, offset) | bit)
                        skip = int(clipped and groups > 1)
                        visible_groups = groups - skip
                        background = bytes((i * 113 + 17) & 255 for i in range(lines * 160))
                        expected = bytearray(background)
                        want_save = bytearray([0xa5] * (lines * 48))
                        want_data = bytearray([0x5a] * (lines * 48))
                        want_masks = bytearray([0xcc] * (lines * 12))
                        for y in range(lines):
                            for g in range(visible_groups):
                                mask = word(masks, y * source_groups * 2 + (g + skip) * 2)
                                put(want_masks, y * 12 + g * 2, mask)
                                for p in range(4):
                                    src = y * source_groups * 8 + (g + skip) * 8 + p * 2
                                    dst = y * 160 + g * 8 + p * 2
                                    backup = y * 48 + g * 8 + p * 2
                                    put(want_save, backup, word(background, dst))
                                    put(want_data, backup, word(data, src))
                                    put(expected, dst, (word(background, dst) & ~mask) | word(data, src))
                        compose_args = [0x30000, 0x40000, 0x50000, 0x60000,
                                        0x80000 + skip * 8, 0x70000 + skip * 2,
                                        lines, visible_groups, 160 - visible_groups * 8,
                                        48 - visible_groups * 8, 12 - visible_groups * 2,
                                        (source_groups - visible_groups) * 8,
                                        (source_groups - visible_groups) * 2]
                        for suffix in ("", "Pointer"):
                            cpu.mem_write(0x30000, background)
                            cpu.mem_write(0x40000, bytes([0xa5] * (lines * 48)))
                            cpu.mem_write(0x50000, bytes([0x5a] * (lines * 48)))
                            cpu.mem_write(0x60000, bytes([0xcc] * (lines * 12)))
                            cpu.mem_write(0x70000, bytes(masks))
                            cpu.mem_write(0x80000, bytes(data))
                            steps = call("_Video_Atari_CursorCompose" + suffix, compose_args)
                            if suffix:
                                self.assertEqual(compose_steps - steps, lines * visible_groups)
                            else:
                                compose_steps = steps
                            for address, want in ((0x30000, expected), (0x40000, want_save),
                                                  (0x50000, want_data), (0x60000, want_masks)):
                                self.assertEqual(cpu.mem_read(address, len(want)), want)
                            written = bytearray(expected)
                            refreshed = bytearray(expected)
                            saved = bytearray(want_save)
                            writes = bytearray(lines * source_groups * 2)
                            for y in range(lines):
                                for g in range(visible_groups):
                                    write = 0 if (y + g) % 3 == 0 else 0x39e7
                                    put(writes, y * source_groups * 2 + g * 2, write)
                                    mask = word(want_masks, y * 12 + g * 2) & write
                                    for p in range(4):
                                        dst = y * 160 + g * 8 + p * 2
                                        backup = y * 48 + g * 8 + p * 2
                                        colour = (dst * 91 + 5) & 0xffff
                                        new = (word(written, dst) & ~write) | (colour & write)
                                        put(written, dst, new)
                                        put(saved, backup, (word(saved, backup) & ~write) | (new & write))
                                        put(refreshed, dst, (new & ~mask) | (word(want_data, backup) & mask))
                            cpu.mem_write(0x30000, bytes(written))
                            cpu.mem_write(0x90000, bytes(writes))
                            refresh_args = [0x30000, 0x40000, 0x50000, 0x60000, 0x90000,
                                            lines, visible_groups, 160 - visible_groups * 8,
                                            48 - visible_groups * 8, 12 - visible_groups * 2,
                                            (source_groups - visible_groups) * 2]
                            steps = call("_Video_Atari_CursorRefresh" +
                                         ("Pointer" if suffix else "Groups"), refresh_args)
                            if suffix:
                                touched = sum((y + g) % 3 != 0 for y in range(lines)
                                              for g in range(visible_groups))
                                self.assertEqual(refresh_steps - steps, touched * 2)
                            else:
                                refresh_steps = steps
                            self.assertEqual(cpu.mem_read(0x30000, len(refreshed)), refreshed)
                            self.assertEqual(cpu.mem_read(0x40000, len(saved)), saved)
                            # Restore takes separate arguments rather than a structure pointer.
                            cpu.mem_write(0xf0000, struct.pack(">6I", 0x1000, 0x30000,
                                                             0x40000, 48, lines, visible_groups))
                            cpu.reg_write(registers.UC_M68K_REG_A7, 0xf0000)
                            cpu.emu_start(symbols["_Video_Atari_CursorRestore"], 0x1000, count=100000)
                            restored = bytearray(refreshed)
                            for y in range(lines):
                                restored[y * 160:y * 160 + visible_groups * 8] = \
                                    saved[y * 48:y * 48 + visible_groups * 8]
                            self.assertEqual(cpu.mem_read(0x30000, len(restored)), restored)
