/** @file src/gui/mentat.h Mentat gui definitions. */

#ifndef GUI_MENTAT_H
#define GUI_MENTAT_H

extern uint8 g_shoulderLeft;
extern uint8 g_shoulderTop;
extern bool g_disableOtherMovement;
extern bool g_interrogation;
extern uint32 g_interrogationTimer;

struct Widget;

extern bool GUI_Widget_Mentat_Click(struct Widget *w);
extern uint16 GUI_Mentat_Show(char *stringBuffer, const char *wsaFilename, struct Widget *w);
#ifdef ATARI_ST_ONLY
extern void *GUI_Mentat_ShowHouseNarration(char *text, const char *wsaFilename);
/* Consumes the animation retained by GUI_Mentat_ShowHouseNarration. */
extern uint16 GUI_Mentat_ChooseHouse(void *wsa, struct Widget *w);
#endif
extern void GUI_Mentat_ShowBriefing(void);
extern void GUI_Mentat_ShowWin(void);
extern void GUI_Mentat_ShowLose(void);
extern void GUI_Mentat_Display(const char *wsaFilename, uint8 houseID);
extern void GUI_Mentat_Animation(uint16 speakingMode);
extern void GUI_Mentat_SelectHelpSubject(int16 difference);
extern void GUI_Mentat_Create_HelpScreen_Widgets(void);
extern bool GUI_Mentat_List_Click(struct Widget *w);
extern void GUI_Mentat_ScrollBar_Draw(struct Widget *w);
extern uint16 GUI_Mentat_Loop(const char *wsaFilename, char *pictureDetails, char *text, bool loopAnimation, struct Widget *w);
extern uint16 GUI_Mentat_SplitText(char *str, uint16 maxWidth);
extern uint16 GUI_Mentat_Tick(void);

#ifdef TOS
/* Leaves present mode active and the mouse hidden; true if a fade-in is needed. */
extern bool GUI_Mentat_BeginPlanarRoom(void);

struct GUITextState;
typedef struct MentatNarration {
	uint8 *background;
	uint16 mouseLeft, mouseTop, mouseRight, mouseBottom;
	bool mouseRestricted;
} MentatNarration;

extern bool GUI_Mentat_BeginNarration(MentatNarration *strip, struct GUITextState *style,
                                      const char *text, uint16 pages);
extern void GUI_Mentat_PresentNarration(const MentatNarration *strip, const struct GUITextState *style,
                                        const char *text);
extern void GUI_Mentat_EndNarration(MentatNarration *strip);
extern bool GUI_Mentat_PresentInstalledStill(const char *filename);
extern bool GUI_Mentat_PlayInstalled(const char *filename, char *text);
/* Prepare after installing the scene palette; free when leaving the scene. */
extern void GUI_Mentat_PreparePlanarFrames(void);
extern void GUI_Mentat_FreePlanarFrames(void);
#endif

#endif /* GUI_MENTAT_H */
