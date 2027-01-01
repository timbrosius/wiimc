// The Settings pages on a PC: the page functions of menu.cpp as they are (settings_extract.py), the real
// three-column view, and a "user" with a pointer and a d-pad. Built and run by build_set.sh.
#include <gccore.h>
#include <math.h>
#include <locale.h>
#include <stdarg.h>
#include <string>
#include <vector>
#include <functional>
#include <thread>
#include <chrono>
#include <mutex>
#include <condition_variable>
#include "libwiigui/gui.h"
#include "video.h"
#include "wiimc.h"
#include "menu.h"
#include "filelist.h"
#include "filebrowser.h"
#include "settings.h"
#include "input.h"
#define private public
#include "settingsview.h"
#undef private
SWiiSettings WiiSettings; bool artSaverFullRes = false, bannerSSactive = false;
const char *gettext(const char *m) { return m; }
extern "C" { void sim_clear(float, float, float); void sim_save(const char *); extern float simRight, simBottom; extern int simW; }
int screenwidth = 854, screenheight = 480;
f32 gridTex = 27.0f/32.0f; int gridFb = 720; int drawPass = 0;
Mtx GXmodelView2D; GXRModeObj vm = {0, 720, 480, 480}; GXRModeObj *vmode = &vm; u32 FrameTimer = 0; GuiTrigger userInput[4];
static int rumbles = 0; void RequestRumble(int) { rumbles++; } double wiiGetTimePos() { return 0; }
extern "C" { int wiiVisGetSamples(short *, int, int *) { return 0; }
void *_mem2_memalign(u8 al, u32 n, const int, const char *, int) { return memalign(al < 8 ? 32 : al, n); }
void *_mem2_malloc(u32 n, const int, const char *, int) { return malloc(n); }
void _mem2_free(void *p, const int, const char *, int) { free(p); }
void *_mem2_calloc(u32 a, u32 b, const int, const char *, int) { return calloc(a, b); }
char *_mem2_strdup(const char *s, const int, const char *, int) { return strdup(s); } }
// ---- what the pages need of menu.cpp and the rest
int menuCurrent = MENU_SETTINGS; static int menuPrevious = MENU_BROWSE_VIDEOS, menuUndo = MENU_BROWSE_VIDEOS; static bool guiShutdown = false;
static GuiWindow *mainWindow; static GuiTrigger *trigA, *trigB; static GuiImageData *uiPillB, *uiPillBOver; static int netEditIndex = -1, tabLit;
#define UI_TITLE_X (UI_MARGIN + 104)
#define UI_TITLE_W (screenwidth - 2*UI_MARGIN - 104 - 368)
enum { TAB_SETTINGS = 6 };
static std::string calls, kbd; static void Call(const char *f, ...) { char b[300]; va_list a; va_start(a, f); vsnprintf(b, 300, f, a); va_end(a); calls += b; calls += ";"; }
static void SuspendGui() {} static void ResumeGui() {} static void SaveFolder() {} static void UpdateMenuImages(int, int) {} static void LayoutTabs() {} static void LightTab(int) {}
static void OnlyKeyboard(char *v, u32 max) { Call("keyboard(%s)", v); snprintf(v, max, "%s", kbd.c_str()); }
bool OnScreenKeyboard(char *v, u32 max) { OnlyKeyboard(v, max); return true; } static bool OnScreenKeypad(char *v, u32 max, bool = false) { OnlyKeyboard(v, max + 1); return true; }
static void ScreenZoomWindow() { Call("zoom"); } static void ScreenPositionWindow() { Call("position"); } static void LanguageWindow(char *l) { Call("language"); } static void CodepageWindow() { Call("codepage"); }
static void ResumeCreditsThread() { Call("credits"); } static void ErrorPrompt(const char *m) { Call("error %s", m); } static void InfoPrompt(const char *) {}
static int WindowPrompt(const char *t, const char *, const char *, const char *) { Call("prompt %s", t); return 1; }
#define NOOPC(f) extern "C" void f(void) { Call(#f); }
NOOPC(nightfade_cb) NOOPC(nofade_cb) NOOPC(SetDoubleStrike) NOOPC(SetDoubleStrikeOff) NOOPC(Set576p) NOOPC(Set576pOff) NOOPC(SetVIscale) NOOPC(SetVIscaleback) NOOPC(SetDf) NOOPC(SetDfOff)
NOOPC(wiiSetTiledVar) NOOPC(wiiSetTiledAuto) NOOPC(wiiSetTiledOFF) NOOPC(wiiSetVidFull) NOOPC(wiiSetVolNorm) NOOPC(wiiSetVolNorm0) NOOPC(wiiUseAltFont) NOOPC(wiiMainFont)
void ChangeLanguage() { Call("ChangeLanguage"); } void SetSleepTimer() { Call("SetSleepTimer"); } void CloseShare(int) { Call("CloseShare"); } void CloseFTP(int) { Call("CloseFTP"); }
#define NOOP(f) template<class... X> static void f(X...) { Call(#f); }
NOOP(wiiSetVolume_) NOOP(ResetSleepTimer_)
#include "pandoraui.h"
void PandoraSignOut() { Call("PandoraSignOut"); } void PandoraShuffleSwitched() { Call("PandoraShuffleSwitched"); } void PandoraPicksChanged() { Call("PandoraPicksChanged"); }
static std::vector<PandoraPick> picks; static void Stations() { const char *n[] = { "Alison Krauss", "Bach", "Bill Evans Trio", "Bon Iver", "Classical Christmas", "Daft Punk", "Debussy", "Ella Fitzgerald", "Explosions In The Sky", "Fleet Foxes", "Hans Zimmer", "Instrumental Folk & Acoustic Guitar for Reading", "Joe Hisaishi", "Khruangbin", "Miles Davis", "Nujabes", "Philip Glass", "Radiohead", "Sufjan Stevens", "Yo-Yo Ma" };
	int i = 0; for (const char *x : n) { PandoraPick p; memset(&p, 0, sizeof p); snprintf(p.token, 64, "T%d", i); snprintf(p.name, 96, "%s", x); p.on = i % 3 != 1; picks.push_back(p); i++; } }
int PandoraPicks(PandoraPick *o, int max) { int n = 0; for (auto &p : picks) if (n < max) o[n++] = p; return n; } void PandoraPickSet(const char *t, bool on) { for (auto &p : picks) if (!t || !strcmp(t, p.token)) p.on = on; }
int PandoraPickCount(int *t) { int n = 0; *t = picks.size(); for (auto &p : picks) n += p.on; return n; }
#define wiiSetVolume wiiSetVolume_
#define ResetSleepTimer ResetSleepTimer_
void CleanupPath(char *p) { int n = strlen(p); if (n && p[n-1] != '/') strcat(p, "/"); } bool SaveSettings(bool) { Call("save"); return true; } static bool IsOnlineMediaPath(const char *) { return false; }
LANG languages[LANGUAGE_SIZE] = {{"Default", "", ""}}; CP codepages[CODEPAGE_SIZE] = {{"Default", ""}}; int subtitleFontFound = 1; static int GetLangIndex(char *) { return 0; }  static int GetCodepageIndex() { return 0; }
static bool hide240p = true, hide576p = true, hide_onlinemediafolder = false, isYggdrasil = false, isAnisonFM = false, artSettingsChanged = false; static char wiiIP[16] = "192.168.50.33";
#define VIDEO_HaveComponentCable() 0
#define CONF_GetProgressiveScan() 0
#define CONF_GetAspectRatio() 1
#define CONF_ASPECT_16_9 1
#define IOS_GetVersion() 58
static u32 getipbyname(char *) { return 0; }
#undef usleep
static void Pump(); 
#define usleep(x) Pump()
#include "pages.h"
#undef usleep
// ---- the two sides: the pages run here; the user in a thread of its own, one of them at a time
static std::mutex mx; static std::condition_variable cv; static int frames = 0; static bool over = false;
static WPADData wd[4]; static u32 nextDown = 0, heldDir = 0; static bool heldA = false; static std::string shot; static std::function<void()> onView; static GuiSettingsView *TheView();
static void Pump()
{
	std::unique_lock<std::mutex> l(mx); cv.wait(l, [] { return frames > 0 || over; });
	if (over) { guiShutdown = true; menuCurrent = MENU_HOME; return; }
	// one frame of the GUI thread: draw, then the controllers
	bool draw = !shot.empty();
	extern int simSkip; simSkip = !draw;
	if (draw) { sim_clear(0xEE, 0xF1, 0xF4); GuiImage *bg = new GuiImage(new GuiImageData(bg_jpg, bg_jpg_size)); bg->SetParent(mainWindow); bg->SetScaleX(1.112f); bg->Draw();
		GuiImage bar(new GuiImageData(bar_png)); bar.SetParent(mainWindow); bar.SetAlignment(ALIGN_CENTRE, ALIGN_TOP); bar.SetPosition(0, 396); bar.Draw(); GuiImage vol(new GuiImageData(round_png)); vol.SetParent(mainWindow); vol.SetPosition(36, 414); vol.Draw();
		const u8 *tabs[7] = {tab_home_png, tab_videos_png, tab_music_png, tab_pandora_png, tab_radio_png, tab_dvd_png, tab_settings_on_png}; for (int i = 0; i < 7; i++) (new GuiImageData(tabs[i]))->Draw(854 - 40 - 44 - 52*(6-i) - 4, 12); }
	mainWindow->Draw();
	if (draw) { sim_save(shot.c_str()); shot.clear(); }
	for (int c = 0; c < 4; c++) { userInput[c].wpad = &wd[c]; userInput[c].chan = c; wd[c].data_present = c == 0; wd[c].btns_d = c == 0 ? nextDown : 0; wd[c].btns_h = c == 0 ? nextDown | heldDir | (heldA ? WPAD_BUTTON_A : 0) : 0; }
	nextDown = 0; padFrame++;
	for (int c = 0; c < 4; c++) mainWindow->Update(&userInput[c]);
	frames--; l.unlock(); cv.notify_all();
}
static void Frame(int n = 1) { std::unique_lock<std::mutex> l(mx); frames += n; cv.notify_all(); cv.wait(l, [] { return frames <= 0; }); }
static float cx = 0, cy = 0;
static void Point(float x, float y) { cx = x; cy = y; wd[0].ir.valid = 1; wd[0].ir.x = x; wd[0].ir.y = y; Frame(); }
static void Glide(float x, float y, int n) { float x0 = cx, y0 = cy; for (int i = 1; i <= n; i++) Point(x0 + (x - x0)*i/n, y0 + (y - y0)*i/n); }
static void Press(u32 b) { nextDown = b; Frame(); Frame(4); }
static void Hold(u32 b, int ms) { nextDown = heldDir = b; for (int i = 0; i < ms/10; i++) { Frame(); std::this_thread::sleep_for(std::chrono::milliseconds(10)); } heldDir = 0; Frame(2); }
static void Settle() { Frame(70); } // enough turns of the page's loop to walk to any value
static void Away() { wd[0].ir.valid = 0; Frame(2); }
static GuiSettingsView *TheView() { for (u32 i = 0; i < mainWindow->GetSize(); i++) if (GuiSettingsView *v = dynamic_cast<GuiSettingsView *>(mainWindow->GetGuiElementAt(i))) return v; return NULL; }
static void Shot(const std::string &f) { shot = f; Frame(); }
static int bad = 0; static void Check(bool ok, const char *f, ...) { char b[300]; va_list a; va_start(a, f); vsnprintf(b, 300, f, a); va_end(a); if (!ok) bad++; printf("%s  %s\n", ok ? "ok  " : "FAIL", b); }
static std::string out;
static const float OX = 330, GX_ = 110; static float RowY(int i) { return 76 + i*36 + 20; }
static float ItemY(int i) { GuiSettingsView *v = TheView(); return v->ChoiceY(i) + (v->ChoicePitch() < 36 ? v->ChoicePitch()/2 : 20); }
static void Group(int g) { Point(GX_, RowY(g)); Press(WPAD_BUTTON_A); Frame(4); }
static void ToRow(const char *name) // by the d-pad
{
	Away(); GuiSettingsView *v = TheView(); v->col = 1; int want = -1; for (int i = 0; i < v->count; i++) if (!strcmp(v->options->name[v->real[i]], name)) want = i;
	if (want < 0) { Check(false, "no setting \"%s\"", name); return; } while (v->sel != want) Press(v->sel < want ? WPAD_BUTTON_DOWN : WPAD_BUTTON_UP); Frame(2);
}
static const char *Value() { GuiSettingsView *v = TheView(); return v->options->value[v->real[v->sel]]; }
static void Narrow() // a 4:3 screen: the lists as they were
{
	Frame(3); Shot(out + "/43_settings.ppm"); Check(menuCurrent == MENU_SETTINGS && !TheView(), "4:3: Settings opens on its own page");
	for (int g = 0; g < 7; g++) { menuCurrent = MENU_SETTINGS; Frame(4); menuCurrent = settingsGroup[g]; Frame(4); char n[40]; sprintf(n, "/43_%d.ppm", g); Shot(out + n); Check(!TheView() && menuCurrent == settingsGroup[g], "4:3: page %d", g); Press(WPAD_BUTTON_B); Frame(4); Check(menuCurrent == MENU_SETTINGS, "4:3: Back goes to the Settings page"); }
	std::unique_lock<std::mutex> l(mx); over = true; cv.notify_all();
}
static void User()
{
	if (screenwidth <= 640) return Narrow();
	Frame(3); GuiSettingsView *v = TheView();
	Check(v && menuCurrent == MENU_SETTINGS_GLOBAL, "Settings opens on Global");
	// 0. a held d-pad (tim60)
	{
		Group(1); Away(); v = TheView(); v->col = 1; while (v->sel) Press(WPAD_BUTTON_UP);
		Hold(WPAD_BUTTON_DOWN, 200); Check(v->sel == 1, "a short press of Down moves one"); Hold(WPAD_BUTTON_DOWN, 4000); Check(v->sel == v->count - 1, "Down held goes to the last setting (%d of %d)", v->sel + 1, v->count);
		Hold(WPAD_BUTTON_UP, 4000); Check(v->sel == 0, "Up held goes to the first");
		std::string before = Value(); int n = 0; for (int i = 0; i < v->count; i++) { while (v->sel != i) Press(v->sel < i ? WPAD_BUTTON_DOWN : WPAD_BUTTON_UP); Frame(2); if (!v->Stepper()) continue; std::string was = Value(); Press(WPAD_BUTTON_LEFT); Hold(WPAD_BUTTON_RIGHT, 1200); Settle(); if (was != Value()) { Check(false, "Right held from the left column changed \"%s\"", v->options->name[v->real[i]]); } n++;
			v->col = 2; Hold(WPAD_BUTTON_RIGHT, 900); Settle(); std::string to = Value(); v->col = 2; Hold(WPAD_BUTTON_LEFT, 2500); Settle(); if (n == 1) Check(true, "\"%s\": %s, Right held -> %s, Left held -> %s", v->options->name[v->real[i]], was.c_str(), to.c_str(), Value()); v->col = 1; }
		Check(n > 0, "Right held from the left column changes nothing (%d settings with arrows)", n);
	}
	// 1. every page: does all of its text fit, is every setting explained, can every choice be reached?
	int settings = 0, choices = 0; const char *gn[8] = {"global", "videos", "music", "dvd", "online", "network", "subtitles", "about"};
	strcpy(WiiSettings.videosFolder, "usb1:/Videos/Movies/Horror/Universal Monsters/"); strcpy(WiiSettings.pandoraEmail, "somebody.with.a.long.name@example.com"); strcpy(WiiSettings.musicFolder, "sd1:/Music/");
	for (int g = 0; g < 8; g++)
	{
		Group(g); v = TheView(); Point(300, 60); Shot(out + "/set_" + gn[g] + ".ppm"); Away(); Check(v->group == g, "group %d opens", g);
		for (int i = 0; i < v->count; i++)
		{
			while (v->sel != i) { v->col = 1; Press(v->sel < i ? WPAD_BUTTON_DOWN : WPAD_BUTTON_UP); } Frame(2); settings++;
			const char *n = v->options->name[v->real[i]]; if (!v->info) Check(false, "%s: \"%s\" is not explained", gn[g], n);
			int end = v->nLines ? v->lineY[v->nLines-1] + (v->linePath[v->nLines-1] ? 17 : 16) : 0, first = v->Stepper() ? 268 : v->PanelItems() ? v->ChoiceY(0) + (v->kind == SI_CHOICE && v->nChoices > 4 ? 0 : 3) : 350;
			if (end > first) Check(false, "%s: the text of \"%s\" runs %d into its choices", gn[g], n, end - first);
			std::string all; for (int k = 0; k < v->nLines; k++) if (!v->linePath[k]) { all += v->lineS[k]; if (v->Width(v->lineS[k], 14) > 222) Check(false, "%s: \"%s\" line %d is too wide", gn[g], n, k); }
			if (v->info && all != v->info->why && all + " " != v->info->why) Check(false, "%s: \"%s\" is cut: %s", gn[g], n, all.c_str());
			if (v->kind == SI_CHOICE && !v->Stepper()) for (int k = 0; k < v->nChoices; k++) if (v->Width(v->choice[k].shown, 16) > 180) Check(false, "%s: \"%s\": the choice \"%s\" is too wide", gn[g], n, v->choice[k].shown);
			if (v->kind == SI_CHOICE)
			{
				if (v->Current() < 0) Check(false, "%s: \"%s\" is \"%s\", which is not among its choices", gn[g], n, v->options->value[v->real[i]]);
				std::string was = v->options->value[v->real[i]];
				for (int k = v->nChoices - 1; k >= -1; k--) // each choice, picked in the panel; the first value again at the end
				{
					int c = k; if (k < 0) for (c = 0; c < v->nChoices - 1 && !(v->choice[c].begins ? !strncmp(was.c_str(), v->choice[c].value, strlen(v->choice[c].value)) : was == v->choice[c].value); c++) ;
					v->PickChoice(c); Settle(); choices++; if (v->Current() != c) Check(false, "%s: \"%s\": \"%s\" was picked, it is \"%s\"", gn[g], n, v->choice[c].value, v->options->value[v->real[i]]);
				}
			}
		}
	}
	Check(true, "%d settings, %d choices picked", settings, choices);
	// 2. with the pointer
	Group(1); v = TheView(); v->Select(0); v->top = 0; v->dirtyRows = true; Frame(3);
	Point(OX, RowY(2)); Frame(12); Check(v->sel == 2 && !strcmp(v->titleS, "Frame Dropping"), "pointing at a setting shows it in the panel"); Shot(out + "/set_point.ppm");
	Glide(620, ItemY(1), 14); Check(v->sel == 2 && v->col == 2 && v->psel == 1, "the way to the panel, down across other settings, keeps the setting (now \"%s\", item %d)", v->titleS, v->psel);
	Shot(out + "/set_pick.ppm"); Press(WPAD_BUTTON_A); Settle(); Check(!strcmp(Value(), "Always") && WiiSettings.frameDropping == FRAMEDROPPING_ALWAYS, "a click on a choice sets it");
	Glide(OX, RowY(0), 10); Glide(OX, RowY(5), 20); Check(v->sel == 5, "moving down the list highlights each setting");
	Glide(OX, RowY(2), 10); Glide(600, RowY(4), 8); Point(520, 60); Check(v->sel == 2, "leaving the list to the right keeps it");
	Point(OX, RowY(2)); Press(WPAD_BUTTON_A); Settle(); Check(!strcmp(Value(), "Disabled"), "a click on the setting itself goes to its next choice");
	Point(532, 345); heldA = true; Press(WPAD_BUTTON_A); heldA = false; Frame(); Check(v->top == 1, "the arrow under the scroll bar moves the list by one (top %d)", v->top);
	Point(532, 130); heldA = true; nextDown = WPAD_BUTTON_A; Frame(); Glide(532, 320, 12); Check(v->top == v->count - 8, "the scroll bar can be dragged to the end"); heldA = false; Frame(2); Shot(out + "/set_scrolled.ppm");
	calls.clear(); ToRow("Videos Folder"); Shot(out + "/set_folder.ppm"); Check(!strcmp(v->valueS[v->sel - v->top] + 0, ".../Universal Monsters/") || strstr(v->valueS[v->sel - v->top], "Monsters/"), "a long folder keeps its end: %s", v->valueS[v->sel - v->top]);
	kbd = "usb1:/Films"; Point(640, ItemY(0)); Press(WPAD_BUTTON_A); Settle(); Check(calls.find("keyboard(usb1:/Videos/Movies") != std::string::npos && !strcmp(WiiSettings.videosFolder, "usb1:/Films/"), "Change folder opens the keyboard: %s", WiiSettings.videosFolder);
	Point(640, ItemY(1)); Press(WPAD_BUTTON_A); Settle(); Check(!WiiSettings.videosFolder[0] && !strcmp(v->valueS[v->sel - v->top], "Not set") && v->PanelItems() == 1, "Clear empties it, and is gone then");
	ToRow("Skip Forward"); WiiSettings.skipForward = 600; Point(780, 284); Press(WPAD_BUTTON_A); Settle(); Shot(out + "/set_step.ppm"); std::string up = Value(); Point(590, 284); Press(WPAD_BUTTON_A); Settle(); Press(WPAD_BUTTON_A); Settle(); printf("      Skip Forward: right %s, left twice %s\n", up.c_str(), Value());
	Point(578 + 210, 268 + 58); Press(WPAD_BUTTON_A); Settle(); Check(!strcmp(Value(), "1200 sec"), "a click at the end of the line under the value: %s", Value());
	Press(WPAD_BUTTON_A); Settle(); Point(780, 284); Press(WPAD_BUTTON_A); Settle(); Check(!strcmp(Value(), "1200 sec"), "the arrows stop at the end");
	Group(0); v = TheView(); WiiSettings.volume = 73; ToRow("Volume"); v->PickChoice(0); Settle(); WiiSettings.volume = 63; ToRow("File Extensions"); Press(WPAD_BUTTON_A); Settle(); ToRow("Volume"); Check(!strcmp(Value(), "63%%") || !strcmp(Value(), "63%"), "a volume between two choices is shown as it is: %s", Value());
	Point(780, 284); Press(WPAD_BUTTON_A); Settle(); std::string a = Value(); Point(590, 284); Press(WPAD_BUTTON_A); Settle(); Check(a == "70%" && !strcmp(Value(), "60%"), "its arrows go to 70%% and then 60%% (%s, %s)", a.c_str(), Value());
	// 3. with the d-pad alone
	Group(6); v = TheView(); ToRow("Color"); std::string color = Value(); Press(WPAD_BUTTON_RIGHT); Check(v->col == 2, "Right goes into the panel"); Press(WPAD_BUTTON_DOWN); Press(WPAD_BUTTON_A); Settle(); Check(color != Value(), "Down and A pick another colour: %s, then %s", color.c_str(), Value());
	Press(WPAD_BUTTON_LEFT); Press(WPAD_BUTTON_LEFT); Check(v->col == 0 && v->gsel == 6, "Left twice goes to the groups"); Press(WPAD_BUTTON_UP); Press(WPAD_BUTTON_UP); Press(WPAD_BUTTON_A); Frame(4); Check(menuCurrent == MENU_SETTINGS_ONLINEMEDIA, "Up twice and A open Online Media");
	// 3b. the channels for the shuffle
	Group(4); ToRow("Shuffle Channels"); calls.clear(); Press(WPAD_BUTTON_A); Settle(); Check(calls.find("error") != std::string::npos && menuCurrent == MENU_SETTINGS_ONLINEMEDIA, "no station list yet: it says so"); Stations(); Settle();
	WiiSettings.pandoraShuffleAll = 0; ToRow("Shuffle From"); Settle(); Shot(out + "/set_from.ppm"); ToRow("Shuffle Channels"); Press(WPAD_BUTTON_A); Frame(6); v = TheView(); Check(menuCurrent == MENU_SETTINGS_SHUFFLE && v->group == 4 && v->count == 22 && v->sel == 0, "the page opens, Online Media stays lit (%d rows)", v->count);
	ToRow("Bon Iver"); Shot(out + "/set_channels.ppm"); bool was = picks[3].on; Press(WPAD_BUTTON_A); Settle(); Check(picks[3].on != was && !strcmp(Value(), picks[3].on ? "On" : "Off"), "A turns a channel on or off"); v->PickChoice(v->Current() ? 0 : 1); Settle(); Check(picks[3].on == was, "a choice in the panel does too");
	for (int i = 0; i < v->count; i++) { while (v->sel != i) { v->col = 1; Press(v->sel < i ? WPAD_BUTTON_DOWN : WPAD_BUTTON_UP); } Frame(2); int end = v->nLines ? v->lineY[v->nLines-1] + 16 : 0; if (!v->info || end > v->ChoiceY(0)) Check(false, "row %d: the panel's text does not fit", i);}
	ToRow("Instrumental Folk & Acoustic Guitar for Reading"); Shot(out + "/set_channels2.ppm"); ToRow("Turn all off"); Shot(out + "/set_channels3.ppm"); Press(WPAD_BUTTON_A); Settle(); int t, n = PandoraPickCount(&t); Check(n == 0, "Turn all off"); ToRow("Turn all on"); Press(WPAD_BUTTON_A); Settle(); n = PandoraPickCount(&t); Check(n == t, "Turn all on"); ToRow("Bach"); Press(WPAD_BUTTON_A); Settle();
	Press(WPAD_BUTTON_B); Frame(6); v = TheView(); Check(menuCurrent == MENU_SETTINGS_ONLINEMEDIA && WiiSettings.pandoraShuffleAll == 2 && !strcmp(v->options->name[v->real[v->sel]], "Shuffle Channels") && !strcmp(Value(), "19 of 20"), "Back: on the same row, \"%s\", and Shuffle From is the chosen ones", Value()); Shot(out + "/set_online2.ppm");
	// 4. shares
	Group(5); v = TheView(); Check(v->count == 2, "Network with nothing set up shows the two Add rows"); ToRow("Add SMB Share"); Press(WPAD_BUTTON_A); Frame(6); v = TheView(); Check(menuCurrent == MENU_SETTINGS_NETWORK_SMB && v->count == 5 && v->group == 5, "Add SMB Share opens a new share");
	kbd = "PC"; ToRow("Display Name"); Press(WPAD_BUTTON_A); Settle(); kbd = "Films"; ToRow("Share Name"); Press(WPAD_BUTTON_A); Settle(); Shot(out + "/set_share.ppm"); Press(WPAD_BUTTON_B); Frame(6); v = TheView();
	Check(menuCurrent == MENU_SETTINGS_NETWORK && v->count == 3 && !strcmp(v->options->name[0], "PC"), "Back shows it in the list"); Shot(out + "/set_shares.ppm"); ToRow("PC"); Press(WPAD_BUTTON_A); Frame(6); v = TheView(); Check(v->count == 6, "it opens with a Delete row"); ToRow("Delete this share"); calls.clear(); Press(WPAD_BUTTON_A); Frame(8); Check(calls.find("prompt Delete Share") != std::string::npos && menuCurrent == MENU_SETTINGS_NETWORK && TheView()->count == 2, "Delete asks, and removes it");
	Group(7); ToRow("Credits"); calls.clear(); Press(WPAD_BUTTON_A); Frame(4); Check(calls.find("credits") != std::string::npos, "About WiiMC shows the credits");
	// 5. leaving, and coming back
	settingsChanged = true; Group(3); Press(WPAD_BUTTON_B); std::unique_lock<std::mutex> l(mx); over = true; cv.notify_all();
}
int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0); setlocale(LC_ALL, "C.UTF-8"); if (argc > 2) { screenwidth = 640; gridFb = 640; gridTex = 1; } out = argc > 1 ? argv[1] : "."; simW = gridFb; simRight = gridFb / gridTex; guMtxIdentity(GXmodelView2D); InitFreeType((u8 *)font_ttf, font_ttf_size);
	mainWindow = new GuiWindow(screenwidth, screenheight); mainWindow->SetFocus(1); trigA = new GuiTrigger; trigA->SetSimpleTrigger(-1, WPAD_BUTTON_A, PAD_BUTTON_A, CTR_BUTTON_A); trigB = new GuiTrigger; trigB->SetButtonOnlyTrigger(-1, WPAD_BUTTON_B, 0, 0);
	uiPillB = new GuiImageData(pill_b_png); uiPillBOver = new GuiImageData(pill_b_over_png);
	memset(&WiiSettings, 0, sizeof WiiSettings); WiiSettings.volume = 80; WiiSettings.screensaverDelay = 300; WiiSettings.startArea = MENU_HOME; WiiSettings.cacheFill = 30; WiiSettings.onlineCacheFill = 20; WiiSettings.pandoraShuffleSongs = 5; WiiSettings.skipBackward = 10; WiiSettings.skipForward = 600; WiiSettings.aspectRatio = -2; WiiSettings.subtitleSize = 2.5; strcpy(WiiSettings.subtitleColor, "FFFFFF00"); WiiSettings.language = LANG_ENGLISH; WiiSettings.videoZoomHor = WiiSettings.videoZoomVert = 1; WiiSettings.audioNorm = 1; WiiSettings.autoPlayNextVideo = AUTOPLAY_SHUFFLE; WiiSettings.dvdMenu = 0; WiiSettings.screensaverArt = ART_PAN; WiiSettings.frameDropping = FRAMEDROPPING_AUTO;
	std::thread u(User); int turns = 0;
	while (!guiShutdown && turns++ < 400)
		switch (menuCurrent) { case MENU_SETTINGS: MenuSettings(); break; case MENU_SETTINGS_GLOBAL: MenuSettingsGlobal(); break; case MENU_SETTINGS_VIDEOS: MenuSettingsVideos(); break; case MENU_SETTINGS_MUSIC: MenuSettingsMusic(); break; case MENU_SETTINGS_DVD: MenuSettingsDVD(); break;
			case MENU_SETTINGS_ONLINEMEDIA: MenuSettingsOnlineMedia(); break; case MENU_SETTINGS_SHUFFLE: MenuSettingsShuffle(); break; case MENU_SETTINGS_NETWORK: MenuSettingsNetwork(); break; case MENU_SETTINGS_NETWORK_SMB: MenuSettingsNetworkSMB(); break; case MENU_SETTINGS_NETWORK_FTP: MenuSettingsNetworkFTP(); break; case MENU_SETTINGS_SUBTITLES: MenuSettingsSubtitles(); break; case MENU_SETTINGS_ABOUT: MenuSettingsAbout(); break;
			default: { static bool once = false; if (!once) { once = true; Check(menuCurrent == MENU_BROWSE_VIDEOS && settingsChanged, "Back leaves Settings for where it was opened from"); } Pump(); } }
	u.join(); printf("\n%s\n", bad ? "FAILED" : "ALL OK"); return bad != 0;
}
