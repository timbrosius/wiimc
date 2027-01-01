/****************************************************************************
 * tim58: Settings in three columns (see settingsview.h)
 *
 * The pages in menu.cpp are as they were: each has a list of names and values
 * and a loop that asks "which one was clicked?" and moves that setting on to
 * its next value. This view stands in for the old list. When a choice is
 * picked in the panel, GetClickedOption() gives the page the same setting
 * again and again until its value is the one picked, so nothing about how a
 * setting is changed lives here.
 *
 * Draw() and Update() run in the GUI thread, the functions for the page in
 * the menu's thread.
 ***************************************************************************/
#include <gccore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wiiuse/wpad.h>
#include <ogc/lwp_watchdog.h>
#include "settingsview.h"
#include "filelist.h"
#include "video.h"
#include "input.h"
#include "menu.h"
#include "settings.h"
#include "filebrowser.h"
#include "utils/gettext.h"

// where things are (854 x 480). A row's picture is 40 high: 32 and 4 of glow all round.
#define ROW_Y 76
#define PITCH 36
#define GROUP_X 36
#define GROUP_W 168
#define OPT_X 204
#define OPT_W 312        // with the scroll bar; 344 without
#define SCROLL_X 516
#define TRACK_Y 116
#define TRACK_H 212
#define PANEL_X 552
#define PANEL_Y 72
#define ITEM_X 566
#define ITEM_W 232
#define TEXT_X 576
#define TEXT_W 216
#define PANEL_END 350    // the last item in the panel ends here
#define STEP_Y 268       // a value with arrows
#define WHITE (GXColor){255, 255, 255, 255}

static const char *groupNames[SV_GROUPS] = { "Global", "Videos", "Music", "DVD", "Online Media", "Network", "Subtitles", "About WiiMC" };
static int keptSel[SV_GROUPS], keptTop[SV_GROUPS]; // each group opens where it was left

static inline bool In(int px, int py, int x, int y, int w, int h) { return px >= x && px < x + w && py >= y && py < y + h; }
static inline int TextY(int middle, int size) { return middle - (size * 5 + 4) / 8; } // top of a text whose middle is there

GuiText *GuiSettingsView::Text(int size, GXColor c, int align)
{
	GuiText *t = new GuiText(NULL, size, c);
	t->SetParent(this);
	t->SetAlignment(align, ALIGN_TOP);
	return t;
}

// a page that is opened from a group: it always begins at its top
static bool SubPage(int menu) { return menu == MENU_SETTINGS_NETWORK_SMB || menu == MENU_SETTINGS_NETWORK_FTP || menu == MENU_SETTINGS_SHUFFLE; }

GuiSettingsView::GuiSettingsView(int g, int m, OptionList *l)
{
	width = screenwidth;
	height = screenheight;
	focus = 0; // takes the d-pad
	group = gsel = g;
	menu = m;
	options = l;
	count = sel = top = 0;
	col = 1;
	psel = 0;
	hoverPanel = dragging = false;
	hoverArrow = hoverStep = 0;
	heldStep = false;
	lastX = lastY = -1000;
	trailAt = 0;
	for(int i = 0; i < 8; i++) trailX[i] = trailY[i] = -1000;
	holdSince = 0;
	dirtyRows = dirtyPanel = false;
	listChanged = true;
	pending = -1; pendingWant[0] = 0; pendingClear = false; pickedGroup = -1;
	seek = -1; seekLeft = 0; seekWant[0] = 0; seekBegins = false;
	memset(full, 0, sizeof(full));
	memset(clears, 0, sizeof(clears));
	kind = SI_INFO; nChoices = 0; cur = -1; info = NULL; hasClear = false; nLines = 0;

	static const u8 *L[3] = { row_left_png, row_over_left_png, row_on_left_png }, *Mi[3] = { row_mid_png, row_over_mid_png, row_on_mid_png },
		*R[3] = { row_right_png, row_over_right_png, row_on_right_png };
	for(int i = 0; i < 3; i++)
	{
		rowL[i] = new GuiImageData(L[i]);
		rowM[i] = new GuiImageData(Mi[i]);
		rowR[i] = new GuiImageData(R[i]);
		rowMid[i] = new GuiImage(rowM[i]);
		rowMid[i]->SetParent(this);
	}
	panel = new GuiImageData(set_panel_png);
	radioOn = new GuiImageData(radio_on_png);
	radioOff = new GuiImageData(radio_off_png);
	stepL[0] = new GuiImageData(step_left_png); stepL[1] = new GuiImageData(step_left_over_png);
	stepR[0] = new GuiImageData(step_right_png); stepR[1] = new GuiImageData(step_right_over_png);
	track = new GuiImageData(set_track_png);
	fillL = new GuiImageData(progressbar_left_png);
	fillM = new GuiImageData(progressbar_mid_png);
	fillR = new GuiImageData(progressbar_right_png);
	fill = new GuiImage(fillM);
	fill->SetParent(this);
	thumbT = new GuiImageData(sthumb_top_png);
	thumbM = new GuiImageData(sthumb_mid_png);
	thumbB = new GuiImageData(sthumb_bottom_png);
	scrollTrack = new GuiImageData(scroll_track_png);
	up[0] = new GuiImageData(scroll_up_png); up[1] = new GuiImageData(scroll_up_over_png);
	down[0] = new GuiImageData(scroll_down_png); down[1] = new GuiImageData(scroll_down_over_png);

	for(int i = 0; i < SV_GROUPS; i++)
	{
		groupTxt[i] = Text(16, UI_TEXT);
		groupTxt[i]->SetPosition(GROUP_X + 14, TextY(ROW_Y + i*PITCH + 20, 16));
		groupS[i][0] = 0;
		Set(groupTxt[i], groupS[i], sizeof(groupS[i]), groupNames[i]);
	}
	for(int i = 0; i < SV_ROWS; i++)
	{
		nameTxt[i] = Text(16, UI_TEXT);
		nameTxt[i]->SetPosition(OPT_X + 16, TextY(ROW_Y + i*PITCH + 20, 16));
		valueTxt[i] = Text(15, UI_TEXT_BLUE, ALIGN_RIGHT);
		nameS[i][0] = valueS[i][0] = 0;
	}
	titleTxt = Text(20, UI_TEXT);
	titleTxt->SetPosition(TEXT_X, PANEL_Y + 20);
	titleS[0] = 0;
	for(int i = 0; i < SV_LINES; i++)
	{
		lineTxt[i] = Text(14, UI_TEXT_SOFT);
		lineS[i][0] = 0;
		linePath[i] = false;
		lineY[i] = 0;
	}
	for(int i = 0; i < SV_CHOICES; i++)
	{
		choiceTxt[i] = Text(16, UI_TEXT);
		choiceS[i][0] = 0;
	}
	bigTxt = Text(20, UI_TEXT_BLUE, ALIGN_CENTRE);
	bigTxt->SetPosition(PANEL_X + 132 - screenwidth/2, TextY(STEP_Y + 15, 20));
	bigS[0] = 0;
	hintTxt = Text(15, UI_TEXT_SOFT);
	hintTxt->SetPosition(100, TextY(440, 15));
	hintTxt->SetText("Changes are saved when you leave Settings.");
	countTxt = Text(15, UI_TEXT_SOFT, ALIGN_RIGHT);
	countTxt->SetPosition(-44, TextY(440, 15));
	countS[0] = 0;
	static const int sizes[4] = { 14, 15, 16, 20 };
	for(int i = 0; i < 4; i++)
		measure[i] = Text(sizes[i], UI_TEXT); // never drawn

	if(!SubPage(menu))
	{
		sel = keptSel[group];
		top = keptTop[group];
	}
}

GuiSettingsView::~GuiSettingsView()
{
	if(!SubPage(menu))
	{
		keptSel[group] = sel;
		keptTop[group] = top;
	}
	for(int i = 0; i < 3; i++) { delete rowMid[i]; delete rowL[i]; delete rowM[i]; delete rowR[i]; }
	delete fill;
	delete panel; delete radioOn; delete radioOff; delete track; delete fillL; delete fillM; delete fillR;
	delete thumbT; delete thumbM; delete thumbB; delete scrollTrack;
	for(int i = 0; i < 2; i++) { delete stepL[i]; delete stepR[i]; delete up[i]; delete down[i]; }
	for(int i = 0; i < SV_GROUPS; i++) delete groupTxt[i];
	for(int i = 0; i < SV_ROWS; i++) { delete nameTxt[i]; delete valueTxt[i]; }
	for(int i = 0; i < SV_LINES; i++) delete lineTxt[i];
	for(int i = 0; i < SV_CHOICES; i++) delete choiceTxt[i];
	for(int i = 0; i < 4; i++) delete measure[i];
	delete titleTxt; delete bigTxt; delete hintTxt; delete countTxt;
}

/****************************************************************************
 * For the page (the menu's thread)
 ***************************************************************************/
static bool Same(const char *value, const char *want, bool begins)
{
	return begins ? strncmp(value, want, strlen(want)) == 0 : strcmp(value, want) == 0;
}

int GuiSettingsView::GetClickedOption()
{
	if(seek >= 0)
	{
		if(Same(options->value[seek], seekWant, seekBegins) || --seekLeft < 0)
		{
			seek = -1;
			listChanged = true;
			return -1;
		}
		return seek; // once more
	}
	int p = pending;
	if(p < 0)
		return -1;
	if(pendingClear)
	{
		if(full[p])
			full[p][0] = 0;
		pendingClear = false;
		pending = -1;
		return SV_CLEARED;
	}
	if(!pendingWant[0])
	{
		pending = -1;
		return p;
	}
	int n = strlen(pendingWant);
	seekBegins = pendingWant[n-1] == '*';
	snprintf(seekWant, sizeof(seekWant), "%s", pendingWant);
	if(seekBegins)
		seekWant[n-1] = 0;
	seekLeft = 2*SV_VALUES;
	seek = p;
	pending = -1;
	return -1; // (from the next call on)
}

void GuiSettingsView::TriggerUpdate()
{
	if(seek < 0) // on the way to the value that was picked: don't show the ones in between
		listChanged = true;
}

int GuiSettingsView::TakeGroup()
{
	int g = pickedGroup;
	pickedGroup = -1;
	return g;
}

void GuiSettingsView::SetFullText(int option, char *text, bool canClear)
{
	full[option] = text;
	clears[option] = canClear;
}

/****************************************************************************
 * Texts (GUI thread)
 ***************************************************************************/
void GuiSettingsView::Set(GuiText *t, char *was, int size, const char *s)
{
	if(strcmp(was, s) == 0)
		return;
	snprintf(was, size, "%s", s);
	t->SetText(was[0] ? was : NULL);
}

int GuiSettingsView::Width(const char *s, int size)
{
	if(!s[0])
		return 0;
	GuiText *t = measure[size == 14 ? 0 : size == 15 ? 1 : size == 16 ? 2 : 3];
	t->SetText(s);
	return t->GetTextWidth();
}

// cuts s to w, with "..." at its end
void GuiSettingsView::FitEnd(char *s, int size, int font, int w)
{
	int len = strlen(s);
	if(Width(s, font) <= w)
		return;
	if(len > size - 4)
		len = size - 4;
	while(len > 1)
	{
		do len--; while(len > 0 && ((u8)s[len] & 0xC0) == 0x80); // whole characters
		while(len > 0 && s[len-1] == ' ') len--;
		strcpy(s + len, "...");
		if(Width(s, font) <= w)
			return;
	}
}

// cuts the beginning off a path: ".../Horror/Universal Monsters/", or if not even the last folder fits, "...al Monsters/"
void GuiSettingsView::FitFront(char *s, int size, int font, int w)
{
	if(Width(s, font) <= w)
		return;
	char out[64];
	const char *p = s, *fits = NULL;
	while(*p)
	{
		do p++; while(((u8)*p & 0xC0) == 0x80);
		if(strlen(p) + 4 > sizeof(out))
			continue;
		snprintf(out, sizeof(out), "...%s", p);
		if(Width(out, font) <= w)
		{
			fits = p;
			break;
		}
	}
	if(!fits)
		return;
	const char *slash = strchr(fits, '/');
	if(slash && slash[1])
		fits = slash; // begin with a whole folder name
	snprintf(out, sizeof(out), "...%s", fits);
	snprintf(s, size, "%s", out);
}

// breaks s into lines of at most w, after a breakAt character
void GuiSettingsView::Wrap(const char *s, int w, int font, char breakAt, int max, char out[][64], int *n)
{
	*n = 0;
	char line[64] = "";
	while(*s && *n < max)
	{
		const char *e = strchr(s, breakAt);
		int len = e ? (int)(e - s) + 1 : (int)strlen(s);
		if(len > 60) len = 60;
		char next[128];
		snprintf(next, sizeof(next), "%s%.*s", line, len, s);
		char bare[128];
		snprintf(bare, sizeof(bare), "%s", next);
		int bl = strlen(bare);
		if(bl > 0 && bare[bl-1] == ' ') bare[bl-1] = 0;
		if(line[0] && (strlen(next) > 63 || Width(bare, font) > w))
		{
			snprintf(out[(*n)++], 64, "%s", line);
			line[0] = 0;
			continue; // the same piece again, at the beginning of a line
		}
		snprintf(line, sizeof(line), "%s", next);
		s += len;
	}
	if(line[0] && *n < max)
		snprintf(out[(*n)++], 64, "%s", line);
}

void GuiSettingsView::Read()
{
	count = 0;
	for(int i = 0; i < options->length && count < MAX_OPTIONS; i++)
		if(options->name[i][0])
			real[count++] = i;
	if(sel >= count) sel = count > 0 ? count - 1 : 0;
	if(top > count - SV_ROWS) top = count - SV_ROWS;
	if(top < 0) top = 0;
	if(sel < top) top = sel;
	if(sel >= top + SV_ROWS) top = sel - SV_ROWS + 1;
	dirtyRows = dirtyPanel = true;
}

// "5 sec" as the page prints it in the language that is on
static void Unit(const char *s, char *out, int size)
{
	const char *sp = strchr(s, ' ');
	if(s[0] >= '0' && s[0] <= '9' && sp)
		snprintf(out, size, "%.*s %s", (int)(sp - s), s, gettext(sp + 1));
	else
		snprintf(out, size, "%s", s);
}

void GuiSettingsView::Rows()
{
	int w = count > SV_ROWS ? OPT_W : OPT_W + 32;
	for(int i = 0; i < SV_ROWS; i++)
	{
		char n[64] = "", v[64] = "";
		if(top + i < count)
		{
			int o = real[top + i];
			const SettingInfo *si = FindSetting(menu, options->name[o]);
			snprintf(n, sizeof(n), "%s", options->name[o]);
			FitEnd(n, sizeof(n), 16, w - 32 - (options->value[o][0] ? 60 : 0));
			int room = w - 32 - Width(n, 16) - 20;
			snprintf(v, sizeof(v), "%s", options->value[o]);
			if(full[o] && si && si->kind == SI_TEXT)
			{
				if(!full[o][0])
					snprintf(v, sizeof(v), "Not set");
				else if(strchr(full[o], '/'))
				{
					int len = strlen(full[o]); // (a row never has room for more than its last 60)
					snprintf(v, sizeof(v), "%s", full[o] + (len > 60 ? len - 60 : 0));
					if(len > 60) v[0] = v[1] = v[2] = '.';
					FitFront(v, sizeof(v), 15, room);
				}
				else
					FitEnd(v, sizeof(v), 15, room);
			}
			else
			{
				// shown as in the panel ("Through" is "All, then stop")
				const char *c = si && si->kind == SI_CHOICE ? si->choices : "";
				while(*c)
				{
					const char *e = strchr(c, '|');
					int len = e ? (int)(e - c) : (int)strlen(c);
					char one[96], key[64];
					snprintf(one, sizeof(one), "%.*s", len, c);
					char *eq = strchr(one, '=');
					if(eq)
					{
						*eq = 0;
						bool begins = eq > one && eq[-1] == '*';
						if(begins) eq[-1] = 0;
						Unit(one, key, sizeof(key));
						if(Same(options->value[o], key, begins))
							snprintf(v, sizeof(v), "%s", eq + 1);
					}
					c += len + (e ? 1 : 0);
				}
				FitEnd(v, sizeof(v), 15, room);
			}
			valueTxt[i]->SetPosition(OPT_X + w - 16 - screenwidth, TextY(ROW_Y + i*PITCH + 20, 15));
		}
		Set(nameTxt[i], nameS[i], sizeof(nameS[i]), n);
		Set(valueTxt[i], valueS[i], sizeof(valueS[i]), v);
	}
}

// which choice is set, worked out once when the panel is made (the page may be writing the value at any other time)
int GuiSettingsView::FindCurrent()
{
	if(kind != SI_CHOICE || count == 0)
		return -1;
	for(int i = 0; i < nChoices; i++)
		if(Same(options->value[real[sel]], choice[i].value, choice[i].begins))
			return i;
	return -1;
}

int GuiSettingsView::PanelItems()
{
	if(kind == SI_CHOICE)
		return nChoices == 0 ? 0 : Stepper() ? 1 : nChoices;
	return kind == SI_INFO ? 0 : hasClear ? 2 : 1;
}

int GuiSettingsView::ChoicePitch()
{
	int n = PanelItems();
	if(kind != SI_CHOICE || n <= 4)
		return PITCH;
	return n >= 8 ? 22 : 38 - 2*n; // more than 4 are without a button's face: 28, 26, 24, 22 apart
}

int GuiSettingsView::ChoiceY(int i) // top of the picture of item i in the panel
{
	int n = PanelItems();
	bool small = kind == SI_CHOICE && n > 4; // without a button's face, closer together
	int pitch = ChoicePitch();
	int y = PANEL_END - n*pitch;
	if(kind == SI_CHOICE && !small && y > PANEL_Y + 140)
		y = PANEL_Y + 140;
	return y + i*pitch;
}

void GuiSettingsView::Panel()
{
	char s[64], lines[SV_LINES][64];
	int o = count > 0 ? real[sel] : -1;
	info = o >= 0 ? FindSetting(menu, options->name[o]) : NULL;
	kind = info ? info->kind : o >= 0 ? SI_OPEN : SI_INFO;
	hasClear = o >= 0 && clears[o] && full[o] && full[o][0];
	nChoices = 0;
	if(kind == SI_CHOICE)
	{
		const char *c = info->choices;
		while(*c && nChoices < SV_VALUES)
		{
			const char *e = strchr(c, '|');
			int len = e ? (int)(e - c) : (int)strlen(c);
			char one[96];
			snprintf(one, sizeof(one), "%.*s", len, c);
			char *eq = strchr(one, '=');
			if(eq) *eq = 0;
			Choice &h = choice[nChoices];
			int l = strlen(one);
			h.begins = l > 0 && one[l-1] == '*';
			if(h.begins) one[l-1] = 0;
			Unit(one, h.value, sizeof(h.value));
			if(eq)
				snprintf(h.shown, sizeof(h.shown), "%s", eq + 1);
			else
				snprintf(h.shown, sizeof(h.shown), "%s", h.value);
			if(!(menu == MENU_SETTINGS_GLOBAL && strcmp(one, "DVD") == 0 && WiiSettings.dvdDisabled)) // (its page skips it too)
				nChoices++;
			c += len + (e ? 1 : 0);
		}
	}

	snprintf(s, sizeof(s), "%s", o >= 0 ? options->name[o] : groupNames[group]);
	FitEnd(s, sizeof(s), 20, TEXT_W);
	Set(titleTxt, titleS, sizeof(titleS), s);

	const char *why = info ? info->why : "";
	if(!info && o >= 0 && menu == MENU_SETTINGS_NETWORK)
		why = options->icon[o] == ICON_FTP ? "An FTP site. Open it to change its details or delete it." : "A shared folder on your network. Open it to change its details or delete it.";
	int n = 0;
	Wrap(why, TEXT_W, 14, ' ', 5, lines, &n);
	int y = PANEL_Y + 52;
	for(int i = 0; i < n; i++, y += 19)
	{
		linePath[i] = false;
		lineY[i] = y;
	}
	nLines = n;
	// what it is set to, in full: a folder, a name, two numbers
	if(o >= 0 && (kind == SI_TEXT || kind == SI_OPEN || kind == SI_INFO))
	{
		const char *v = full[o] ? full[o] : options->value[o];
		if(kind == SI_TEXT && !v[0]) v = "Not set";
		int room = (ChoiceY(0) - y - 4) / 20;
		if(room > SV_LINES - n) room = SV_LINES - n;
		if(room > 0 && v[0])
		{
			static char path[SV_LINES + 12][64]; // (a very long path: its last lines are shown)
			int m = 0;
			Wrap(v, TEXT_W, 15, strchr(v, '/') ? '/' : ' ', SV_LINES + 12, path, &m);
			int from = m > room ? m - room : 0;
			y += 8;
			for(int i = from; i < m; i++, y += 20)
			{
				snprintf(lines[nLines], 64, "%s", path[i]);
				if(i == from && from > 0)
					FitFront(lines[nLines], 64, 15, TEXT_W - 20);
				FitEnd(lines[nLines], 64, 15, TEXT_W);
				linePath[nLines] = true;
				lineY[nLines++] = y;
			}
		}
	}
	for(int i = 0; i < SV_LINES; i++)
	{
		Set(lineTxt[i], lineS[i], sizeof(lineS[i]), i < nLines ? lines[i] : "");
		if(i < nLines)
		{
			lineTxt[i]->SetFontSize(linePath[i] ? 15 : 14);
			lineTxt[i]->SetColor(linePath[i] ? UI_TEXT_BLUE : UI_TEXT_SOFT);
			lineTxt[i]->SetPosition(TEXT_X, lineY[i]);
		}
	}

	int items = PanelItems();
	for(int i = 0; i < SV_CHOICES; i++)
	{
		s[0] = 0;
		if(i < items && !Stepper())
		{
			if(kind == SI_CHOICE)
				snprintf(s, sizeof(s), "%s", choice[i].shown);
			else
				snprintf(s, sizeof(s), "%s", i == 1 ? "Clear" : info ? info->choices : "Open");
			bool small = kind == SI_CHOICE && items > 4;
			choiceTxt[i]->SetPosition(kind == SI_CHOICE ? ITEM_X + 46 : ITEM_X + 16, TextY(ChoiceY(i) + (small ? ChoicePitch()/2 : 20), 16));
		}
		Set(choiceTxt[i], choiceS[i], sizeof(choiceS[i]), s);
	}
	cur = FindCurrent();
	Set(bigTxt, bigS, sizeof(bigS), Stepper() ? (cur >= 0 ? choice[cur].shown : options->value[o]) : "");
	if(psel >= items) psel = items > 0 ? items - 1 : 0;

	if(count > 0)
		snprintf(s, sizeof(s), "%d of %d", sel + 1, count);
	else
		s[0] = 0;
	Set(countTxt, countS, sizeof(countS), s);
}

/****************************************************************************
 * Drawing
 ***************************************************************************/
void GuiSettingsView::DrawRow(int x, int y, int w, int look)
{
	int n = (w - 40) / 16;
	rowL[look]->Draw(x, y);
	rowMid[look]->SetPosition(x + 20, y);
	rowMid[look]->SetTile(n);
	rowMid[look]->Draw();
	rowR[look]->Draw(x + 20 + n*16, y);
}

int GuiSettingsView::ThumbH()
{
	int h = (TRACK_H - 8) * SV_ROWS / (count > 0 ? count : 1);
	return h < 36 ? 36 : h & ~3;
}

void GuiSettingsView::Draw()
{
	if(!this->IsVisible())
		return;
	if(drawPass == 0) // (a wide screen is drawn in two halves: once a frame is enough)
	{
		if(listChanged)
		{
			listChanged = false;
			Read();
		}
		if(dirtyRows)
		{
			dirtyRows = false;
			Rows();
		}
		if(dirtyPanel)
		{
			dirtyPanel = false;
			Panel();
		}
	}

	for(int i = 0; i < SV_GROUPS; i++)
	{
		int look = i == group ? 2 : (col == 0 && i == gsel) ? 1 : 0;
		DrawRow(GROUP_X, ROW_Y + i*PITCH, GROUP_W, look);
		groupTxt[i]->SetColor(look == 2 ? WHITE : look == 1 ? UI_TEXT_BLUE : UI_TEXT);
		ftgxPureColor = look == 2;
		groupTxt[i]->Draw();
		ftgxPureColor = false;
	}

	bool scrolls = count > SV_ROWS;
	for(int i = 0; i < SV_ROWS && top + i < count; i++)
	{
		bool on = top + i == sel;
		DrawRow(OPT_X, ROW_Y + i*PITCH, scrolls ? OPT_W : OPT_W + 32, on ? 1 : 0);
		nameTxt[i]->SetColor(on ? UI_TEXT_BLUE : UI_TEXT);
		nameTxt[i]->Draw();
		valueTxt[i]->Draw();
	}
	if(scrolls)
	{
		up[hoverArrow < 0]->Draw(SCROLL_X, ROW_Y + 4);
		scrollTrack->Draw(SCROLL_X, TRACK_Y);
		down[hoverArrow > 0]->Draw(SCROLL_X, TRACK_Y + TRACK_H + 4);
		int h = ThumbH(), y = TRACK_Y + 4 + (TRACK_H - 8 - h) * top / (count - SV_ROWS);
		thumbT->Draw(SCROLL_X + 4, y);
		for(int at = 16; at < h - 16; at += 16)
			thumbM->Draw(SCROLL_X + 4, y + (at < h - 32 ? at : h - 32)); // (the last one over the one before)
		thumbB->Draw(SCROLL_X + 4, y + h - 16);
	}

	panel->Draw(PANEL_X, PANEL_Y);
	titleTxt->Draw();
	for(int i = 0; i < nLines; i++)
		lineTxt[i]->Draw();
	int items = PanelItems(), c = Current();
	if(Stepper())
	{
		bool f = col == 2;
		stepL[f && hoverStep <= 0]->Draw(ITEM_X + 8, STEP_Y);
		stepR[f && hoverStep >= 0]->Draw(ITEM_X + ITEM_W - 40, STEP_Y);
		bigTxt->Draw();
		track->Draw(TEXT_X, STEP_Y + 52);
		// (a value between two choices, such as a volume of 73%, counts as the one below it)
		int at = c;
		for(int i = 0; at < 0 && i < nChoices; i++)
			if(atoi(choice[i].value) > atoi(bigS))
				at = i > 0 ? i - 1 : 0;
		if(at < 0) at = 0;
		int tiles = (216 - 24) / 4 * at / (nChoices - 1);
		fillL->Draw(TEXT_X + 4, STEP_Y + 52);
		if(tiles > 0)
		{
			fill->SetPosition(TEXT_X + 12, STEP_Y + 52);
			fill->SetTile(tiles);
			fill->Draw();
		}
		fillR->Draw(TEXT_X + 12 + tiles*4, STEP_Y + 52);
	}
	else
		for(int i = 0; i < items; i++)
		{
			bool f = col == 2 && i == psel, small = kind == SI_CHOICE && items > 4;
			int y = ChoiceY(i);
			if(!small)
				DrawRow(ITEM_X, y, ITEM_W, f ? 1 : 0);
			if(kind == SI_CHOICE)
				(i == c ? radioOn : radioOff)->Draw(ITEM_X + 14, y + (small ? ChoicePitch()/2 - 12 : 8));
			choiceTxt[i]->SetColor(f ? UI_TEXT_BLUE : UI_TEXT);
			choiceTxt[i]->Draw();
		}
	hintTxt->Draw();
	countTxt->Draw();
	this->UpdateEffects();
}

/****************************************************************************
 * Pointer and d-pad
 ***************************************************************************/
void GuiSettingsView::Pick(int option, const char *want)
{
	if(pending >= 0 || seek >= 0 || option < 0)
		return; // the page is still busy with the last one
	snprintf(pendingWant, sizeof(pendingWant), "%s", want);
	pending = option;
}

void GuiSettingsView::PickChoice(int i)
{
	if(i < 0 || i >= nChoices || i == Current())
		return;
	char want[42];
	snprintf(want, sizeof(want), "%s%s", choice[i].value, choice[i].begins ? "*" : "");
	Pick(real[sel], want);
}

void GuiSettingsView::Step(int dir)
{
	int c = Current();
	if(c >= 0)
		PickChoice(c + dir);
	else // between two choices
	{
		int v = atoi(bigS), i = 0;
		while(i < nChoices && atoi(choice[i].value) < v) i++;
		PickChoice(dir > 0 ? (i < nChoices ? i : nChoices - 1) : (i > 0 ? i - 1 : 0));
	}
}

void GuiSettingsView::Select(int n)
{
	if(n < 0 || n >= count)
		return;
	if(n != sel)
		psel = 0;
	sel = n;
	if(sel < top) { top = sel; dirtyRows = true; }
	if(sel >= top + SV_ROWS) { top = sel - SV_ROWS + 1; dirtyRows = true; }
	dirtyPanel = true;
}

void GuiSettingsView::Update(GuiTrigger *t)
{
	if(!t || state == STATE_DISABLED || (parentElement && parentElement->GetState() == STATE_DISABLED) || !this->IsVisible())
		return;
	if(dirtyPanel || dirtyRows || listChanged)
		return; // what is on the screen is about to change

	bool aDown = (t->wpad->btns_d & (WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A)) || (t->pad.btns_d & PAD_BUTTON_A) || (t->cpad.data.down & CTR_BUTTON_A);
	bool aHeld = (t->wpad->btns_h & (WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A)) != 0;
	bool pointer = t->wpad->ir.valid;
	int px = pointer ? (int)t->wpad->ir.x : -1, py = pointer ? (int)t->wpad->ir.y : -1;
	// the volume slider is open over this spot: leave the pointer to it
	bool blocked = pointer && guiBlockW > 0 && In(px, py, guiBlockX, guiBlockY, guiBlockW, guiBlockH);
	bool scrolls = count > SV_ROWS;
	int oldTop = top;

	if(pointer && !blocked)
	{
		bool still = abs(px - lastX) < 5 && abs(py - lastY) < 5; // (the d-pad may have moved on)
		int fromX = trailX[trailAt], fromY = trailY[trailAt];
		trailX[trailAt] = px;
		trailY[trailAt] = py;
		trailAt = (trailAt + 1) % 8;

		int overGroup = -1, overRow = -1, overItem = -1, overStep = 0;
		if(In(px, py, GROUP_X + 4, ROW_Y + 2, GROUP_W - 8, SV_GROUPS*PITCH))
			overGroup = (py - ROW_Y - 2) / PITCH;
		if(In(px, py, OPT_X + 4, ROW_Y + 2, (scrolls ? OPT_W : OPT_W + 32) - 8, SV_ROWS*PITCH))
		{
			overRow = top + (py - ROW_Y - 2) / PITCH;
			if(overRow >= count) overRow = -1;
		}
		bool overPanel = In(px, py, PANEL_X, PANEL_Y, 264, 296);
		if(overPanel && Stepper())
		{
			if(In(px, py, ITEM_X, STEP_Y - 8, 52, 48)) overStep = -1;
			if(In(px, py, ITEM_X + ITEM_W - 52, STEP_Y - 8, 52, 48)) overStep = 1;
		}
		else if(overPanel)
		{
			int items = PanelItems(), pitch = ChoicePitch();
			int y0 = ChoiceY(0) + (pitch == PITCH ? 2 : 0);
			if(items > 0 && py >= y0 && py < y0 + items*pitch)
				overItem = (py - y0) / pitch;
		}

		if(overGroup >= 0 && (!still || aDown))
		{
			if((col != 0 || overGroup != gsel) && !aDown)
				RequestRumble(t->chan);
			col = 0;
			gsel = overGroup;
		}
		if(overRow >= 0 && (!still || aDown))
		{
			// On the way from a setting to the panel the pointer crosses other settings. While it
			// moves to the right, the highlighted one stays, so the panel does too.
			int dx = px - fromX, dy = abs(py - fromY);
			// (Not on the way in from the groups: there is no setting to keep yet.)
			bool passing = col != 0 && fromX > -1000 && dx >= 10 && dx * 2 > dy && overRow != sel;
			u64 now = gettime();
			if(!passing)
				holdSince = 0;
			else if(!holdSince)
				holdSince = now;
			if(aDown || !passing || diff_msec(holdSince, now) > 600)
			{
				holdSince = 0;
				if((col != 1 || overRow != sel) && !aDown)
					RequestRumble(t->chan);
				col = 1;
				if(overRow != sel)
					Select(overRow);
			}
		}
		else if(overRow >= 0 && holdSince && col == 1 && abs(px - fromX) < 5 && abs(py - fromY) < 5)
		{
			// on the way right, but it stopped here
			holdSince = 0;
			if(overRow != sel)
			{
				RequestRumble(t->chan);
				Select(overRow);
			}
		}
		if(overRow < 0)
			holdSince = 0;
		if(overPanel && (!still || aDown))
		{
			if((overItem >= 0 && (col != 2 || overItem != psel)) || (overStep && overStep != hoverStep))
				if(!aDown) RequestRumble(t->chan);
			if(overItem >= 0 || overStep)
				col = 2;
			else if(col == 2)
				col = 1; // on nothing in the panel: the setting keeps the highlight
			if(overItem >= 0)
				psel = overItem;
		}
		if(overPanel || !still)
			hoverStep = overStep;
		if(!overPanel && !still && col == 2)
			col = 1;
		if(!still)
		{
			lastX = px;
			lastY = py;
		}

		hoverArrow = 0;
		if(scrolls && In(px, py, SCROLL_X - 2, ROW_Y, 38, 38)) hoverArrow = -1;
		if(scrolls && In(px, py, SCROLL_X - 2, TRACK_Y + TRACK_H + 2, 38, 38)) hoverArrow = 1;
		if(scrolls && aDown && In(px, py, SCROLL_X - 2, TRACK_Y, 38, TRACK_H))
			dragging = true;

		if(aDown && !dirtyPanel)
		{
			if(overGroup >= 0)
				pickedGroup = overGroup;
			else if(overStep)
				Step(overStep);
			else if(Stepper() && overPanel && In(px, py, TEXT_X, STEP_Y + 46, TEXT_W, 24)) // on the line under the value
				PickChoice(((px - TEXT_X) * (nChoices - 1) + TEXT_W/2) / TEXT_W);
			else if(overItem >= 0 && kind == SI_CHOICE)
				PickChoice(overItem);
			else if(overItem == 1)
			{
				if(pending < 0 && seek < 0)
				{
					pendingClear = true;
					pending = real[sel];
				}
			}
			else if(overItem == 0)
				Pick(real[sel], "");
			else if(overRow >= 0 && kind == SI_CHOICE && nChoices > 0)
			{
				int c = Current();
				if(c < 0) Step(1);
				else PickChoice((c + 1) % nChoices); // a click on the setting itself: its next choice, as before
			}
			else if(overRow >= 0 && kind != SI_INFO)
				Pick(real[sel], "");
		}
		else if(aDown && overRow >= 0)
		{
			// clicked before the panel has caught up: act on it with the values the page knows
			int o = real[overRow];
			const SettingInfo *si = FindSetting(menu, options->name[o]);
			if(!si || si->kind != SI_INFO)
				Pick(o, "");
		}
	}
	else if(t->chan == 0)
		hoverArrow = 0;

	if(dragging && pointer && aHeld)
	{
		int h = ThumbH(), range = TRACK_H - 8 - h, last = count - SV_ROWS;
		int at = py - TRACK_Y - 4 - h/2;
		if(at < 0) at = 0;
		if(at > range) at = range;
		if(range > 0)
			top = (at * last + range/2) / range;
	}
	else if(dragging && t->wpad->data_present && !aHeld)
		dragging = false;

	// the arrows: a press, then on while A is held
	if(hoverArrow && pointer && !blocked && aHeld)
	{
		static int wait = 0;
		if(aDown) wait = 0;
		if(wait <= 0)
		{
			int n = top + hoverArrow;
			if(n >= 0 && n <= count - SV_ROWS) top = n;
			wait = aDown ? 20 : 6;
		}
		else
			wait--;
	}
	if(top != oldTop) // keep the highlighted setting on the screen
	{
		dirtyRows = true;
		int n = sel < top ? top : sel >= top + SV_ROWS ? top + SV_ROWS - 1 : sel;
		if(n != sel)
		{
			sel = n;
			psel = 0;
			dirtyPanel = true;
		}
	}

	// d-pad
	int dx = t->Right() ? 1 : t->Left() ? -1 : 0, dy = dx ? 0 : t->Down() ? 1 : t->Up() ? -1 : 0;
	int items = PanelItems();
	// tim60: a held direction repeats. From column to column it takes a new press, so that holding
	// Right on the left side does not run on into a setting and change it
	if(!t->Repeating())
	{
		if(dx || dy)
			heldStep = dx && col == 2 && Stepper(); // this press began on the value's arrows
	}
	else if(!heldStep)
		dx = 0;
	if(dx || dy)
		hoverStep = 0;
	if(col == 0)
	{
		if(dy && gsel + dy >= 0 && gsel + dy < SV_GROUPS) gsel += dy;
		if(dx > 0 && count > 0) col = 1;
	}
	else if(col == 1)
	{
		if(dy) Select(sel + dy);
		if(dx < 0) { col = 0; gsel = group; }
		if(dx > 0 && items > 0)
		{
			col = 2;
			int c = Current();
			psel = c >= 0 && !Stepper() ? c : 0;
		}
	}
	else if(Stepper())
	{
		if(dx) { hoverStep = dx; Step(dx); }
		if(dy) { col = 1; Select(sel + dy); }
	}
	else
	{
		if(dy && psel + dy >= 0 && psel + dy < items) psel += dy;
		if(dx < 0) col = 1;
	}
	if(aDown && !pointer && !dirtyPanel)
	{
		if(col == 0)
			pickedGroup = gsel;
		else if(col == 2 && kind == SI_CHOICE)
		{
			if(!Stepper()) PickChoice(psel);
			else if(Current() >= 0) PickChoice((Current() + 1) % nChoices);
			else Step(1);
		}
		else if(col == 2 && psel == 1 && hasClear)
		{
			if(pending < 0 && seek < 0) { pendingClear = true; pending = real[sel]; }
		}
		else if(count > 0 && kind == SI_CHOICE && nChoices > 0)
		{
			if(Current() < 0) Step(1);
			else PickChoice((Current() + 1) % nChoices);
		}
		else if(count > 0 && kind != SI_INFO)
			Pick(real[sel], "");
	}
}
