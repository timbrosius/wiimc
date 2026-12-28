// A held d-pad (tim60): the real windows and lists, with the two bars that never take the focus, on
// a clock of 60 frames a second. Built and run by build_hold.sh.
#include <gccore.h>
#include <stdarg.h>
#include <locale.h>
#include <string>
#include <vector>
#include <exception>
#define private public
#define protected public
#include "libwiigui/gui.h"
#undef private
#undef protected
#include "video.h"
#include "wiimc.h"
#include "menu.h"
#include "filelist.h"
#include "filebrowser.h"
#include "settings.h"
#include "input.h"
SWiiSettings WiiSettings; bool artSaverFullRes = false, bannerSSactive = false; BROWSER browser;
const char *gettext(const char *m) { return m; }
int screenwidth = 854, screenheight = 480, menuCurrent = MENU_BROWSE_ONLINEMEDIA; int simFrame = 0;
f32 gridTex = 27.0f/32.0f; int gridFb = 720; int drawPass = 0;
Mtx GXmodelView2D; GXRModeObj vm = {0, 720, 480, 480}; GXRModeObj *vmode = &vm; u32 FrameTimer = 0; GuiTrigger userInput[4];
void RequestRumble(int) {} double wiiGetTimePos() { return 0; }
extern "C" { int wiiVisGetSamples(short *, int, int *) { return 0; }
void *_mem2_memalign(u8 al, u32 n, const int, const char *, int) { return memalign(al < 8 ? 32 : al, n); }
void *_mem2_malloc(u32 n, const int, const char *, int) { return malloc(n); } void _mem2_free(void *p, const int, const char *, int) { free(p); }
void *_mem2_calloc(u32 a, u32 b, const int, const char *, int) { return calloc(a, b); } char *_mem2_strdup(const char *s, const int, const char *, int) { return strdup(s); } }
BROWSERENTRY *PositionToEntry(BROWSER *b, int pos) { BROWSERENTRY *e = b->first; while (e && pos--) e = e->next; return e; }
void GetDisplay(BROWSERENTRY *e, char *d, int n) { snprintf(d, n, "%s", e->display); }
bool MusicPlaylistFind(BROWSERENTRY *) { return false; } int EntryPosition(BROWSER *, BROWSERENTRY *e) { return e ? e->pos : -1; }
static WPADData wd[4]; static GuiWindow *mainWindow;
#ifndef OLD
#define NEXT padFrame++
#else
#define NEXT
#endif
static void Frame(u32 held, u32 down = 0, float stick = 0)
{
	simFrame++; NEXT;
	for (int c = 0; c < 4; c++) { userInput[c].wpad = &wd[c]; userInput[c].chan = c; wd[c].data_present = c == 0; wd[c].btns_d = c ? 0 : down; wd[c].btns_h = c ? 0 : held; userInput[c].pad.stickY = c ? 0 : (int)stick; }
	for (int c = 3; c >= 0; c--) mainWindow->Update(&userInput[c]);
}
static int bad = 0; static void Check(bool ok, const char *f, ...) { char b[300]; va_list a; va_start(a, f); vsnprintf(b, 300, f, a); va_end(a); if (!ok) bad++; printf("%s  %s\n", ok ? "ok  " : "FAIL", b); }
int main()
{
	setlocale(LC_ALL, "C.UTF-8"); setenv("PCM", "1", 1); InitFreeType((u8 *)font_ttf, font_ttf_size);
	guMtxIdentity(GXmodelView2D); 
	mainWindow = new GuiWindow(854, 480);
	GuiWindow bottom(854, 80), top(854, 64); bottom.SetFocus(-1); top.SetFocus(-1);
	GuiButton b1(40, 40), b2(40, 40); b1.SetPosition(0, 0); b2.SetPosition(100, 0); bottom.Append(&b1); top.Append(&b2);
	mainWindow->Append(&bottom); mainWindow->Append(&top);
	for (int i = 0; i < 150; i++) { BROWSERENTRY *e = (BROWSERENTRY *)calloc(1, sizeof(*e)); char n[40]; sprintf(n, "Station %03d", i); e->file = strdup(n); e->display = strdup(n); e->pos = i; e->type = TYPE_FILE; if (browser.last) browser.last->next = e; else browser.first = e; e->prior = browser.last; browser.last = e; browser.numEntries++; }
	GuiFileBrowser *list = new GuiFileBrowser(480, 9); mainWindow->Append(list); browser.selIndex = browser.first; list->TriggerUpdate();
	for (int i = 0; i < 20; i++) Frame(0);
	#define AT (browser.pageIndex + list->selectedItem)
	int a = AT; Frame(WPAD_BUTTON_DOWN, WPAD_BUTTON_DOWN); int b = AT; Check(b == a + 1, "list: a press moves one (%d -> %d)", a, b);
	for (int i = 0; i < 15; i++) Frame(WPAD_BUTTON_DOWN); for (int i = 0; i < 30; i++) Frame(0); Check(AT == b, "a press of a quarter of a second is still one");
	a = AT; Frame(WPAD_BUTTON_DOWN, WPAD_BUTTON_DOWN); int at1 = 0; for (int i = 1; i <= 180; i++) { Frame(WPAD_BUTTON_DOWN); if (i == 60) at1 = AT - a; } Check(at1 >= 5 && at1 <= 9 && AT - a >= 30 && AT - a <= 60, "held down: %d rows in 1 s, %d in 3 s", at1, AT - a);
	b = AT; for (int i = 0; i < 60; i++) Frame(0); Check(AT == b, "it stops when let go");
	Frame(WPAD_BUTTON_UP, WPAD_BUTTON_UP); for (int i = 0; i < 1200; i++) Frame(WPAD_BUTTON_UP); Check(AT == 0, "held up: to the first row (%d)", AT);
	Frame(WPAD_BUTTON_DOWN, WPAD_BUTTON_DOWN); for (int i = 0; i < 1200; i++) Frame(WPAD_BUTTON_DOWN); Check(AT == 149, "held down: to the last row (%d)", AT);
	Frame(WPAD_BUTTON_LEFT, WPAD_BUTTON_LEFT); b = browser.pageIndex; for (int i = 0; i < 60; i++) Frame(WPAD_BUTTON_LEFT); Check(browser.pageIndex < b, "held left: page after page (%d -> %d)", b, browser.pageIndex);
	for (int i = 0; i < 30; i++) Frame(0); a = AT; for (int i = 0; i < 3; i++) Frame(0, 0, -90); Check(AT == a + 1, "a stick pushed down: one row at once (%d)", AT - a); for (int i = 0; i < 60; i++) Frame(0, 0, -90); Check(AT - a >= 5, "and held: %d rows in 1 s", AT - a);
	puts(bad ? "FAIL" : "ALL OK"); return bad != 0;
}
