// The on-screen keyboard (tim67): which keys are lit after presses with the pointer and with the
// d-pad, and a picture of it. Built and run by build_keys.sh.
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
extern "C" { void sim_clear(float, float, float); void sim_save(const char *); }
SWiiSettings WiiSettings; bool artSaverFullRes = false, bannerSSactive = false; BROWSER browser;
const char *gettext(const char *m) { return m; }
int screenwidth = 854, screenheight = 480, menuCurrent = MENU_BROWSE_ONLINEMEDIA; int simFrame = 0;
f32 gridTex = 27.0f/32.0f; int gridFb = 720; int drawPass = 0;
Mtx GXmodelView2D; GXRModeObj vm = {0, 720, 480, 480}; GXRModeObj *vmode = &vm; u32 FrameTimer = 0; GuiTrigger userInput[4];
int shakes = 0; void RequestRumble(int) { shakes++; } double wiiGetTimePos() { return 0; }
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
static int Lit(GuiKeyboard *k, std::string *which)
{
	int n = 0; which->clear();
	for (u32 i = 0; i < k->_elements.size(); i++) if (k->_elements[i]->GetState() == STATE_SELECTED) { n++; *which += std::to_string(i) + " "; }
	return n;
}
static void At(int x, int y, bool on = true) { wd[0].ir.valid = on; wd[0].ir.x = x; wd[0].ir.y = y; }
static void Press(GuiElement *e) { At(e->GetLeft() + e->GetWidth() / 2, e->GetTop() + e->GetHeight() / 2); for (int i = 0; i < 6; i++) Frame(0); Frame(WPAD_BUTTON_A, WPAD_BUTTON_A); for (int i = 0; i < 6; i++) Frame(0); }
int main(int argc, char **argv)
{
	setlocale(LC_ALL, "C.UTF-8"); setenv("PCM", "1", 1); InitFreeType((u8 *)font_ttf, font_ttf_size);
	guMtxIdentity(GXmodelView2D);
	mainWindow = new GuiWindow(854, 480); std::string w; int n;
	char start[1024] = ""; GuiKeyboard *k = new GuiKeyboard(start, 1024); // (as the folder settings call it)
	GuiTrigger a; a.SetSimpleTrigger(-1, WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A, PAD_BUTTON_A, CTR_BUTTON_A);
	GuiImageData bo(button_png), boo(button_over_png); GuiImage oi(&bo), oio(&boo), ci(&bo), cio(&boo); GuiText ot("OK", 20, UI_TEXT), ct("Cancel", 20, UI_TEXT);
	GuiButton ok(bo.GetWidth(), bo.GetHeight()), cancel(bo.GetWidth(), bo.GetHeight());
	ok.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM); ok.SetPosition(25, -25); ok.SetLabel(&ot); ok.SetImage(&oi); ok.SetImageOver(&oio); ok.SetTrigger(&a);
	cancel.SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM); cancel.SetPosition(-25, -25); cancel.SetLabel(&ct); cancel.SetImage(&ci); cancel.SetImageOver(&cio); cancel.SetTrigger(&a);
	k->Append(&ok); k->Append(&cancel); mainWindow->Append(k);
	for (int i = 0; i < 10; i++) Frame(0);
	// "nye c" with the pointer, as on Dec 31
	Press(k->keyBtn[3][5]); Press(k->keyBtn[1][5]); Press(k->keyBtn[1][2]); Press(k->keySpace); Press(k->keyBtn[3][2]);
	n = Lit(k, &w); Check(strcmp(k->kbtextstr, "nye c") == 0, "the pointer wrote \"%s\"", k->kbtextstr); Check(n == 1, "%d key(s) lit, the pointer still on the last one", n);
	if (argc > 1) { sim_clear(0xEE, 0xF1, 0xF4); { GuiImage *bg = new GuiImage(new GuiImageData(bg_jpg, bg_jpg_size)); bg->SetScaleX(1.112f); bg->Draw(); GuiText *t = new GuiText("New Year's countdown 2027: LIVE ball drop and fireworks", 20, UI_TEXT); t->SetPosition(60, 150); t->Draw(); } mainWindow->Draw(); sim_save(argv[1]); }
	At(10, 470); for (int i = 0; i < 5; i++) Frame(0); n = Lit(k, &w); Check(n <= 1, "%d lit with the pointer off the keys", n);
	int s0 = shakes; for (int i = 0; i < 120; i++) Frame(0); Check(shakes == s0, "no shaking while nothing moves (%d)", shakes - s0);
	Press(k->keyBack); Press(k->keyBack); Check(strcmp(k->kbtextstr, "nye") == 0, "Back: \"%s\"", k->kbtextstr);
	Press(k->keyShift); Press(k->keyBtn[1][0]); Press(k->keyBtn[1][0]); Check(strcmp(k->kbtextstr, "nyeQq") == 0, "Shift counts once: \"%s\"", k->kbtextstr); n = Lit(k, &w); Check(n == 1, "%d lit", n);
	// the d-pad, no pointer: from the key that is lit
	At(0, 0, false); for (int i = 0; i < 5; i++) Frame(0);
	for (int r = 0; r < 4; r++) { Frame(WPAD_BUTTON_RIGHT, WPAD_BUTTON_RIGHT); for (int i = 0; i < 3; i++) Frame(0); n = Lit(k, &w); Check(n == 1, "d-pad step %d: %d lit (%s)", r + 1, n, w.c_str());
		int len = strlen(k->kbtextstr); Frame(WPAD_BUTTON_A, WPAD_BUTTON_A); for (int i = 0; i < 5; i++) Frame(0); std::string w2; int m = Lit(k, &w2); Check(m == 1 && w2 == w && (int)strlen(k->kbtextstr) == len + 1, "   and A there: \"%s\", still lit (%s)", k->kbtextstr, w2.c_str()); }
	printf(bad ? "%d BAD\n" : "ALL OK\n", bad); return bad != 0;
}
