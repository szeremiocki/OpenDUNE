"""Check ST/STE selection-transition state and redundant widget drawing."""

import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile
import unittest

from tools.test_viewport_sprite_cache import function


ROOT = Path(__file__).resolve().parents[1]


class SelectionTransitionTest(unittest.TestCase):
    def test_dedicated_atari_rejects_all_chunky_screen_access(self):
        source = (ROOT / "src/gfx.c").read_text()
        production = "\n".join(function(source, name) for name in (
            "GFX_RejectChunkyScreen", "GFX_Screen_GetSize_ByIndex"))
        harness = r"""
#include <stdio.h>
#include <stdlib.h>
#include "types.h"
#include "gfx.h"
Screen g_screenActiveID = SCREEN_1;
#define Error(...) fprintf(stderr, __VA_ARGS__)
/* PRODUCTION */
static void LegacyDraw(Screen screen)
{
    (void)GFX_Screen_Get_ByIndex(screen);
}
int main(int argc, char **argv)
{
    if (argc > 1) {
        int mode = atoi(argv[1]);
        if (mode == 2) return GFX_Screen_GetSize_ByIndex(SCREEN_0);
        LegacyDraw(mode == 0 ? SCREEN_0 : SCREEN_ACTIVE);
    }
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="no-chunky-screen-") as directory:
            c_file, binary = Path(directory) / "test.c", Path(directory) / "test"
            c_file.write_text(harness.replace("/* PRODUCTION */", production))
            compiler = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run([*compiler, "-std=c99", "-DNDEBUG", "-DATARI_ST_ONLY",
                            "-I", str(ROOT / "include"), "-iquote", str(ROOT / "src"),
                            str(c_file), "-o", str(binary)], check=True)
            for mode, screen, caller in ((0, 0, "LegacyDraw"), (1, 1, "LegacyDraw"),
                                         (2, 0, "GFX_Screen_GetSize_ByIndex")):
                result = subprocess.run([str(binary), str(mode)], cwd=directory,
                                        capture_output=True, text=True)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(f"Unexpected chunky screen access: screen {screen} in {caller}",
                              result.stderr)

    def test_mentat_directory_survives_on_demand_topic_reads(self):
        source = (ROOT / "src/gui/mentat.c").read_text()
        production = "\n".join(function(source, name) for name in (
            "GUI_Mentat_LoadHelpSubjects", "GUI_Mentat_ReadTopic"))
        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t uint8;
typedef uint16_t uint16;
typedef uint32_t uint32;
enum { FILE_INVALID = 255, CC_NAME = 1, CC_INFO = 2 };
#define HTOBE32(n) (n)
#define READ_BE_UINT32(p) (((uint32)(p)[0] << 24) | ((uint32)(p)[1] << 16) | ((uint32)(p)[2] << 8) | (p)[3])
#define Warning(...) ((void)0)
static struct { const char *name; } g_table_houseInfo[] = {{"Atreides"}};
static unsigned g_playerHouseID, g_campaignID, opens;
static uint8 *s_helpDirectory, *s_helpSubjects;
static uint16 s_numberHelpSubjects, s_topHelpList, s_selectedHelpSubject;
static char s_mentatFilename[13], g_readBuffer[16];
static unsigned g_readBufferSize = sizeof(g_readBuffer);
static uint32 position;
static uint8 file[] = {
    /* NAME payload */
    10,0,0,0,50,'1','1','A',0,1,
    10,0,0,0,50,'1','1','B',0,2,
    10,0,0,0,50,'1','1','C',0,1,
    /* INFO header space and payload */
    0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,20,
    'W','?','D',0
};
static const char *String_GenerateFilename(const char *s) {
    assert(!strcmp(s, "MENTATA")); return "MENTATA.ENG";
}
static uint8 ChunkFile_Open(const char *s) { assert(!strcmp(s, "MENTATA.ENG")); opens++; return 0; }
static void ChunkFile_Close(uint8 id) { assert(!id); }
static uint32 ChunkFile_Seek(uint8 id, uint32 tag) {
    assert(!id);
    position = tag == CC_NAME ? (uint32)-8 : 30;
    return tag == CC_NAME ? 30 : 12;
}
static uint32 File_GetSize(uint8 id) { assert(!id); return sizeof(file); }
static uint32 File_Seek(uint8 id, uint32 off, uint8 mode) {
    assert(!id); position = mode ? position + off : off; return position;
}
static uint32 File_Read(uint8 id, void *out, uint32 n) {
    assert(!id && position + n <= sizeof(file));
    memcpy(out, file + position, n); position += n; return n;
}
static void String_DecompressAndTranslate(const char *s, char *out, uint32 n) {
    assert(n >= strlen(s) + 1); strcpy(out, s);
}
/* PRODUCTION */
int main(void) {
    assert(GUI_Mentat_LoadHelpSubjects());
    assert(s_numberHelpSubjects == 2 && s_helpDirectory == s_helpSubjects);
    assert(s_helpSubjects[7] == 'A' && s_helpSubjects[17] == 'C' && s_helpSubjects[19] == 10);
    s_helpSubjects += 10;
    assert(GUI_Mentat_ReadTopic(READ_BE_UINT32(s_helpSubjects + 1)));
    assert(!strcmp(g_readBuffer, "W?D") && s_helpSubjects[7] == 'C' && opens == 2);
    file[53] = 0x1b;
    assert(!GUI_Mentat_ReadTopic(50));
    free(s_helpDirectory);
    file[10] = 0;
    assert(!GUI_Mentat_LoadHelpSubjects());
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="mentat-data-") as directory:
            c_file, binary = Path(directory) / "test.c", Path(directory) / "test"
            c_file.write_text(harness.replace("/* PRODUCTION */", production))
            compiler = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run([*compiler, "-std=c99", "-Wall", "-Wextra", "-Werror",
                            str(c_file), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_mentat_picker_repaints_each_row_once_and_bounds_scroll_updates(self):
        source = (ROOT / "src/gui/mentat.c").read_text()
        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
typedef uint8_t uint8;
typedef uint16_t uint16;
typedef uint32_t uint32;
typedef int Screen;
typedef struct { char *text; } Draw;
typedef struct {
    Draw drawParameterDown, drawParameterSelected, drawParameterNormal;
    int offsetX, fgColourSelected, fgColourDown, fgColourNormal, stringID;
    struct { bool selectedLast, hover1Last, selected, hover1, hover2; } state;
} Widget;
enum { SCREEN_0, SCREEN_1, STR_SELECT_SUBJECT, SCREEN_WIDTH = 320,
       HELP_LIST_X = 16, HELP_SCROLLBAR_X = 168,
       HELP_MASK_GROUPS = 11, HELP_VISIBLE_ROWS = 11, HELP_ROW_HEIGHT = 8,
       HELP_STRIP_STRIDE = 44, HELP_STRIP_HEIGHT = 96, HELP_TEXT_WIDTH = 168,
       GUI_MONO_TEXT_FIELD_COLOUR = 116 };
static Widget widgets[18], *g_widgetMentatTail = widgets;
static uint8 subject[] = "______0Category", topic[] = "______1Topic";
static uint8 *s_helpSubjects = subject;
static uint16 s_topHelpList, s_selectedHelpSubject, s_numberHelpSubjects = 20;
static uint16 g_curWidgetXBase = 16, g_curWidgetYBase = 48;
static uint16 g_curWidgetWidth = 23, g_curWidgetHeight = 112;
static int g_curWidgetFGColourNormal = 233;
static Screen active;
static bool direct, narrow, mono;
static unsigned rows, titles, copies, fills, arrows, builds, batches, presents;
static bool s_helpMasksAttempted, useMasks = true, useStrip = true, ready;
static uint16 maskMarker, page[88 * (SCREEN_WIDTH / 4)], *s_helpRowMasks;
static uint16 strip[HELP_STRIP_STRIDE * HELP_STRIP_HEIGHT], *s_helpScrollStrip;
#define Video_Atari_CursorDirect() direct
#define Video_Atari_Mono() mono
#define GUI_DrawSprite(...) ((void)0)
#define GUI_Mouse_Hide_Safe() ((void)0)
#define GUI_Mouse_Show_Safe() ((void)0)
#define String_Get_ByIndex(id) "Select Subject"
static int expected_ink(void) {
    if (rows == 0) return 11;
    if (rows == s_selectedHelpSubject) return mono ? 15 : 8;
    return mono ? 12 : 15;
}
static Screen GFX_Screen_SetActive(Screen next) { Screen old = active; active = next; return old; }
static void Widget_SetCurrentWidget(int index) { assert(index == 8); }
static void GUI_DrawFilledRectangle(int x, int y, int right, int bottom, int colour) {
    assert(active == (direct ? SCREEN_0 : SCREEN_1));
    assert(x == (narrow ? 144 : 128) && y == (narrow ? 64 : 48));
    assert(right == 311 && bottom == 159 && colour == 233); fills++;
}
static bool GUI_DrawMonoTextField(int x, int y, int w, int h) {
    if (!mono) return false;
    assert(direct && active == SCREEN_0);
    assert(x == (narrow ? 144 : 128) && y == (narrow ? 64 : 48));
    assert(x + w == 312 && y + h == 160); fills++;
    return true;
}
static uint16 helpPattern[4] = {0x1111, 0x4444, 0xaaaa, 0x2222};
static void Video_Atari_MonoColourWords(uint8 colour, uint16 y, uint16 words[4]) {
    assert(mono && colour == GUI_MONO_TEXT_FIELD_COLOUR);
    words[0] = words[1] = helpPattern[(y & 1) * 2];
    words[2] = words[3] = helpPattern[(y & 1) * 2 + 1];
}
static uint8 Video_Atari_GetPalettePen(uint8 colour) { assert(colour == 233); return 5; }
static void Video_Atari_PaintPlanar(uint16 *dst, int stride, int x, int y, int w, int h,
    const uint16 *masks, int maskStride, int pen, int phaseX, int phaseY) {
    assert(!mono && dst == strip && stride == HELP_STRIP_STRIDE && w == 176 && h == 2);
    assert(x == 0 && y == 0 && !masks && maskStride == 0 && pen == 5 && phaseX == 0 && phaseY == 0);
    for (int i = 0; i < stride * h; i++) dst[i] = 0x1234;
}
static bool GUI_Mentat_PreparePlanarShoulder(void) { return useStrip; }
static void GUI_Mentat_PaintHelpShoulder(int x, int y, uint16 *target) {
    assert(direct && active == SCREEN_0 && x == (narrow ? 144 : 128) && y == (narrow ? 64 : 48));
    if (target == NULL) return;
    assert(target == strip && narrow && useStrip);
    for (unsigned row = 0; row < HELP_STRIP_HEIGHT; row++)
        for (unsigned col = 0; col < HELP_STRIP_STRIDE; col++) {
            uint16 expected = mono ? helpPattern[((y + row) & 1) * 2 + (col >= HELP_STRIP_STRIDE / 2)] : 0x1234;
            assert(target[row * HELP_STRIP_STRIDE + col] == expected);
        }
    ready = true;
}
static void GUI_Mentat_BuildHelpRowMasks(void) {
    assert(direct && !s_helpMasksAttempted);
    builds++;
    s_helpMasksAttempted = true;
    s_helpRowMasks = useMasks ? &maskMarker : NULL;
    s_helpScrollStrip = useMasks ? strip : NULL;
}
static uint16 *Video_Atari_LiveBegin(int x, int y, int w, int h) {
    assert(direct && active == SCREEN_0 && x == 144 && y == 64 && w == 176 && h == 88);
    batches++;
    return page;
}
static void GUI_Mentat_PaintHelpRow(unsigned index, uint16 *dst, unsigned stride, unsigned y, int c) {
    assert(index == s_topHelpList + rows && y == 64 + 8 * rows && c == expected_ink());
    assert(stride == (ready ? HELP_STRIP_STRIDE : SCREEN_WIDTH / 4));
    assert(dst == (ready ? strip : page) + 8 * rows * stride);
    rows++;
}
static bool Video_Atari_PresentPlanarRect(uint16 *src, unsigned stride, int x, int y, int w, int h) {
    assert(ready && active == SCREEN_0 && src == strip && stride == 88);
    assert(x == 144 && x + w == 296 && y == 64 && h == 96 && rows == 11);
    assert(fills == 0 && batches == 0 && arrows == 0);
    presents++;
    return true;
}
static void Video_Atari_LiveEnd(int x, int y, int w, int h) {
    assert(x == 144 && y == 64 && w == 176 && h == 88 && rows == 11);
}
static void GUI_DrawText_Wrapper(const char *text, int x, int y, int fg, int bg, int flags) {
    if (text) { assert(!narrow && x == 144 && y == 50 && fg == 12 && bg == 0 && flags == 0x12); titles++; }
}
static Widget *GUI_Widget_Get_ByIndex(Widget *w, int index) { return w + index; }
static Widget *GUI_Widget_GetNext(Widget *w) { return w + 1; }
static uint8 *String_NextString(uint8 *text) { assert(text == subject || text == topic); return topic; }
static void GUI_Widget_MakeNormal(Widget *w, bool click) {
    assert(w == widgets + 3 + rows && !click && w->offsetX == (rows == 0 ? 16 : 24));
    assert(w->fgColourNormal == expected_ink() && w->fgColourSelected == w->fgColourNormal &&
           w->fgColourDown == w->fgColourNormal);
    rows++;
}
static void GUI_Widget_Draw(Widget *w) { assert(w == widgets + 16 + arrows); arrows++; }
static void GUI_Widget_Scrollbar_Init(Widget *w, uint16 count, int visible, uint16 pos) {
    assert(w == widgets + 15 && count == 20 && visible == 11 && pos == s_topHelpList);
}
static void GUI_Screen_Copy(int sx, int sy, int dx, int dy, int w, int h, Screen src, Screen dst) {
    assert(src == SCREEN_1 && dst == SCREEN_0 && sx == dx && sy == dy);
    assert(sx == (narrow ? 18 : 16) && sy == (narrow ? 64 : 48));
    assert(w == (narrow ? 21 : 23) && h == (narrow ? 96 : 112)); copies++;
}
/* PRODUCTION */
static void check(bool native, bool force, uint16 top, bool update, bool partial) {
    direct = native; narrow = partial; s_topHelpList = top;
    rows = titles = copies = fills = arrows = batches = presents = 0;
    ready = false;
    GUI_Mentat_Draw(force);
    assert(presents == (update && native && partial && useMasks && useStrip));
    assert(active == SCREEN_0 && copies == (update && !native) && fills == (update && !presents));
    assert(batches == (update && native && useMasks && !presents));
    assert(rows == 11u * update && arrows == 2u * update && titles == (update && !partial));
}
int main(void) {
    s_selectedHelpSubject = 1;
    check(true, true, 0, true, false);
    check(true, false, 1, true, true);
    check(true, false, 1, false, false);
    check(true, true, 1, true, false);
    assert(builds == 1);
    mono = true;
    check(true, true, 1, true, false);
    check(true, false, 2, true, true);
    useStrip = false;
    check(true, false, 3, true, true);
    useMasks = false; s_helpMasksAttempted = false;
    check(true, true, 1, true, false);
    check(true, false, 2, true, true);
    mono = false;
    check(false, false, 3, true, false);
    direct = mono = true;
    narrow = false;
    s_helpMasksAttempted = false;
    s_topHelpList = 4;
    rows = titles = fills = arrows = batches = presents = 0;
    unsigned previousBuilds = builds;
    GUI_Mentat_UpdateHelpList(true, false);
    assert(rows == 0 && titles == 0 && fills == 0 && arrows == 0 && batches == 0 && presents == 0);
    assert(builds == previousBuilds && !s_helpMasksAttempted);
    assert(widgets[4].fgColourNormal == 15 && widgets[5].fgColourNormal == 12);
    GUI_Mentat_Draw(false);
    assert(rows == 0 && fills == 0 && builds == previousBuilds);
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="mentat-picker-") as directory:
            c_file, binary = Path(directory) / "test.c", Path(directory) / "test"
            c_file.write_text(harness.replace("/* PRODUCTION */", "\n".join(
                function(source, name) for name in ("GUI_Mentat_ResetHelpStrip", "GUI_Mentat_HelpSubjectColour",
                    "GUI_Mentat_UpdateHelpList", "GUI_Mentat_Draw"))))
            compiler = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run([*compiler, "-std=c99", "-Wall", "-Wextra", "-Werror",
                            "-DTOS", str(c_file), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_mentat_exit_flips_back_or_rebuilds(self):
        source = (ROOT / "src/gui/mentat.c").read_text()
        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef uint8_t uint8;
typedef uint16_t uint16;
typedef int Screen;
typedef struct { int unused; } Widget;
enum { SCREEN_0, SCREEN_1, TIMER_GAME };
static Widget button;
static Screen screen;
static uint16 g_cursorSpriteID, g_curWidgetIndex;
static uint8 g_playerHouseID, s_helpPageHouse;
enum { ATARI_MODAL_NONE, ATARI_MODAL_MENTAT };
static uint8 g_paletteActive[768];
static int sprites[2], *g_sprites[] = {&sprites[0], &sprites[1]};
static bool direct, available, paused, modal, g_textDisplayNeedsUpdate;
static unsigned normal, flips, rebuilds, clears, loads, unloads;
#define Sound_Output_Feedback(...) ((void)0)
#define Driver_Voice_Play(...) ((void)0)
#define Music_Play(...) ((void)0)
#define Driver_Sound_Play(...) ((void)0)
#define Warning(...) ((void)0)
#define GUI_Widget_Viewport_ReleaseCursor() ((void)0)
#define Video_Atari_CursorDirect() direct
#define Input_History_Clear() (clears++)
#define Sprites_LoadTiles() (loads++)
#define Sprites_UnloadTiles() (unloads++)
static Screen GFX_Screen_SetActive(Screen next) { Screen old = screen; screen = next; return old; }
static void Timer_SetTimer(int timer, bool running) { assert(timer == TIMER_GAME && !modal); paused = !running; }
static void Sprites_SetMouseSprite(int x, int y, const int *sprite) {
    assert(!x && !y && sprite == g_sprites[g_cursorSpriteID]);
}
static void GUI_Widget_MakeNormal(Widget *w, bool click) {
    assert(w == &button && !click && !modal && screen == SCREEN_0);
    normal++;
}
static bool Video_Atari_BeginRetainedModalPage(int owner, bool *reused) {
    assert(direct && paused && normal == 1 && screen == SCREEN_1);
    assert(owner == (g_playerHouseID == s_helpPageHouse ? ATARI_MODAL_MENTAT : ATARI_MODAL_NONE));
    *reused = available && owner == ATARI_MODAL_MENTAT;
    return modal = available;
}
static void GUI_Mentat_ShowHelpList(bool proceed, bool privatePage, bool reused) {
    assert(!proceed && paused && privatePage == modal && g_cursorSpriteID == 0);
    assert(reused == (modal && g_playerHouseID == s_helpPageHouse));
    g_curWidgetIndex = 8;
    g_paletteActive[4] = 9;
}
static void GFX_SetPalette(uint8 *palette) { assert(modal); memcpy(g_paletteActive, palette, 768); }
static void Widget_SetCurrentWidget(uint16 widget) { g_curWidgetIndex = widget; }
static void Video_Atari_EndModalPage(void) {
    assert(modal && paused && g_paletteActive[4] == 3 && g_cursorSpriteID == 1 && g_curWidgetIndex == 2);
    modal = false;
    flips++;
}
static void GUI_DrawInterfaceAndRadar(Screen target) { assert(!modal && target == SCREEN_0); rebuilds++; }
/* PRODUCTION */
static void check(bool native, bool alloc, bool preserve) {
    direct = native; available = alloc; screen = SCREEN_1;
    normal = flips = rebuilds = clears = loads = unloads = 0;
    g_cursorSpriteID = 1; g_curWidgetIndex = 2; g_paletteActive[4] = 3;
    g_textDisplayNeedsUpdate = false;
    assert(GUI_Widget_Mentat_Click(&button));
    assert(g_textDisplayNeedsUpdate && !paused && !modal && screen == SCREEN_1);
    assert(normal == native && flips == preserve && rebuilds == !native && clears == native);
    if (native) assert(g_cursorSpriteID == 1 && g_curWidgetIndex == 2);
    assert(loads == !native && unloads == !native);
}
int main(void) {
    check(true, true, true);
    g_playerHouseID = 1;
    check(true, true, true);
    check(true, false, false);
    check(false, false, false);
    return 0;
}
"""
        help_list = function(source, "GUI_Mentat_ShowHelpList")
        self.assertLess(help_list.index("GUI_Mentat_LoadPlanarRoom(source)"), help_list.index("GUI_Mentat_Draw(true)"))
        self.assertLess(help_list.index("GUI_Mentat_Draw(true)"), help_list.index("Video_Atari_ShowModalPage(false)"))
        self.assertLess(help_list.index("Video_Atari_ShowModalPage(false)"), help_list.index("GUI_Mentat_HelpListLoop()"))
        with tempfile.TemporaryDirectory(prefix="mentat-modal-") as directory:
            c_file, binary = Path(directory) / "test.c", Path(directory) / "test"
            c_file.write_text(harness.replace("/* PRODUCTION */",
                                             function(source, "GUI_Widget_Mentat_Click")))
            compiler = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run([*compiler, "-std=c99", "-Wall", "-Wextra", "-Werror",
                            "-DTOS", str(c_file), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_options_resume_preserves_native_battlefield(self):
        source = (ROOT / "src/gui/widget_click.c").read_text()
        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef uint16_t uint16;
typedef struct { int unused; } Widget, WindowDesc;
enum { SCREEN_0, TIMER_GAME, GM_NORMAL, GM_RESTART, GM_PICKHOUSE,
       STR_ARE_YOU_SURE_YOU_WISH_TO_RESTART, STR_ARE_YOU_SURE_YOU_WISH_TO_PICK_A_NEW_HOUSE,
       STR_ARE_YOU_SURE_YOU_WANT_TO_QUIT_PLAYING };
static WindowDesc g_optionsWindowDesc;
static Widget options, modal, *g_widgetLinkedListTail = &modal;
static uint16 g_cursorSpriteID, keys[2];
static unsigned reads, restores, rebuilds, normal, clears, loads, unloads;
static bool direct, attempted, loaded, g_running = true, g_textDisplayNeedsUpdate;
static int g_gameMode;
static char g_palette_998A[768], g_paletteActive[768];
#define Sprites_SetMouseSprite(...) ((void)0)
#define Driver_Voice_Play(...) ((void)0)
#define Driver_Voice_IsPlaying() false
#define Timer_SetTimer(...) ((void)0)
#define GUI_DrawText_Wrapper(...) ((void)0)
#define ShadeScreen() ((void)0)
#define UnshadeScreen() ((void)0)
#define GUI_Window_BackupScreen(d) ((void)(d), true)
#define GUI_Window_Create(d) ((void)(d))
#define GUI_Window_RestoreScreen(d) ((void)(d), restores++)
#define Video_Atari_PlacementHide() ((void)0)
#define GUI_Widget_Viewport_ReleaseCursor() ((void)0)
#define Video_Atari_CursorDirect() direct
#define GUI_Widget_GameControls_Click(w) ((void)(w))
#define Driver_Music_FadeOut() ((void)0)
#define Sound_Output_Feedback(...) ((void)0)
#define GUI_PaletteAnimate() ((void)0)
#define GameOptions_Save() ((void)0)
#define Structure_Recount() ((void)0)
#define Unit_Recount() ((void)0)
#define Sprites_LoadTiles() (loads++)
#define Sprites_UnloadTiles() (unloads++)
#define Input_History_Clear() (clears++)
static bool sleepIdle(void) { return true; }
static uint16 GUI_Widget_HandleEvents(Widget *w) { assert(w == &modal && reads < 2); return keys[reads++]; }
static Widget *GUI_Widget_Get_ByIndex(Widget *w, uint16 key) { assert(key & 0x8000); return w; }
static bool GUI_Widget_SaveLoad(bool save, bool *loadAttempted) {
    assert(!save && restores && loadAttempted);
    *loadAttempted = attempted;
    return loaded;
}
static bool GUI_Widget_SaveLoad_Click(bool save) { assert(save && restores); return false; }
static bool GUI_YesNo(int str) { assert(str == STR_ARE_YOU_SURE_YOU_WISH_TO_RESTART); return true; }
static void GUI_DrawInterfaceAndRadar(int screen) { assert(screen == SCREEN_0 && restores); rebuilds++; }
static void GUI_Widget_MakeNormal(Widget *w, bool click) { assert(w == &options && !click && restores); normal++; }
static void GUI_Widget_MakeSelected(Widget *w, bool click) { assert(w == &modal && !click && rebuilds); }
/* PRODUCTION */
static void check(bool native, unsigned key, bool load_attempted, bool load_succeeds, bool preserve) {
    direct = native; attempted = load_attempted; loaded = load_succeeds; g_gameMode = GM_NORMAL;
    reads = restores = rebuilds = normal = clears = loads = unloads = 0;
    keys[0] = 0x801e + key; keys[1] = 0x8023;
    assert(!GUI_Widget_Options_Click(&options));
    assert(restores == reads && rebuilds == !preserve && normal == preserve && clears == preserve);
    assert(loads == !native && unloads == !native);
}
int main(void) {
    check(true, 5, false, false, true);  /* Resume. */
    check(true, 2, false, false, true);  /* Game Controls, then Resume. */
    check(true, 0, false, false, true);  /* Cancel Load Game, then Resume. */
    check(true, 0, true, true, false);   /* Successful load. */
    check(true, 0, true, false, false);  /* Failed load, then Resume. */
    check(true, 3, false, false, false); /* Confirm restart. */
    check(false, 5, false, false, false);
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="options-resume-") as directory:
            c_file = Path(directory) / "test.c"
            binary = Path(directory) / "test"
            c_file.write_text(harness.replace("/* PRODUCTION */",
                                             function(source, "GUI_Widget_Options_Click")))
            compiler = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run([*compiler, "-std=c99", "-Wall", "-Wextra", "-Werror",
                            "-DTOS", str(c_file), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_map_boundaries_yield_scroll_input_and_cursor(self):
        viewport = (ROOT / "src/gui/viewport.c").read_text()
        handler = function((ROOT / "src/gui/widget.c").read_text(), "GUI_Widget_HandleEvents")
        blocked = function(viewport, "GUI_Widget_Viewport_ScrollBlocked")
        callback = function(viewport, "GUI_Widget_Viewport_Click")
        cursor = callback[callback.index("\tspriteID = g_cursorSpriteID;"):
                          callback.index("\n\tif (w->index == 45)")]
        map_source = (ROOT / "src/map.c").read_text()
        maps = re.search(r"const MapInfo g_mapInfos\[3\] = \{.*?\n\};", map_source, re.S)[0]
        harness = r"""
#include <assert.h>
#include <stddef.h>
#include <string.h>
#include "types.h"
#include "src/gui/widget.h"
#include "src/gui/gui.h"
#include "src/map.h"
#include "src/scenario.h"
#include "src/tile.h"
typedef struct XYPosition { int16 x, y; } XYPosition;
WidgetProperties g_widgetProperties[22];
Scenario g_scenario;
uint16 g_minimapPosition, g_viewportPosition;
uint16 g_viewportColumns = VIEWPORT_CLASSIC_COLUMNS;
static bool s_widgetReset, s_idleBattleWidgets;
static const Widget *s_prepaintedWindow;
static uint16 g_mouseX, g_mouseY, g_mouseClickX, g_mouseClickY, g_mouseDisabled;
static uint16 inputKey, called, deliveredButtons, g_selectionType;
Widget *g_widgetLinkedListHead;
uint16 g_cursorSpriteID, g_cursorDefaultSpriteID;
static uint32 s_tickCursor, g_timerGame;
static bool direct = true;
static uint8 *g_sprites[6];
static unsigned spriteChanges;
#define VIEWPORT_CURSOR_HYSTERESIS 12
/* MAPS */
static uint16 Input_IsInputAvailable(void) { return inputKey != 0; }
static uint16 Input_Wait(void) { uint16 key = inputKey; inputKey = 0; return key; }
static uint16 Input_Test(uint16 key) { (void)key; return 0; }
static bool Video_Atari_CursorDirect(void) { return direct; }
static bool GUI_Widget_IsHiddenByLayout(const Widget *w) { (void)w; return false; }
bool GUI_Widget_TextButton_OpensTarget(const Widget *w) { (void)w; return false; }
bool GUI_Widget_TextButton_RepaintHover(const Widget *w, uint16 x, uint16 y)
{ (void)w; (void)x; (void)y; return false; }
Widget *GUI_Widget_GetNext(Widget *w) { return w->next; }
void GUI_Widget_Draw(Widget *w) { (void)w; }
static void Sprites_SetMouseSprite(int16 x, int16 y, const uint8 *sprite) {
    (void)x; (void)y; (void)sprite; spriteChanges++;
}
/* BLOCKED */
bool GUI_Widget_Viewport_Click(Widget *w) {
    uint16 spriteID;
    assert(!direct || !GUI_Widget_Viewport_ScrollBlocked(w->index));
    /* CURSOR */
    called = w->index;
    deliveredButtons = w->state.buttonState;
    return true;
}
/* HANDLER */
static Widget widgets[7];
static void pointer(unsigned x, unsigned y, uint16 key, bool reset) {
    g_mouseX = g_mouseClickX = x;
    g_mouseY = g_mouseClickY = y;
    inputKey = key; s_widgetReset = reset; called = 0; deliveredButtons = 0;
    GUI_Widget_HandleEvents(widgets);
}
static void view(unsigned x, unsigned y) {
    g_minimapPosition = Tile_PackXY(x,y);
}
int main(void) {
    const unsigned geometry[7][4] = {
        {0,24,240,16}, {240,40,10,160}, {0,40,2,160},
        {0,198,240,2}, {0,40,240,160}, {256,136,64,64}, {0,0,320,200}
    };
    for (unsigned i = 0; i < 7; i++) {
        widgets[i].index = 39+i;
        widgets[i].clickProc = GUI_Widget_Viewport_Click;
        widgets[i].next = i == 6 ? NULL : &widgets[i+1];
        widgets[i].offsetX = geometry[i][0]; widgets[i].offsetY = geometry[i][1];
        widgets[i].width = geometry[i][2]; widgets[i].height = geometry[i][3];
        widgets[i].flags.buttonFilterLeft = 15;
        widgets[i].flags.buttonFilterRight = 4;
    }
    g_timerGame = 100;
    for (unsigned scale = 0; scale < 3; scale++) {
        g_scenario.mapScale = scale;
        const MapInfo *m = &g_mapInfos[scale];
        unsigned right = m->minX+m->sizeX-15, bottom = m->minY+m->sizeY-10;
        view(m->minX+1,m->minY+1);
        for (unsigned edge = 39; edge <= 42; edge++)
            assert(!GUI_Widget_Viewport_ScrollBlocked(edge));
        view(m->minX,m->minY);
        assert(GUI_Widget_Viewport_ScrollBlocked(39));
        assert(GUI_Widget_Viewport_ScrollBlocked(41));
        assert(!GUI_Widget_Viewport_ScrollBlocked(40));
        assert(!GUI_Widget_Viewport_ScrollBlocked(42));
        view(right,bottom);
        assert(GUI_Widget_Viewport_ScrollBlocked(40));
        assert(GUI_Widget_Viewport_ScrollBlocked(42));
        assert(!GUI_Widget_Viewport_ScrollBlocked(39));
        assert(!GUI_Widget_Viewport_ScrollBlocked(41));

        /* Visible, not pending, viewport bounds govern the decision. */
        g_viewportPosition = Tile_PackXY(m->minX,m->minY);
        pointer(100,199,0x41,true);
        assert(called == 43 && (deliveredButtons & 1));
        pointer(239,100,0x842,true);
        assert(called == 43 && (deliveredButtons & 0x40));
        pointer(240,100,0x41,true);
        assert(called == 45); /* Outside battlefield: never column 15. */
        pointer(100,200,0x41,true);
        assert(called == 45); /* Never row 10. */

        /* Reaching the boundary needs neither a click nor fresh mouse motion. */
        view(right-1,bottom-1);
        pointer(100,199,0,true);
        assert(called == 42 && g_cursorSpriteID == 3);
        view(right-1,bottom);
        pointer(100,199,0,false);
        assert(called == 43 && g_cursorSpriteID == g_cursorDefaultSpriteID);

        /* A captured bottom edge yields to earlier valid directions. */
        view(m->minX+1,bottom-1);
        g_viewportPosition = Tile_PackXY(right,bottom);
        pointer(100,199,0x41,true);
        assert(called == 42);
        view(m->minX+1,bottom);
        pointer(1,199,0,false);
        assert(called == 41);
        pointer(1,199,0x841,false);

        /* Capture also yields directly to battlefield commands/releases. */
        view(right-1,bottom-1);
        pointer(100,199,0x41,true);
        assert(called == 42);
        view(right,bottom);
        pointer(100,199,0,false);
        assert(called == 43 && (deliveredButtons & 2));
        pointer(100,199,0x841,false);
        assert(called == 43 && (deliveredButtons & 4));

        view(m->minX,m->minY);
        pointer(1,100,0x41,true); assert(called == 43);
        pointer(100,40,0x41,true); assert(called == 43);
        pointer(100,24,0x41,true); assert(called == 45);
        pointer(240,40,0,true); assert(called == 40); /* Right remains possible. */
        view(right,bottom);
        pointer(1,199,0,true); assert(called == 41); /* Left remains possible. */

        for (unsigned icon = 1; icon <= 4; icon++) {
            for (unsigned target = 0; target < 2; target++) {
                g_cursorDefaultSpriteID = target ? 5 : 0;
                view(icon == 2 ? right : m->minX, icon == 3 ? bottom : m->minY);
                g_cursorSpriteID = icon; s_tickCursor = g_timerGame; spriteChanges = 0;
                pointer(100,100,0,true);
                assert(called == 43 && g_cursorSpriteID == g_cursorDefaultSpriteID);
                assert(spriteChanges == 1); /* No arrow persistence at blocked bounds. */
                view(m->minX+1,m->minY+1);
                g_cursorSpriteID = icon; s_tickCursor = g_timerGame; spriteChanges = 0;
                pointer(100,100,0,true);
                assert(g_cursorSpriteID == icon && !spriteChanges); /* Existing hysteresis. */
            }
        }
        direct = false;
        view(right,bottom);
        pointer(100,199,0x41,true);
        assert(called == 42); /* Other Atari video modes keep existing routing. */
        g_cursorSpriteID = 3; s_tickCursor = g_timerGame;
        pointer(100,100,0,true);
        assert(g_cursorSpriteID == 3);
        direct = true;
    }
    g_widgetLinkedListHead = widgets;
    g_selectionType = SELECTIONTYPE_UNIT;
    view(g_mapInfos[2].minX+1,g_mapInfos[2].minY+1);
    g_cursorDefaultSpriteID = g_cursorSpriteID = 0;
    pointer(100,100,0,true); assert(called == 43);
    pointer(100,100,0,false); assert(called == 0);
    pointer(101,100,0,false); assert(called == 43);
    pointer(101,100,0,false); assert(called == 0);
    s_idleBattleWidgets = false;
    pointer(101,100,0,false); assert(called == 43);
    pointer(101,100,0x41,false); assert(called == 43 && (deliveredButtons & 1));
    pointer(101,100,0,false); assert(called == 43 && (deliveredButtons & 2));
    pointer(101,100,0x841,false); assert(called == 43 && (deliveredButtons & 4));
    g_selectionType = SELECTIONTYPE_TARGET;
    pointer(101,100,0,false); assert(called == 43);
    pointer(101,100,0,false); assert(called == 43);
    g_selectionType = SELECTIONTYPE_PLACE;
    pointer(101,100,0,false); assert(called == 43);
    pointer(101,100,0,false); assert(called == 43);
    g_selectionType = SELECTIONTYPE_STRUCTURE;
    view(g_mapInfos[2].minX,g_mapInfos[2].minY);
    pointer(1,100,0,false); assert(called == 43);
    view(g_mapInfos[2].minX+1,g_mapInfos[2].minY);
    pointer(1,100,0,false); assert(called == 41);
    g_cursorSpriteID = 0; g_cursorDefaultSpriteID = 5;
    pointer(0,0,0,true); assert(called == 45 && g_cursorSpriteID == 0);
    pointer(0,0,0,false); assert(called == 0);
    pointer(270,150,0,false); assert(called == 44 && g_cursorSpriteID == 5);
    pointer(270,150,0,false); assert(called == 0);
    pointer(270,150,0x41,false); assert(called == 44 && (deliveredButtons & 1));
    pointer(270,150,0,false); assert(called == 44 && (deliveredButtons & 2));
    pointer(270,150,0x841,false); assert(called == 44 && (deliveredButtons & 4));
    return 0;
}
"""
        harness = harness.replace("/* MAPS */", maps).replace("/* BLOCKED */", blocked)
        harness = harness.replace("/* CURSOR */", cursor).replace("/* HANDLER */", handler)
        with tempfile.TemporaryDirectory(prefix="map-edge-scroll-") as directory:
            cfile, binary = Path(directory) / "test.c", Path(directory) / "test"
            cfile.write_text(harness)
            flags = shlex.split(os.environ.get("TEST_CFLAGS", ""))
            subprocess.run(["cc", "-std=gnu17", "-O2", "-Wall", "-Wextra", "-Werror",
                            "-DTOS", "-I", str(ROOT), "-I", str(ROOT / "include"),
                            *flags, str(cfile), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_widget_event_bookkeeping_equivalence(self):
        video = (ROOT / "src/gui/widget.c").read_text()
        handler = function(video, "GUI_Widget_HandleEvents")
        start = handler.index("\t\t/* Store the previous button state */")
        end = handler.index("\t\t/* Check if the mouse is inside the widget */", start)
        reference = handler[:start] + r"""
        w->state.selectedLast = w->state.selected;
        w->state.hover1Last = w->state.hover1;
        positionX = w->offsetX;
        if (w->offsetX < 0) positionX += g_widgetProperties[w->parentID].width << 3;
        positionX += g_widgetProperties[w->parentID].xBase << 3;
        positionY = w->offsetY;
        if (w->offsetY < 0) positionY += g_widgetProperties[w->parentID].height;
        positionY += g_widgetProperties[w->parentID].yBase;
        widgetHover = false;
        w->state.keySelected = false;
""" + handler[end:]
        reference = reference.replace(
            "/* Update the hover state */",
            "/* Update the hover state */\n"
            "        w->state.hover1 = false;\n        w->state.hover2 = false;", 1)
        reference = reference.replace("GUI_Widget_HandleEvents(", "reference_events(", 1)
        reference = reference.replace("s_widgetReset", "reference_reset")
        harness = r"""
#include <assert.h>
#include <string.h>
#include "types.h"
#include "src/gui/widget.h"
#include "src/gui/gui.h"
WidgetProperties g_widgetProperties[22];
uint16 g_viewportColumns = VIEWPORT_CLASSIC_COLUMNS;
static bool s_widgetReset, reference_reset, direct, s_idleBattleWidgets;
static bool s_sidebarWidgetsHidden;
static const Widget *s_prepaintedWindow;
static uint16 g_selectionType;
Widget *g_widgetLinkedListHead;
uint16 g_cursorSpriteID, g_cursorDefaultSpriteID;
static uint16 g_mouseX, g_mouseY, g_mouseClickX, g_mouseClickY, g_mouseDisabled;
static uint16 inputKey;
static unsigned mode, eventCount;
static Widget current[8], reference[8], *activeWidgets;
static uint16 events[128][4], savedEvents[128][4];
static uint32 randomState = 0x73a195df;
static uint32 random_next(void) {
    randomState ^= randomState << 13;
    randomState ^= randomState >> 17;
    randomState ^= randomState << 5;
    return randomState;
}
static void record(Widget *w, uint16 kind) {
    assert(eventCount < 128);
    events[eventCount][0] = kind;
    events[eventCount][1] = w->index;
    events[eventCount][2] = w->state.selected | (w->state.hover1 << 1) |
        (w->state.hover2 << 2) | (w->state.selectedLast << 3) |
        (w->state.hover1Last << 4) | (w->state.hover2Last << 5) |
        (w->state.keySelected << 6);
    events[eventCount++][3] = w->state.buttonState;
}
Widget *GUI_Widget_GetNext(Widget *w) { return w->next; }
void GUI_Widget_InvalidateIdleBattle(void) { s_idleBattleWidgets = false; }
/* LAYOUT */
void GUI_Widget_Draw(Widget *w) {
    if (GUI_Widget_IsHiddenByLayout(w)) return;
    record(w, 1);
    if (mode & 1) w->state.selected = !w->state.selected;
    if ((mode & 2) && w->next != NULL) {
        w->next->offsetX = -16;
        g_widgetProperties[w->next->parentID].width = 31;
    }
}
static bool click(Widget *w) {
    record(w, 2);
    if (mode & 4) {
        w->state.hover1 = !w->state.hover1;
        activeWidgets[7].flags.invisible = !activeWidgets[7].flags.invisible;
        g_widgetProperties[1].yBase += 1;
    }
    return (mode & 8) != 0;
}
static uint16 Input_IsInputAvailable(void) { return inputKey != 0; }
static uint16 Input_Wait(void) { uint16 key = inputKey; inputKey = 0; return key; }
static uint16 Input_Test(uint16 key) { (void)key; return 0; }
static bool Video_Atari_CursorDirect(void) { return direct; }
bool GUI_Widget_TextButton_OpensTarget(const Widget *w) { return w->index == 1; }
bool GUI_Widget_TextButton_RepaintHover(const Widget *w, uint16 x, uint16 y)
{ (void)w; (void)x; (void)y; return false; }
bool GUI_Widget_Viewport_Click(Widget *w) { (void)w; assert(false); return false; }
bool GUI_Widget_Viewport_ScrollBlocked(uint16 index) { (void)index; assert(false); return false; }
/* HANDLERS */
int main(void) {
    for (unsigned i = 0; i < 8; i++) {
        current[i].index = i + 1;
        current[i].next = i == 7 ? NULL : &current[i + 1];
        current[i].parentID = i & 3;
        current[i].offsetX = i & 1 ? -16 : 0;
        current[i].offsetY = i & 1 ? -8 : 0;
        current[i].width = 40; current[i].height = 40;
        current[i].shortcut = 1 + i; current[i].shortcut2 = 9 + i;
        current[i].clickProc = click;
        current[i].flags.buttonFilterLeft = 15;
        current[i].flags.buttonFilterRight = 15;
        reference[i] = current[i];
        reference[i].next = i == 7 ? NULL : &reference[i + 1];
    }
    const uint16 keys[] = {0,1,9,0x41,0x841,0x42,0x842,0x80c6,
                          0x88c6,0x80c7,0x88c7,2,10,0x77,0,0};
    for (unsigned step = 0; step < 4096; step++) {
        unsigned changed = random_next() & 7;
        Widget *w = &current[changed];
        uint32 bits = random_next();
        w->flags.invisible = (bits & 1) != 0;
        w->flags.requiresClick = (bits & 2) != 0;
        w->flags.clickAsHover = (bits & 4) != 0;
        w->flags.loseSelect = (bits & 8) != 0;
        w->flags.noClickCascade = (bits & 16) != 0;
        w->flags.buttonFilterLeft = (bits >> 5) & 15;
        w->flags.buttonFilterRight = (bits >> 9) & 15;
        w->state.hover2Last = (bits >> 13) & 1;
        w->offsetX = step & 1 ? -16 : 16;
        w->offsetY = step & 2 ? -8 : 8;
        w->parentID = (bits >> 14) & 3;
        Widget *next = reference[changed].next;
        reference[changed] = *w; reference[changed].next = next;
        g_widgetProperties[0].xBase = step & 1 ? 0 : 2;
        g_widgetProperties[0].yBase = step & 2 ? 0 : 8;
        for (unsigned i = 0; i < 4; i++) {
            g_widgetProperties[i].width = 40;
            g_widgetProperties[i].height = 100;
        }
        uint16 key = keys[random_next() & 15];
        g_mouseX = random_next() % 321;
        g_mouseY = random_next() % 201;
        g_mouseClickX = random_next() % 321;
        g_mouseClickY = random_next() % 201;
        g_mouseDisabled = (random_next() & 31) == 0;
        mode = random_next() & 15; direct = (step & 1) != 0;
        unsigned head = step % 19 == 0 ? 2 : 0;
        bool reset = step % 29 == 0;
        if (step < 2) {
            current[0].flags.invisible = false;
            current[0].flags.requiresClick = false;
            current[0].flags.clickAsHover = true;
            current[0].flags.buttonFilterLeft = 8;
            current[0].flags.noClickCascade = true;
            current[0].offsetX = current[0].offsetY = 0;
            current[0].parentID = 0;
            current[0].state.selected = current[0].state.hover1 = false;
            next = reference[0].next; reference[0] = current[0]; reference[0].next = next;
            g_widgetProperties[0].xBase = g_widgetProperties[0].yBase = 0;
            g_mouseX = g_mouseY = 10; g_mouseDisabled = 0;
            key = 0; mode = 8; head = 0; reset = step == 0;
        }
        bool nullHead = step > 1 && step % 17 == 0;
        WidgetProperties before[22], after[22];
        memcpy(before, g_widgetProperties, sizeof(before));
        activeWidgets = current; s_widgetReset = reset; inputKey = key; eventCount = 0;
        uint16 result = GUI_Widget_HandleEvents(nullHead ? NULL : &current[head]);
        unsigned savedCount = eventCount;
        memcpy(savedEvents, events, sizeof(events));
        memcpy(after, g_widgetProperties, sizeof(after));
        memcpy(g_widgetProperties, before, sizeof(before));
        activeWidgets = reference; reference_reset = reset; inputKey = key; eventCount = 0;
        assert(reference_events(nullHead ? NULL : &reference[head]) == result);
        assert(reference_reset == s_widgetReset);
        assert(eventCount == savedCount);
        assert(!memcmp(savedEvents, events, eventCount * sizeof(events[0])));
        assert(!memcmp(after, g_widgetProperties, sizeof(after)));
        for (unsigned i = 0; i < 8; i++) {
            Widget a = current[i], b = reference[i];
            a.next = b.next = NULL;
            assert(!memcmp(&a, &b, sizeof(a)));
        }
        if (step < 2) {
            unsigned callbacks = 0;
            for (unsigned i = 0; i < eventCount; i++) callbacks += events[i][0] == 2;
            assert(callbacks == 1); /* stationary, released-button callbacks still run */
        }
    }
    activeWidgets = current;
    s_widgetReset = true;
    s_prepaintedWindow = current;
    inputKey = 0;
    eventCount = 0;
    GUI_Widget_HandleEvents(current);
    assert(eventCount == 0 && !s_widgetReset);
    s_widgetReset = true;
    GUI_Widget_HandleEvents(current);
    assert(eventCount == 8); /* A later reset still repaints the list. */

    Widget panel[] = {
        {.index = 6, .shortcut = 0x72, .clickProc = click, .flags = {.buttonFilterLeft = 4}},
        {.index = 8, .shortcut = 0x28, .shortcut2 = 0x27, .clickProc = click,
         .flags = {.buttonFilterLeft = 4}},
        {.index = 43, .width = 320, .height = 200, .clickProc = click,
         .flags = {.buttonFilterLeft = 1}},
    };
    panel[0].next = &panel[1];
    panel[1].next = &panel[2];
    panel[0].width = panel[0].height = 32;
    g_widgetLinkedListHead = panel;
    g_mouseX = g_mouseY = g_mouseClickX = g_mouseClickY = 0;
    mode = 8;
    GUI_Widget_SetSidebarWidgetsShown(false);
    inputKey = 0x72; eventCount = 0;
    assert(GUI_Widget_HandleEvents(panel) == 0x8006);
    assert(events[eventCount - 1][0] == 2 && events[eventCount - 1][1] == 6);
    inputKey = 0x27; eventCount = 0;
    assert(GUI_Widget_HandleEvents(panel) == 0x8008);
    assert(eventCount == 1 && events[0][0] == 2 && events[0][1] == 8);
    panel[1].flags.invisible = true;
    inputKey = 0x27;
    assert(GUI_Widget_HandleEvents(panel) == 0x27);
    inputKey = 0x41; eventCount = 0;
    assert(GUI_Widget_HandleEvents(panel) == 0x802b);
    assert(events[eventCount - 1][0] == 2 && events[eventCount - 1][1] == 43);
    Widget dialog = panel[0];
    assert(!GUI_Widget_IsHiddenByLayout(&dialog));
    GUI_Widget_SetSidebarWidgetsShown(true);
    assert(!GUI_Widget_IsHiddenByLayout(&panel[0]) && panel[1].flags.invisible);
    return 0;
}
"""
        harness = harness.replace("/* LAYOUT */", "\n".join(function(video, name) for name in (
            "GUI_Widget_Get_ByIndex", "GUI_Widget_SetSidebarWidgetsShown", "GUI_Widget_IsHiddenByLayout")))
        harness = harness.replace("/* HANDLERS */", reference + "\n" + handler)
        with tempfile.TemporaryDirectory(prefix="widget-events-") as directory:
            cfile, binary = Path(directory) / "test.c", Path(directory) / "test"
            cfile.write_text(harness)
            flags = shlex.split(os.environ.get("TEST_CFLAGS", ""))
            subprocess.run(["cc", "-std=gnu17", "-O2", "-Wall", "-Wextra", "-Werror",
                            "-DTOS", "-I", str(ROOT), "-I", str(ROOT / "include"),
                            *flags, str(cfile), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_state_and_drawing_policy(self):
        header = (ROOT / "src/gui/gui.h").read_text()
        selection_types = re.search(
            r"typedef enum SelectionType \{.*?\} SelectionType;", header, re.S
        ).group()
        selection_info = re.search(
            r"typedef struct SelectionTypeStruct \{.*?\} SelectionTypeStruct;",
            header, re.S
        ).group()
        table = (ROOT / "src/table/selectiontype.c").read_text()
        table = table[table.index("const SelectionTypeStruct"):]
        gui = (ROOT / "src/gui/gui.c").read_text()
        transition = function(gui, "GUI_ChangeSelectionType")
        factory_result = re.search(
            r"typedef enum FactoryResult \{.*?\} FactoryResult;", header, re.S
        ).group()
        factory_restore = "\n".join((
            function(gui, "GUI_FactoryWindow_RestoreSelection"), "#ifdef TOS",
            function(gui, "GUI_FactoryWindow_FinishReturn"), "#endif",
        ))
        harness = r"""
#include <assert.h>
#define GCC_OPTIMIZE_SIZE
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
typedef uint16_t uint16;
typedef int8_t int8;
typedef int Screen;
enum { SCREEN_0, SCREEN_1, SCREEN_2, TIMER_GAME = 2 };
enum { UNIT_UPDATE_MAP_REPAINT = 2, UNIT_SPRITE_SELECTION = 1 };
/* TYPES */
/* TABLE */
typedef struct Widget {
    struct Widget *next;
    uint16 index;
    struct { bool selected; } state;
    struct { bool invisible; } flags;
} Widget;
typedef struct { uint16 position; bool keyValid; } Unit;
static void Unit_InvalidateSpriteAppearance(Unit *u) { assert(u != NULL); u->keyValid = false; }
static Unit unit;
static Unit *g_unitSelected;
static void Unit_PrepareSpriteChange(Unit *u, unsigned kind) {
    assert(u == &unit && kind == UNIT_SPRITE_SELECTION);
    Unit_InvalidateSpriteAppearance(u);
}
static Widget widgets[18], *g_widgetLinkedListHead;
static uint16 g_selectionType, g_selectionTypeNew, g_cursorDefaultSpriteID;
#ifdef TOS
static bool s_factoryReturnPreserved;
static FactoryResult g_factoryWindowResult;
static bool g_factoryWindowStarport;
static unsigned creditRefreshes, g_playerHouseID;
static const Widget *paintedWindow;
static bool sidebarNeedsUpdate, hiddenGameplayTarget;
static unsigned returnSlides;
static void GUI_Widget_MarkWindowPainted(const Widget *w) { paintedWindow = w; }
static void Video_Atari_PrepareModalReturn(void) {
    assert(!hiddenGameplayTarget);
    hiddenGameplayTarget = true;
}
static void Video_Atari_EndModalPage(void) {
    assert(hiddenGameplayTarget && creditRefreshes == 1 && paintedWindow == NULL);
    hiddenGameplayTarget = false;
    returnSlides++;
}
#endif
static uint8_t g_palette1[768];
static unsigned paletteSets;
static void GFX_SetPalette(const uint8_t *palette) {
    assert(palette == g_palette1);
    paletteSets++;
}
#ifdef TOS
static void GUI_DrawCredits(unsigned house, unsigned mode) {
    assert(house == g_playerHouseID && mode == 2);
    creditRefreshes++;
}
#endif
static uint16 g_cursorSpriteID, g_curWidgetIndex, g_structureActivePosition;
static uint16 g_selectionPosition, g_structureActiveType;
static struct { uint16 layout; } g_table_structureInfo[1];
static bool g_var_37B8, g_viewport_forceRedraw, g_viewport_fadein;
static bool g_textDisplayNeedsUpdate, direct, gameTimer;
static Screen active;
static uint8_t pixels[46];
static unsigned draws[46], fullPasses, panels, timerCalls, borders;
static unsigned interfaces, textClears, unitUpdates, mapSelections, spriteChanges;
static bool interfaceHeadersVisible;
static unsigned placementHides;
static bool tileCursorOwns, cursorSuppressed;
static unsigned classicCursorDraws;
static bool Config_ViewportFadeEnabled(void) { return true; }
static Screen GFX_Screen_SetActive(Screen screen) {
    Screen old = active;
    active = screen;
    return old;
}
#ifdef TOS
static bool Video_Atari_CursorDirect(void) { return direct; }
static void Video_Atari_PlacementHide(void) {
    placementHides++;
    cursorSuppressed = false;
}
static bool GUI_Widget_Viewport_TileCursorActive(void) { return tileCursorOwns; }
static void Video_Atari_PlacementCursor(bool hidden) { cursorSuppressed = hidden; }
#endif
static void Timer_SetTimer(unsigned timer, bool enabled) {
    assert(timer == TIMER_GAME);
    timerCalls++;
    gameTimer = enabled;
}
static void Map_SetSelection(uint16 position) {
    assert(position == g_structureActivePosition);
    mapSelections++;
}
static void GUI_DisplayText(const char *text, int priority) {
    assert(text == NULL && priority == -1);
    textClears++;
}
static void Unit_UpdateMap(unsigned kind, Unit *u) {
    assert(kind == UNIT_UPDATE_MAP_REPAINT && u == &unit);
    Unit_InvalidateSpriteAppearance(u);
    unitUpdates++;
}
static void GUI_DrawInterfaceAndRadar(Screen screen) {
    assert(screen == SCREEN_0);
    interfaceHeadersVisible = !widgets[0].flags.invisible && !widgets[1].flags.invisible;
    interfaces++;
}
#ifdef TOS
static unsigned entryViewportDraws;
static void GUI_DrawInterfaceAndRadarInternal(Screen screen, bool deferActionPanel) {
    GUI_DrawInterfaceAndRadar(screen);
    if (direct && g_selectionType == SELECTIONTYPE_STRUCTURE) assert(deferActionPanel);
}
static void GUI_DrawScreen(Screen screen) {
    assert(screen == SCREEN_0 && panels == 1);
    entryViewportDraws++;
}
#endif
static uint16 Widget_SetCurrentWidget(uint16 index) {
    uint16 old = g_curWidgetIndex;
    g_curWidgetIndex = index;
    return old;
}
static void GUI_Widget_DrawBorder(uint16 index, unsigned type, bool pressed) {
    assert(index == g_curWidgetIndex && type == 0 && !pressed);
    if (direct && tileCursorOwns && !cursorSuppressed) classicCursorDraws++;
    borders++;
}
static void GUI_Widget_Draw(Widget *w) {
    draws[w->index]++;
    /* Only header/panel widgets draw pixels; viewport widgets are hit regions. */
    if (!w->flags.invisible && w->index <= 11)
        pixels[w->index] = w->state.selected ? 2 : 1;
}
static Widget *GUI_Widget_GetNext(Widget *w) { return w->next; }
#ifdef TOS
static void GUI_Widget_InvalidateIdleBattle(void) {}
#endif
static void GUI_Widget_DrawAll(Widget *w) {
    fullPasses++;
    for (; w != NULL; w = w->next) GUI_Widget_Draw(w);
}
static void Sprites_SetMouseSprite(unsigned x, unsigned y, const void *sprite) {
    assert(x == 0 && y == 0 && sprite == &unit);
    spriteChanges++;
}
static const void *g_sprites[1] = { &unit };
static void GUI_Widget_ActionPanel_Draw(bool force) {
#ifdef TOS
    if (!force) {
        assert(hiddenGameplayTarget && g_selectionType == SELECTIONTYPE_STRUCTURE);
        assert(!widgets[4].flags.invisible);
        if (sidebarNeedsUpdate) {
            pixels[5] = 2;
            panels++;
        }
        return;
    }
#else
    assert(force);
#endif
    if (direct && tileCursorOwns && !cursorSuppressed) classicCursorDraws++;
    panels++;
    for (unsigned i = 2; i < 11; i++) {
        Widget *w = &widgets[i];
        w->flags.invisible = true;
        pixels[w->index] = 0;
        if (g_selectionType == SELECTIONTYPE_UNIT) {
            w->flags.invisible = !(w->index == 3 || w->index >= 8);
            w->state.selected = w->index == 9;
        } else if (g_selectionType == SELECTIONTYPE_TARGET
                   || g_selectionType == SELECTIONTYPE_PLACE) {
            w->flags.invisible = w->index != 7;
        }
        if (!w->flags.invisible) pixels[w->index] = w->state.selected ? 2 : 1;
    }
}
static void Unit_Select(Unit *u) { g_unitSelected = u; }
static void Map_SetSelectionSize(uint16 layout) { assert(layout == 0); }
/* TRANSITION */
/* FACTORY RESTORE */
typedef struct {
    uint16 selection, selectionNew, cursor, cursorDefault, widget, position;
    bool hasUnit, timer, changed, forceRedraw, fade, textUpdate;
    Screen screen;
    uint8_t pixels[46], selected[18], invisible[18];
    unsigned panels, timerCalls, borders, interfaces, textClears, unitUpdates;
    unsigned mapSelections, spriteChanges, placementHides;
} Snapshot;
static Snapshot snapshot(void) {
    Snapshot s = {0};
    s.selection = g_selectionType; s.selectionNew = g_selectionTypeNew;
    s.cursor = g_cursorSpriteID; s.cursorDefault = g_cursorDefaultSpriteID;
    s.widget = g_curWidgetIndex; s.position = g_structureActivePosition;
    s.hasUnit = g_unitSelected != NULL; s.timer = gameTimer;
    s.changed = g_var_37B8; s.forceRedraw = g_viewport_forceRedraw;
    s.fade = g_viewport_fadein; s.textUpdate = g_textDisplayNeedsUpdate;
    s.screen = active;
    memcpy(s.pixels, pixels, sizeof(pixels));
    for (unsigned i = 0; i < 18; i++) {
        s.selected[i] = widgets[i].state.selected;
        s.invisible[i] = widgets[i].flags.invisible;
    }
    s.panels = panels; s.timerCalls = timerCalls; s.borders = borders;
    s.interfaces = interfaces; s.textClears = textClears; s.unitUpdates = unitUpdates;
    s.mapSelections = mapSelections; s.spriteChanges = spriteChanges;
    s.placementHides = placementHides;
    return s;
}
static void init(unsigned old, unsigned variant, bool useDirect) {
    static const unsigned indices[18] = {
        1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 39, 40, 41, 42, 43, 44, 45
    };
    memset(widgets, 0, sizeof(widgets));
    memset(pixels, 0, sizeof(pixels));
    g_widgetLinkedListHead = widgets;
    for (unsigned i = 0; i < 18; i++) {
        Widget *w = &widgets[i];
        w->index = indices[i];
        w->next = i < 17 ? &widgets[i + 1] : NULL;
        w->flags.invisible = true;
        for (const int8 *s = g_table_selectionType[old].visibleWidgets; *s != -1; s++)
            if (*s == w->index) w->flags.invisible = false;
    }
    g_selectionType = g_selectionTypeNew = old;
    if (old == SELECTIONTYPE_UNIT || old == SELECTIONTYPE_TARGET)
        GUI_Widget_ActionPanel_Draw(true);
    /* Selected and unexpectedly hidden header controls still need repainting. */
    widgets[0].state.selected = variant == 1;
    if (variant == 2) widgets[1].flags.invisible = true;
    for (unsigned i = 0; i < 18; i++) GUI_Widget_Draw(&widgets[i]);
    g_unitSelected = variant == 3 ? NULL : &unit;
    unit.keyValid = true;
    g_cursorDefaultSpriteID = old == SELECTIONTYPE_TARGET ? 5 : 0;
    g_cursorSpriteID = 5; g_curWidgetIndex = 6;
    g_structureActivePosition = 12; g_selectionPosition = 34;
    g_structureActiveType = 0;
    g_var_37B8 = g_viewport_forceRedraw = g_viewport_fadein = false;
    g_textDisplayNeedsUpdate = false;
    gameTimer = true; active = SCREEN_2; direct = useDirect;
    memset(draws, 0, sizeof(draws));
    fullPasses = panels = timerCalls = borders = interfaces = textClears = 0;
    unitUpdates = mapSelections = spriteChanges = placementHides = 0;
    interfaceHeadersVisible = false;
    tileCursorOwns = cursorSuppressed = false;
    classicCursorDraws = 0;
}
int main(void) {
    init(SELECTIONTYPE_UNIT, 0, false);
    GUI_ChangeSelectionType(SELECTIONTYPE_STRUCTURE);
    assert(!g_unitSelected && !unit.keyValid);
    init(SELECTIONTYPE_UNIT, 0, false);
    GUI_ChangeSelectionType(SELECTIONTYPE_MENTAT);
    assert(!g_unitSelected && !unit.keyValid);
    assert(memcmp(g_table_selectionType[SELECTIONTYPE_UNIT].visibleWidgets,
                  g_table_selectionType[SELECTIONTYPE_TARGET].visibleWidgets,
                  sizeof(g_table_selectionType[0].visibleWidgets)) == 0);
#ifdef TOS
    /* The intro returns to Mentat selection, then loading rebuilds the interface
     * before the new selection's visibility flags are applied. */
    init(SELECTIONTYPE_MENTAT, 0, true);
    GUI_ChangeSelectionType(SELECTIONTYPE_INTRO);
    assert(fullPasses == 0 && draws[1] == 0 && draws[2] == 0);
    GUI_ChangeSelectionType(SELECTIONTYPE_MENTAT);
    entryViewportDraws = 0;
    paintedWindow = NULL;
    GUI_ChangeSelectionType(SELECTIONTYPE_STRUCTURE);
    assert(interfaces == 1 && interfaceHeadersVisible);
    assert(panels == 1 && entryViewportDraws == 1 && paintedWindow == g_widgetLinkedListHead);
#endif
    for (unsigned old = 0; old < SELECTIONTYPE_MAX; old++) {
        for (unsigned next = 0; next < SELECTIONTYPE_MAX; next++) {
            for (unsigned variant = 0; variant < 4; variant++) {
                init(old, variant, false);
                GUI_ChangeSelectionType(next);
                Snapshot expected = snapshot();
                unsigned expectedDraws[46], expectedPasses = fullPasses;
                memcpy(expectedDraws, draws, sizeof(draws));
                init(old, variant, true);
                GUI_ChangeSelectionType(next);
                Snapshot actual = snapshot();
#ifdef TOS
                if (old != next && next == SELECTIONTYPE_INTRO) {
                    assert(memcmp(actual.invisible, expected.invisible, sizeof(actual.invisible)) == 0);
                    assert(fullPasses == 0 && draws[1] == 0 && draws[2] == 0);
                    assert(g_selectionType == SELECTIONTYPE_INTRO && active == SCREEN_2);
                    continue;
                }
#endif
                assert(memcmp(&actual, &expected, sizeof(actual)) == 0);
                bool fast = false;
#ifdef TOS
                fast = (old == SELECTIONTYPE_UNIT && next == SELECTIONTYPE_TARGET)
                    || (old == SELECTIONTYPE_TARGET && next == SELECTIONTYPE_UNIT
                        && variant != 3);
#endif
                if (fast) {
                    assert(fullPasses == 0 && expectedPasses == 1);
                    assert(draws[1] == (variant == 1 ? 1u : 0u));
                    assert(draws[2] == (variant == 2 ? 1u : 0u));
                    assert(panels == 1 && timerCalls == 2 && gameTimer);
                    assert(!g_viewport_forceRedraw && !g_viewport_fadein);
                } else {
                    assert(fullPasses == expectedPasses);
                    assert(memcmp(draws, expectedDraws, sizeof(draws)) == 0);
                }
                assert(active == SCREEN_2);
            }
        }
    }
    init(SELECTIONTYPE_MENTAT, 0, true);
    GUI_FactoryWindow_RestoreSelection();
    assert(interfaces == 1 && g_viewport_forceRedraw);
    assert(paletteSets == 1);
#ifdef TOS
    const struct { FactoryResult result; bool page, starport, fast; } returns[] = {
        {FACTORY_RESUME,  true,  false, true},
        {FACTORY_BUY,     true,  false, true},  /* Unit factory or Construction Yard. */
        {FACTORY_BUY,     false, false, false},
        {FACTORY_BUY,     true,  true,  true},  /* Starport purchase. */
        {FACTORY_BUY,     false, true,  false},
        {FACTORY_UPGRADE, true,  false, false},
    };
    for (unsigned changed = 0; changed < 2; changed++)
    for (unsigned i = 0; i < sizeof(returns) / sizeof(*returns); i++) {
        init(SELECTIONTYPE_MENTAT, 0, true);
        paletteSets = creditRefreshes = 0;
        hiddenGameplayTarget = false;
        returnSlides = 0;
        paintedWindow = NULL;
        sidebarNeedsUpdate = false;
        /* This dynamic production widget was part of the preserved gameplay page. */
        assert(widgets[4].index == 5);
        widgets[4].flags.invisible = false;
        pixels[5] = 1;
        g_factoryWindowResult = returns[i].result;
        g_factoryWindowStarport = returns[i].starport;
        /* DisplayFactoryWindow leaves only preserved resume/buy pages pending. */
        s_factoryReturnPreserved = returns[i].page && g_factoryWindowResult != FACTORY_UPGRADE;
        GUI_FactoryWindow_RestoreSelection();
        assert(hiddenGameplayTarget == returns[i].fast);
        assert(returnSlides == 0 && panels == !returns[i].fast);
        sidebarNeedsUpdate = changed != 0; /* The purchase takes effect now. */
        GUI_FactoryWindow_FinishReturn();
        GUI_FactoryWindow_FinishReturn(); /* A hint can finish before the regular exit. */
        assert(!hiddenGameplayTarget && returnSlides == returns[i].fast);
        assert(!s_factoryReturnPreserved);
        assert(g_selectionType == SELECTIONTYPE_STRUCTURE && gameTimer && active == SCREEN_2);
        assert(interfaces == !returns[i].fast && fullPasses == !returns[i].fast);
        assert(panels == (!returns[i].fast || changed));
        if (returns[i].fast) {
            assert(!widgets[4].flags.invisible && pixels[5] == 1 + changed && draws[5] == 0);
            assert(paintedWindow == g_widgetLinkedListHead);
        } else {
            assert(paintedWindow == g_widgetLinkedListHead);
        }
        assert(g_viewport_forceRedraw == !returns[i].fast && g_viewport_fadein == !returns[i].fast);
        assert(paletteSets == !returns[i].fast && creditRefreshes == returns[i].fast);
    }
    for (unsigned targeting = 0; targeting < 2; targeting++) {
        unsigned old = targeting ? SELECTIONTYPE_TARGET : SELECTIONTYPE_UNIT;
        unsigned next = targeting ? SELECTIONTYPE_UNIT : SELECTIONTYPE_TARGET;
        for (unsigned owns = 0; owns < 2; owns++) {
            init(old, 0, true);
            tileCursorOwns = cursorSuppressed = owns != 0;
            GUI_ChangeSelectionType(next);
            assert(cursorSuppressed == (owns != 0));
            assert(classicCursorDraws == 0);
            assert(placementHides == 1 && panels == 1);
        }
        init(old, 0, true);
        tileCursorOwns = cursorSuppressed = true;
        GUI_ChangeSelectionType(SELECTIONTYPE_MENTAT);
        assert(!cursorSuppressed);
    }
#endif
    return 0;
}
"""
        harness = harness.replace("/* TYPES */", selection_types + selection_info + factory_result)
        harness = harness.replace("/* TABLE */", table)
        harness = harness.replace("/* TRANSITION */", transition)
        harness = harness.replace("/* FACTORY RESTORE */", factory_restore)
        with tempfile.TemporaryDirectory(prefix="selection-transition-") as directory:
            source = Path(directory) / "test.c"
            binary = Path(directory) / "test"
            source.write_text(harness)
            compiler = shlex.split(os.environ.get("CC", "cc"))
            flags = shlex.split(os.environ.get("TEST_CFLAGS", ""))
            for platform in ([], ["-DTOS"]):
                subprocess.run(
                    [*compiler, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                     *flags, *platform, str(source), "-o", str(binary)],
                    check=True
                )
                subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
