// tim58: Settings in three columns, on a wide screen: the groups, the settings of the group that
// is open, and what the highlighted setting does with its choices. Tim (Dec 28), from a photo of
// the old page: "These very wide buttons aren't the best use of space, and the scroll bar does not
// give feedback as to how many items are in the menu." He chose this layout from five mock-ups.
#ifndef _SETTINGSVIEW_H_
#define _SETTINGSVIEW_H_

#include "libwiigui/gui.h"

#define SV_GROUPS 8
#define SV_ROWS 8
#define SV_LINES 9       // lines of text in the panel
#define SV_CHOICES 8     // choices shown as a list; more than that: a value with arrows
#define SV_VALUES 24
#define SV_CLEARED 1000  // GetClickedOption: a folder was emptied (no case of its own in the pages)

// one setting: what the panel says about it (settingsinfo.cpp)
enum
{
	SI_CHOICE, // its values, "|" between them, as the page prints them; "value=Shown as this"; "On*" = begins with On
	SI_OPEN,   // opens a window or the keyboard; choices = the button's text
	SI_TEXT,   // as SI_OPEN, for a folder or a name: the panel shows it in full
	SI_INFO    // nothing to change
};
typedef struct { int menu; const char *name; int kind; const char *choices; const char *why; } SettingInfo;
const SettingInfo *FindSetting(int menu, const char *name);
extern const SettingInfo settingInfos[];
extern const int settingInfoCount;

class GuiSettingsView : public GuiElement
{
	public:
		//!\param group The group that is lit (0 = Global ... 7 = About WiiMC)
		//!\param menu The page (MENU_SETTINGS_...), to look its settings up
		GuiSettingsView(int group, int menu, OptionList *l);
		~GuiSettingsView();
		void Draw();
		void Update(GuiTrigger *t);

		// ---- for the page (its own thread)
		int GetClickedOption();  //!< the setting to act on, -1 = none. Picking a choice gives the same setting until its value is that choice
		void TriggerUpdate();    //!< names or values have changed
		int TakeGroup();         //!< the group picked in the first column, -1 = none
		void SetFullText(int option, char *text, bool canClear); //!< a folder or name, for the panel (values are cut to 59 characters)
	private:
		typedef struct { char value[40], shown[40]; bool begins; } Choice;
		GuiText *Text(int size, GXColor c, int align = ALIGN_LEFT);
		void Set(GuiText *t, char *was, int size, const char *s);
		int Width(const char *s, int size);
		void FitEnd(char *s, int size, int font, int w);
		void FitFront(char *s, int size, int font, int w);
		void Wrap(const char *s, int w, int font, char breakAt, int max, char out[][64], int *n);
		void Read();             // the page's list into ours (GUI thread)
		void Rows();             // the texts of the rows on the screen
		void Panel();            // the panel's texts
		void Pick(int option, const char *want);
		void PickChoice(int i);
		void Select(int row);
		void Step(int dir);
		int FindCurrent();
		int Current() { return cur; } // the choice that is set, -1 = none of them
		void DrawRow(int x, int y, int w, int look);
		int ThumbH();
		int ChoicePitch();
		int ChoiceY(int i);
		bool Stepper() { return kind == SI_CHOICE && nChoices > SV_CHOICES; }
		int PanelItems();        // how many things in the panel can be picked

		OptionList *options;
		int group, menu;
		int real[MAX_OPTIONS], count; // the settings that are shown (the page leaves some without a name)
		int sel, top;                 // the highlighted setting and the first row, counting shown ones
		int col, gsel, psel;          // which column has the focus: 0 groups, 1 settings, 2 panel; and where in it
		bool hoverPanel;
		bool heldStep;                // the d-pad is held on the value's arrows (tim60)
		int hoverArrow, hoverStep;    // -1 or 1: the pointer is on the scroll arrow, the value's arrow
		bool dragging;
		int lastX, lastY, trailX[8], trailY[8], trailAt; // where the pointer has been
		u64 holdSince;
		bool dirtyRows, dirtyPanel;
		volatile bool listChanged;

		// from the GUI thread to the page
		volatile int pending; char pendingWant[40]; volatile bool pendingClear; volatile int pickedGroup;
		// the page's own
		int seek, seekLeft; char seekWant[40]; bool seekBegins;

		char *full[MAX_OPTIONS]; bool clears[MAX_OPTIONS];
		int kind, nChoices, cur; Choice choice[SV_VALUES];
		const SettingInfo *info;
		bool hasClear;

		GuiText *groupTxt[SV_GROUPS], *nameTxt[SV_ROWS], *valueTxt[SV_ROWS], *titleTxt, *lineTxt[SV_LINES], *choiceTxt[SV_CHOICES],
			*bigTxt, *hintTxt, *countTxt, *measure[4];
		char groupS[SV_GROUPS][40], nameS[SV_ROWS][64], valueS[SV_ROWS][64], titleS[64], lineS[SV_LINES][64], choiceS[SV_CHOICES][40], bigS[40], countS[32];
		bool linePath[SV_LINES]; // drawn in blue: part of a folder's name
		int lineY[SV_LINES], nLines;
		GuiImageData *rowL[3], *rowM[3], *rowR[3], *panel, *radioOn, *radioOff, *stepL[2], *stepR[2], *track, *fillL, *fillM, *fillR,
			*thumbT, *thumbM, *thumbB, *scrollTrack, *up[2], *down[2];
		GuiImage *rowMid[3], *fill;
};

#endif
