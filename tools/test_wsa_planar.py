"""Exercise shared WSA traversal with original and prepared planar payloads."""

import os
from pathlib import Path
import shlex
import struct
import subprocess
import tempfile
import unittest

from tools.test_viewport_sprite_cache import function


ROOT = Path(__file__).resolve().parents[1]


def archive_wsas(path):
    data = path.read_bytes()
    entries = []
    position = 0
    while True:
        offset = struct.unpack_from("<I", data, position)[0]
        position += 4
        if offset == 0:
            break
        end = data.index(0, position)
        entries.append((data[position:end].decode("ascii"), offset))
        position = end + 1
    return {name: data[start:entries[i + 1][1] if i + 1 < len(entries) else len(data)]
            for i, (name, start) in enumerate(entries) if name.upper().endswith(".WSA")}


def encode_wsa(width, height, commands):
    blocks = []
    for command in commands:
        block = b"".join(bytes([128 | len(command[i:i + 63])]) + command[i:i + 63]
                         for i in range(0, len(command), 63)) + b"\x80"
        blocks.append(block)
    offsets = [10 + 4 * (len(commands) + 1)]
    for block in blocks:
        offsets.append(offsets[-1] + len(block))
    workspace = max(max(map(len, commands)), max(map(len, blocks))) + 35
    return (struct.pack("<5H", 3, width, height, workspace, 0) +
            struct.pack("<5I", *offsets) + b"".join(blocks))


def fixture():
    width, height = 24, 3
    first = bytes([0, width * height, 31, 128, 0, 0])
    second = bytes([0x8F, 0, 4, 3, 128, 0, 0])
    third = bytes([128, 70, 0, 1, 8, 128, 0, 0])
    closing = bytearray(width * height)
    closing[15:19] = bytes([3] * 4)
    closing[70] = 8
    closing = bytes([len(closing)]) + closing + bytes([128, 0, 0])
    return encode_wsa(width, height, [first, second, third, closing])


def intro_fixture():
    width, height = 304, 120
    end = b"\x80\x00\x00"
    first = bytearray()
    remaining = width * height
    while remaining:
        count = min(remaining, 0x3fff)
        first += b"\x80" + struct.pack("<H", 0xc000 | count) + b"\x1f"
        remaining -= count

    def delta(changes):
        command = bytearray()
        position = 0
        for pixel, value in sorted(changes.items()):
            skip = pixel - position
            while skip:
                count = min(skip, 0x7fff)
                command += b"\x80" + struct.pack("<H", count)
                skip -= count
            command += bytes([1, value])
            position = pixel + 1
        return command + end

    second = {0: 3, 303: 5, 304: 7, 18244: 8, width * height - 1: 11}
    third = {0: 1, 8: 8, 303: 3, 18244: 4, width * height - 1: 5}
    closing = {pixel: second.get(pixel, 0) ^ third.get(pixel, 0)
               for pixel in second.keys() | third.keys()}
    return encode_wsa(width, height, [first + end, delta(second), delta(third), delta(closing)])


def continuation_fixture(data=None):
    if data is None:
        data = fixture()
    offsets = list(struct.unpack_from("<5I", data, 10))
    first_length = offsets[1] - offsets[0]
    return (data[:10] + struct.pack("<5I", 0, *(offset - first_length for offset in offsets[1:])) +
            data[offsets[1]:])


class WSAPlanarTest(unittest.TestCase):
    def test_native_word_delta(self):
        encoder = function((ROOT / "src/wsa.c").read_text(), "WSA_EncodeWordDelta")
        source = r"""
#include <assert.h>
#include "file.c"
#include "os/endian.c"
#define TOS
#include "wsa.c"
#include "video/atari_mono.c"
""" + encoder + r"""
static uint16 screen[SCREEN_HEIGHT * (SCREEN_WIDTH / 4)];
bool g_videoAtariMono;
void Error(const char *text, ...) { assert(false); }
void Warning(const char *text, ...) { (void)text; }
void Video_Atari_GetPlanarCacheInfo(VideoAtariPlanarCacheInfo *info) {
    info->extension = g_videoAtariMono ? ".PWM" : ".PWS";
    info->format = g_videoAtariMono ? 1 : 4;
}
uint16 *Video_Atari_LiveBegin(uint16 x, uint16 y, uint16 w, uint16 h) {
    assert(x == 16 && y == 80 && w == 192 && h == 112);
    return screen + y * (SCREEN_WIDTH / 4) + (g_videoAtariMono ? 2 : 4);
}
void Video_Atari_LiveEnd(uint16 x, uint16 y, uint16 w, uint16 h) {}
bool Video_Atari_PresentPlanarRect(const uint16 *src, uint16 stride, uint16 x, uint16 y,
    uint16 w, uint16 h) { assert(false); return false; }

static void record(FILE *file, const uint16 *words, uint32 bytes) {
    assert(fwrite_le_uint32(bytes, file));
    for (unsigned i = 0; i < bytes / 2; i++) {
        uint16 be = HTOBE16(words[i]);
        assert(fwrite(&be, 2, 1, file) == 1);
    }
}
int main(void) {
    enum { GROUPS = 12, HEIGHT = 112, WORDS = GROUPS * 4 * HEIGHT };
    static uint16 raw[WORDS], changed[WORDS], decoded[WORDS], delta[WORDS + HEIGHT * 4 + 2];
    static uint16 mask[GROUPS * HEIGHT];
    strcpy(g_personal_data_dir, ".");
    for (unsigned mono = 0; mono < 2; mono++) {
        g_videoAtariMono = mono;
        unsigned rows = HEIGHT << mono, step = mono ? 2 : 4;
        unsigned width = GROUPS * step, stride = mono ? 40 : 80;
        /* Dense enough to stream, with holes and distinct mono scanlines. */
        for (unsigned r = 0; r < rows; r++)
            for (unsigned w = 0; w < width; w++)
                changed[r * width + w] = (r < 3 || (r + w / step) % 9 == 0) ? 0 :
                    (uint16)(0xa101u ^ r ^ (w << 8));
        uint32 bytes = WSA_EncodeWordDelta(delta, raw, changed, GROUPS, HEIGHT, mono);
        assert(bytes > 8192 && bytes == WSA_EncodeWordDelta(NULL, raw, changed, GROUPS, HEIGHT, mono));
        /* A valid single-word run makes the next record only word-aligned. */
        const uint16 single[] = {width - 1, 1, 0x1234, 0, 0};
        const uint16 invalid[] = {width - 1, 2, 1, 1, 0, 0};
        for (unsigned bad = 0; bad < 2; bad++) {
            FILE *file = fopen(mono ? "WORD.PWM" : "WORD.PWS", "wb");
            assert(file && fwrite("PWS6", 1, 4, file) == 4);
            assert(fwrite_le_uint16(3, file) && fwrite_le_uint16(192, file) &&
                fwrite_le_uint16(HEIGHT, file) && fwrite_le_uint16(0, file) &&
                fwrite_le_uint32(mono ? 1 : 4, file));
            const uint8 reserved[36] = {0};
            assert(fwrite(reserved, 1, sizeof(reserved), file) == sizeof(reserved));
            record(file, raw, sizeof(raw));
            if (bad) record(file, invalid, sizeof(invalid));
            else record(file, single, sizeof(single));
            record(file, delta, bytes);
            memcpy(decoded, changed, sizeof(decoded));
            decoded[width - 1] ^= 0x1234;
            bytes = WSA_EncodeWordDelta(delta, decoded, raw, GROUPS, HEIGHT, mono);
            record(file, delta, bytes);
            bytes = WSA_EncodeWordDelta(delta, raw, changed, GROUPS, HEIGHT, mono);
            assert(fclose(file) == 0);

            WSAHeader *h = WSA_LoadInstalled("WORD.WSA", 192, HEIGHT);
            assert(h);
            for (unsigned r = 0; r < HEIGHT; r++) mask[r * GROUPS] = r & 1 ? 0xffff : 0x8000;
            memset(screen, 0x55, sizeof(screen));
            bool shown = WSA_DisplayMaskedFrame(h, 2, 16, 80, SCREEN_0, mask);
            assert(shown != bad);
            if (!bad) {
                uint16 *out = screen + 80 * (SCREEN_WIDTH / 4);
                for (unsigned r = 0; r < rows; r++)
                    for (unsigned w = 0; w < stride; w++) {
                        uint16 expected = 0x5555;
                        if (w >= step && w < step + width) {
                            unsigned i = w - step;
                            uint16 protect = i >= step ? 0 : (r >> mono) & 1 ? 0xffff :
                                mono ? (i == 0 ? 0xc000 : 0) : 0x8000;
                            expected = (0x5555 & protect) | (decoded[r * width + i] & ~protect);
                        }
                        assert(out[r * stride + w] == expected);
                    }
                assert(WSA_DisplayMaskedFrame(h, 1, 16, 80, SCREEN_0, mask));
                assert(out[step + width - 1] == 0x1234 && out[step + width] == 0x5555);
                assert(WSA_DisplayMaskedFrame(h, 2, 16, 80, SCREEN_0, mask));
                assert(WSA_DisplayMaskedFrame(h, 0, 16, 80, SCREEN_0, mask));
                assert(out[step + width - 1] == 0 && out[stride * (rows - 1) + step + width - 1] == 0);
            }
            WSA_Unload(h);
            if (!bad) {
                h = WSA_LoadInstalled("WORD.WSA", 192, HEIGHT);
                assert(h && WSA_DisplayFrame(h, 2, 16, 80, SCREEN_0));
                for (unsigned r = 0; r < rows; r++)
                    assert(!memcmp(screen + 80 * (SCREEN_WIDTH / 4) + r * stride + step,
                        decoded + r * width, width * sizeof(uint16)));
                WSA_Unload(h);
            }
        }
    }
}
"""
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            executable = work / "replay"
            subprocess.run(shlex.split(os.environ.get("CC", "cc")) + [
                "-std=gnu17", "-DATARI_ST_ONLY", "-ffunction-sections", "-fdata-sections",
                "-iquote", str(ROOT / "src"), f"-I{ROOT / 'include'}", "-x", "c", "-",
                "-Wl,--gc-sections", "-o", str(executable),
            ], input=source, text=True, check=True)
            subprocess.run([executable], cwd=work, check=True)

    def test_st_streaming_playback(self):
        source = r"""
#include <assert.h>
#include "file.c"
#include "os/endian.c"
#define TOS
#include "wsa.c"
#include "video/atari_mono.c"
static uint16 screen[SCREEN_HEIGHT][SCREEN_WIDTH / 4];
void Error(const char *text, ...) { assert(false); }
void Warning(const char *text, ...) { (void)text; }
bool g_videoAtariMono;
#define mono g_videoAtariMono
void Video_Atari_GetPlanarCacheInfo(VideoAtariPlanarCacheInfo *info) {
    info->extension = mono ? ".PWM" : ".PWS"; info->format = mono ? 1 : 4;
}
uint16 *Video_Atari_LiveBegin(uint16 x, uint16 y, uint16 w, uint16 h) {
    assert(!(x & 15) && x+w <= SCREEN_WIDTH && y+h <= SCREEN_HEIGHT);
    return screen[y] + (x / 16) * (mono ? 2 : 4);
}
void Video_Atari_LiveEnd(uint16 x, uint16 y, uint16 w, uint16 h) {}
bool Video_Atari_PresentPlanarRect(const uint16 *src, uint16 stride, uint16 x, uint16 y,
    uint16 w, uint16 h) {
    assert(w == SCREEN_WIDTH && !x);
    for (unsigned r = 0; r < h; r++) memcpy(screen[y+r], src + r*stride/2, stride);
    return true;
}
int main(void) {
    strcpy(g_personal_data_dir, ".");
    for (unsigned mode = 0; mode < 2; mode++) {
        mono = mode;
        assert(!WSA_LoadInstalled("OLD.WSA", 184, 112));
        WSAHeader *h = WSA_LoadInstalled("BIG.WSA", 184, 112);
        assert(h && h->stream->capacity == 8192);
        uint16 mask[112 * 12] = {0};
        mask[0] = 0x8000;
        mask[1] = 0xffff;
        for (unsigned y = 0; y < 112; y++) mask[y * 12 + 11] = 0x00ff;
        memset(screen, 0x55, sizeof(screen));
        unsigned off = 0;
        uint16 top = mono ? 0xc000 : 0x8000;
        uint16 middle = mono ? 40 : 2;
        uint16 edge = mono ? 23 : 44;
        uint16 padding = mono ? 0xffff : 0x00ff;
        assert(WSA_DisplayMaskedFrame(h, 0, 0, 0, SCREEN_0, mask));
        assert(screen[0][off] == (0x5555 & top));
        assert(screen[111][(mono ? 22 : 44)] == (mono ? 0 : 0x0055));
        assert(screen[0][mono ? 2 : 4] == 0x5555);
        assert(WSA_DisplayMaskedFrame(h, 2, 0, 0, SCREEN_0, mask));
        assert(screen[0][off] == ((0x5555 & top) | (0x2222 & ~top)));
        assert(screen[0][middle] == ((0x5555 & top) | (0x2222 & ~top)));
        assert(screen[0][mono ? 2 : 4] == 0x5555);
        assert((screen[111][edge] & padding) == (0x5555 & padding));
        assert(WSA_DisplayMaskedFrame(h, 1, 0, 0, SCREEN_0, mask));
        assert(screen[0][off] == ((0x5555 & top) | (0x1111 & ~top)));
        assert(WSA_DisplayMaskedFrame(h, 2, 0, 0, SCREEN_0, mask));
        assert(WSA_DisplayMaskedFrame(h, 0, 0, 0, SCREEN_0, mask));
        assert(screen[0][off] == (0x5555 & top));
        WSA_Unload(h);
        memset(screen, 0x55, sizeof(screen));
        assert(WSA_PresentInstalledPreview("BIG.WSA", 128, 48, 184, 112));
        unsigned pane = mono ? 16 : 32;
        assert(screen[48][pane] == 0 && screen[159][pane] == 0);
        assert(screen[48][pane + edge] == (0x5555 & padding));
        assert(screen[159][pane + edge] == (0x5555 & padding));
        h = WSA_LoadInstalled("SPARSE.WSA", 48, 4);
        memset(screen, 0x55, sizeof(screen));
        assert(h && WSA_DisplayFrame(h, 1, 16, 196, SCREEN_0));
        /* Two runs on row 0, zero skip at its right edge, then an empty row. */
        for (unsigned y = 0; y < 4; y++) {
            for (unsigned w = 0; w < SCREEN_WIDTH / 4; w++) {
                unsigned step = mono ? 2 : 4;
                unsigned col = mono ? w % 40 : w;
                uint16 expected = 0x5555;
                if (col >= step && col < 4 * step) {
                    unsigned group = col / step - 1;
                    expected = ((y == 0 && group != 1) || (y == 1 && group == 0) ||
                                (y == 3 && group == 2)) ? 0x1111 : 0;
                }
                assert(screen[196 + y][w] == expected);
            }
        }
        assert(WSA_DisplayFrame(h, 0, 16, 196, SCREEN_0));
        assert(screen[199][3 * (mono ? 2 : 4)] == 0);
        WSA_Unload(h);
        uint32 largest = WSA_InstalledSize("INTRO.WSA");
        assert(largest > 256 * 1024 && WSA_BeginIntro(largest));
        h = WSA_LoadInstalledCutscene("SHORT.WSA", 8, true);
        assert(h && WSA_DisplayFrame(h, 0, 8, 24, SCREEN_1));
        WSAPlanarStream *workspace = h->stream;
        uint16 *dissolve = workspace->stage;
        assert(dissolve);
        WSA_Unload(h);
        h = WSA_LoadInstalledCutscene("INTRO.WSA", 8, true);
        assert(h && h->stream == workspace && h->stream->end == largest && !workspace->stage);
        assert(WSA_DisplayFrame(h, 0, 8, 24, SCREEN_1) && workspace->stage == dissolve);
        assert(WSA_DisplayFrame(h, 1, 8, 24, SCREEN_0));
        assert(!h->stream->stage && screen[24][0] == 0x1111);
        WSA_Unload(h);
        WSA_EndIntro();
    }
}
"""
        def record(data):
            return struct.pack("<I", len(data)) + data

        def recording(groups, height, width, flags, fmt, long_intro=False):
            step, rows = (2, height * 2) if fmt == 1 else (4, height)
            def delta(word):
                row = struct.pack(">HH", 0, groups * step) + struct.pack(">H", word) * (groups * step)
                return record(row * rows + bytes(4))
            transitions = ([0x1111, 0x1111] * 7 + [0]) if long_intro else [0x1111, 0x3333, 0x2222]
            return (struct.pack("<4s4HI", b"PWS6", len(transitions), width, height, flags, fmt) + bytes(36)
                    + record(bytes(groups * height * 8)) + b"".join(delta(word) for word in transitions))
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            for suffix, fmt in (("PWS", 4), ("PWM", 1)):
                big = recording(12, 112, 184, 0, fmt)
                (work / f"BIG.{suffix}").write_bytes(big)
                (work / f"OLD.{suffix}").write_bytes(b"PWS5" + big[4:])
                step, row_scale = (2, 2) if fmt == 1 else (4, 1)
                sparse = bytearray()
                end = 0
                for row, cols in enumerate(((0, 2), (0,), (), (2,))):
                    for subrow in range(row_scale):
                        for col in cols:
                            start = ((row * row_scale + subrow) * 3 + col) * step
                            sparse += struct.pack(">HH", start - end, step) + struct.pack(">H", 0x1111) * step
                            end = start + step
                sparse += bytes(4)
                (work / f"SPARSE.{suffix}").write_bytes(
                    struct.pack("<4s4HI", b"PWS6", 2, 48, 4, 1, fmt) + bytes(36)
                    + record(bytes(3 * 4 * 8)) + record(sparse))
                (work / f"SHORT.{suffix}").write_bytes(recording(20, 120, 304, 4, fmt))
                (work / f"INTRO.{suffix}").write_bytes(recording(20, 120, 304, 4, fmt, long_intro=True))
            executable = work / "replay"
            subprocess.run(shlex.split(os.environ.get("CC", "cc")) + [
                "-std=gnu17", "-DATARI_ST_ONLY", "-ffunction-sections", "-fdata-sections",
                "-iquote", str(ROOT / "src"), f"-I{ROOT / 'include'}", "-x", "c", "-",
                "-Wl,--gc-sections", "-o", str(executable),
            ], input=source, text=True, check=True)
            subprocess.run([executable], cwd=work, check=True)

    def test_briefing_background_palette_order(self):
        source = (ROOT / "src/gui/mentat.c").read_text()
        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
typedef uint16_t uint16;
typedef struct Widget Widget;
enum { HOUSE_ATREIDES, HOUSE_MERCENARY };
static const struct { const char *name; } g_table_houseInfo[] = {{"Atreides"}, {"Mercenary"}};
static int g_playerHouseID;
static bool mono, paletteLit, backgroundLit, present, mapped, paletteRead;
static int g_palette1[768], g_palette2[768], directLoads, fades, dims, previews, mouseDepth;
static int animation, framePrepares, frameFrees, animationFrees;
static uint16 choice;
#define Video_Atari_Mono() mono
#define Video_Atari_CursorDirect() true
#define Sprites_UnloadTiles() ((void)0)
#define File_Exists(...) true
#define FILE_TRACE_BEGIN(scene) ((void)0)
#define FILE_TRACE_END() ((void)0)
#define ATARI_PACK_ADD(mask) ((void)0)
#define ATARI_PACK_END() ((void)0)
#define GUI_Widget_Viewport_ReleaseCursor() ((void)0)
static int File_ReadBlockFile(const char *name, int *dst, int size) {
    assert(!strcmp(name, g_playerHouseID == HOUSE_MERCENARY ? "BENE.PAL" : "IBM.PAL"));
    assert(present && (mono || !paletteLit) && dst == g_palette1);
    paletteRead = true;
    return size;
}
#define GUI_Mouse_Hide_Safe() (++mouseDepth)
#define GUI_Mouse_Show_Safe() (--mouseDepth)
#define GUI_Mentat_PreparePlanarFrames() (++framePrepares)
#define GUI_Mentat_FreePlanarFrames() (++frameFrees)
#define WSA_Unload(wsa) (assert((wsa) == &animation), ++animationFrees)
#define GUI_Widget_PrepareSpriteDraws(...) ((void)0)
#define GUI_Widget_FreeSpriteDraws() ((void)0)
#define GUI_Widget_HandleEvents(...) 0x8001
#define GUI_PaletteAnimate() ((void)0)
#define GUI_Mentat_Animation(...) ((void)0)
#define sleepIdle() ((void)0)
#define Input_History_Clear() ((void)0)
#define Load_Palette_Mercenaries() ((void)0)
#define Sprites_LoadTiles() ((void)0)
static void GUI_SetPaletteAnimated(int *palette, int ticks) {
    assert(ticks == 15 && present && mouseDepth == 1);
    if (palette == g_palette2) {
        assert(!mono && !directLoads && !paletteRead);
        paletteLit = false;
        dims++;
        return;
    }
    assert(palette == g_palette1 && paletteRead && directLoads == !mono);
    paletteLit = true;
    fades++;
}
static bool Video_Atari_PresentEnter(void) {
    assert(mouseDepth == 1);
    present = true;
    return true;
}
static void Video_Atari_PresentPalette(int *palette) {
    assert(palette == g_palette1 && present && !paletteLit && paletteRead && !directLoads);
    mapped = true;
}
#define GUI_Atari_ArtworkError(...) assert(false)
static void GUI_Mentat_LoadPlanarRoom(const char *source) {
    assert(!strcmp(source, g_playerHouseID == HOUSE_MERCENARY ? "MENTATM.CPS" : "MENTATA.CPS"));
    assert(present && (mono ? paletteLit : mapped && !paletteLit));
    directLoads++;
    backgroundLit = paletteLit;
}
static void Video_Atari_PresentLeave(void) {
    assert(present && paletteLit && directLoads == 1);
    present = false;
}
static uint16 GUI_Mentat_LoopInternal(const char *wsaFilename, char *pictureDetails,
    char *text, bool loopAnimation, Widget *w, bool *installedOK, bool fadeIn, void **retainedWSA) {
    if (wsaFilename == NULL) {
        assert(w != NULL && !fadeIn && retainedWSA && *retainedWSA == &animation);
        assert(framePrepares == 1 && frameFrees == 0 && animationFrees == 0);
        return choice;
    }
    assert(fadeIn == !mono && directLoads == 1);
    if (fadeIn) {
        assert(present && mapped && !paletteLit && fades == 0 && previews == 0);
        assert(mouseDepth == 1);
        GUI_SetPaletteAnimated(g_palette1, 15);
        Video_Atari_PresentLeave();
        GUI_Mouse_Show_Safe();
    } else {
        assert(paletteLit && previews == 1 && mouseDepth == 0);
    }
    if (retainedWSA != NULL) {
        assert(*retainedWSA == NULL);
        *retainedWSA = &animation;
    }
    return 0;
}
static bool GUI_Mentat_PresentInstalledStill(const char *filename) {
    assert(filename != NULL && mono && present && directLoads == 1 && fades == 1);
    previews++;
    return true;
}
""" + "\n".join(function(source, name) for name in (
            "GUI_Mentat_BeginPlanarRoom", "GUI_Mentat_ShowInternal", "GUI_Mentat_Show",
            "GUI_Mentat_ShowHouseNarration", "GUI_Mentat_ChooseHouse",
        )) + r"""
int main(void) {
    for (int mode = 0; mode < 2; mode++) {
        for (int house = 0; house < 2; house++) {
            mono = mode;
            g_playerHouseID = house;
            paletteLit = true; /* Includes Repeat, starting with the previous room visible. */
            present = mapped = paletteRead = false;
            directLoads = fades = dims = previews = mouseDepth = 0;
            framePrepares = frameFrees = animationFrees = 0;
            if (house == HOUSE_MERCENARY) {
                choice = 0x8001 + mode;
                void *wsa = GUI_Mentat_ShowHouseNarration(NULL, "TEST.WSA");
                assert(wsa == &animation && frameFrees == 0);
                assert(GUI_Mentat_ChooseHouse(wsa, (Widget *)&animation) == choice);
                assert(animationFrees == 1);
            } else {
                GUI_Mentat_Show(NULL, "TEST.WSA", NULL);
            }
            assert(framePrepares == 1 && frameFrees == 1);
            assert(directLoads == 1 && fades == 1 && dims == !mono && previews == mono && paletteLit);
            assert(backgroundLit == mono && mapped == !mono);
            assert(!present && mouseDepth == 0);
        }
    }
    return 0;
}
"""
        compiler = shlex.split(os.environ.get("CC", "cc"))
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "briefing"
            subprocess.run(compiler + ["-std=c99", "-DTOS", "-DATARI_ST_ONLY", "-x", "c", "-", "-o", str(binary)],
                           input=harness, text=True, check=True)
            subprocess.run([str(binary)], check=True)

    def test_native_intro_playback_budget_and_tail_pacing(self):
        source = (ROOT / "src/cutscene.c").read_text()
        playback = function(source, "GameLoop_PlayAnimation")
        intro = function(source, "GameLoop_GameIntroAnimation")
        harness = r"""
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "GFX_HEADER"
#include "HOUSE_HEADER"
#include "WSA_HEADER"
#include "MATH_HEADER"
#define Debug(...) ((void)0)
volatile uint32 g_timerGUI, g_timerTimeout;
static uint32 wallMs, processedTicks, loadMs, dissolveMs, drawMs, stallMs, paletteMs;
static uint32 tickUsec, nextTickUsec;
static uint32 shown[128];
static unsigned shownCount, sourceFrames, loads, fades, speechPumps, frameAttempt, skipAfter;
static uint16 s_subtitleIndex;
static uint8 palette[768], g_palette_998A[768];
uint8 *g_palette1 = palette;
static uint8 screens[4][64000];
static bool direct = true, skip, mono, title;
static bool campaignFixture;
static unsigned campaignProbes;
static unsigned paletteRestores, presentsTicks;
uint8 g_paletteActive[256 * 3];
bool g_canSkipIntro;
enum { SELECTIONTYPE_INTRO, SELECTIONTYPE_MENTAT };
const HouseAnimation_Animation g_table_houseAnimation_animation[HOUSEANIMATION_MAX][32] = {
    [HOUSEANIMATION_INTRO] = {{"", 20, 10, HOUSEANIM_FLAGS_DISPLAYFRAME},
        {"INTRO1", 30, 0, HOUSEANIM_FLAGS_MODE2 | HOUSEANIM_FLAGS_POS0_0 |
                         HOUSEANIM_FLAGS_DISPLAYFRAME}}
};
const HouseAnimation_Subtitle g_table_houseAnimation_subtitle[HOUSEANIMATION_MAX][32] = {0};
const HouseAnimation_SoundEffect g_table_houseAnimation_soundEffect[HOUSEANIMATION_MAX][90] = {0};
static char logs[4096];
static void Warning(const char *format, ...) {
    va_list ap; va_start(ap, format);
    vsnprintf(logs + strlen(logs), sizeof(logs) - strlen(logs), format, ap);
    va_end(ap);
}
static void Error(const char *format, ...) { (void)format; assert(false); }
static void PrepareEnd(void) { assert(false); }
static void Timer_Tick(void) {
    g_timerGUI++;
    if (g_timerTimeout != 0) g_timerTimeout--;
}
static void Timer_Change(void (*callback)(void), uint32 usec) {
    assert(callback == Timer_Tick);
    tickUsec = usec;
}
static void sleepIdle(void) {
    wallMs += 5;
    while (nextTickUsec <= wallMs * 1000) {
        Timer_Tick();
        nextTickUsec += tickUsec;
        processedTicks++;
    }
}
static bool Video_Atari_CursorDirect(void) { return direct; }
static void Video_Atari_PresentPalette(uint8 *p) { assert(p == g_palette1); }
static bool Video_Atari_Mono(void) { return mono; }
static bool Video_Atari_PresentEnter(void) { return direct; }
static void Video_Atari_PresentLeave(void) {}
static void GUI_ChangeSelectionType(int selection) { (void)selection; }
static void Gameloop_Logos(void) {
    assert(tickUsec == 1000000 / 60);
    g_paletteActive[0] = 0;
}
static void Music_Play(int song) { assert(song == 0x1B); }
static void Driver_Music_FadeOut(void) {}
static void GameLoop_PrepareAnimation(const HouseAnimation_Subtitle *s, uint16 id,
                                      const HouseAnimation_SoundEffect *e, bool staticPalette) {
    assert(s && e && id == 0x4A && staticPalette);
}
static void GameLoop_FinishAnimation(void) {}
void *GFX_Screen_Get_ByIndex(Screen screen) { return screens[screen]; }
uint16 GFX_Screen_GetSize_ByIndex(Screen screen) { (void)screen; return 64000; }
static void GUI_ClearScreen(Screen screen) { (void)screen; }
static void GameLoop_PlaySubtitle(uint8 step) {
    if (campaignFixture) { assert(step < 2); return; }
    if (title && step == 0) {
        assert(loads == 0);
        assert(paletteRestores == (mono ? 0u : 1u));
        presentsTicks++;
    } else {
        assert(step == (title ? 1 : 0));
    }
}
static uint16 GameLoop_PalettePart_Update(bool finish) { (void)finish; speechPumps++; return 0; }
static void GameLoop_CopySubtitlePalette(uint8 *p) { (void)p; }
static void GUI_SetPaletteAnimated(uint8 *p, int16 ticks) {
    if (ticks == 0) {
        assert(title && !mono && loads == 0 && presentsTicks == 0 && p == g_palette1);
        memcpy(g_paletteActive, p, sizeof(g_paletteActive));
        paletteRestores++;
        return;
    }
    wallMs += paletteMs; sleepIdle();
}
static uint16 Input_Keyboard_NextKey(void) { return skip || shownCount >= skipAfter; }
void *WSA_LoadFile(const char *name, void *wsa, uint32 size, bool reserve, bool allow) {
    (void)size; (void)reserve; (void)allow;
    assert(!campaignFixture);
    assert(!strcmp(name, title ? "INTRO1.WSA" : "INTRO8A.WSA"));
    wallMs += loadMs; loads++;
    return wsa == NULL ? screens[SCREEN_3] : wsa;
}
void *WSA_LoadInstalledCutscene(const char *name, uint16 x, bool intro) {
    assert(x == (title ? 0 : 8));
    if (!campaignFixture) {
        assert(!strcmp(name, title ? "INTRO1.WSA" : "INTRO8A.WSA"));
        wallMs += loadMs; loads++;
        return screens[SCREEN_3];
    }
    assert(!intro && !strcmp(name, campaignProbes == 0 ? "HFINALB.WSA" : "HFINALC.WSA"));
    return campaignProbes++ == 0 ? screens[SCREEN_3] : NULL;
}
bool WSA_IsContinuation(void *wsa) { return campaignFixture && wsa == screens[SCREEN_1]; }
bool WSA_PreparePlanarContinuation(void *wsa, const char *const *parents, uint16 count) {
    (void)wsa; (void)parents; (void)count; assert(false); return false;
}
WSAFrameFormat WSA_GetFrameFormat(void *wsa) { assert(wsa); return WSA_FRAME_PLANAR; }
uint16 WSA_GetFrameCount(void *wsa) { assert(wsa); return sourceFrames; }
void WSA_Unload(void *wsa) { (void)wsa; }
bool WSA_DisplayFrame(void *wsa, uint16 frame, uint16 x, uint16 y, Screen screen) {
    if (wsa == NULL) return false;
    assert(wsa && x == (title ? 0 : 8) && y == (title ? 0 : 24));
    if (title && !mono) assert(paletteRestores == 1 && g_paletteActive[0] == g_palette1[0]);
    if (frame >= sourceFrames) return false;
    wallMs += drawMs;
    if (frame == 1) wallMs += stallMs;
    if (screen == SCREEN_0) {
        assert(frameAttempt++ == frame);
        assert(shownCount < 128); shown[shownCount++] = wallMs;
    }
    return true;
}
static bool GUI_Screen_FadeInPlanar(void *wsa, uint16 x, uint16 y, uint16 width, uint16 height) {
    assert(wsa && x == 1 && y == 24 && width == 38 && height == 120);
    fades++; frameAttempt = 1;
    wallMs += dissolveMs / 2;
    sleepIdle();
    wallMs += dissolveMs - dissolveMs / 2; /* Deliberately leave pending timer work. */
    return true;
}
static void GUI_Screen_FadeIn(int xs, int ys, int xd, int yd, int width, int height,
                              Screen src, Screen dst) {
    (void)xs; (void)ys; (void)xd; (void)yd; (void)width; (void)height; (void)src; (void)dst;
    GUI_Screen_FadeInPlanar(screens[SCREEN_3], 1, 24, 38, 120);
}
static void GUI_Screen_FadeIn2(int x, int y, int width, int height,
                               Screen src, Screen dst, int speed, bool clear) {
    (void)speed; (void)clear;
    GUI_Screen_FadeIn(1, y, x / 8, y, width / 8, height, src, dst);
}
/* PLAYBACK */
/* INTRO */
static void reset(void) {
    g_timerGUI = g_timerTimeout = wallMs = processedTicks = 0;
    tickUsec = nextTickUsec = 1000000 / 50;
    shownCount = loads = fades = speechPumps = frameAttempt = 0;
    loadMs = dissolveMs = stallMs = paletteMs = 0;
    paletteRestores = presentsTicks = 0;
    sourceFrames = 16; drawMs = 1; skip = false; skipAfter = 128; g_canSkipIntro = true;
    logs[0] = '\0';
}
static void check_pacing(unsigned first, unsigned minimum) {
    for (unsigned i = first + 1; i < shownCount; i++) {
        if (shown[i] - shown[i - 1] < minimum)
            fprintf(stderr, "frame %u gap=%u minimum=%u\n%s", i,
                shown[i] - shown[i - 1], minimum, logs);
        assert(shown[i] - shown[i - 1] >= minimum);
    }
}
int main(void) {
    HouseAnimation_Animation scene[2] = {{"INTRO8A", 30, 0, HOUSEANIM_FLAGS_MODE2 |
        HOUSEANIM_FLAGS_FADEIN}, {{0}, 0, 0, 0}};
    for (unsigned variant = 0; variant < 2; variant++) {
        reset(); loadMs = 8000; dissolveMs = variant == 0 ? 3000 : 8000;
        GameLoop_PlayAnimation(scene, true);
        assert(loads == 1 && fades == 1 && shownCount == 15 && speechPumps > 15);
        assert(logs[0] == '\0');
        assert(shown[shownCount - 1] - shown[0] >= 3000);
        check_pacing(0, 210);
    }
    /* No transition: a long unpumped load must not erase the playback budget. */
    reset(); scene[0].flags = HOUSEANIM_FLAGS_MODE2; loadMs = 10000;
    GameLoop_PlayAnimation(scene, true);
    assert(fades == 0 && shownCount == sourceFrames && logs[0] == '\0');
    check_pacing(0, 210);
    /* A stall can still overrun the deadline, but its tail must remain paced. */
    reset(); scene[0].flags |= HOUSEANIM_FLAGS_FADEIN;
    dissolveMs = 3000; stallMs = 4000;
    GameLoop_PlayAnimation(scene, true);
    assert(shownCount == 15 && logs[0] == '\0');
    check_pacing(0, 210);
    /* A paced tail keeps keyboard skipping responsive too. */
    reset(); dissolveMs = 3000; stallMs = 4000; skipAfter = 3;
    GameLoop_PlayAnimation(scene, true);
    assert(shownCount == 3 && logs[0] == '\0');
    /* Other setup can exhaust the deadline too: log it and keep nominal pacing. */
    reset(); scene[0].flags = HOUSEANIM_FLAGS_MODE2 | HOUSEANIM_FLAGS_FADEINTEXT;
    paletteMs = 8000;
    GameLoop_PlayAnimation(scene, true);
    assert(strstr(logs, "playback budget exhausted"));
    assert(shownCount == sourceFrames);
    check_pacing(1, 230);
    /* Non-native cutscenes retain their existing timing. */
    reset(); scene[0].flags = HOUSEANIM_FLAGS_MODE2 | HOUSEANIM_FLAGS_FADEIN;
    dissolveMs = 8000;
    direct = false;
    GameLoop_PlayAnimation(scene, false);
    assert(shownCount == 15 && logs[0] == '\0');
    assert(shown[2] - shown[1] < 20);
    direct = true;
    reset();
    campaignFixture = true;
    HouseAnimation_Animation campaignScene[] = {
        {"HFINALB", 30, 0, HOUSEANIM_FLAGS_MODE2},
        {"HFINALC", 30, 0, HOUSEANIM_FLAGS_MODE2},
        {{0}, 0, 0, 0}
    };
    GameLoop_PlayAnimation(campaignScene, false);
    assert(campaignProbes == 2 && loads == 0);
    assert(shownCount == sourceFrames && logs[0] == '\0');
    campaignFixture = false;
    title = true;
    reset();
    g_palette1[0] = 42;
    GameLoop_GameIntroAnimation();
    assert(paletteRestores == 1 && presentsTicks == 10 && shownCount == sourceFrames && fades == 0);
    assert(tickUsec == 1000000 / 50);
    mono = true;
    reset();
    g_paletteActive[0] = 0;
    GameLoop_GameIntroAnimation();
    assert(paletteRestores == 0 && presentsTicks == 10 && g_paletteActive[0] == 0 && shownCount == sourceFrames);
    assert(tickUsec == 1000000 / 50);
    reset(); skip = true;
    GameLoop_GameIntroAnimation();
    assert(shownCount == 0 && presentsTicks == 0 && tickUsec == 1000000 / 50);
    reset(); skipAfter = 3;
    GameLoop_GameIntroAnimation();
    assert(shownCount == 3 && tickUsec == 1000000 / 50);
    return 0;
}
"""
        harness = (harness.replace("GFX_HEADER", str(ROOT / "src/gfx.h"))
                   .replace("HOUSE_HEADER", str(ROOT / "src/house.h"))
                   .replace("WSA_HEADER", str(ROOT / "src/wsa.h"))
                   .replace("MATH_HEADER", str(ROOT / "src/os/math.h"))
                   .replace("/* PLAYBACK */", playback)
                   .replace("/* INTRO */", intro))
        with tempfile.TemporaryDirectory(prefix="intro-timing-") as directory:
            c_file, binary = Path(directory) / "test.c", Path(directory) / "test"
            c_file.write_text(harness)
            compiler = shlex.split(os.environ.get("CC", "cc"))
            flags = shlex.split(os.environ.get("TEST_CFLAGS", ""))
            subprocess.run(compiler + ["-std=c99", "-DTOS", "-O2", "-Wall", "-Wextra", "-Werror",
                                      *flags, "-I", str(ROOT / "include"), str(c_file),
                                      "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_strategic_map_planar_message_scroll(self):
        source = (ROOT / "src/gui/gui.c").read_text()
        start = source.rindex("enum {", 0, source.index("STRATEGIC_TEXT_X"))
        constants = source[start:source.index("};", start) + 2]
        production = "\n".join(function(source, name) for name in (
            "GUI_StrategicMap_PreparePlanarText", "GUI_StrategicMap_DrawText"))
        harness = r"""
#include <assert.h>
#include <stdlib.h>
#include "types.h"
typedef enum { SCREEN_0, SCREEN_1, SCREEN_ACTIVE } Screen;
typedef int PlanarBox;
static uint16 oldTarget, *s_planarTarget = &oldTarget;
static uint16 s_planarTargetStride = 80, s_planarTargetRows = 10;
static PlanarBox touch, *s_planarTouch = &touch;
static uint8 s_strategicMapTextBgColor = 116;
static bool mono;
static unsigned g_timerGUI, g_timerTimeout, frames, slept, rendered;
static bool Video_Atari_CursorDirect(void) { return true; }
static bool Video_Atari_Mono(void) { return mono; }
static uint8 Video_Atari_GetPalettePen(uint8 c) { assert(c == 116); return 5; }
static void Video_Atari_MonoColourWords(uint8 c, uint16 row, uint16 words[4]) {
    assert(c == 116 && row < 2);
    words[0] = 100 + row; words[2] = 200 + row;
}
static void Video_Atari_PaintPlanar(uint16 *p, uint16 stride, uint16 x, uint16 y,
    uint16 w, uint16 h, const uint16 *m, uint16 ms, uint8 pen, int16 ox, int16 oy) {
    assert(!mono && stride == 48 && !x && !y && w == 192 && h == 27);
    assert(!m && !ms && pen == 5 && !ox && !oy);
    for (unsigned i = 0; i < stride * h; i++) p[i] = 5;
}
static void GUI_DrawText_Wrapper(const char *text, int16 x, int16 y, uint8 fg, uint8 bg, int flags) {
    assert(!x && y == 3 && fg == 12 && !bg && flags == 0x12);
    assert(s_planarTarget != &oldTarget && s_planarTargetStride == 48 && s_planarTargetRows == 27 && !s_planarTouch);
    if (*text) s_planarTarget[3 * 48] = 999;
    ++rendered;
}
static bool Video_Atari_PresentPlanarSubRect(const uint16 *p, uint16 stride, uint16 sx,
    uint16 x, uint16 y, uint16 w, uint16 h) {
    assert(stride == 96 && !sx && x == 64 && y == 165 && w == 192 && h == 14);
    assert(s_planarTarget == &oldTarget && s_planarTouch == &touch);
    assert(s_planarTargetStride == 80 && s_planarTargetRows == 10);
    for (unsigned row = 0; row < h; row++) {
        unsigned src = 13 - frames + row;
        assert(p[row * 48] == (!mono && src == 3 ? 999 : mono ? 100 + src % 2 : 5));
        assert(p[row * 48 + 47] == (mono ? 200 + src % 2 : 5));
    }
    ++frames;
    return true;
}
static bool GUI_StrategicMap_FastForwardToggleWithESC(void) { return mono; }
static void sleepIdle(void) { assert(g_timerTimeout > 0); --g_timerTimeout; ++slept; ++g_timerGUI; }
static Screen GFX_Screen_SetActive(Screen s) { (void)s; abort(); }
#define GUI_DrawFilledRectangle(...) abort()
#define GUI_Screen_Copy(...) abort()
#define GUI_Atari_ArtworkError(...) abort()
/* MESSAGE */
int main(void) {
    GUI_StrategicMap_DrawText("test");
    assert(frames == 13 && slept == 39 && rendered == 1);
    frames = slept = 0;
    mono = true;
    GUI_StrategicMap_DrawText("");
    assert(frames == 13 && slept == 0 && rendered == 2);
}
"""
        with tempfile.TemporaryDirectory(prefix="map-message-") as directory:
            c_file, binary = Path(directory) / "test.c", Path(directory) / "test"
            c_file.write_text(harness.replace("/* MESSAGE */", constants + "\n" + production))
            compiler = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(compiler + ["-std=c99", "-DTOS", "-Wall", "-Wextra", "-Werror",
                                       "-I", str(ROOT / "include"), str(c_file), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_strategic_map_installed_background(self):
        source = (ROOT / "src/gui/gui.c").read_text()
        production = "\n".join(function(source, name) for name in (
            "GUI_CopyPlanarTrim", "GUI_StrategicMap_ClearPanel",
            "GUI_StrategicMap_PresentBackground", "GUI_StrategicMap_CapturePlanarFrame"))
        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t uint8;
typedef uint16_t uint16;
enum { SCREEN_WIDTH = 320, SCREEN_HEIGHT = 200,
       LANGUAGE_ENGLISH, LANGUAGE_GERMAN, LANGUAGE_FRENCH };
enum { HOUSE_HARKONNEN, HOUSE_ATREIDES, HOUSE_ORDOS };
static int g_playerHouseID;
static struct { int language; } g_config;
static uint8 s_strategicMapTextBgColor, g_remap[256], g_monoWidgetRemap[256], g_palette1[768];
static uint16 hidden[16000], visible[16000];
static bool borrowed, nativeMode, mono, missing, paletteSet;
static unsigned shows;
static uint8 *Video_Atari_BorrowModalScratch(void) {
    assert(!borrowed);
    borrowed = true;
    return (uint8 *)hidden;
}
static void Video_Atari_ReleaseModalScratch(void) { assert(borrowed); borrowed = false; }
static bool Video_Atari_PresentEnter(void) { assert(!nativeMode); return nativeMode = true; }
static void Video_Atari_PresentLeave(void) { assert(nativeMode); nativeMode = paletteSet = false; }
static void Video_Atari_PresentPalette(const uint8 *palette) {
    assert(palette == g_palette1 && nativeMode && borrowed);
    paletteSet = true;
}
static bool Video_Atari_Mono(void) { return mono; }
static const uint16 *Video_Atari_LiveBegin(uint16 x, uint16 y, uint16 w, uint16 h) {
    assert(x == 0 && y == 0 && w == SCREEN_WIDTH && h == SCREEN_HEIGHT);
    return visible;
}
static unsigned raw(unsigned x, unsigned y) {
    if (x == 13 && (y == 0 || y == 96 || y == 120)) return 0x92;
    return (3 * x + 7 * y + x / 11 + y / 16) & 15;
}
static unsigned ink(unsigned c) { return c == 0x92 ? (mono ? 12u : 5u + g_playerHouseID) : c; }
static uint8 Video_Atari_GetPalettePen(uint8 c) { return c; }
static unsigned mono_pixel(unsigned c, unsigned x, unsigned y, unsigned subcol, unsigned subrow) {
    return ((x & 1) + 2 * (y & 1) + 4 * subcol + 8 * subrow) < c;
}
static void Video_Atari_MonoColourWords(uint8 c, uint16 y, uint16 fill[4]) {
    memset(fill, 0, sizeof(uint16) * 4);
    for (unsigned r = 0; r < 2; r++) {
        for (unsigned x = 0; x < 16; x++)
            fill[r * 2] |= mono_pixel(c, x / 2, y, x & 1, r) << (15 - x);
        fill[r * 2 + 1] = fill[r * 2];
    }
}
static void set_colour(uint16 *page, unsigned c, unsigned x, unsigned y) {
    for (unsigned p = 0; p < 4; p++) {
        uint16 *word = page + y * 80 + x / 16 * 4 + p, bit = 0x8000u >> (x & 15);
        *word = (*word & ~bit) | ((c & (1u << p)) ? bit : 0);
    }
}
static void Video_Atari_PaintPlanar(uint16 *page, uint16 stride, uint16 x, uint16 y,
    uint16 w, uint16 h, const uint16 *masks, uint16 maskStride, uint8 pen, int ox, int oy) {
    assert(!mono && stride == 80 && masks == NULL && !maskStride && ox == x && oy == y);
    for (unsigned dy = 0; dy < h; dy++)
        for (unsigned dx = 0; dx < w; dx++) set_colour(page, pen, x + dx, y + dy);
}
static void GUI_Atari_ArtworkError(const char *msg, const char *source) {
    assert(missing && !borrowed && !shows && strstr(msg, "Missing") && !strcmp(source, "MAPMACH.CPS"));
    exit(17);
}
static bool AtariCPS_Load(const char *source, uint16 variant, uint16 *page, const uint8 *map, uint8 *sample) {
    assert(borrowed && paletteSet && !variant && page == hidden && !strcmp(source, "MAPMACH.CPS"));
    assert(map[0x92] == (mono ? 12 : 0x92 + g_playerHouseID * 16));
    if (missing) return false;
    *sample = 116;
    memset(page, 0, sizeof(hidden));
    for (unsigned y = 0; y < 200; y++) {
        for (unsigned x = 0; x < 320; x++) {
            unsigned c = ink(raw(x, y));
            if (!mono) set_colour(page, c, x, y);
            else for (unsigned r = 0; r < 2; r++)
                for (unsigned col = 0; col < 2; col++)
                    page[y * 80 + r * 40 + x / 8] |= mono_pixel(c, x, y, col, r) << (15 - ((x & 7) * 2 + col));
        }
    }
    return true;
}
static bool Video_Atari_PresentPlanarRect(const uint16 *page, int stride, int x, int y, int w, int h) {
    assert(page == hidden && borrowed && stride == 160 && x == 0 && y == 0 && w == 320 && h == 200);
    assert(s_strategicMapTextBgColor == 116);
    for (unsigned py = 0; py < 200; py++) {
        for (unsigned px = 0; px < 320; px++) {
            unsigned sx = px, sy = py;
            if (py >= 152 && py < 192 && (px < 56 || px >= 264)) {
                sx = (px >= 264 ? px - 264 : px) +
                     (g_playerHouseID == HOUSE_HARKONNEN ? 0 : g_playerHouseID == HOUSE_ORDOS ? 8 : 264);
                sy = g_playerHouseID == HOUSE_ORDOS ? py - 128 : py;
            }
            if (px >= 8 && px < 312 && py < 24)
                sy += g_config.language == LANGUAGE_FRENCH ? 96 : g_config.language == LANGUAGE_GERMAN ? 120 : 0;
            unsigned c = (px >= 8 && px < 312 && py >= 24 && py < 144) ? 12 : ink(raw(sx, sy));
            if (!mono) {
                for (unsigned p = 0; p < 4; p++)
                    assert(((page[py * 80 + px / 16 * 4 + p] >> (15 - (px & 15))) & 1) == ((c >> p) & 1));
            } else {
                for (unsigned r = 0; r < 2; r++)
                    for (unsigned col = 0; col < 2; col++)
                        assert(((page[py * 80 + r * 40 + px / 8] >> (15 - ((px & 7) * 2 + col))) & 1) ==
                            mono_pixel(c, px, py, col, r));
            }
        }
    }
    shows++;
    return true;
}
static void GUI_SetPaletteAnimated(uint8 *palette, int ticks) {
    assert(palette == g_palette1 && ticks == 15 && nativeMode && !borrowed);
}
/* MAP */
static void check_region_backing(void) {
    memset(hidden, 0x5a, sizeof(hidden));
    for (unsigned i = 0; i < 16000; i++) visible[i] = (uint16)(0x8421u + i * 19u);
    GUI_StrategicMap_CapturePlanarFrame(hidden);
    for (unsigned y = 0; y < 200; y++) {
        for (unsigned i = 0; i < 80; i++) {
            unsigned x = mono ? (i % 40) * 8 : (i / 4) * 16;
            unsigned bitWidth = mono ? 2 : 1;
            for (unsigned bit = 0; bit < 16; bit++) {
                unsigned px = x + bit / bitWidth;
                bool pane = y >= 24 && y < 144 && px >= 8 && px < 312;
                uint16 expected = pane ? 0x5a5a : visible[y * 80 + i];
                assert(((hidden[y * 80 + i] ^ expected) & (0x8000u >> bit)) == 0);
            }
        }
    }
}
int main(int argc, char **argv) {
    (void)argv;
    missing = argc > 1;
    for (unsigned mode = 0; mode < 2; mode++) {
        mono = mode != 0;
        check_region_backing();
        for (g_playerHouseID = 0; g_playerHouseID < 3; g_playerHouseID++) {
            for (unsigned i = 0; i < 256; i++) g_remap[i] = g_monoWidgetRemap[i] = i;
            g_remap[0x92] = 0x92 + 16 * g_playerHouseID;
            g_monoWidgetRemap[0x92] = 12;
            for (g_config.language = 0; g_config.language < 3; g_config.language++) {
                GUI_StrategicMap_PresentBackground();
                assert(!borrowed && !nativeMode);
            }
        }
    }
    assert(shows == 18);
}
"""
        with tempfile.TemporaryDirectory(prefix="planar-strategic-map-") as directory:
            c_file, binary = Path(directory) / "test.c", Path(directory) / "test"
            c_file.write_text(harness.replace("/* MAP */", production))
            compiler = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(compiler + ["-std=c99", "-DGCC_OPTIMIZE_SIZE=", "-O2", "-Wall", "-Wextra", "-Werror",
                                       str(c_file), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], cwd=directory, check=True)
            self.assertEqual(subprocess.run([str(binary), "missing"], cwd=directory).returncode, 17)

    def test_static_logo_uses_installed_artwork(self):
        source = (ROOT / "src/cutscene.c").read_text()
        production = "\n".join(function(source, name) for name in (
            "GameLoop_HasInstalledLogo", "GameLoop_PresentPlanarLogo"))
        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <setjmp.h>
#include <string.h>
typedef uint8_t uint8;
typedef uint16_t uint16;
enum { SCREEN_WIDTH = 320, SCREEN_HEIGHT = 200 };
static uint16 live[16000];
static uint8 g_palette_998A[768], mappedColour;
static bool mono, embedded, installed, original, corrupt, writing;
static unsigned loads, warnings, ends;
static jmp_buf diagnostic;
#define Warning(...) (++warnings)
static bool Video_Atari_Mono(void) { return mono; }
static bool AtariCPS_Name(const char *source, bool isMono, char name[13]) {
    assert(!strcmp(source, "AND.ENG") && mono == isMono);
    strcpy(name, mono ? "AND.PME" : "AND.PCE");
    return true;
}
typedef int AtariAsset;
#define ATARI_ASSET_INVALID (-1)
static AtariAsset AtariAsset_Open(const char *name, bool isMono) {
    assert(isMono == mono && !strcmp(name, mono ? "AND.PME" : "AND.PCE"));
    return installed ? 1 : ATARI_ASSET_INVALID;
}
static void AtariAsset_Close(AtariAsset asset) { assert(asset == 1); }
static bool File_Exists(const char *name) { assert(!strcmp(name, "AND.ENG")); return original; }
static bool AtariCPS_ReadPalette(const char *name, uint8 *palette) {
    assert(!strcmp(name, "AND.ENG") && !writing && palette[0] == 12);
    if (installed && embedded) palette[0] = 9;
    return installed;
}
static void Video_Atari_PresentPalette(const uint8 *palette) {
    assert(!writing); mappedColour = palette[0];
}
static uint16 *Video_Atari_LiveBegin(uint16 x, uint16 y, uint16 w, uint16 h) {
    assert(!x && !y && w == 320 && h == 200 && !writing);
    writing = true;
    return live;
}
static bool AtariCPS_Load(const char *name, uint16 variant, uint16 *page, const void *remap, void *sample) {
    assert(!strcmp(name, "AND.ENG") && installed && writing && page == live);
    assert(!variant && !remap && !sample && mappedColour == (embedded ? 9 : 12));
    ++loads;
    return !corrupt;
}
static void Video_Atari_LiveEnd(uint16 x, uint16 y, uint16 w, uint16 h) {
    assert(!x && !y && w == 320 && h == 200 && writing);
    writing = false;
    ++ends;
}
static void GUI_Atari_ArtworkError(const char *message, const char *source) {
    assert(!writing && !strcmp(message, "Missing or unusable artwork: ") && !strcmp(source, "AND.ENG"));
    longjmp(diagnostic, 1);
}
/* LOGO */
int main(void) {
    static const uint8 westwood[768] = {12};
    GameLoop_PresentPlanarLogo("AND.ENG", westwood);
    assert(warnings == 1 && loads == 0);
    original = true;
    if (!setjmp(diagnostic)) {
        GameLoop_PresentPlanarLogo("AND.ENG", westwood);
        assert(false);
    }
    assert(loads == 0 && ends == 0);
    original = false; installed = true; embedded = true;
    GameLoop_PresentPlanarLogo("AND.ENG", westwood);
    assert(loads == 1 && ends == 1 && g_palette_998A[0] == 9);
    mono = true; embedded = false;
    GameLoop_PresentPlanarLogo("AND.ENG", westwood);
    assert(loads == 2 && ends == 2 && g_palette_998A[0] == 12);
    corrupt = true;
    if (!setjmp(diagnostic)) {
        GameLoop_PresentPlanarLogo("AND.ENG", westwood);
        assert(false);
    }
    assert(loads == 3 && ends == 3);
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="planar-logo-") as directory:
            c_file, binary = Path(directory) / "test.c", Path(directory) / "test"
            c_file.write_text(harness.replace("/* LOGO */", production))
            compiler = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(compiler + ["-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                                       str(c_file), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], cwd=directory, check=True)

    def test_original_and_planar_replay(self):
        video = (ROOT / "src/video/video_atari.c").read_text()
        presenter = "\n".join(function(video, name) for name in (
            "Video_Atari_CopyColourRun", "Video_Atari_CopyMonoRun",
            "Video_Atari_MonoPenWords", "Video_Atari_PaintColour", "Video_Atari_PaintMono")) + r"""
static unsigned copyRuns;
static void counted_colour_copy(uint8 *dst, uint16 ds, const uint8 *src, uint16 ss,
                                uint16 groups, uint16 height) {
    copyRuns++;
    Video_Atari_CopyColourRun(dst, ds, src, ss, groups, height);
}
static void counted_mono_copy(uint8 *dst, uint16 ds, const uint8 *src, uint16 ss,
                              uint16 groups, uint16 height) {
    copyRuns++;
    Video_Atari_CopyMonoRun(dst, ds, src, ss, groups, height);
}
static const struct {
    void (*copyRun)(uint8 *, uint16, const uint8 *, uint16, uint16, uint16);
    void (*paint)(uint16 *, uint16, uint16, uint16, uint16, uint16, const uint16 *, uint16, uint8, int16, int16);
    uint8 xShift;
} rectangleBackend[] = {{counted_colour_copy, Video_Atari_PaintColour, 1},
    {counted_mono_copy, Video_Atari_PaintMono, 2}},
    *s_planarBackend = &rectangleBackend[0];
static inline uint16 Video_Atari_GroupWords(void) { return g_videoAtariMono ? 2 : 4; }
""" + "\n".join(function(video, name) for name in (
            "Video_Atari_PlanarOffset", "Video_Atari_CopyPlanar", "Video_Atari_PaintPlanar",
            "Video_Atari_MergePlanarRows", "Video_Atari_GetPlanarCacheInfo",
            "Video_Atari_PlanarMappingHash", "Video_Atari_PlanarDeltaChanged",
            "Video_Atari_EncodePlanarDelta", "Video_Atari_ApplyPlanarDelta",
            "Video_Atari_LiveBegin", "Video_Atari_LiveEnd",
            "Video_Atari_PublishPlanarRun", "Video_Atari_PublishPlanarRect",
            "Video_Atari_PresentRestoreStrided", "Video_Atari_PresentPlanarSubRect",
            "Video_Atari_PresentPlanarRect", "Video_Atari_BlitPlanarSprite"))
        gui = (ROOT / "src/gui/gui.c").read_text()
        fade = "\n".join(function(gui, name) for name in (
            "GUI_Screen_FadeInInternal", "GUI_Screen_FadeIn", "GUI_Screen_FadeInPlanar",
            "GUI_Screen_FadeInPlanarPage", "GUI_Screen_DissolvePlanarPage"))
        ownership = "\n".join(function(gui, name) for name in (
            "GUI_StrategicMap_ShowPlanarRect", "GUI_StrategicMap_DrawPlanarSprite",
            "GUI_StrategicMap_FlashPlanar"))
        palette_setter = "\n".join(function(video, name) for name in (
            "Video_Atari_MonoCoverage", "Video_Atari_SetMonoCoverage",
            "Video_SetPalette"))
        harness = r"""
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "atari_mono.h"
#include "atari_mono_palette.h"
static int failAllocation = -1, allocationCalls, liveAllocations;
static void *checked_malloc(size_t size) {
    if (allocationCalls++ == failAllocation) return NULL;
    void *p = malloc(size);
    if (p != NULL) liveAllocations++;
    return p;
}
static void *checked_calloc(size_t count, size_t size) {
    if (allocationCalls++ == failAllocation) return NULL;
    void *p = calloc(count, size);
    if (p != NULL) liveAllocations++;
    return p;
}
static void checked_free(void *p) {
    if (p != NULL) liveAllocations--;
    free(p);
}
#include "CODEC_HEADER"
static unsigned decompressions, imageCopies;
static void *counted_memcpy(void *dst, const void *src, size_t size) {
    if (size == 19200 || size == 17920) imageCopies++;
    return memcpy(dst, src, size);
}
static uint16 counted_format80(uint8 *dst, const uint8 *src, uint16 size) {
    decompressions++;
    return Format80_Decode(dst, src, size);
}
#define malloc checked_malloc
#define calloc checked_calloc
#define free checked_free
#define Format80_Decode counted_format80
#define memcpy counted_memcpy
#include "WSA_SOURCE"
#undef malloc
#undef calloc
#undef free
#undef Format80_Decode
#undef memcpy
WidgetProperties g_widgetProperties[22] = {{0, 0, 40, 200, 0, 0, 0}};
Screen g_screenActiveID = SCREEN_0;
static uint8 screens[4][64000];
static uint8 pens[256];
static uint16 visible[16000];
uint32 g_dirty_blocks[200];
#define dirtyScreen g_dirty_blocks
static FILE *files[8];
static unsigned encodes, publications, publishedGroups, warnings, fileReads, fileSeeks, sourceOpens;
static unsigned cacheOpens, cacheWrites, cacheDeletes;
static bool failCacheOpen, failCacheRead;
static int failCacheWord = -1, cacheWords;
static bool direct = true, cursorActive;
bool g_videoAtariMono;
static bool s_monoWhiteIsOne = true;
static AtariDitherLookup s_palette4BitDither;
void Video_Atari_PublishNativeRect(const uint16 *, const uint16 *,
    uint16, uint16, uint16, uint16, int16, int16);
#define Video_Atari_DisplayListFlush() ((void)0)
#define Video_Atari_RestoreTileCursor() ((void)0)
enum { MCH_ST, MCH_STE, MCH_MEGA_STE, MCH_TT, MCH_FALCON };
static int s_machine_type = MCH_STE;
uint16 g_viewportColumns = 15;
static bool s_presentMode, s_screen_needrepaint, s_minimapPaletteChanged;
static unsigned s_paletteGeneration;
#define s_palette4BitMap pens
static uint8 s_paletteMonoCoverage[256];
static uint8 Palette_FindClosestColor(uint8 r, uint8 g, uint8 b) { return (r + g + b) & 15; }
static void Video_Atari_UpdatePaletteLookups(int first, int count);
static void set_mapping(void) {
    for (unsigned c = 0; c < 256; c++)
        for (unsigned y = 0; y < 4; y++)
            for (unsigned x = 0; x < 4; x++)
                s_palette4BitDither.pens[y][x][c] = g_videoAtariMono ?
                    ((pens[c] >> ((y & 1) * 2 + (x & 1))) ^ (x >> 1) ^ (y >> 1)) & 1 : pens[c];
}
void Video_Atari_CursorPreloadIcons(void) {}
static void VsetRGB(int first, int count, uint8 *rgb) {
    (void)first; (void)count; (void)rgb; assert(false);
}
static void EsetPalette(int first, int count, uint16 *rgb) {
    (void)first; (void)count; (void)rgb; assert(false);
}
static uint16 cursorSaved[4];
enum { ST_PLANAR_LINE_BYTES = 160, CURSOR_ROW = 50, CURSOR_GROUP = 19 };
static uint16 *cursor_words(void) { return visible + CURSOR_ROW * 80 + CURSOR_GROUP * 4; }
static void cursor_draw(void) {
    for (unsigned p = 0; p < 4; p++) cursor_words()[p] = cursorSaved[p] | 0x2020;
}
void Warning(const char *format, ...) { (void)format; warnings++; }
void Error(const char *format, ...) { (void)format; assert(false); }
/* PALETTE */
static void Video_Atari_UpdatePaletteLookups(int first, int count) {
    assert(first >= 0 && count > 0 && first + count <= 256);
    if (g_videoAtariMono)
        for (int i = first; i < first + count; i++)
            Video_Atari_SetMonoCoverage(&s_palette4BitDither, i, s_paletteMonoCoverage[i]);
}
static void exercise_palette(void) {
    uint8 palette[768] = {0};
    for (unsigned i = 0; i < 256; i++) palette[i * 3] = 15;
    s_presentMode = true;
    Video_SetPalette(palette, 0, 256);
    assert(!s_screen_needrepaint && pens[215] == 15);
    for (unsigned i = 0; i < 256; i++) palette[i * 3] = 3;
    s_presentMode = false;
    Video_SetPalette(palette, 0, 256);
    assert(s_screen_needrepaint == !g_videoAtariMono && pens[215] == 3);
    s_screen_needrepaint = false;
    if (g_videoAtariMono) {
        unsigned generation = s_paletteGeneration;
        /* Same ST pen as (3,0,0) in the stub, but a much brighter source RGB. */
        uint8 brighter[] = {51, 48, 48};
        Video_SetPalette(brighter, 215, 1);
        assert(pens[215] == 3 && s_paletteGeneration == generation + 1);
        assert(s_paletteMonoCoverage[215] == 12 && s_paletteMonoCoverage[216] == 0);
        unsigned white = 0;
        for (unsigned y = 0; y < 4; y++)
            for (unsigned x = 0; x < 4; x++)
                white += s_palette4BitDither.pens[y][x][215];
        assert(white == 12 && !s_screen_needrepaint);
        Video_SetPalette(brighter, 215, 1);
        assert(s_paletteGeneration == generation + 1);
    }
}
FILE *fopendatadir(enum SearchDirectory directory, const char *name, const char *mode) {
    assert(directory == SEARCHDIR_PERSONAL_DATA_DIR);
    cacheOpens++;
    if (mode[0] == 'r' && failCacheRead) { errno = EACCES; return NULL; }
    if (mode[0] == 'w') {
        cacheWrites++; cacheWords = 0;
        if (failCacheOpen) { errno = EACCES; return NULL; }
    }
    return fopen(name, mode);
}
void File_Delete_Personal(const char *name) { cacheDeletes++; remove(name); }
bool fread_le_uint16(uint16 *value, FILE *file) {
    uint8 bytes[2];
    if (fread(bytes, 1, 2, file) != 2) return false;
    *value = READ_LE_UINT16(bytes); return true;
}
bool fread_le_uint32(uint32 *value, FILE *file) {
    uint8 bytes[4];
    if (fread(bytes, 1, 4, file) != 4) return false;
    *value = READ_LE_UINT32(bytes); return true;
}
bool fwrite_le_uint16(uint16 value, FILE *file) {
    uint8 bytes[2] = {value & 255, value >> 8};
    if (cacheWords++ == failCacheWord) return false;
    return fwrite(bytes, 1, 2, file) == 2;
}
bool fwrite_le_uint32(uint32 value, FILE *file) {
    uint8 bytes[4] = {value & 255, (value >> 8) & 255, (value >> 16) & 255, value >> 24};
    if (cacheWords++ == failCacheWord) return false;
    return fwrite(bytes, 1, 4, file) == 4;
}
uint8 File_Open_Ex(enum SearchDirectory directory, const char *name, uint8 mode) {
    (void)directory;
    assert(mode == FILE_MODE_READ);
    sourceOpens++;
    for (uint8 i = 0; i < 8; i++) if (files[i] == NULL) {
        files[i] = fopen(name, "rb"); assert(files[i] != NULL); return i;
    }
    assert(false); return 0;
}
bool File_Exists_Ex(enum SearchDirectory directory, const char *name, uint32 *size) {
    (void)directory; (void)size;
    FILE *file = fopen(name, "rb");
    if (file == NULL) return false;
    fclose(file); return true;
}
void File_Close(uint8 i) { assert(files[i]); fclose(files[i]); files[i] = NULL; }
uint32 File_Read(uint8 i, void *buffer, uint32 size) {
    fileReads++;
    return fread(buffer, 1, size, files[i]);
}
uint16 File_Read_LE16(uint8 i) {
    uint8 b[2]; assert(File_Read(i, b, 2) == 2); return READ_LE_UINT16(b);
}
uint32 File_Read_LE32(uint8 i) {
    uint8 b[4]; assert(File_Read(i, b, 4) == 4); return READ_LE_UINT32(b);
}
uint32 File_Seek(uint8 i, uint32 position, uint8 mode) {
    fileSeeks++;
    assert(fseek(files[i], (int32)position, mode == 0 ? SEEK_SET : mode == 1 ? SEEK_CUR : SEEK_END) == 0);
    return ftell(files[i]);
}
uint32 File_GetSize(uint8 i) {
    long position = ftell(files[i]);
    assert(fseek(files[i], 0, SEEK_END) == 0);
    long size = ftell(files[i]);
    assert(fseek(files[i], position, SEEK_SET) == 0);
    return size;
}
static bool frontBufferOnly;
bool GFX_Screen_IsActive(Screen screen) {
    return screen == SCREEN_ACTIVE || screen == g_screenActiveID;
}
void *GFX_Screen_Get_ByIndex(Screen screen) {
    if (screen == SCREEN_ACTIVE) screen = g_screenActiveID;
    assert(!frontBufferOnly || screen == SCREEN_0);
    assert(screen >= SCREEN_0 && screen <= SCREEN_3); return screens[screen];
}
void GFX_Screen_SetDirty_(uint16 left, uint16 top, uint16 right, uint16 bottom) {
    (void)left; (void)top; assert(right <= 320 && bottom <= 200);
}
bool Video_Atari_CursorDirect(void) { return direct; }
bool Video_Atari_PresentChunky(const void *src, uint16 stride, int16 x, int16 y,
                               uint16 width, uint16 height) {
    (void)src; (void)stride; (void)x; (void)y; (void)width; (void)height;
    assert(false); return false;
}
static unsigned native_word(unsigned stride, unsigned x, unsigned y, unsigned p) {
    return g_videoAtariMono ? y * stride + (p / 2) * (stride / 2) + (x * 2 + (p & 1)) / 16 :
        y * stride + (x / 16) * 4 + p;
}
static uint16 native_mask(unsigned x, unsigned p) {
    return 0x8000u >> (g_videoAtariMono ? (x * 2 + (p & 1)) & 15 : x & 15);
}
static bool native_pixel(const uint16 *src, unsigned stride, unsigned x, unsigned y, unsigned p) {
    return (src[native_word(stride, x, y, p)] & native_mask(x, p)) != 0;
}
static void native_put(uint16 *dst, unsigned stride, unsigned x, unsigned y, unsigned p, bool value) {
    uint16 *word = &dst[native_word(stride, x, y, p)], bit = native_mask(x, p);
    *word = (*word & ~bit) | (value ? bit : 0);
}
static bool expected_pixel(uint8 index, unsigned x, unsigned y, unsigned p) {
    if (g_videoAtariMono)
        return s_palette4BitDither.pens[(y * 2 + p / 2) & 3][(x * 2 + (p & 1)) & 3][index] ^
            !s_monoWhiteIsOne;
    return (s_palette4BitDither.pens[y & 3][x & 3][index] & (1u << p)) != 0;
}
void Video_Atari_PreparePlanar(const AtariDitherSource *source,
                              const AtariDitherLookup *lookup, uint16 *dst) {
    assert(lookup == NULL);
    encodes++;
    unsigned stride = ((source->width + 15) / 16) * 4;
    if (g_videoAtariMono) {
        AtariMonoPackedLookup packed;
        Video_Atari_MonoPreparePackedLookup(&packed, &s_palette4BitDither, 0, 256, s_monoWhiteIsOne);
        Video_Atari_MonoPackNative(source, &packed, dst, stride);
        return;
    }
    memset(dst, 0, stride * source->height * 2);
    for (unsigned y = 0; y < source->height; y++)
        for (unsigned x = 0; x < source->width; x++)
            for (unsigned p = 0; p < 4; p++)
                native_put(dst, stride, x, y, p,
                    expected_pixel(source->pixels[y * source->stride + x],
                        source->originX + x, source->originY + y, p));
}
void Video_Atari_EncodePlanarStrided(const uint8 *src, uint16 stride, uint16 *dst,
                                    uint16 width, uint16 height) {
    const AtariDitherSource source = {src, width, height, stride, 0, 0, 1, 1};
    Video_Atari_PreparePlanar(&source, NULL, dst);
}
static uint8 *Video_Atari_PlanarBase(void) { return (uint8 *)visible; }
static bool s_viewportBlitter;
static bool Video_Atari_CursorRectOverlap(uint8 *base, uint16 first, uint16 end,
                                         uint16 y, uint16 height) {
    assert(base == (uint8 *)visible && first < end && end <= 20 && y + height <= 200);
    assert(!cursorActive);
    return false;
}
static void Video_Atari_CursorEraseFull(void) { assert(false); }
static void Video_Atari_CursorSync(uint8 *base) { (void)base; assert(false); }
static void Video_Atari_PlanarFinishRun(uint8 *base, uint16 x, uint16 y,
                                       uint16 width, uint16 height) {
    assert(base == (uint8 *)visible);
    publications++;
    publishedGroups += width / 16 * height;
    if (cursorActive && y <= CURSOR_ROW && y + height > CURSOR_ROW &&
        x <= CURSOR_GROUP * 16 && x + width > CURSOR_GROUP * 16) {
        memcpy(cursorSaved, cursor_words(), 8);
        cursor_draw();
    }
}
bool g_screenViewportPlanar;
void GFX_Screen_ClearDirtyRect_(uint16 left, uint16 top, uint16 right, uint16 bottom) {
    for (unsigned y = top; y < bottom; y++)
        for (unsigned g = left / 16; g < (right + 15u) / 16; g++) dirtyScreen[y] &= ~(1u << g);
}
static bool Video_Atari_PlanarOverlaysOverlap(uint8 *base, uint16 x, uint16 y,
                                            uint16 width, uint16 height) {
    assert(base == (uint8 *)visible);
    return cursorActive && x < (CURSOR_GROUP + 1) * 16 && x + width > CURSOR_GROUP * 16 &&
           y <= CURSOR_ROW && y + height > CURSOR_ROW;
}
static void Video_Atari_PlanarMergePlain(uint16 *dst, uint16 mask, const uint16 *src) {
    for (unsigned p = 0; p < 4; p++) dst[p] = (dst[p] & ~mask) | (src[p] & mask);
}
static void Video_Atari_PlanarMergeGroup(uint8 *base, uint16 y, uint16 group,
                                       uint16 mask, const uint16 *src) {
    if (g_videoAtariMono) {
        for (unsigned x = 0; x < 16; x++)
            if (mask & (0x8000u >> x))
                for (unsigned p = 0; p < 4; p++)
                    native_put((uint16 *)base, 80, group * 16 + x, y, p,
                        native_pixel(src, 4, x, 0, p));
        publications++; publishedGroups++;
        return;
    }
    uint16 *dst = (uint16 *)base + y * 80 + group * 4;
    if (cursorActive && y == CURSOR_ROW && group == CURSOR_GROUP) {
        Video_Atari_PlanarMergePlain(cursorSaved, mask, src);
        cursor_draw();
    } else Video_Atari_PlanarMergePlain(dst, mask, src);
    publications++; publishedGroups++;
}
void Video_Atari_PublishNativeRect(const uint16 *pixels, const uint16 *masks,
    uint16 sourceWidth, uint16 sourceX, uint16 width, uint16 height, int16 x, int16 y) {
    assert(masks == NULL && x >= 0 && y >= 0);
    for (unsigned row = 0; row < height; row++)
        for (unsigned col = 0; col < width; col++)
            for (unsigned p = 0; p < 4; p++)
                native_put(visible, 80, x + col, y + row, p,
                    native_pixel(pixels, sourceWidth / 4, sourceX + col, row, p));
    GFX_Screen_ClearDirtyRect_(x & ~15, y, (x + width + 15) & ~15, y + height);
    publications++; publishedGroups += ((x + width + 15) / 16 - x / 16) * height;
}
/* PRESENTER */
static unsigned cells, sleeps, randomState;
static uint16 cellX[4000], cellY[4000], expectedX[4000], expectedY[4000];
static void record_cell(uint16 x, uint16 y) {
    assert(cells < 4000);
    cellX[cells] = x; cellY[cells++] = y;
}
static bool traced_region(void *wsa, uint16 x, uint16 y, uint16 left, uint16 top,
                          uint16 width, uint16 height) {
    assert(width == 8 && height == 2);
    record_cell(x + left, y + top);
    return WSA_PresentPlanarRegion(wsa, x, y, left, top, width, height);
}
static uint16 expectedCellWidth = 8;
static bool traced_page(const uint16 *pixels, uint16 stride, uint16 srcX, uint16 x, uint16 y,
                        uint16 width, uint16 height) {
    assert(stride == 160 && srcX == x && width == expectedCellWidth && height == 2);
    record_cell(x, y);
    return Video_Atari_PresentPlanarSubRect(pixels, stride, srcX, x, y, width, height);
}
static void GUI_Mouse_Hide_InRegion(uint16 x, uint16 y, uint16 right, uint16 bottom) {
    assert(x < right && y < bottom);
}
static void GUI_Mouse_Show_InRegion(void) {}
static uint16 Tools_RandomLCG_Range(uint16 low, uint16 high) {
    randomState = randomState * 1664525u + 1013904223u;
    return low + randomState % (high - low + 1);
}
static void Timer_Sleep(uint16 ticks) { assert(ticks == 1); sleeps++; }
static void GUI_Screen_Copy(int16 xs, int16 ys, int16 xd, int16 yd,
                            int16 width, int16 height, Screen src, Screen dst) {
    assert(xs == xd && ys == yd && width == 1 && height == 2);
    assert(src == SCREEN_1 && dst == SCREEN_0);
    record_cell(xd * 8, yd);
}
#define WSA_PresentPlanarRegion traced_region
#define Video_Atari_PresentPlanarSubRect traced_page
/* FADE */
#undef Video_Atari_PresentPlanarSubRect
#undef WSA_PresentPlanarRegion
typedef struct { uint16 *pixels, width, height; } GUI_PlanarSprite;
typedef struct { int16 index, arrow, offsetX, offsetY; } StrategicMapData;
static uint8 g_remap[256], testArrow, *g_sprites[514];
static unsigned mouseDepth, g_timerTimeout, flashTicks;
static void GUI_Mouse_Hide_Safe(void) { ++mouseDepth; }
static void GUI_Mouse_Show_Safe(void) { assert(mouseDepth == 1); --mouseDepth; }
static void sleepIdle(void) { assert(g_timerTimeout > 0 && !mouseDepth); --g_timerTimeout; ++flashTicks; }
static void GUI_Atari_ArtworkError(const char *message, const char *source) {
    fprintf(stderr, "%s %s\n", message, source ? source : "");
    abort();
}
static bool GUI_PreparePlanarSprite(GUI_PlanarSprite *frame, uint8 *sprite, uint16 x, uint16 y,
                                   const uint8 *remap) {
    assert(sprite && remap[*sprite] == *sprite + 1 && y >= 24);
    uint16 bit = 0x8000u >> (x & 15);
    frame->pixels = malloc(5 * sizeof(uint16));
    for (unsigned i = 0; i < 4; ++i) frame->pixels[i] = 0xffff;
    frame->pixels[4] = bit;
    frame->width = 16;
    frame->height = 1;
    return true;
}
/* OWNERSHIP */
static void exercise_ownership_flash(void) {
    static uint16 page[16000], before[16000];
    StrategicMapData data[20] = {{1, 0, 25, 30}};
    uint8 piece = 20, arrowRemap[256] = {0};
    testArrow = 30;
    g_sprites[505] = &testArrow;
    arrowRemap[testArrow] = testArrow + 1;
    g_remap[piece] = piece + 1;
    memset(page, 0, sizeof(page));
    memset(visible, 0, sizeof(visible));
    GUI_StrategicMap_DrawPlanarSprite(page, &piece, 17, 30, g_remap, true);
    GUI_StrategicMap_ShowPlanarRect(page, 16, 30, 48, 4);
    assert(!memcmp(page, visible, sizeof(page)));
    memcpy(before, page, sizeof(before));
    GUI_Mouse_Hide_Safe();
    GUI_StrategicMap_DrawPlanarSprite(NULL, &testArrow, 25, 30, arrowRemap, false);
    GUI_Mouse_Show_Safe();
    assert(memcmp(before, visible, sizeof(before)) && !memcmp(before, page, sizeof(page)));
    GUI_StrategicMap_FlashPlanar(page, 1, data, &piece, 17, 30, 30, 3, arrowRemap);
    assert(flashTicks == 80 && !mouseDepth && !g_timerTimeout);
    assert(memcmp(page, before, sizeof(page)) && !memcmp(visible, before, sizeof(before)));

    /* Erasure crosses the bottom boundary and restores exactly the saved scene. */
    memset(visible, 0x5a, sizeof(visible));
    for (unsigned p = 0; p < 4; p++) native_put(visible, 80, 155, 144, p, false);
    memcpy(page, visible, sizeof(page));
    GUI_Mouse_Hide_Safe();
    GUI_StrategicMap_DrawPlanarSprite(NULL, &testArrow, 155, 144, arrowRemap, false);
    assert(memcmp(visible, page, sizeof(page)));
    GUI_StrategicMap_ShowPlanarRect(page, 155, 136, 16, 16);
    GUI_Mouse_Show_Safe();
    assert(!memcmp(visible, page, sizeof(page)));
    memset(visible, 0, sizeof(visible));
}
static void exercise_credits_dissolve(void) {
    static uint16 target[16000];
    bool visited[76][36] = {{false}};
    for (unsigned i = 0; i < 16000; i++) target[i] = i * 271u;
    memset(visible, 0x5a, sizeof(visible));
    cells = sleeps = randomState = 0;
    expectedCellWidth = g_videoAtariMono ? 8 : 16;
    unsigned columns = 288 / expectedCellWidth;
    assert(GUI_Screen_DissolvePlanarPage(target, 16, 24, 288, 152, expectedCellWidth));
    assert(cells == columns * 76 && sleeps == 38);
    for (unsigned i = 0; i < cells; i++) {
        assert(cellX[i] >= 16 && (cellX[i] - 16) % expectedCellWidth == 0);
        assert(cellY[i] >= 24 && (cellY[i] - 24) % 2 == 0);
        unsigned x = (cellX[i] - 16) / expectedCellWidth, y = (cellY[i] - 24) / 2;
        assert(x < columns && y < 76 && !visited[y][x]);
        visited[y][x] = true;
    }
    for (unsigned i = 0; i < 16000; i++) {
        unsigned y = i / 80, x = g_videoAtariMono ? (i % 40) * 8 : (i % 80) / 4 * 16;
        assert(((uint16 *)visible)[i] == (x >= 16 && x < 304 && y >= 24 && y < 176 ? target[i] : 0x5a5a));
    }
    expectedCellWidth = 8;
    memset(visible, 0, sizeof(visible));
}
static void exercise_fade(WSAHeader *wsa) {
    static uint16 original[16000], target[16000];
    cells = sleeps = randomState = 0;
    GUI_Screen_FadeIn(1, 24, 1, 24, 38, 120, SCREEN_1, SCREEN_0);
    assert(cells == 2280 && sleeps == 30);
    memcpy(expectedX, cellX, sizeof(cellX)); memcpy(expectedY, cellY, sizeof(cellY));
    cells = sleeps = randomState = 0;
    memcpy(original, visible, sizeof(original));
    unsigned beforeEncodes = encodes, beforeDecodes = decompressions, beforeReads = fileReads;
    assert(GUI_Screen_FadeInPlanar(wsa, 1, 24, 38, 120));
    assert(cells == 2280 && sleeps == 30);
    assert(!memcmp(expectedX, cellX, sizeof(cellX)) && !memcmp(expectedY, cellY, sizeof(cellY)));
    bool visited[60][38] = {{false}};
    for (unsigned cell = 0; cell < cells; cell++) {
        unsigned x = (cellX[cell] - 8) / 8, y = (cellY[cell] - 24) / 2;
        assert(x < 38 && y < 60 && !visited[y][x]); visited[y][x] = true;
    }
    memcpy(target, visible, sizeof(target));
    memcpy(visible, original, sizeof(original));
    cells = sleeps = randomState = 0;
    assert(GUI_Screen_FadeInPlanarPage(target, 1, 24, 38, 120));
    assert(cells == 2280 && sleeps == 30);
    assert(!memcmp(expectedX, cellX, sizeof(cellX)) && !memcmp(expectedY, cellY, sizeof(cellY)));
    assert(!memcmp(visible, target, sizeof(target)));
    assert(encodes == beforeEncodes && decompressions == beforeDecodes && fileReads == beforeReads);
}
static void check_window(WSAHeader *wsa, unsigned left, unsigned top, bool padded) {
    for (unsigned y = 0; y < 200; y++)
        for (unsigned x = 0; x < 320; x++) {
            bool inside = x >= left && x < left + wsa->width && y >= top && y < top + wsa->height;
            for (unsigned plane = 0; plane < 4; plane++) {
                bool expected = inside ?
                    expected_pixel(screens[SCREEN_1][(y - top) * 320 + x - left], x - left, y - top, plane) :
                    padded && y >= top && y < top + wsa->height ?
                        g_videoAtariMono && !s_monoWhiteIsOne : !!(0xa55a & native_mask(x, plane));
                assert(native_pixel(visible, 80, x, y, plane) == expected);
            }
        }
}
static void exercise_intro(const char *name, const char *const *parents, unsigned count) {
    cursorActive = false;
    memset(screens, 0xcd, sizeof(screens));
    memset(screens[SCREEN_1], 0, sizeof(screens[SCREEN_1]));
    memset(dirtyScreen, 0, sizeof(dirtyScreen));
    for (unsigned i = 0; i < 16000; i++) visible[i] = 0xa55a;
    WSAHeader *original = WSA_LoadFile(name, NULL, 1, false, false);
    WSAHeader *prepared = WSA_LoadFile(name, NULL, 1, true, true);
    assert(original && prepared);
    assert(WSA_IsContinuation(prepared) == (count != 0));
    if (count != 0) {
        assert(WSA_PreparePlanarContinuation(prepared, parents, count));
        if (!strncmp(name, "CONT", 4)) {
            assert(WSA_Install(name, -1, parents, count));
            WSAHeader *installed = WSA_LoadInstalled(name, original->width, original->height);
            assert(installed);
            for (unsigned i = 0; i <= installed->frames; i++) {
                unsigned bytes = i == 0 ? installed->planar->groups * installed->height * 8 :
                    WSA_PlanarDeltaLength(prepared->planar->frames[i], 4);
                assert(!memcmp(installed->planar->frames[i], prepared->planar->frames[i], bytes));
            }
            WSA_Unload(installed);
        }
    }
    assert(WSA_GetFrameFormat(prepared) == WSA_FRAME_PLANAR);
    for (unsigned parent = 0; parent < count; parent++) {
        WSAHeader *previous = WSA_LoadFile(parents[parent], NULL, 1, false, false);
        assert(previous);
        for (unsigned frame = 0; frame < previous->frames; frame++)
            assert(WSA_DisplayFrame(previous, frame, 0, 0, SCREEN_1));
        WSA_Unload(previous);
    }
    unsigned x = prepared->width == 320 || !strcmp(name, "INTRO1.WSA") ? 0 : 8;
    unsigned y = x == 0 ? 0 : 24;
    static uint8 untouched[sizeof(screens)];
    for (unsigned step = 0; step < prepared->frames * 3u; step++) {
        unsigned frame = step < prepared->frames ? step :
            step < prepared->frames * 2u ? prepared->frames * 2u - step - 1 :
            (step * 7) % prepared->frames;
        assert(WSA_DisplayFrame(original, frame, 0, 0, SCREEN_1));
        if (!strncmp(name, "INTRO", 5))
            for (unsigned row = 0; row < original->height; row++)
                for (unsigned column = 0; column < original->width; column++) {
                    unsigned index = screens[SCREEN_1][row * 320 + column];
                    assert(index < 215 || index > 220);
                }
        memcpy(untouched, screens, sizeof(screens));
        unsigned beforeEncodes = encodes, beforeDecodes = decompressions, beforeReads = fileReads;
        assert(WSA_DisplayFrame(prepared, frame, x, y, SCREEN_0));
        assert(!memcmp(untouched, screens, sizeof(screens)));
        assert(encodes == beforeEncodes && decompressions == beforeDecodes && fileReads == beforeReads);
        check_window(prepared, x, y, false);
        if (step == 1 && x == 8 && prepared->width == 304) {
            native_put(visible, 80, 304, y, 0, !native_pixel(visible, 80, 304, y, 0));
            dirtyScreen[y] = 1u << 19;
            assert(WSA_DisplayFrame(prepared, frame, x, y, SCREEN_0));
            check_window(prepared, x, y, false);
        }
        if (step == 0 && x == 8 && prepared->width == 304 && prepared->height == 120) {
            for (unsigned i = 0; i < 16000; i++) visible[i] = 0xa55a;
            exercise_fade(prepared);
            check_window(prepared, x, y, false);
            assert(!memcmp(untouched, screens, sizeof(screens)));
        }
    }
    WSA_Unload(original);
    assert(rename(name, "INTRO.TMP") == 0);
    unsigned beforeReads = fileReads, beforeDecodes = decompressions, beforeEncodes = encodes;
    WSAHeader *cached = WSA_LoadFile(name, NULL, 1, true, true);
    assert(cached && cached->buffer == NULL && cached->fileContent == NULL);
    assert(WSA_IsContinuation(cached) == (count != 0));
    assert(fileReads == beforeReads && decompressions == beforeDecodes && encodes == beforeEncodes);
    for (unsigned frame = 0; frame < cached->frames; frame++) {
        assert(WSA_DisplayFrame(prepared, frame, x, y, SCREEN_2));
        assert(WSA_DisplayFrame(cached, frame, x, y, SCREEN_0));
        assert(!memcmp(cached->planar->pixels, prepared->planar->pixels,
                       (uint32)cached->planar->groups * cached->height * 8));
    }
    assert(!memcmp(untouched, screens, sizeof(screens)));
    assert(fileReads == beforeReads && decompressions == beforeDecodes && encodes == beforeEncodes);
    assert(rename("INTRO.TMP", name) == 0);
    WSA_Unload(cached); WSA_Unload(prepared);
    assert(liveAllocations == 0);
}
static void check_padded_image(WSAHeader *wsa) {
    for (unsigned row = 0; row < wsa->height; row++)
        for (unsigned x = 0; x < 320; x++)
            for (unsigned p = 0; p < 4; p++) {
                bool expected = x >= 8 && x < 312 ?
                    expected_pixel(screens[SCREEN_1][row * 320 + x - 8], x - 8, row, p) :
                    g_videoAtariMono && !s_monoWhiteIsOne;
                assert(native_pixel(wsa->planar->pixels, 80, x, row, p) == expected);
            }
}
static void exercise_left_intro(const char *name) {
    memset(screens[SCREEN_1], 0, sizeof(screens[SCREEN_1]));
    for (unsigned i = 0; i < 16000; i++) visible[i] = 0xa55a;
    WSAHeader *original = WSA_LoadFile(name, NULL, 1, false, false);
    WSAHeader *compact = WSA_LoadFile(name, NULL, 1, true, true);
    assert(original && compact && compact->intro == WSA_PLANAR_COMPACT);
    WSA_Unload(compact);
    unsigned beforeWrites = cacheWrites;
    WSAHeader *live = WSA_LoadIntro(name, true, 0);
    assert(live && live->intro == WSA_PLANAR_INTRO_LEFT && live->planar->groups == 20);
    assert(live->planar->composed == NULL && cacheWrites == beforeWrites + 1);
    WSA_Unload(live);
    live = WSA_LoadIntro(name, true, 0);
    assert(live && live->intro == WSA_PLANAR_INTRO_LEFT && cacheWrites == beforeWrites + 1);
    assert(!WSA_DisplayFrame(live, 0, 8, 24, SCREEN_0));
    unsigned copies = imageCopies, runs = copyRuns, presents = publications;
    for (unsigned step = 0; step <= live->frames; step++) {
        unsigned frame = step % live->frames;
        assert(WSA_DisplayFrame(original, frame, 0, 0, SCREEN_1));
        unsigned reads = fileReads, decodes = decompressions, conversions = encodes;
        assert(WSA_DisplayFrame(live, frame, 0, 0, SCREEN_0));
        assert(live->planar->screen == visible);
        assert(imageCopies == copies + 1);
        assert(copyRuns == runs && publications == presents);
        assert(fileReads == reads && decompressions == decodes && encodes == conversions);
        check_window(live, 0, 0, true);
    }
    WSA_Unload(live);
    WSA_Unload(original);
}
static void exercise_padded_intro(const char *name, const char *const *parents, unsigned count) {
    cursorActive = false;
    memset(screens, 0, sizeof(screens));
    memset(dirtyScreen, 0, sizeof(dirtyScreen));
    for (unsigned i = 0; i < 16000; i++) visible[i] = 0xa55a;
    /* A previous compact cache must be recoded, not mistaken for screen-stride data. */
    WSAHeader *compact = WSA_LoadFile(name, NULL, 1, true, true);
    assert(compact);
    if (count != 0) assert(WSA_PreparePlanarContinuation(compact, parents, count));
    assert(compact->planar && compact->planar->groups == 19 && !compact->intro);
    WSA_Unload(compact);
    unsigned beforeWarnings = warnings, beforeWrites = cacheWrites;
    WSAHeader *prepared = WSA_LoadIntro(name, true, 8);
    assert(prepared && prepared->intro && warnings == beforeWarnings + 1);
    if (count != 0) assert(WSA_PreparePlanarContinuation(prepared, parents, count));
    assert(prepared->planar && prepared->planar->groups == 20 && prepared->planar->composed == NULL);
    assert(cacheWrites == beforeWrites + 1);
    char cache[13];
    assert(WSA_PlanarFilename(name, cache));
    FILE *file = fopen(cache, "rb");
    uint8 header[56];
    assert(file && fread(header, 1, sizeof(header), file) == sizeof(header));
    fclose(file);
    assert((READ_LE_UINT16(header + 10) & 4) != 0 && READ_LE_UINT32(header + 52) == 19200);
    assert(READ_LE_UINT16(header + 6) == 304 && READ_LE_UINT16(header + 8) == 120);
    for (unsigned parent = 0; parent < count; parent++) {
        WSAHeader *previous = WSA_LoadFile(parents[parent], NULL, 1, false, false);
        assert(previous);
        for (unsigned frame = 0; frame < previous->frames; frame++)
            assert(WSA_DisplayFrame(previous, frame, 0, 0, SCREEN_1));
        WSA_Unload(previous);
    }
    WSAHeader *original = WSA_LoadFile(name, NULL, 1, false, false);
    assert(original);
    uint16 unstarted = prepared->frameCurrent;
    unsigned unstartedCopies = imageCopies;
    assert(!WSA_DisplayFrame(prepared, 0, 0, 24, SCREEN_0));
    assert(prepared->frameCurrent == unstarted && imageCopies == unstartedCopies);
    unsigned initial = prepared->frames - 1;
    assert(WSA_DisplayFrame(original, initial, 0, 0, SCREEN_1));
    unsigned oldPublications = publications, oldCopies = copyRuns;
    assert(WSA_DisplayFrame(prepared, initial, 8, 24, SCREEN_1));
    assert(prepared->planar->screen == NULL && publications == oldPublications && copyRuns == oldCopies);
    check_padded_image(prepared);
    for (unsigned i = 0; i < 16000; i++) assert(visible[i] == 0xa55a);
    exercise_fade(prepared);
    check_window(prepared, 8, 24, false);
    uint16 retained[9600];
    memcpy(retained, prepared->planar->pixels, sizeof(retained));
    static uint8 untouched[sizeof(screens)];
    for (unsigned step = 0; step < prepared->frames * 3u + 4; step++) {
        unsigned frame = step < prepared->frames ? step :
            step < prepared->frames * 2u ? prepared->frames * 2u - step - 1 :
            (step * 7) % prepared->frames;
        assert(WSA_DisplayFrame(original, frame, 0, 0, SCREEN_1));
        memcpy(untouched, screens, sizeof(screens));
        unsigned beforeEncodes = encodes, beforeReads = fileReads, beforeDecodes = decompressions;
        unsigned beforeImages = imageCopies;
        oldPublications = publications; oldCopies = copyRuns;
        dirtyScreen[23] = dirtyScreen[24] = dirtyScreen[143] = dirtyScreen[144] = 0xfffff;
        assert(WSA_DisplayFrame(prepared, frame, 8, 24, SCREEN_ACTIVE));
        assert(prepared->planar->screen == visible + 24 * 80);
        assert(!memcmp(retained, prepared->planar->pixels, sizeof(retained)));
        assert(imageCopies == beforeImages + (step == 0));
        assert(copyRuns == oldCopies && publications == oldPublications);
        assert(encodes == beforeEncodes && fileReads == beforeReads && decompressions == beforeDecodes);
        assert(!memcmp(untouched, screens, sizeof(screens)));
        assert(dirtyScreen[23] == 0xfffff && dirtyScreen[144] == 0xfffff);
        assert(dirtyScreen[24] == 0 && dirtyScreen[143] == 0);
        check_window(prepared, 8, 24, true);
    }
    /* Repeated frames remain copy-free; private preparation detaches only once. */
    unsigned frame = prepared->frameCurrent, beforeImages = imageCopies;
    assert(WSA_DisplayFrame(prepared, frame, 8, 24, SCREEN_0));
    assert(imageCopies == beforeImages);
    assert(!WSA_DisplayFrame(prepared, prepared->frames, 8, 24, SCREEN_0));
    assert(!WSA_DisplayFrame(prepared, frame, 0, 24, SCREEN_0));
    assert(!WSA_DisplayFrame(prepared, frame, 8, 81, SCREEN_0));
    assert(prepared->frameCurrent == frame && imageCopies == beforeImages);
    static uint16 unchanged[16000];
    memcpy(unchanged, visible, sizeof(visible));
    assert(WSA_DisplayFrame(prepared, frame, 8, 24, SCREEN_2));
    assert(prepared->planar->screen == NULL && imageCopies == beforeImages + 1);
    assert(!memcmp(unchanged, visible, sizeof(visible)));
    check_padded_image(prepared);
    frame = (frame + 1) % prepared->frames;
    assert(WSA_DisplayFrame(original, frame, 0, 0, SCREEN_1));
    assert(WSA_DisplayFrame(prepared, frame, 8, 24, SCREEN_2));
    check_padded_image(prepared);
    exercise_fade(prepared);
    assert(WSA_DisplayFrame(prepared, frame, 8, 24, SCREEN_0));
    check_window(prepared, 8, 24, true);
    /* A regional request also recovers the current image from the live accumulator. */
    beforeImages = imageCopies;
    assert(WSA_PresentPlanarRegion(prepared, 8, 24, 0, 0, 8, 2));
    assert(prepared->planar->screen == NULL && imageCopies == beforeImages + 1);
    check_padded_image(prepared);
    WSA_Unload(original);
    assert(rename(name, "PADDED.TMP") == 0);
    unsigned beforeReads = fileReads, beforeDecodes = decompressions, beforeEncodes = encodes;
    WSAHeader *cached = WSA_LoadIntro(name, false, 8);
    assert(cached && cached->intro && cached->planar && cached->buffer == NULL);
    assert(WSA_IsContinuation(cached) == (count != 0));
    assert(fileReads == beforeReads && decompressions == beforeDecodes && encodes == beforeEncodes);
    for (unsigned step = 0; step < cached->frames * 2u + 3; step++) {
        frame = (step * 7) % cached->frames;
        assert(WSA_DisplayFrame(prepared, frame, 8, 24, SCREEN_2));
        assert(WSA_DisplayFrame(cached, frame, 8, 24, SCREEN_0));
        assert(!memcmp(visible + 24 * 80, prepared->planar->pixels, 19200));
    }
    assert(fileReads == beforeReads && decompressions == beforeDecodes && encodes == beforeEncodes);
    assert(rename("PADDED.TMP", name) == 0);
    WSA_Unload(cached); WSA_Unload(prepared);
    /* General loading must never interpret an intro canvas as a compact image. */
    beforeWarnings = warnings;
    compact = WSA_LoadFile(name, NULL, 1, true, true);
    assert(compact && !compact->intro && warnings == beforeWarnings + 1);
    if (count != 0) assert(WSA_PreparePlanarContinuation(compact, parents, count));
    assert(compact->planar && compact->planar->groups == 19);
    WSA_Unload(compact);
    prepared = WSA_LoadIntro(name, false, 8);
    assert(prepared && prepared->intro);
    if (count != 0) assert(WSA_PreparePlanarContinuation(prepared, parents, count));
    assert(prepared->planar && prepared->planar->groups == 20);
    WSA_Unload(prepared);
    assert(liveAllocations == 0);
}
static void exercise_subrect(void) {
    uint8 source[128];
    uint16 pixels[32];
    for (unsigned i = 0; i < sizeof(source); i++) source[i] = i * 11;
    Video_Atari_EncodePlanarStrided(source, 64, pixels, 64, 2);
    const unsigned widths[] = {1, 8, 16, 33};
    for (unsigned phase = 0; phase < 16; phase++)
        for (unsigned sx = 0; sx < 32; sx++)
            for (unsigned size = 0; size < 4; size++) {
                unsigned x = 16 + phase, width = widths[size];
                if (width > 64 - sx) width = 64 - sx;
                for (unsigned i = 0; i < 16000; i++) visible[i] = 0xa55a;
                assert(Video_Atari_PresentPlanarSubRect(pixels, 32, sx, x, 100, width, 2));
                for (unsigned y = 0; y < 2; y++)
                    for (unsigned dx = 0; dx < 112; dx++) {
                        for (unsigned p = 0; p < 4; p++) {
                            bool expected = dx >= x && dx < x + width ?
                                expected_pixel(source[y * 64 + sx + dx - x], sx + dx - x, y, p) :
                                !!(0xa55a & native_mask(dx, p));
                            assert(native_pixel(visible, 80, dx, 100 + y, p) == expected);
                        }
                    }
            }
    assert(!Video_Atari_PresentPlanarSubRect(pixels, 32, 63, 0, 0, 2, 1));
    assert(!Video_Atari_PresentPlanarSubRect(pixels, 32, 0, 319, 0, 2, 1));
}
static void compare_frame(WSAHeader *prepared, const uint16 *overlay, const uint16 *masks) {
    unsigned groups = prepared->planar->groups;
    for (unsigned y = 0; y < prepared->height; y++)
        for (unsigned x = 0; x < prepared->width; x++) {
            unsigned bit = 0x8000u >> (x & 15), group = x / 16;
            uint8 expected = screens[SCREEN_1][y * 320 + x];
            for (unsigned p = 0; p < 4; p++) {
                assert(native_pixel(prepared->planar->pixels, groups * 4, x, y, p) ==
                    expected_pixel(expected, x, y, p));
                bool output = (masks[y * groups + group] & bit) ?
                    native_pixel(overlay, groups * 4, x, y, p) : expected_pixel(expected, x, y, p);
                bool shown = native_pixel(visible, 80, x + 128, y + 48, p);
                if (cursorActive && y + 48 == CURSOR_ROW && group + 8 == CURSOR_GROUP)
                    shown = (cursorSaved[p] & bit) != 0;
                assert(shown == output);
            }
        }
    if (prepared->width & 15) {
        for (unsigned y = 0; y < prepared->height; y++)
            for (unsigned x = prepared->width; x < groups * 16; x++)
                for (unsigned p = 0; p < 4; p++) {
                    bool shown = native_pixel(visible, 80, x + 128, y + 48, p);
                    if (cursorActive && y + 48 == CURSOR_ROW && x / 16 + 8 == CURSOR_GROUP)
                        shown = (cursorSaved[p] & native_mask(x + 128, p)) != 0;
                    assert(shown == !!(0xa55a & native_mask(x + 128, p)));
                }
    }
}
static void exercise(const char *name, bool disk) {
    allocationCalls = 0;
    WSAHeader *original = WSA_LoadFile(name, NULL, disk ? 1 : 0, false, false);
    WSAHeader *prepared = WSA_LoadFile(name, NULL, disk ? 1 : 0, false, false);
    assert(original && prepared && WSA_GetFrameFormat(prepared) == WSA_FRAME_CHUNKY);
    unsigned width = prepared->width, height = prepared->height;
    uint8 *saved = malloc(prepared->bufferLength);
    memcpy(saved, prepared->buffer, prepared->bufferLength);
    unsigned before = encodes;
    assert(WSA_PreparePlanar(prepared, width, height));
    assert(encodes == before + prepared->frames);
    assert(!memcmp(saved, prepared->buffer, prepared->bufferLength));
    assert(WSA_GetFrameFormat(prepared) == WSA_FRAME_PLANAR);
    assert(WSA_PreparePlanar(prepared, width, height));
    assert(!WSA_PreparePlanar(prepared, width - 1, height));
    free(saved);
    memset(screens, 0, sizeof(screens));
    for (unsigned i = 0; i < 16000; i++) visible[i] = 0xa55a;
    cursorActive = !g_videoAtariMono && width == 184 && height == 112;
    memcpy(cursorSaved, cursor_words(), 8);
    if (cursorActive) cursor_draw();
    unsigned groups = prepared->planar->groups;
    uint16 *overlay = calloc(groups * height * 4, sizeof(uint16));
    uint16 *masks = calloc(groups * height, sizeof(uint16));
    masks[0] = 0x8000; /* An opaque black overlay pixel. */
    masks[groups * height - 1] = 0x5555;
    overlay[(groups * height - 1) * 4] = 0x5555;
    for (unsigned step = 0; step < prepared->frames * 3u + 9; step++) {
        uint16 frame = step < prepared->frames * 2 ? step % prepared->frames :
            (step * 7 + prepared->frames / 2) % prepared->frames;
        assert(WSA_DisplayFrame(original, frame, 0, 0, SCREEN_1));
        unsigned oldEncodes = encodes, oldDecodes = decompressions, oldReads = fileReads;
        assert(WSA_DisplayFrame(prepared, frame, 128, 48, SCREEN_2));
        bool force = step == prepared->frames;
        if (force) { masks[0] = 0xf000; overlay[1] = 0xf000; }
        memset(dirtyScreen, 0, sizeof(dirtyScreen));
        if (step == 2) dirtyScreen[48 + height / 2] = (1u << 8) | (1u << 7);
        uint32 expectedDirty[200];
        for (unsigned y = 0; y < height; y++)
            expectedDirty[y] = force ? (1u << groups) - 1 :
                prepared->planar->dirty[y] | ((dirtyScreen[y + 48] >> 8) & ((1u << groups) - 1));
        assert(WSA_PresentPlanar(prepared, 128, 48, overlay, masks, force));
        assert(encodes == oldEncodes && decompressions == oldDecodes && fileReads == oldReads);
        compare_frame(prepared, overlay, masks);
        unsigned oldPublications = publications;
        assert(WSA_DisplayFrame(prepared, frame, 128, 48, SCREEN_2));
        assert(WSA_PresentPlanar(prepared, 128, 48, overlay, masks, false));
        assert(publications == oldPublications);
        for (unsigned y = 0; y < height; y++)
            assert((dirtyScreen[y + 48] & (expectedDirty[y] << 8)) == 0);
        if (step == 2) assert(dirtyScreen[48 + height / 2] & (1u << 7));
    }
    assert(!WSA_DisplayFrame(prepared, prepared->frames, 128, 48, SCREEN_2));
    /* Foreground redraw after playback stopped: no new WSA frame or overlay build. */
    unsigned damagedRow = 48 + height - 1;
    for (unsigned x = 128; x < 144; x++)
        for (unsigned p = 0; p < 4; p++)
            native_put(visible, 80, x, damagedRow, p, !native_pixel(visible, 80, x, damagedRow, p));
    dirtyScreen[damagedRow] = (1u << 8) | (1u << 7);
    unsigned oldEncodes = encodes, oldDecodes = decompressions, oldReads = fileReads;
    unsigned oldGroups = publishedGroups;
    assert(WSA_PresentPlanar(prepared, 128, 48, overlay, masks, false));
    compare_frame(prepared, overlay, masks);
    assert(publishedGroups == oldGroups + 1);
    assert(dirtyScreen[damagedRow] == (1u << 7));
    assert(encodes == oldEncodes && decompressions == oldDecodes && fileReads == oldReads);
    assert(!WSA_PresentPlanar(prepared, 321, 48, overlay, masks, false));
    assert(!WSA_PresentPlanar(prepared, 128, 48, overlay, NULL, false));
    WSA_Unload(prepared);
    WSA_Unload(original);
    free(overlay); free(masks);
    cursorActive = false;
    assert(liveAllocations == 0);
}
static void exercise_cache(const char *name) {
    char cache[13];
    assert(WSA_PlanarFilename(name, cache));
    unsigned oldOpens = cacheOpens;
    WSAHeader *original = WSA_LoadFile(name, NULL, 0, false, false);
    assert(original && cacheOpens == oldOpens);
    unsigned oldWrites = cacheWrites;
    assert(WSA_PresentPlanarPreview(name, NULL, 0, 128, 48, original->width, original->height));
    assert(cacheWrites == oldWrites + 1);
    WSAHeader *prepared = WSA_LoadFile(name, NULL, 0, false, true);
    assert(prepared && prepared->planar && cacheWrites == oldWrites + 1);
    FILE *file = fopen(cache, "rb");
    assert(file);
    char magic[4];
    assert(fread(magic, 1, 4, file) == 4 && !memcmp(magic, "PWS5", 4));
    assert(fseek(file, 56, SEEK_SET) == 0);
    for (unsigned i = 0; i < prepared->planar->groups * prepared->height * 4u; i++) {
        uint8 bytes[2];
        uint16 word = prepared->planar->frames[0][i];
        assert(fread(bytes, 1, 2, file) == 2);
        assert(bytes[0] == word >> 8 && bytes[1] == (word & 255));
    }
    fclose(file);
    assert(rename(name, "SOURCE.TMP") == 0);
    unsigned oldReads = fileReads, oldDecodes = decompressions, oldEncodes = encodes;
    WSAHeader *preview = WSA_LoadPlanar(name, cache, NULL, 0, false, true);
    assert(preview && preview->frames == 0 && preview->planar->pixels == NULL &&
        preview->planar->composed == NULL);
    assert(!memcmp(preview->planar->frames[0], prepared->planar->frames[0],
        prepared->planar->groups * prepared->height * 8u));
    WSA_Unload(preview);
    assert(WSA_PresentPlanarPreview(name, NULL, 0, 128, 48, original->width, original->height));
    uint32 *caller = malloc(64000);
    assert(caller);
    memset(caller, 0xa5, 64000);
    WSAHeader *cached = WSA_LoadFile(name, caller, 64000, false, true);
    assert(cached == (void *)caller && cached->planar);
    assert(cached->buffer == NULL && cached->fileContent == NULL && !cached->flags.malloced);
    for (unsigned i = sizeof(*cached); i < 64000; i++)
        assert(((uint8 *)caller)[i] == 0xa5);
    assert(fileReads == oldReads && decompressions == oldDecodes && encodes == oldEncodes);
    assert(cacheWrites == oldWrites + 1);
    WSAHeader *owned = WSA_LoadFile(name, NULL, 1, false, true);
    assert(owned && owned->planar && owned->flags.malloced && owned->buffer == NULL);
    WSA_Unload(owned);
    assert(fileReads == oldReads && decompressions == oldDecodes && encodes == oldEncodes);
    assert(cached->frames == prepared->frames && cached->width == prepared->width &&
           cached->height == prepared->height && cached->flags.noAnimation == prepared->flags.noAnimation);
    unsigned groups = cached->planar->groups, height = cached->height;
    for (unsigned i = 0; i <= cached->frames; i++) {
        unsigned bytes = i == 0 ? groups * height * 8 : WSA_PlanarDeltaLength(prepared->planar->frames[i], 4);
        assert(!memcmp(cached->planar->frames[i], prepared->planar->frames[i], bytes));
    }
    assert(rename("SOURCE.TMP", name) == 0);
    for (unsigned i = 0; i < 16000; i++) visible[i] = 0xa55a;
    memset(screens, 0, sizeof(screens));
    memset(dirtyScreen, 0, sizeof(dirtyScreen));
    uint16 *overlay = calloc(groups * height * 4, 2), *masks = calloc(groups * height, 2);
    for (unsigned step = 0; step < cached->frames * 2u + 3; step++) {
        uint16 frame = (step * 7) % cached->frames;
        assert(WSA_DisplayFrame(original, frame, 0, 0, SCREEN_1));
        oldReads = fileReads; oldDecodes = decompressions; oldEncodes = encodes;
        assert(WSA_DisplayFrame(cached, frame, 128, 48, SCREEN_2));
        assert(WSA_PresentPlanar(cached, 128, 48, NULL, NULL, false));
        compare_frame(cached, overlay, masks);
        assert(fileReads == oldReads && decompressions == oldDecodes && encodes == oldEncodes);
    }
    free(overlay); free(masks);
    if (!strcmp(name, "TEST.WSA")) {
        unsigned seeks = fileSeeks, opens = sourceOpens;
        assert(WSA_Install(name, -1, NULL, 0));
        /* Header/seed and streaming passes each open once; no frame seeks. */
        assert(sourceOpens - opens == 2 && fileSeeks - seeks == 5);
        WSAHeader *installed = WSA_LoadInstalled(name, original->width, original->height);
        assert(installed);
        for (unsigned i = 0; i <= installed->frames; i++) {
            unsigned bytes = i == 0 ? groups * height * 8 : WSA_PlanarDeltaLength(prepared->planar->frames[i], 4);
            assert(!memcmp(installed->planar->frames[i], prepared->planar->frames[i], bytes));
        }
        WSA_Unload(installed);
    }
    WSA_Unload(cached);
    WSA_Unload(cached);
    free(caller);
    WSA_Unload(prepared);
    WSA_Unload(original);
    assert(liveAllocations == 0);
    oldOpens = cacheOpens;
    original = WSA_LoadFile(name, NULL, 0, false, false);
    assert(original && !original->planar && cacheOpens == oldOpens);
    WSA_Unload(original);
    original = WSA_LoadFile(name, NULL, 0, true, true);
    assert(original && original->planar && cacheOpens > oldOpens);
    WSA_Unload(original);
    assert(liveAllocations == 0);
}
static void cache_failures(const char *name) {
    char cache[13];
    assert(WSA_PlanarFilename(name, cache));
    FILE *file = fopen(cache, "rb");
    assert(file && fseek(file, 0, SEEK_END) == 0);
    unsigned size = ftell(file);
    rewind(file);
    uint8 *good = malloc(size), *bad = malloc(size + 1);
    assert(fread(good, 1, size, file) == size);
    fclose(file);
    unsigned imageBytes = READ_LE_UINT32(good + 52);
    for (unsigned variant = 0; variant < 11; variant++) {
        memcpy(bad, good, size);
        unsigned length = size;
        switch (variant) {
            case 0: bad[0] = 'X'; break;
            case 1: bad[4] = bad[5] = 0xff; break; /* Invalid frame count. */
            case 2: bad[6] = bad[7] = 0; break; /* Invalid geometry. */
            case 3: bad[10] = 8; break; /* Unknown flags. */
            case 4: memset(bad + 52, 0xff, 4); break; /* Oversized/odd block. */
            case 5: length = 11; break;
            case 6: length--; break;
            case 7: bad[size] = 0; length++; break; /* Trailing data. */
            case 8: bad[56 + imageBytes + 6] = 0xff; break; /* Delta exceeds its row. */
            case 9: bad[12] ^= 1; break; /* Native layout / mono polarity mismatch. */
            case 10: /* Older recording version is rebuilt. */
                bad[3] = '4'; length -= 40; memmove(bad + 12, good + 52, length - 12); break;
        }
        file = fopen(cache, "wb"); assert(file);
        assert(fwrite(bad, 1, length, file) == length); fclose(file);
        unsigned before = warnings;
        WSAHeader *wsa = WSA_LoadFile(name, NULL, 0, false, true);
        assert(wsa && wsa->planar && warnings == before + 1);
        WSA_Unload(wsa);
        assert(liveAllocations == 0);
    }
    free(good); free(bad);
    failCacheRead = true;
    unsigned beforeRead = warnings;
    WSAHeader *readFallback = WSA_LoadFile(name, NULL, 0, false, true);
    failCacheRead = false;
    assert(readFallback && readFallback->planar && warnings == beforeRead + 1);
    WSA_Unload(readFallback);
    assert(liveAllocations == 0);
    for (int fault = 0; fault < 9; fault++) {
        failAllocation = fault; allocationCalls = 0;
        unsigned before = warnings;
        WSAHeader *wsa = WSA_LoadFile(name, NULL, 0, false, true);
        failAllocation = -1;
        assert(wsa && wsa->planar && warnings == before + 1);
        WSA_Unload(wsa);
        assert(liveAllocations == 0);
    }
    for (unsigned variant = 0; variant < 2; variant++) {
        remove(cache);
        failCacheOpen = variant == 0;
        failCacheWord = variant == 1 ? 4 : -1;
        unsigned before = warnings, oldDeletes = cacheDeletes;
        WSAHeader *wsa = WSA_LoadFile(name, NULL, 0, false, true);
        failCacheOpen = false; failCacheWord = -1;
        assert(wsa && wsa->planar && warnings == before + 1);
        assert(cacheDeletes == oldDeletes + (variant == 1));
        file = fopen(cache, "rb"); assert(file == NULL);
        WSA_Unload(wsa);
        assert(liveAllocations == 0);
    }
    direct = false;
    unsigned oldOpens = cacheOpens;
    WSAHeader *wsa = WSA_LoadFile(name, NULL, 0, false, true);
    assert(wsa && !wsa->planar && cacheOpens == oldOpens);
    WSA_Unload(wsa);
    direct = true;
    assert(liveAllocations == 0);
}
static void exercise_mapping_cache(void) {
    char cache[13];
    assert(WSA_PlanarFilename("TEST.WSA", cache));
    assert(WSA_Install("TEST.WSA", -1, NULL, 0));
    FILE *file = fopen(cache, "r+b");
    assert(file && fseek(file, 16, SEEK_SET) == 0);
    /* Earlier PWS5 files carry a mapping hash and mask here. */
    assert(fwrite("OLD!", 1, 4, file) == 4 && fclose(file) == 0);
    unsigned oldReads = fileReads, oldEncodes = encodes, oldWrites = cacheWrites, before = warnings;
    s_palette4BitDither.pens[0][0][31] ^= 1; /* A used index changes mapping. */
    assert(rename("TEST.WSA", "MAPPING.TMP") == 0);
    WSAHeader *prepared = WSA_LoadFile("TEST.WSA", NULL, 0, false, true);
    assert(prepared && prepared->planar && prepared->buffer == NULL);
    assert(fileReads == oldReads && encodes == oldEncodes &&
        cacheWrites == oldWrites && warnings == before);
    WSA_Unload(prepared);
    assert(rename("MAPPING.TMP", "TEST.WSA") == 0);
    s_palette4BitDither.pens[0][0][31] ^= 1;
    assert(liveAllocations == 0);
}
int main(int argc, char **argv) {
    assert(argc > 2);
    bool hitOnly = strstr(argv[1], "-hit") != NULL;
    g_videoAtariMono = !strncmp(argv[1], "mono", 4);
    s_monoWhiteIsOne = strcmp(argv[1], "mono-inverted") != 0;
    s_planarBackend = &rectangleBackend[g_videoAtariMono];
    exercise_ownership_flash();
    exercise_credits_dissolve();
    argc--; argv++;
    exercise_palette();
    for (unsigned i = 0; i < 256; i++) pens[i] = (i * i + i * 3 + 5) & 15;
    pens[0] = pens[12] = 0;
    set_mapping();
    if (hitOnly) {
        const char *names[] = {"COEXIST.WSA", "PADDED.WSA"};
        for (unsigned i = 0; i < 2; i++) {
            assert(rename(names[i], "COEXIST.TMP") == 0);
            unsigned oldReads = fileReads, oldEncodes = encodes, oldWrites = cacheWrites;
            WSAHeader *cached = i == 0 ? WSA_LoadFile(names[i], NULL, 0, false, true) :
                WSA_LoadInstalledCutscene(names[i], 8, true);
            assert(cached && cached->planar && cached->buffer == NULL);
            assert(cached->intro == (i == 1 ? WSA_PLANAR_INTRO_CENTER : WSA_PLANAR_COMPACT));
            if (i == 0) {
                assert(WSA_LoadInstalledCutscene(names[i], 8, true) == NULL);
                uint16 width = cached->width, height = cached->height;
                WSAHeader *installed = WSA_LoadInstalled(names[i], width, height);
                assert(installed && installed->planar && installed->frames == cached->frames);
                WSA_Unload(installed);
                assert(WSA_PresentInstalledPreview(names[i], 128, 48, width, height));
                assert(!WSA_PresentInstalledPreview(names[i], 128, 48, width + 1, height));

                /* With the original back in place, a missing installed cache
                 * must still not open or convert the original WSA. */
                char cache[13];
                assert(WSA_PlanarFilename(names[i], cache));
                assert(rename("COEXIST.TMP", names[i]) == 0);
                assert(rename(cache, "CACHE.TMP") == 0);
                assert(WSA_LoadInstalled(names[i], width, height) == NULL);
                assert(!WSA_PresentInstalledPreview(names[i], 128, 48, width, height));
                assert(rename("CACHE.TMP", cache) == 0);
                assert(rename(names[i], "COEXIST.TMP") == 0);
            }
            assert(fileReads == oldReads && encodes == oldEncodes && cacheWrites == oldWrites);
            WSA_Unload(cached);
            assert(rename("COEXIST.TMP", names[i]) == 0 && liveAllocations == 0);
        }
        return 0;
    }
    unsigned initialWarnings = warnings;
    assert(WSA_LoadFile("BAD.WSA", NULL, 0, false, false) == NULL);
    assert(warnings == initialWarnings + 1 && liveAllocations == 0);
    for (int i = 1; i < argc; i++) {
        exercise(argv[i], false);
        exercise(argv[i], true);
        exercise_cache(argv[i]);
    }
    cache_failures(argv[1]);
    exercise_mapping_cache();
    exercise_subrect();
    const char *one[] = {"TEST.WSA"}, *two[] = {"TEST.WSA", "CONT1.WSA"};
    exercise_intro("CONT1.WSA", one, 1);
    exercise_intro("CONT2.WSA", two, 2);
    exercise_padded_intro("PADDED.WSA", NULL, 0);
    exercise_left_intro("LEFT.WSA");
    const char *paddedParents[] = {"PADDED.WSA"};
    exercise_padded_intro("PADCONT.WSA", paddedParents, 1);
    if (File_Exists("INTRO1.WSA")) {
        const char *independent[] = {"INTRO1.WSA", "INTRO2.WSA", "INTRO3.WSA", "INTRO4.WSA",
            "INTRO5.WSA", "INTRO6.WSA", "INTRO7A.WSA", "INTRO8A.WSA", "INTRO9.WSA",
            "INTRO10.WSA", "INTRO11.WSA", "WESTWOOD.WSA"};
        for (unsigned i = 0; i < sizeof(independent) / sizeof(*independent); i++)
            exercise_intro(independent[i], NULL, 0);
        exercise_left_intro("WESTWOOD.WSA");
        const char *seven[] = {"INTRO7A.WSA"}, *eight[] = {"INTRO8A.WSA", "INTRO8B.WSA"};
        exercise_intro("INTRO7B.WSA", seven, 1);
        exercise_intro("INTRO8B.WSA", eight, 1);
        exercise_intro("INTRO8C.WSA", eight, 2);
        for (unsigned i = 1; i < sizeof(independent) / sizeof(*independent) - 1; i++)
            exercise_padded_intro(independent[i], NULL, 0);
        exercise_padded_intro("INTRO7B.WSA", seven, 1);
        exercise_padded_intro("INTRO8B.WSA", eight, 1);
        exercise_padded_intro("INTRO8C.WSA", eight, 2);
    }
    for (int fault = 0; fault < 16; fault++) {
        allocationCalls = 0;
        WSAHeader *wsa = WSA_LoadFile(argv[1], NULL, 0, false, false);
        uint8 *saved = malloc(wsa->bufferLength);
        memcpy(saved, wsa->buffer, wsa->bufferLength);
        failAllocation = fault; allocationCalls = 0;
        unsigned beforeWarnings = warnings;
        bool ready = WSA_PreparePlanar(wsa, wsa->width, wsa->height);
        failAllocation = -1;
        assert(!memcmp(saved, wsa->buffer, wsa->bufferLength));
        if (!ready) {
            assert(warnings == beforeWarnings + 1);
            assert(WSA_GetFrameFormat(wsa) == WSA_FRAME_CHUNKY);
            memset(screens, 0, sizeof(screens));
            assert(WSA_DisplayFrame(wsa, 0, 0, 0, SCREEN_1));
            assert(pens[screens[SCREEN_1][0]] == pens[31]);
        }
        WSA_Unload(wsa); free(saved);
        assert(liveAllocations == 0);
    }
    WSAHeader *wsa = WSA_LoadFile(argv[1], NULL, 0, false, false);
    assert(!WSA_PreparePlanar(wsa, wsa->width - 1, wsa->height));
    direct = false;
    assert(!WSA_PreparePlanar(wsa, wsa->width, wsa->height));
    direct = true;
    wsa->flags.hasNoFirstFrame = true;
    assert(!WSA_PreparePlanar(wsa, wsa->width, wsa->height));
    wsa->flags.hasNoFirstFrame = false;
    assert(WSA_PreparePlanar(wsa, wsa->width, wsa->height));
    assert(WSA_DisplayFrame(wsa, 0, 128, 48, SCREEN_0));
    unsigned beforePublication = publications;
    assert(WSA_DisplayFrame(wsa, 1, 128, 48, SCREEN_ACTIVE));
    assert(publications > beforePublication);
    beforePublication = publications;
    frontBufferOnly = true;
    assert(WSA_DisplayFrame(wsa, 0, 128, 48, SCREEN_1));
    frontBufferOnly = false;
    assert(publications == beforePublication);
    WSA_Unload(wsa);
    static uint8 callerBuffer[65536];
    wsa = WSA_LoadFile(argv[1], callerBuffer, sizeof(callerBuffer), false, false);
    assert(wsa == (void *)callerBuffer && WSA_PreparePlanar(wsa, wsa->width, wsa->height));
    WSA_Unload(wsa);
    assert(liveAllocations == 0 && WSA_GetFrameFormat(wsa) == WSA_FRAME_CHUNKY);
    WSA_Unload(wsa);
    return 0;
}
"""
        harness = (harness.replace("WSA_SOURCE", str(ROOT / "src/wsa.c"))
                   .replace("CODEC_HEADER", str(ROOT / "src/codec/format80.h"))
                   .replace("/* PRESENTER */", presenter).replace("/* FADE */", fade)
                   .replace("/* OWNERSHIP */", ownership).replace("/* PALETTE */", palette_setter))
        with tempfile.TemporaryDirectory(prefix="wsa-planar-") as directory:
            folder = Path(directory)
            c_file, binary = folder / "test.c", folder / "test"
            c_file.write_text(harness)
            files = {"TEST.WSA": fixture()}
            files["COEXIST.WSA"] = fixture()
            bad = bytearray(fixture())
            struct.pack_into("<H", bad, 6, 32)
            (folder / "BAD.WSA").write_bytes(bad)
            archive = ROOT / "MENTAT.PAK"
            if archive.exists():
                files.update(archive_wsas(archive))
            for name, data in files.items():
                (folder / name).write_bytes(data)
            for name in ("CONT1.WSA", "CONT2.WSA"):
                (folder / name).write_bytes(continuation_fixture())
            (folder / "PADDED.WSA").write_bytes(intro_fixture())
            (folder / "LEFT.WSA").write_bytes(intro_fixture())
            (folder / "PADCONT.WSA").write_bytes(continuation_fixture(intro_fixture()))
            intro = ROOT / "INTRO.PAK"
            if intro.exists():
                for name, data in archive_wsas(intro).items():
                    (folder / name).write_bytes(data)
            compiler = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(compiler + shlex.split(os.environ.get("TEST_CFLAGS", "")) +
                                     ["-std=c99", "-DTOS", "-O2", "-Wall", "-Wextra", "-Werror",
                                      "-I", str(ROOT / "include"), "-I", str(ROOT / "src/video"), str(c_file),
                                      str(ROOT / "src/codec/format40.c"),
                                      str(ROOT / "src/codec/format80.c"),
                                      str(ROOT / "src/video/atari_mono.c"),
                                      str(ROOT / "src/video/atari_dither.c"), "-o", str(binary)], check=True)
            subprocess.run([str(binary), "colour", *files], cwd=folder, check=True)
            colour_cache = (folder / "COEXIST.PWS").read_bytes()
            colour_intro_cache = (folder / "PADDED.PWS").read_bytes()
            subprocess.run([str(binary), "mono", *files], cwd=folder, check=True)
            self.assertEqual((folder / "COEXIST.PWS").read_bytes(), colour_cache)
            self.assertEqual((folder / "PADDED.PWS").read_bytes(), colour_intro_cache)
            mono_cache = (folder / "COEXIST.PWM").read_bytes()
            mono_intro_cache = (folder / "PADDED.PWM").read_bytes()
            subprocess.run([str(binary), "colour-hit", *files], cwd=folder, check=True)
            self.assertEqual((folder / "COEXIST.PWM").read_bytes(), mono_cache)
            self.assertEqual((folder / "PADDED.PWM").read_bytes(), mono_intro_cache)
            subprocess.run([str(binary), "mono-hit", *files], cwd=folder, check=True)
            subprocess.run([str(binary), "mono-inverted", *files], cwd=folder, check=True)
            self.assertEqual((folder / "COEXIST.PWS").read_bytes(), colour_cache)
            self.assertEqual((folder / "PADDED.PWS").read_bytes(), colour_intro_cache)

    def test_mentat_overlay_cache(self):
        source = (ROOT / "src/gui/mentat.c").read_text()
        start = source.index("typedef struct MentatPlanarOverlay")
        end = source.index("\nbool GUI_Mentat_PresentInstalledStill", start)
        production = source[start:end]
        shoulder = source[source.index("static struct MentatPlanarShoulder"):source.index("\nvoid GUI_Mentat_FreePlanarFrames")]
        draw_frame = function(source, "GUI_Mentat_DrawFrame")
        animation = function(source, "GUI_Mentat_Animation")
        opacity = function((ROOT / "src/gui/gui.c").read_text(), "GUI_DrawSpriteOpacity")
        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t uint8;
typedef uint16_t uint16;
typedef int16_t int16;
typedef uint32_t uint32;
enum { SCREEN_WIDTH = 320, SCREEN_HEIGHT = 200, SCREEN_0 = 0, SCREEN_2 = 2 };
#define DRAWSPRITE_FLAG_REMAP 0x100
#define GUI_SPRITE_COLOUR_EMBEDDED 0xfe
#define GUI_SPRITE_ID_UNKNOWN 0xffff
enum { HOUSE_HARKONNEN, HOUSE_ATREIDES, HOUSE_ORDOS };
enum { MENTAT_EYES, MENTAT_MOUTH, MENTAT_OTHER };
static uint16 g_curWidgetWidth = 23, g_curWidgetHeight = 112;
static uint16 g_curWidgetXBase = 16, g_curWidgetYBase = 48;
static uint16 g_shoulderLeft = 131, g_shoulderTop = 58, g_playerHouseID;
static uint8 s_otherLeft = 72, s_otherTop = 152;
static uint8 sprite, *g_sprites[480];
static uint8 *s_mentatSprites[3][5];
static uint32 g_timerGUI;
static bool g_disableOtherMovement, g_interrogation;
static uint8 s_eyesLeft = 40, s_eyesTop = 80, s_eyesRight = 60, s_eyesBottom = 88;
static uint8 s_mouthLeft = 40, s_mouthTop = 96, s_mouthRight = 60, s_mouthBottom = 104;
static unsigned shoulders, shoulderEncodes, presents, stillPresents;
static uint16 generation;
static uint16 g_curWidgetIndex = 8;
static uint8 g_curWidgetFGColourBlink = 233;
typedef struct { uint8 width; const uint8 *data; } FontChar;
#define FONT_CHAR_PRESENT(fc) ((fc)->data != NULL)
typedef int8_t int8;
typedef struct { uint16 count, height; FontChar chars[256]; } Font;
typedef struct { const Font *font; int spacing; uint8 colours[16]; } GUITextState;
enum { GLYPH_MAX_CHARS = 128, GLYPH_LINE_UNSUPPORTED = 0xFFFF };
static Font font = { .count = 128, .height = 8, .chars = { ['X'] = {3, (const uint8 *)"x"} } };
static GUITextState style;
static int8 g_fontCharOffset = -2;
static uint16 g_mouseRegionLeft = 1, g_mouseRegionTop = 2, g_mouseRegionRight = 318, g_mouseRegionBottom = 197;
static uint16 g_mouseX = 12, g_mouseY = 3, g_mouseSpriteHotspotY = 4;
static unsigned saves, restores;
static uint16 live[40 * 80];
static unsigned planarLines;
static unsigned otherDraws, warnings;
#define Warning(...) (warnings++)
static void Mouse_SetRegion(uint16 l, uint16 t, uint16 r, uint16 b) {
    g_mouseRegionLeft = l; g_mouseRegionTop = t; g_mouseRegionRight = r; g_mouseRegionBottom = b;
}
static void GUI_Mouse_SetPosition(uint16 x, uint16 y) {
    assert(x == g_mouseX);
    g_mouseY = y;
}
static bool Video_Atari_PresentSave(int x, int y, uint16 width, uint16 height, uint8 *dst) {
    assert(x == 0 && y == 0 && width == 320 && height == 40);
    memcpy(dst, live, sizeof(live));
    saves++;
    return true;
}
static bool Video_Atari_PresentRestore(int x, int y, uint16 width, uint16 height, const uint8 *src) {
    assert(x == 0 && y == 0 && width == 320 && height == 40);
    memcpy(live, src, sizeof(live));
    restores++;
    return true;
}
static void GUI_TextState_Get(GUITextState *state) { *state = style; }
static void GUI_TextState_Set(const GUITextState *state) { style = *state; }
static void GUI_DrawText_Wrapper(const char *text, int x, int y, uint8 fg, uint8 bg, int flags) {
    assert(!text && x == 0 && y == 0 && fg == 233 && bg == 0 && (flags == 0x31 || flags == 0x32));
    style = (GUITextState){ .font = &font, .spacing = -1, .colours = {0, 233, 12, 12, 6} };
}
static bool GUI_Glyph_Usable(const Font *candidate) { return candidate == &font; }
static uint16 GUI_Glyph_LineAtY(const Font *candidate, const uint8 *colours, const char *text,
                              uint16 phase, uint16 groups, uint16 rows, uint16 *pixels,
                              uint16 stride, uint16 *masks, uint16 maskStride, uint16 y) {
    assert(candidate == &font && colours[1] == 233 && colours[2] == 12);
    if (masks == NULL) {
        assert(strcmp(text, "X") == 0 && (y == 1 || y == 9));
        assert(phase == 4 && groups == 20 && rows == 40 - y && stride == 80 && maskStride == 0);
        assert(g_fontCharOffset == -1);
        *pixels = 0x1234;
        return 1;
    }
    assert(strcmp(text, "X") == 0 && (y == 3 || y == 11));
    assert(phase == 5 && groups == 12 && rows == 112 - y && stride == 48 && maskStride == 12);
    planarLines++;
    *masks |= 0x0600;
    masks[11] |= 0x0180; /* Last visible pixel and first padding pixel. */
    *pixels |= 0x0600;
    return 12;
}
static uint8 Sprite_GetWidth(uint8 *src) { assert(src == &sprite); return 96; }
static uint8 Sprite_GetHeight(uint8 *src) { assert(src == &sprite); return 48; }
static uint16 Video_Atari_GetPaletteGeneration(void) { return generation; }
static void GUI_Mouse_Hide_InRegion(unsigned left, unsigned top, unsigned right, unsigned bottom) {
    (void)left; (void)top; (void)right; (void)bottom;
}
static void GUI_Mouse_Show_InRegion(void) {}
static unsigned Input_Test(unsigned key) { (void)key; return 0; }
static unsigned Mouse_InsideRegion(int left, int top, int right, int bottom) {
    (void)left; (void)top; (void)right; (void)bottom; return 0;
}
static uint16 Tools_RandomLCG_Range(uint16 low, uint16 high) {
    return low == 1 && high == 3 ? 1 : high;
}
static void GUI_DrawSprite(unsigned screenID, const uint8 *src, unsigned id,
                            unsigned colour, unsigned x, unsigned y, unsigned window, int flags) {
    if (screenID == SCREEN_0) {
        assert(src == &sprite && id == GUI_SPRITE_ID_UNKNOWN && colour == 0xfe);
        if (x == s_otherLeft && y == s_otherTop) otherDraws++;
        return;
    }
    assert(false);
    (void)window; (void)flags;
}
static void GUI_DrawSpriteToBuffer(uint8 *dst, uint16 width, uint16 height, const uint8 *src, int16 x, int16 y) {
    assert(src == &sprite && width == 112 && height == 50 && x == 3 && y == 2);
    shoulders++;
    dst[y * width + x] = 12;
    dst[y * width + x + 1] = 0; /* Opaque colour 0. */
    dst[(y + 1) * width + x] = 31;
    dst[(y + 1) * width + x + 2] = 82;
}
static void GUI_DrawSpriteMask(uint8 *dst, uint16 width, uint16 height, const uint8 *src,
                               int x, int y, int flags, ...) {
    assert(src == &sprite && width == 112 && height == 50 && x == 3 && y == 2);
    assert(flags == DRAWSPRITE_FLAG_REMAP);
    va_list ap;
    va_start(ap, flags);
    const uint8 *map = va_arg(ap, const uint8 *);
    assert(va_arg(ap, int) == 1);
    for (unsigned i = 0; i < 256; i++) assert(map[i] == 1);
    va_end(ap);
    dst[y * width + x] = dst[y * width + x + 1] = 1;
    dst[(y + 1) * width + x] = dst[(y + 1) * width + x + 2] = 1;
}
static void encode(const uint8 *src, uint16 stride, uint16 *dst, uint16 width, uint16 height) {
    memset(dst, 0, width * height / 2);
    for (unsigned y = 0; y < height; y++)
        for (unsigned x = 0; x < width; x++)
            for (unsigned p = 0; p < 4; p++)
                if ((src[y * stride + x] == 12 ? 0 : src[y * stride + x] & 15) & (1u << p))
                    dst[y * (width / 4) + (x / 16) * 4 + p] |= 0x8000u >> (x & 15);
}
static void Video_Atari_EncodePlanar(const uint8 *src, uint16 *dst, uint16 width, uint16 height) {
    assert(width == 112 && height == 50);
    shoulderEncodes++;
    encode(src, width, dst, width, height);
}
static uint32 Video_Atari_PlanarOffset(uint16 stride, uint16 x, uint16 y) {
    return y * stride + x / 4;
}
static void Video_Atari_MergePlanarRows(uint16 *dst, uint16 dstStride,
       const uint16 *src, uint16 srcStride, const uint16 *masks, uint16 maskStride,
       uint16 groups, uint16 height) {
    for (unsigned y = 0; y < height; y++)
        for (unsigned group = 0; group < groups; group++)
            for (unsigned p = 0; p < 4; p++) {
                uint16 mask = masks[y * maskStride + group];
                uint16 *d = dst + y * dstStride + group * 4 + p;
                *d = (*d & ~mask) | (src[y * srcStride + group * 4 + p] & mask);
            }
}
static void GUI_Mouse_Hide_InWidget(uint16 widget) { assert(widget == 8); }
static void GUI_Mouse_Show_InWidget(void) {}
static void Video_Atari_DisplayListFlush(void) {}
static void Video_Atari_PresentPlanarText(const uint16 *pixels, const uint16 *masks,
                                         uint16 width, uint16 height, uint16 x, uint16 y) {
    assert(width == 192 && height == 112 && x == 128 && y == 48);
    assert((pixels[3 * 48] & 0x0600) == 0x0600 && masks[10 * 12] == 0x1800);
    stillPresents++;
}
static bool WSA_PresentPlanar(void *wsa, uint16 x, uint16 y, const uint16 *pixels,
                              const uint16 *masks, bool force) {
    assert(wsa == &sprite && x == 128 && y == 48 && force);
    assert(masks[3 * 12] == 0 && masks[10 * 12] == 0x1800);
    assert(pixels[(11 * 12) * 4] == 0x1000);
    presents++;
    return true;
}
/* OPACITY */
/* DRAW FRAME */
/* ANIMATION */
/* SHOULDER */
/* OVERLAY */
int main(void) {
    g_sprites[397] = &sprite;
    MentatPlanarOverlay *overlay = GUI_Mentat_CreatePlanarOverlay();
    assert(overlay && overlay->width == 192 && overlay->height == 112);
    assert(GUI_Mentat_PresentPlanarFrame(&sprite, overlay, NULL, 0));
    assert(presents == 1 && shoulders == 1 && shoulderEncodes == 1);
    assert(GUI_Mentat_PresentPlanarFrame(NULL, overlay, "X\0X", 1));
    assert(GUI_Mentat_PresentPlanarFrame(NULL, overlay, "X\0X", 1));
    assert(stillPresents == 1);
    for (unsigned y = 0; y < 112; y++)
        for (unsigned x = 0; x < 192; x++) {
            bool expected = (y == 3 && (x == 5 || x == 6 || x == 183)) ||
                (y == 10 && (x == 3 || x == 4)) || (y == 11 && (x == 3 || x == 5));
            bool mask = !!(overlay->masks[y * 12 + x / 16] & (0x8000u >> (x & 15)));
            assert(mask == expected);
        }
    assert(overlay->pixels[(10 * 12) * 4] == 0);
    assert(overlay->masks[10 * 12] & (0x8000u >> 4)); /* Black is not a hole. */
    assert(!GUI_Mentat_BuildPlanarOverlay(overlay, "X\0X", 1));
    assert(planarLines == 1 && shoulders == 1);
    assert(GUI_Mentat_BuildPlanarOverlay(overlay, "X\0X", 2));
    assert(overlay->masks[11 * 12] & (0x8000u >> 6));
    assert((overlay->pixels[(11 * 12) * 4] & 0x0600) == 0x0200); /* Shoulder wins at x=5. */
    assert(planarLines == 3 && shoulders == 1 && style.font == NULL);
    assert(!GUI_Mentat_PresentPlanarFrame(NULL, overlay, "X\0X\rX\0X", 3));
    assert(planarLines == 4 && shoulders == 1 && warnings == 1);
    assert(!overlay->ready && stillPresents == 1); /* Never publish a partial build. */
    GUI_Mentat_FreePlanarOverlay(overlay);
    GUI_Mentat_FreePlanarOverlay(NULL);
    overlay = GUI_Mentat_CreatePlanarOverlay();
    assert(overlay && shoulderEncodes == 1);
    GUI_Mentat_FreePlanarOverlay(overlay);
    generation++;
    overlay = GUI_Mentat_CreatePlanarOverlay();
    assert(overlay && shoulderEncodes == 2);
    GUI_Mentat_FreePlanarOverlay(overlay);
    free((void *)s_planarShoulder.pixels);
    /* Foreground animation must not rebuild the WSA overlay. */
    g_playerHouseID = HOUSE_ATREIDES;
    s_otherLeft = 72; s_otherTop = 152;
    for (unsigned part = 0; part < 3; part++)
        for (unsigned i = 0; i < 5; i++) s_mentatSprites[part][i] = &sprite;
    g_timerGUI = 10;
    GUI_Mentat_Animation(0);
    assert(otherDraws == 0);
    g_timerGUI = 71;
    GUI_Mentat_Animation(0);
    assert(otherDraws == 1 && planarLines == 4);
    MentatNarration strip = {0};
    GUITextState narrationStyle;
    memset(live, 0x55, sizeof(live));
    assert(!GUI_Mentat_BeginNarration(&strip, &narrationStyle, "X\0\xff", 2));
    assert(saves == 0 && g_mouseRegionTop == 2);
    assert(GUI_Mentat_BeginNarration(&strip, &narrationStyle, "X\rX\0X", 2));
    assert(saves == 1 && g_mouseRegionTop == 44 && g_mouseY == 44);
    GUI_Mentat_PresentNarration(&strip, &narrationStyle, "X\rX");
    assert(live[80] == 0x1234 && live[9 * 80] == 0x1234 && live[9 * 80 + 1] == 0x5555);
    GUI_Mentat_PresentNarration(&strip, &narrationStyle, "X");
    assert(live[80] == 0x1234 && live[9 * 80] == 0x5555);
    GUI_Mentat_EndNarration(&strip);
    GUI_Mentat_EndNarration(&strip);
    assert(restores == 3 && strip.background == NULL && g_fontCharOffset == -2);
    assert(g_mouseRegionLeft == 1 && g_mouseRegionTop == 2 &&
           g_mouseRegionRight == 318 && g_mouseRegionBottom == 197);
    for (unsigned i = 0; i < sizeof(live) / sizeof(*live); i++) assert(live[i] == 0x5555);
    GUI_Mentat_Animation(0);
    assert(otherDraws == 1);
    g_disableOtherMovement = true;
    g_timerGUI = 1000;
    GUI_Mentat_Animation(0);
    assert(otherDraws == 1);
    return 0;
}
"""
        mentat_header = (ROOT / "src/gui/mentat.h").read_text()
        narration = mentat_header[mentat_header.index("typedef struct MentatNarration"):mentat_header.index(
            "\n\nextern bool GUI_Mentat_BeginNarration")]
        harness = (harness.replace("/* OPACITY */", opacity).replace("/* DRAW FRAME */", draw_frame)
                   .replace("/* ANIMATION */", animation).replace("/* SHOULDER */", shoulder)
                   .replace("/* OVERLAY */", narration + "\n" + production))
        with tempfile.TemporaryDirectory(prefix="mentat-overlay-") as directory:
            c_file, binary = Path(directory) / "test.c", Path(directory) / "test"
            c_file.write_text(harness)
            compiler = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(compiler + ["-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                                      str(c_file), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_mentat_native_animation_sprites(self):
        gui = (ROOT / "src/gui/gui.c").read_text()
        draw = function(gui, "GUI_DrawSpriteInternal")
        mentat = (ROOT / "src/gui/mentat.c").read_text()
        sprites = mentat[mentat.index("enum { MENTAT_EYES"):mentat.index("\nbool g_interrogation")]
        cache = mentat[mentat.index("#ifndef ATARI_ST_ONLY\nstatic GUI_PlanarSprite s_planarFrames"):mentat.index(
            "\n#else\nvoid GUI_Mentat_PreparePlanarFrames")]
        cache += "\n#endif\n"
        disk_cache = mentat[mentat.index("typedef struct MentatFrameHeader"):mentat.index(
            "\n#endif\n\nstatic void GUI_Mentat_LoadPlanarRoom")]
        widget = (ROOT / "src/gui/widget.c").read_text()
        widget_cache = widget[widget.index("typedef struct WidgetSpriteDraw"):widget.index(
            "\n#endif", widget.index("static bool GUI_Widget_DrawPreparedSprite"))]
        harness = r"""
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "file.h"
#include "gui/gui.h"
#include "gui/widget.h"
#include "os/endian.h"
#include "os/math.h"
#include "sprites.h"
#include "video/atari_mono.h"
#include "video/video.h"
WidgetProperties g_widgetProperties[22] = {{0, 0, 40, 200, 0, 0, 0}};
Screen g_screenActiveID = SCREEN_0;
static uint8 screen[64000];
static uint8 reference[96 * 48];
static unsigned presents, dirty, chunkyLookups;
static uint8 *s_spriteBatchBuf;
static uint16 s_spriteBatchStride;
static int16 s_spriteBatchOriginX, s_spriteBatchOriginY, s_spriteBatchW, s_spriteBatchH;
void *GFX_Screen_Get_ByIndex(Screen screenID) {
    assert(screenID == SCREEN_0);
    chunkyLookups++;
    return screen;
}
#undef GFX_Screen_SetDirty
void GFX_Screen_SetDirty(Screen screenID, uint16 left, uint16 top, uint16 right, uint16 bottom) {
    assert(screenID == SCREEN_0 && left < right && top < bottom);
    dirty++;
}
bool Video_Atari_CursorDirect(void) { return true; }
void Video_Atari_GetPlanarCacheInfo(VideoAtariPlanarCacheInfo *info) { info->format = 1; }
static uint16 Format80_Decode(uint8 *dst, const uint8 *src, uint16 size) {
    (void)dst; (void)src; (void)size; assert(false); return 0;
}
void GUI_Widget_Viewport_RepairTiles(int16 left, int16 top, int16 right, int16 bottom) {
    (void)left; (void)top; (void)right; (void)bottom; assert(false);
}
bool Video_Atari_PresentChunkyTransparent(const void *pixels, uint16 stride,
                                                 int16 x, int16 y, uint16 width, uint16 height) {
    const uint8 *src = pixels;
    assert(x == 72 && y == 152 && width == 96 && height == 48 && stride == 96);
    memcpy(reference, src, sizeof(reference));
    for (unsigned row = 0; row < height; row++)
        for (unsigned col = 0; col < width; col++)
            assert(src[row * stride + col] == (row < 8 && col >= 56 ? 0 : 81));
    presents++;
    return true;
}
/* DRAW */
/* BUFFER */
/* SPRITES */
static uint8 s_otherLeft = 72, s_otherTop = 152;
static uint8 s_eyesLeft = 40, s_eyesTop = 80, s_mouthLeft = 56, s_mouthTop = 96;
bool g_videoDisplayListActive;
static bool g_disableOtherMovement, mono, whiteIsOne;
static uint16 generation;
static unsigned preparations, publications, fallbacks, hides, shows;
static AtariDitherLookup lookup;
static AtariMonoPackedLookup packed;
static unsigned left, top, spriteWidth, spriteHeight;
static const uint8 *expectedSprite;
#define Warning(...) assert(false)
uint8 Sprite_GetWidth(uint8 *sprite) { return sprite ? sprite[3] : 0; }
uint8 Sprite_GetHeight(uint8 *sprite) { return sprite ? sprite[2] : 0; }
uint16 Video_Atari_GetPaletteGeneration(void) { return generation; }
void GUI_Mouse_Hide_InRegion(uint16 x, uint16 y, uint16 right, uint16 bottom) {
    assert(x == left && y == top && right == x + spriteWidth && bottom == y + spriteHeight);
    hides++;
}
void GUI_Mouse_Show_InRegion(void) { shows++; }
void GUI_DrawSprite(Screen screenID, const uint8 *sprite, uint16 id, uint8 colour,
                    int16 x, int16 y, uint16 window, int flags, ...) {
    assert(screenID == SCREEN_0 && sprite == expectedSprite && id == GUI_SPRITE_ID_UNKNOWN);
    assert(colour == GUI_SPRITE_COLOUR_EMBEDDED && x == (int)left && y == (int)top);
    assert(window == 0 && flags == 0);
    fallbacks++;
}
void Video_Atari_PreparePlanar(const AtariDitherSource *src,
                                     const AtariDitherLookup *dither, uint16 *dst) {
    assert(dither == NULL);
    preparations++;
    if (mono) {
        Video_Atari_MonoPackNative(src, &packed, dst, src->width / 4);
    } else {
        for (unsigned y = 0; y < src->height; y++)
            for (unsigned x = 0; x < src->width; x++)
                for (unsigned p = 0; p < 4; p++)
                    if (src->pixels[y * src->stride + x] & (1u << p))
                        dst[y * src->width / 4 + x / 16 * 4 + p] |= 0x8000u >> (x & 15);
    }
}
void Video_Atari_PresentPlanarText(const uint16 *pixels, const uint16 *masks,
                                         uint16 width, uint16 height, uint16 x, uint16 y) {
    unsigned phase = left & 15, groups = width / 16;
    assert(x == (left & ~15u) && y == top &&
           width == ((phase + spriteWidth + 15) & ~15u) && height == spriteHeight);
    publications++;
    for (unsigned row = 0; row < height; row++)
        for (unsigned col = 0; col < width; col++) {
            unsigned group = col / 16, bit = col & 15;
            unsigned src = 0;
            if (col >= phase && col < phase + spriteWidth) {
                if (top == s_otherTop) src = reference[row * 96 + col - phase];
                else if (col > phase) src = top == s_mouthTop ? 37 : 62;
            }
            assert(!!(masks[row * groups + group] & (0x8000u >> bit)) == (src != 0));
            if (!src) continue; /* No writes over the existing picture or edge padding. */
            if (mono) {
                uint16 words[4];
                Video_Atari_MonoReadGroup(pixels, width / 4, row, group, words);
                for (unsigned dy = 0; dy < 2; dy++)
                    for (unsigned dx = 0; dx < 2; dx++) {
                        unsigned d = 2 * bit + dx;
                        unsigned expected = lookup.pens[(2 * row + dy) & 3]
                            [(2 * (col - phase) + dx) & 3][src] == whiteIsOne;
                        assert(((words[2 * dy + d / 16] >> (15 - d % 16)) & 1) == expected);
                    }
            } else {
                for (unsigned p = 0; p < 4; p++)
                    assert(((pixels[row * width / 4 + group * 4 + p] >> (15 - bit)) & 1) == ((src >> p) & 1));
            }
        }
}
static unsigned clippedPublications;
void Video_Atari_PublishNativeRect(const uint16 *pixels, const uint16 *masks,
    uint16 sourceWidth, uint16 sourceX, uint16 width, uint16 height, int16 x, int16 y) {
    bool leading = clippedPublications++ == 0;
    assert(sourceWidth == 16 && sourceX == (leading ? 8 : 15));
    assert(width == (leading ? 3 : 1) && height == (leading ? 1 : 2));
    assert(x == (leading ? 24 : 31) && y == 40);
    for (unsigned row = 0; row < height; row++)
        for (unsigned col = sourceX; col < sourceX + width; col++) {
            unsigned bit = 15 - (col & 15);
            unsigned pen = leading && col > sourceX ? 9 : 0;
            assert(((masks[row * sourceWidth / 16 + col / 16] >> bit) & 1) == (pen != 0));
            for (unsigned p = 0; p < 4; p++)
                assert(((pixels[row * sourceWidth / 4 + col / 16 * 4 + p] >> bit) & 1) == ((pen >> p) & 1));
        }
}
/* CACHE */
/* DISPATCH */
FILE *fopendatadir(enum SearchDirectory dir, const char *path, const char *mode) {
    assert(dir == SEARCHDIR_PERSONAL_DATA_DIR);
    return fopen(path, mode);
}
static uint32 mapping = 1;
uint32 Video_Atari_PlanarMappingHash(const uint8 colours[32]) {
    return colours[4] ^ mapping;
}
/* DISK CACHE */
uint8 g_remap[256], g_monoWidgetRemap[256];
static bool s_widgetReset;
#undef Video_Atari_Mono
static bool Video_Atari_Mono(void) { return mono; }
bool GFX_Screen_IsActive(Screen screenID) { return screenID == SCREEN_0; }
Widget *GUI_Widget_GetNext(Widget *w) { return w->next; }
/* WIDGET CACHE */
static void check_frame(uint16 part, uint16 frame, uint16 x, uint16 y, const uint8 *sprite) {
    left = x; top = y; expectedSprite = sprite;
    spriteWidth = sprite == NULL ? 0 : sprite[3];
    spriteHeight = sprite == NULL ? 0 : sprite[2];
    GUI_Mentat_DrawFrame(part, frame, x, y);
}
int main(int argc, char **argv) {
    uint8 sprite[10 + 128 * 48] = {2, 0, 48, 96, 0};
    uint8 mouth[] = {3, 0, 1, 9, 0, 0, 0, 0, 0, 0,
                      0, 37, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                      2, 1, 1, 1, 1, 1, 1, 1, 1};
    uint8 eyes[] = {2, 0, 2, 3, 0, 0, 0, 0, 0, 0, 0, 1, 62, 62, 0, 1, 62, 62};
    uint8 clipSprite[] = {2, 0, 2, 4, 0, 0, 0, 0, 0, 0, 62, 62, 62, 62, 62, 0, 1, 62, 62};
    uint8 remap[256] = {[62] = 9};
    unsigned end = 10;
    for (unsigned row = 0; row < 48; row++) {
        unsigned opaque = row < 8 ? 56 : 96;
        memset(sprite + end, 81, opaque); end += opaque;
        if (row < 8) { sprite[end++] = 0; sprite[end++] = 40; }
    }
    memset(screen, 0x55, sizeof(screen));
    GUI_DrawSpriteInternal(SCREEN_0, sprite, 72, 152, 0, 0, NULL, NULL, 0, 0);
    assert(presents == 1 && dirty == 0 && chunkyLookups == 0);
    for (unsigned i = 0; i < sizeof(screen); i++) assert(screen[i] == 0x55);
    GUI_DrawSpriteInternal(SCREEN_0, sprite, 72, 152, 0,
                           DRAWSPRITE_FLAG_NO_PLANAR_DIRECT, NULL, NULL, 0, 0);
    assert(presents == 1 && dirty == 1 && chunkyLookups == 1);
    assert(screen[152 * 320 + 128] == 0x55); /* Transparent WSA overlap stays untouched. */
    s_mentatSprites[MENTAT_OTHER][0] = sprite;
    s_mentatSprites[MENTAT_MOUTH][4] = mouth; /* Palette index 2 decodes to zero. */
    s_mentatSprites[MENTAT_EYES][3] = eyes;
    for (unsigned mode = 0; mode < 3; mode++) {
        mono = mode != 0;
        whiteIsOne = mode == 1;
        for (unsigned y = 0; y < 4; y++)
            for (unsigned x = 0; x < 4; x++) {
                lookup.pens[y][x][81] = (y + (x >> 1)) % 3 == 0;
                lookup.pens[y][x][37] = (y ^ x) & 1;
                lookup.pens[y][x][62] = ((y >> 1) ^ (x >> 1)) & 1;
            }
        Video_Atari_MonoPreparePackedLookup(&packed, &lookup, 0, 256, whiteIsOne);
        GUI_Mentat_PreparePlanarFrames();
        check_frame(MENTAT_OTHER, 0, s_otherLeft, s_otherTop, sprite);
        check_frame(MENTAT_EYES, 3, s_eyesLeft, s_eyesTop, eyes);
        check_frame(MENTAT_MOUTH, 4, s_mouthLeft, s_mouthTop, mouth);
        mouth[11] = 99; /* Later draws use the predecoded embedded palette. */
        check_frame(MENTAT_MOUTH, 4, s_mouthLeft, s_mouthTop, mouth);
        mouth[11] = 37;
        assert(preparations == 5 * mode + 3 && publications == 6 * mode + 4);
        assert(fallbacks == 0);
        check_frame(MENTAT_EYES, 0, s_eyesLeft, s_eyesTop, NULL);
        assert(preparations == 5 * mode + 3 && publications == 6 * mode + 4);
        generation++;
        check_frame(MENTAT_EYES, 3, s_eyesLeft, s_eyesTop, eyes);
        GUI_Mentat_FreePlanarFrames();
        generation--;
        check_frame(MENTAT_OTHER, 0, s_otherLeft, s_otherTop, sprite);
        assert(preparations == 5 * (mode + 1) && publications == 6 * (mode + 1));
        assert(fallbacks == 0 && hides == 0 && shows == 0);
    }
    g_disableOtherMovement = true;
    GUI_Mentat_PreparePlanarFrames();
    check_frame(MENTAT_MOUTH, 4, s_mouthLeft, s_mouthTop, mouth);
    check_frame(MENTAT_OTHER, 0, s_otherLeft, s_otherTop, sprite);
    assert(preparations == 18 && publications == 20 && fallbacks == 0);
    GUI_Mentat_FreePlanarFrames();
    Widget buttons[2] = {0};
    for (unsigned i = 0; i < 256; i++) g_remap[i] = i;
    g_remap[37] = 62;
    buttons[0].offsetX = buttons[1].offsetX = 168;
    buttons[0].offsetY = buttons[1].offsetY = 168;
    buttons[0].next = &buttons[1];
    for (unsigned i = 0; i < 2; i++) {
        buttons[i].drawModeNormal = buttons[i].drawModeSelected = buttons[i].drawModeDown = DRAW_MODE_SPRITE;
        buttons[i].drawParameterNormal.sprite = buttons[i].drawParameterSelected.sprite = i ? eyes : mouth;
        buttons[i].drawParameterDown.sprite = i ? mouth : eyes;
    }
    GUI_Widget_PrepareSpriteDraws(buttons);
    assert(s_widgetReset && preparations == 20 && s_spriteDrawCount == 2);
    left = top = 168; spriteWidth = mouth[3]; spriteHeight = mouth[2];
    assert(GUI_Widget_DrawPreparedSprite(&buttons[0], mouth, g_remap, left, top));
    assert(publications == 21 && preparations == 20);
    generation++;
    assert(!GUI_Widget_DrawPreparedSprite(&buttons[0], mouth, g_remap, left, top));
    generation--;
    GUI_Widget_FreeSpriteDraws();
    assert(!GUI_Widget_DrawPreparedSprite(&buttons[0], mouth, g_remap, left, top));
    /* Keep the fallback for sprites larger than the new 4,608-byte capacity. */
    sprite[2] = 40; sprite[3] = 128;
    memset(sprite + 10, 81, 128 * 40);
    GUI_DrawSpriteInternal(SCREEN_0, sprite, 0, 0, 0, 0, NULL, NULL, 0, 0);
    assert(presents == 1 && dirty == 2);

    assert(argc == 2);
    uint8 colours[32] = {0};
    g_disableOtherMovement = false;
    assert(GUI_Mentat_PrepareFrames(colours));
    assert(colours[37 >> 3] & (1u << (37 & 7)));
    GUI_Mentat_WriteFrames(argv[1], colours);
    GUI_Mentat_FreePlanarFrames();
    FILE *file = fopen(argv[1], "rb");
    assert(file != NULL);
    mapping++;
    assert(!GUI_Mentat_ReadFrames(file));
    mapping--;
    const unsigned beforeRead = preparations;
    rewind(file);
    assert(GUI_Mentat_ReadFrames(file));
    assert(preparations == beforeRead);
    check_frame(MENTAT_MOUTH, 4, s_mouthLeft, s_mouthTop, mouth);
    GUI_Mentat_FreePlanarFrames();
    FILE *shortFile = tmpfile();
    assert(shortFile != NULL && fseek(file, 0, SEEK_SET) == 0);
    /* Preserve the header and the first frame; truncate the remaining payload. */
    const size_t partialSize = sizeof(MentatFrameHeader) + 10 * ((eyes[3] + 8 + 15) / 16) * eyes[2];
    for (size_t i = 0; i < partialSize; i++) {
        int c = fgetc(file);
        assert(c != EOF && fputc(c, shortFile) != EOF);
    }
    rewind(shortFile);
    assert(!GUI_Mentat_ReadFrames(shortFile));
    assert(s_planarFrames[MENTAT_EYES][3].pixels == NULL);
    fclose(shortFile);
    fclose(file);
    mono = false;
    unsigned lookupsBeforeClipping = chunkyLookups;
    g_widgetProperties[8] = (WidgetProperties){3, 40, 1, 2, 0, 0, 0};
    GUI_DrawClippedPlanarSprite(clipSprite, -1, -1, 8, remap);
    GUI_DrawClippedPlanarSprite(eyes, 7, 0, 8, remap);
    GUI_DrawClippedPlanarSprite(eyes, 8, 0, 8, remap);
    assert(clippedPublications == 2 && chunkyLookups == lookupsBeforeClipping);
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="mentat-native-sprites-") as directory:
            c_file, binary = Path(directory) / "test.c", Path(directory) / "test"
            c_file.write_text(harness.replace("/* DRAW */", draw)
                              .replace("/* BUFFER */", function(gui, "GUI_DrawSpriteToBuffer"))
                              .replace("/* SPRITES */", sprites)
                              .replace("/* CACHE */", function(gui, "GUI_EncodePlanarSprite")
                                       + "\n" + function(gui, "GUI_PreparePlanarSpriteWithColours")
                                       + "\n" + function(gui, "GUI_PreparePlanarSprite")
                                       + "\n" + function(gui, "GUI_DrawClippedPlanarSprite") + "\n" + cache)
                              .replace("/* DISK CACHE */", disk_cache)
                              .replace("/* WIDGET CACHE */", widget_cache)
                              .replace("/* DISPATCH */", function(mentat, "GUI_Mentat_DrawFrame")))
            compiler = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(compiler + ["-std=c99", "-DTOS", "-O2", "-Wall", "-Wextra", "-Werror",
                                      "-I", str(ROOT / "include"), "-iquote", str(ROOT / "src"),
                                      str(c_file), str(ROOT / "src/video/atari_mono.c"),
                                      "-o", str(binary)], check=True)
            subprocess.run([str(binary), str(Path(directory) / "MENTATA.MFP")], check=True)

    def test_palette_quantization(self):
        video = (ROOT / "src/video/video_atari.c").read_text()
        start = video.index("const uint8 s_palette4BitPC[")
        end = video.index("\n};", start) + len("\n};")
        harness = r"""
#include <assert.h>
#include "types.h"
#define MAKE_PC_COLOR(r, g, b) (r)>>2, (g)>>2, (b)>>2, 0
/* PALETTE */
static uint16 s_SquareTable[256];
/* QUANTIZER */
static uint8 reference(unsigned r, unsigned g, unsigned b) {
    r &= ~3u; g &= ~3u; b &= ~3u;
    unsigned best = 0, distance = ~0u;
    for (unsigned pen = 0; pen < 16; pen++) {
        int dr = (s_palette4BitPC[pen * 4] & ~3) - (int)r;
        int dg = (s_palette4BitPC[pen * 4 + 1] & ~3) - (int)g;
        int db = (s_palette4BitPC[pen * 4 + 2] & ~3) - (int)b;
        unsigned error = 3 * dr * dr + 6 * dg * dg + 2 * db * db;
        if (error < distance) { distance = error; best = pen; }
    }
    return best;
}
int main(void) {
    for (unsigned i = 0; i < 256; i++) s_SquareTable[i] = i * i;
    for (unsigned r = 0; r < 64; r++)
        for (unsigned g = 0; g < 64; g++)
            for (unsigned b = 0; b < 64; b++) {
                unsigned pen = Palette_FindClosestColor(r, g, b);
                assert(pen == reference(r, g, b));
            }
    assert(Palette_FindClosestColor(0, 0, 0) == 0);
    assert(Palette_FindClosestColor(1, 0, 0) == 0);
    assert(Palette_FindClosestColor(0, 1, 0) == 0);
    assert(Palette_FindClosestColor(0, 0, 1) == 0);
    return 0;
}
"""
        harness = harness.replace("/* PALETTE */", video[start:end]).replace(
            "/* QUANTIZER */", function(video, "Palette_FindClosestColor"))
        with tempfile.TemporaryDirectory(prefix="palette-quantization-") as directory:
            folder = Path(directory)
            c_file, binary = folder / "test.c", folder / "test"
            c_file.write_text(harness)
            compiler = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(compiler + ["-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                                      "-I", str(ROOT / "include"), str(c_file),
                                      "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_static_intro_subtitles(self):
        cutscene = (ROOT / "src/cutscene.c").read_text()
        functions = "\n".join(function(cutscene, name) for name in (
            "GameLoop_CopySubtitlePalette", "GameLoop_PrepareAnimation"))
        harness = r"""
#include <assert.h>
#include <string.h>
#include "types.h"
#include "GFX_HEADER"
typedef struct { uint16 colour; } HouseAnimation_Subtitle;
typedef struct { uint16 unused; } HouseAnimation_SoundEffect;
enum { PPD_STOPPED };
static const HouseAnimation_Subtitle *s_houseAnimation_subtitle;
static const HouseAnimation_SoundEffect *s_houseAnimation_soundEffect;
static unsigned s_houseAnimation_currentSubtitle, s_houseAnimation_currentSoundEffect;
static unsigned g_fontCharOffset, s_feedback_base_index, s_subtitleIndex, s_subtitleWait;
static bool s_subtitleActive, s_staticSubtitlePalette, direct = true;
static unsigned s_palettePartDirection, s_palettePartCount, s_paletteAnimationTimeout;
static uint8 s_palettePartCurrent[18], s_palettePartTarget[18], s_palettePartChange[18];
static uint8 palette1[768], g_palette_998A[768], sourcePalette[768];
uint8 *g_palette1 = palette1;
static void *g_fontIntro;
bool Video_Atari_CursorDirect(void) { return direct; }
void GFX_ClearScreen(Screen screen) { (void)screen; }
Screen GFX_Screen_SetActive(Screen screen) { return screen; }
static void Font_Select(void *font) { assert(font == g_fontIntro); }
static void File_ReadBlockFile(const char *name, void *buffer, unsigned bytes) {
    assert(!strcmp(name, "INTRO.PAL") && bytes == 768);
    memcpy(buffer, sourcePalette, bytes);
}
static void GUI_InitColors(const uint8 *colors, uint8 first, uint8 last) {
    assert(first == 0 && last == 15 && colors[0] == 0);
    for (unsigned i = 0; i < 6; i++) assert(colors[i + 1] == 215 + i);
}
/* FUNCTIONS */
int main(void) {
    const uint8 red[6] = {55, 49, 42, 36, 30, 23};
    for (unsigned i = 0; i < 6; i++) sourcePalette[(215 + i) * 3] = red[i];
    HouseAnimation_Subtitle subtitle = {0};
    GameLoop_PrepareAnimation(&subtitle, 0x4a, NULL, true);
#ifdef TOS
    assert(s_staticSubtitlePalette && !memcmp(g_palette1, sourcePalette, 768));
    memset(s_palettePartCurrent, 0, 18);
    GameLoop_CopySubtitlePalette(g_palette1);
    assert(!memcmp(g_palette1, sourcePalette, 768));
    memset(g_palette_998A + 3, 63, 765); /* White flash still keeps subtitle mapping. */
    GameLoop_CopySubtitlePalette(g_palette_998A);
    assert(!memcmp(g_palette_998A + 215 * 3, sourcePalette + 215 * 3, 18));
    memset(s_palettePartCurrent, 7, 18); /* A different house/fade ramp is ignored. */
    GameLoop_CopySubtitlePalette(g_palette1);
    GameLoop_CopySubtitlePalette(g_palette_998A);
    assert(!memcmp(g_palette1, sourcePalette, 768));
    assert(!memcmp(g_palette_998A + 215 * 3, sourcePalette + 215 * 3, 18));
#else
    assert(!s_staticSubtitlePalette);
    for (unsigned i = 0; i < 18; i++) assert(g_palette1[215 * 3 + i] == 0);
#endif
    GameLoop_PrepareAnimation(&subtitle, 0xffff, NULL, false);
    assert(!s_staticSubtitlePalette);
    for (unsigned i = 0; i < 18; i++) assert(g_palette1[215 * 3 + i] == 0);
    memset(s_palettePartCurrent, 9, 18);
    GameLoop_CopySubtitlePalette(g_palette1);
    for (unsigned i = 0; i < 18; i++) assert(g_palette1[215 * 3 + i] == 9);
    direct = false;
    GameLoop_PrepareAnimation(&subtitle, 0x4a, NULL, true);
    assert(!s_staticSubtitlePalette);
    for (unsigned i = 0; i < 18; i++) assert(g_palette1[215 * 3 + i] == 0);
    return 0;
}
"""
        harness = harness.replace("GFX_HEADER", str(ROOT / "src/gfx.h")).replace(
            "/* FUNCTIONS */", functions)
        with tempfile.TemporaryDirectory(prefix="intro-subtitles-") as directory:
            folder = Path(directory)
            c_file, binary = folder / "test.c", folder / "test"
            c_file.write_text(harness)
            compiler = shlex.split(os.environ.get("CC", "cc"))
            for defines in ([], ["-DTOS"]):
                subprocess.run(compiler + defines + [
                    "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-I", str(ROOT / "include"), str(c_file), "-o", str(binary)], check=True)
                subprocess.run([str(binary)], check=True)

    def test_non_tos_compilation(self):
        with tempfile.TemporaryDirectory(prefix="wsa-original-") as directory:
            compiler = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(compiler + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-I",
                                      str(ROOT / "include"), "-c", str(ROOT / "src/wsa.c"),
                                      "-o", str(Path(directory) / "wsa.o")], check=True)


if __name__ == "__main__":
    unittest.main()
