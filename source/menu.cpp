/****************************************************************************
 * WiiMC
 * Tantric 2009-2012
 *
 * menu.cpp
 * Menu flow routines - handles all menu logic
 ***************************************************************************/

#include <gccore.h>
#include <ogcsys.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <ctype.h>
#include <map>
#include <libexif/exif-data.h>
#include <wiiuse/wpad.h>
#include <di/di.h>
#include <iso9660.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <dirent.h>

#include "libwiigui/gui.h"
#include "menu.h"
#include "streamlog.h"
#include "wiimc.h"
#include "settings.h"
#include "fileop.h"
#include "input.h"
#include "networkop.h"
#include "musicplaylist.h"
#include "filebrowser.h"
#include "utils/gettext.h"
#include "utils/http.h"
#include "utils/playlog.h"
#include "filelist.h"
#include "artsaver.h"

extern "C" {
#include "mplayer/stream/url.h"
#include "utils/wiitls.h"
#include "pandoraui.h"
#include "youtube/ytplay.h"
}
#include "pandoraview.h"
#include "startbox.h"
#include "settingsview.h"

u32 getipbyname(char *domain)
{
	//Care should be taken when using net_gethostbyname,
	//it returns a static buffer which makes it not threadsafe
	// Tim's build: wiitls_resolve() takes turns between threads and retries
	unsigned int ip = 0;
	if(wiitls_resolve(domain, &ip) < 0)
		return 0;
	return ip;
}

#define THREAD_SLEEP 	200
#define GSTACK 			(64*1024)	// Tim's build: was 16384, but the thread was created with 24576
#define SSTACK 			(48*1024)	// screensaver thread (reads tags and decodes covers)
#define TSTACK 			(32*1024)	// thumbnail thread (file I/O + image decoding; was the 8 KB default)
#define GUITH_STACK 	(16384)

static u8 guistack[GSTACK] ATTRIBUTE_ALIGN (32);
static u8 progressstack[GUITH_STACK] ATTRIBUTE_ALIGN (32);
static u8 screensaverstack[SSTACK] ATTRIBUTE_ALIGN (32);
static u8 thumbstack[TSTACK] ATTRIBUTE_ALIGN (32);
static u8 creditsstack[GUITH_STACK] ATTRIBUTE_ALIGN (32);

extern char streamtitle[128]; // ICY data (http.c)
extern char streamurl[128]; // ICY data (http.c)
extern char streamname[128]; // ICY data (http.c)
extern int streamtitle_changed;
extern int streamurl_changed;
extern int streamname_changed;
extern int wii_error; // to display a specific error when loading fails

// frequently used objects

static GuiImageData *bg = NULL;
static GuiImageData *navDivider = NULL;
static GuiImageData *btnBottom = NULL;
static GuiImageData *btnBottomOver = NULL;
static GuiImageData *arrowRightSmall = NULL;
static GuiImageData *pointer[4] = { NULL, NULL, NULL, NULL };
static const u8 *pointerImg[4] = { NULL, NULL, NULL, NULL };
static const u8 *pointerGrabImg[4] = { NULL, NULL, NULL, NULL };
static GuiImageData *throbber[16]; // the loading circle, a sixteenth of a turn on in each
static GuiImageData *progressLeft = NULL;
static GuiImageData *progressMid = NULL;
static GuiImageData *progressRight = NULL;
static GuiImageData *progressEmpty = NULL;
static GuiImageData *progressShortEmpty = NULL;
static GuiImageData *progressLongEmpty = NULL;
static GuiImageData *progressLine = NULL;
static GuiImageData *volumeTop = NULL;
static GuiImageData *volumeMid = NULL;
static GuiImageData *volumeBottom = NULL;
static GuiImageData *volumeEmpty = NULL;
static GuiImageData *volumeLine = NULL;
static GuiImage *disabled = NULL;
static GuiTrigger *trigA = NULL;
static GuiTrigger *trigHeldA = NULL;
static GuiTrigger *trigB = NULL;
static GuiTrigger *trigLeft = NULL;
static GuiTrigger *trigRight = NULL;
static GuiTrigger *trigUp = NULL;
static GuiTrigger *trigDown = NULL;
static GuiTrigger *trigMinus = NULL;
static GuiTrigger *trigPlus = NULL;

static GuiImage *videoImg = NULL;
static GuiButton *videosBtn = NULL;
static GuiButton *musicBtn = NULL;
static GuiButton *dvdBtn = NULL;
static GuiButton *onlineBtn = NULL;
static GuiButton *settingsBtn = NULL;

static GuiImage *videosBtnImg = NULL;
static GuiImage *videosBtnOnImg = NULL;
static GuiImage *musicBtnImg = NULL;
static GuiImage *musicBtnOnImg = NULL;
static GuiImage *dvdBtnImg = NULL;
static GuiImage *dvdBtnOnImg = NULL;
static GuiImage *onlineBtnImg = NULL;
static GuiImage *onlineBtnOnImg = NULL;
static GuiImage *settingsBtnImg = NULL;
static GuiImage *settingsBtnOnImg = NULL;

static GuiButton *logoBtn = NULL;
static GuiWindow *mainWindow = NULL;
static GuiWindow *menuWindow = NULL;
static GuiWindow *mplayerWindow = NULL;
static GuiText *settingText = NULL;
static GuiText *settingText2 = NULL;
static GuiText *nowPlaying = NULL;

// actionbar

static GuiText *statusText = NULL;

static GuiWindow *videobar = NULL;
static GuiWindow *audiobar = NULL;
static GuiWindow *audiobar2 = NULL;

static GuiImageData *actionbarLeft = NULL;
static GuiImageData *actionbarMid = NULL;
static GuiImageData *actionbarRight = NULL;
static GuiImageData *actionbarBackward = NULL;
static GuiImageData *actionbarPause = NULL;
static GuiImageData *actionbarPlay = NULL;
static GuiImageData *actionbarPauseW = NULL, *actionbarPlayW = NULL; // white, for the solid blue button in the music bar
static GuiImageData *actionbarForward = NULL;
static GuiImageData *actionbarRotate = NULL;
static GuiImageData *actionbarSingle = NULL;
static GuiImageData *actionbarContinuous = NULL;
static GuiImageData *actionbarShuffle = NULL;
static GuiImageData *actionbarLoop = NULL;
static GuiImageData *actionbarPlaylist = NULL;
static GuiImageData *actionbarClose = NULL;
static GuiImageData *actionbarVolume = NULL;
static GuiImageData *actionbarThrough = NULL;

static GuiImage *videobarLeftImg = NULL;
static GuiImage *videobarMidImg = NULL;
static GuiImage *videobarRightImg = NULL;
static GuiImage *videobarProgressImg = NULL;
static GuiImage *videobarProgressLeftImg = NULL;
static GuiImage *videobarProgressMidImg = NULL;
static GuiImage *videobarProgressLineImg = NULL;
static GuiImage *videobarProgressRightImg = NULL;
static GuiImage *videobarVolumeImg = NULL;
static GuiImage *videobarVolumeLevelImg = NULL;
static GuiImage *videobarVolumeLevelTopImg = NULL;
static GuiImage *videobarVolumeLevelMidImg = NULL;
static GuiImage *videobarVolumeLevelLineImg = NULL;
static GuiImage *videobarVolumeLevelBottomImg = NULL;
static GuiImage *videobarBackwardImg = NULL;
static GuiImage *videobarPauseImg = NULL;
static GuiImage *videobarForwardImg = NULL;

static GuiTooltip *videobarVolumeTip = NULL;
static GuiTooltip *videobarBackwardTip = NULL;
static GuiTooltip *videobarPauseTip = NULL;
static GuiTooltip *videobarForwardTip = NULL;

static GuiButton *videobarProgressBtn = NULL;
static GuiButton *videobarVolumeBtn = NULL;
static GuiButton *videobarVolumeLevelBtn = NULL;
static GuiButton *videobarBackwardBtn = NULL;
static GuiButton *videobarPauseBtn = NULL;
static GuiButton *videobarForwardBtn = NULL;

static GuiText *videobarTime = NULL;
static GuiText *videobarDropped = NULL;
static GuiText *videobarMemory = NULL;
static GuiText *videobarFPS = NULL;

static GuiText *fileYear = NULL;
static GuiText *fileInfo = NULL;

static GuiImage *audiobarLeftImg = NULL;
static GuiImage *audiobarMidImg = NULL;
static GuiImage *audiobarRightImg = NULL;
static GuiImage *audiobarProgressImg = NULL;
static GuiImage *audiobarProgressLeftImg = NULL;
static GuiImage *audiobarProgressMidImg = NULL;
static GuiImage *audiobarProgressLineImg = NULL;
static GuiImage *audiobarProgressRightImg = NULL;
static GuiImage *audiobarPlaylistImg = NULL;
static GuiImage *audiobarBackwardImg = NULL;
static GuiImage *audiobarPauseImg = NULL;
static GuiImage *audiobarForwardImg = NULL;
static GuiImage *audiobarModeImg = NULL;
static GuiImage *audiobarVolumeImg = NULL;
static GuiImage *audiobarVolumeLevelImg = NULL;
static GuiImage *audiobarVolumeLevelTopImg = NULL;
static GuiImage *audiobarVolumeLevelMidImg = NULL;
static GuiImage *audiobarVolumeLevelLineImg = NULL;
static GuiImage *audiobarVolumeLevelBottomImg = NULL;

static GuiTooltip *audiobarPlaylistTip = NULL;
static GuiTooltip *audiobarBackwardTip = NULL;
static GuiTooltip *audiobarPauseTip = NULL;
static GuiTooltip *audiobarForwardTip = NULL;
static GuiTooltip *audiobarModeTip = NULL;
static GuiTooltip *audiobarVolumeTip = NULL;

static GuiButton *audiobarProgressBtn = NULL;
static GuiButton *audiobarPlaylistBtn = NULL;
static GuiButton *audiobarBackwardBtn = NULL;
static GuiButton *audiobarPauseBtn = NULL;
static GuiButton *audiobarForwardBtn = NULL;
static GuiButton *audiobarModeBtn = NULL;
static GuiButton *audiobarVolumeBtn = NULL;
static GuiButton *audiobarVolumeLevelBtn = NULL;

static GuiText *audiobarNowPlaying[4] = { NULL, NULL, NULL, NULL };
static GuiButton *audiobarNowPlayingBtn = NULL;
bool nowPlayingSet = false;

static GuiImage *navDividerImg = NULL;
static GuiImage *bgImg = NULL;
static GuiTooltip *logoBtnTip = NULL;
static GuiImageData *logo = NULL;
static GuiImage *logoBtnImg = NULL;
static GuiImageData *navHighlight = NULL;
static GuiImageData *videos = NULL;
static GuiImageData *videosOver = NULL;
static GuiImageData *videosOn = NULL;
static GuiImageData *music = NULL;
static GuiImageData *musicOver = NULL;
static GuiImageData *musicOn = NULL;
static GuiImageData *dvd = NULL;
static GuiImageData *dvdOver = NULL;
static GuiImageData *dvdOn = NULL;
static GuiImageData *online = NULL;
static GuiImageData *onlineOver = NULL;
static GuiImageData *onlineOn = NULL;
static GuiImageData *settings = NULL;
static GuiImageData *settingsOver = NULL;
static GuiImageData *settingsOn = NULL;
static GuiTooltip *videosBtnTip = NULL;
static GuiImage *videosBtnOverImg = NULL;
static GuiImage *videosBtnHighlightImg = NULL;
static GuiTooltip *musicBtnTip = NULL;
static GuiImage *musicBtnOverImg = NULL;
static GuiImage *musicBtnHighlightImg = NULL;
static GuiTooltip *dvdBtnTip = NULL;
static GuiImage *dvdBtnOverImg = NULL;
static GuiImage *dvdBtnHighlightImg = NULL;
static GuiTooltip *onlineBtnTip = NULL;
static GuiImage *onlineBtnOverImg = NULL;
static GuiImage *onlineBtnHighlightImg = NULL;
static GuiTooltip *settingsBtnTip = NULL;
static GuiImage *settingsBtnOverImg = NULL;
static GuiImage *settingsBtnHighlightImg = NULL;

// ---------------------------------------------------------------------------
// Tim's build (tim27): the mock-up layout. See claude/wiimc-design-refresh.md.
// ---------------------------------------------------------------------------
enum { TAB_HOME, TAB_VIDEOS, TAB_MUSIC, TAB_PANDORA, TAB_RADIO, TAB_DVD, TAB_SETTINGS, TAB_COUNT };
static GuiButton *tabBtn[TAB_COUNT];
static GuiImage *tabImg[TAB_COUNT];
static GuiImage *tabOverImg[TAB_COUNT];
static GuiImage *tabOnImg[TAB_COUNT];
static GuiTooltip *tabTip[TAB_COUNT];
static int tabLit = -1;               // the tab drawn as "you are here"

static GuiWindow *topBar = NULL;      // title and section tabs (taken off on the Home screen)
static GuiText *topTitle = NULL;
static GuiText *topPath = NULL;
static GuiWindow *bottomBar = NULL;   // grey bar and the volume control: on every screen
static GuiImage *barImg = NULL;
static GuiImage *volPanelImg = NULL;
static u64 volUsed = 0; // tim65: when the volume slider was opened or last used
static GuiImage *volBtnBg = NULL;
static GuiImage *volBtnBgOver = NULL;
static GuiText *audiobarModeTxt = NULL;
static GuiText *audiobarTimeDone = NULL;
static GuiText *audiobarTimeTotal = NULL;
static GuiButton *audiobarSaverBtn = NULL;
static GuiText *audiobarSaverTxt = NULL;
static int audioProgressW = 680;      // width of the song progress line
static int audioProgressX = 47;       // its left edge inside the audio bar
static int audioProgressTiles = 166;  // 4 px pieces that fill it
static int onlineJump = 0;            // 1: show Pandora, 2: show the radio list (set by the tabs)
static bool pvLook = false;           // tim46: the blue Pandora pages are on screen (MenuPandora)
static GuiImageData *progressTrackData = NULL;
static GuiImage *pauseBtnImg = NULL, *pauseBtnOver = NULL, *forwardBtnImg = NULL, *forwardBtnOver = NULL;
static GuiImage *saverBtnImg = NULL, *saverBtnOver = NULL;

static GuiImageData *uiRound = NULL, *uiRoundOver = NULL, *uiRoundPrimary = NULL;
static GuiImageData *uiPillB = NULL, *uiPillBOver = NULL;
static GuiImageData *uiPillHome = NULL, *uiPillHomeOver = NULL;
static GuiImageData *uiPillOne = NULL, *uiPillOneOver = NULL;
static GuiImageData *uiPillPlusS = NULL, *uiPillPlusSOver = NULL;
static GuiImageData *uiPillMinusS = NULL, *uiPillMinusSOver = NULL;
static GuiImageData *uiPillPlain = NULL, *uiPillPlainOver = NULL;
static GuiImageData *uiPillPlainS = NULL, *uiPillPlainSOver = NULL;

#define UI_TITLE_X	(UI_MARGIN + 104)                        // right of the Back button
#define UI_TITLE_W	(screenwidth - 2*UI_MARGIN - 104 - 368)  // up to the tabs
#define VOL_X		(UI_MARGIN + 14)   // volume slider: above the volume button
#define VOL_Y		(-76)              // its lower end, from the bottom of the screen

// "Back" in the top left corner: A on it, or B anywhere.
#define UI_BACK_BUTTON() \
	GuiText backBtnTxt("Back", 15, UI_TEXT); \
	backBtnTxt.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE); \
	backBtnTxt.SetPosition(44, 0); \
	GuiImage backBtnImg(uiPillB); \
	GuiImage backBtnImgOver(uiPillBOver); \
	GuiButton backBtn(uiPillB->GetWidth(), uiPillB->GetHeight()); \
	backBtn.SetAlignment(ALIGN_LEFT, ALIGN_TOP); \
	backBtn.SetPosition(UI_MARGIN-4, UI_TOP_Y-4); \
	backBtn.SetLabel(&backBtnTxt); \
	backBtn.SetImage(&backBtnImg); \
	backBtn.SetImageOver(&backBtnImgOver); \
	backBtn.SetSelectable(false); \
	backBtn.SetTrigger(trigA); \
	backBtn.SetTrigger(trigB)

// "Resume" at the right end of the grey bar (a video is loaded and paused)
#define UI_RESUME_BUTTON() \
	GuiText backBtnTxt("Resume", 15, UI_TEXT_BLUE); \
	backBtnTxt.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE); \
	GuiImage backBtnImg(uiPillPlainS); \
	GuiImage backBtnImgOver(uiPillPlainSOver); \
	GuiButton backBtn(uiPillPlainS->GetWidth(), uiPillPlainS->GetHeight()); \
	backBtn.SetAlignment(ALIGN_RIGHT, ALIGN_TOP); \
	backBtn.SetPosition(-(UI_MARGIN-4), UI_CTRL_Y-4); \
	backBtn.SetLabel(&backBtnTxt); \
	backBtn.SetImage(&backBtnImg); \
	backBtn.SetImageOver(&backBtnImgOver); \
	backBtn.SetSelectable(false); \
	backBtn.SetTrigger(trigA)

static void SetTopTitle(const char *title, const char *path);
static void SetBarTall(bool tall);
// "now playing" lines: under the cover. Positions are inside the audio bar window, which
// is the full width of the screen and UI_BAR_TALL_H high at the bottom.
#define NOWPLAYING_X	(screenwidth - UI_MARGIN - UI_COVER)
#define NOWPLAYING_Y	(UI_LIST_Y + UI_COVER + 6 - (screenheight - UI_BAR_TALL_H))
#define UI_AUDIO_ROW	(UI_CTRL_Y - (screenheight - UI_BAR_TALL_H) - 4)  // top of a button picture in the audio bar

int menuCurrent = -1;
static int menuPrevious = MENU_BROWSE_VIDEOS;
static int menuUndo = MENU_BROWSE_VIDEOS;
static int netEditIndex = 0; // current index of FTP/SMB share being edited

// threads
static lwp_t guithread = LWP_THREAD_NULL;
static lwp_t progressthread = LWP_THREAD_NULL;
static lwp_t screensaverthread = LWP_THREAD_NULL;
static lwp_t creditsthread = LWP_THREAD_NULL;
static lwp_t thumbthread = LWP_THREAD_NULL;

static int progressThreadHalt = 0;
static int screensaverThreadHalt = 0;
static int creditsThreadHalt = 0;
static int thumbThreadHalt = 0;

static volatile int guiHalt = 0;
static bool guiShutdown = true;
static int showProgress = 0;

static char progressTitle[100];
static char progressMsg[200];
static int progressDone = 0;
static int progressTotal = 0;

bool menuMode = 0; // 0 - normal GUI, 1 - GUI for MPlayer
static int slideshow = 0; // slideshow mode
static u64 ssTimer = 0;
static bool ssStartNow = false; // Wiimote 1 in the music menu: start the screensaver right away
static u64 ssManualAt = 0;      // tim42: when the 1 button (or the on-screen button) started it
static bool ssManual = false;   // screensaver was started with the 1 button
static u64 ssTimer_2 = 0; // banner ss
u16 cnt_tes = 0;
static vu32* HW_VIDIM = (vu32*)0xCD80001C;
bool dontdim = false;

bool isUpdateArt = false; // Start looking for new art.
bool update_art = false; // Removes current art.
bool ssUpdateArt = false; // Sigh
static u64 artTimer = 0;
bool artFirst = true; // is static (well... is it?)
static bool hide_onlinemediafolder = false;
extern bool isDynamic;
int isRepeat = 0;
extern char curTheme[];
extern int cover_fade;
extern int forceArtVal;
extern bool hide240p;
extern bool hide576p;

// Which tab shows "you are here" for a section. Online is two tabs: Pandora and Radio.
static int TabForMenu(int menu)
{
	switch(menu)
	{
		case MENU_HOME: return TAB_HOME;
		case MENU_BROWSE_VIDEOS: return TAB_VIDEOS;
		case MENU_BROWSE_MUSIC: return TAB_MUSIC;
		case MENU_DVD: return TAB_DVD;
		case MENU_BROWSE_ONLINEMEDIA:
			if(onlineJump)
				return onlineJump == 1 ? TAB_PANDORA : TAB_RADIO;
			if(browser.menu == MENU_BROWSE_ONLINEMEDIA && menuCurrent == MENU_BROWSE_ONLINEMEDIA)
				return PandoraIsFolder(browser.dir) ? TAB_PANDORA : TAB_RADIO;
			return PandoraIsFolder(WiiSettings.onlinemediaFolder) ? TAB_PANDORA : TAB_RADIO;
	}
	return (menu >= MENU_SETTINGS && menu != MENU_HOME) ? TAB_SETTINGS : -1;
}

static void LightTab(int tab)
{
	if(tab == tabLit || !tabBtn[TAB_HOME])
		return;
	if(pvLook) // (tim46) the tabs are blue; PandoraLook puts this right when it ends
		return;

	if(tabLit >= 0)
	{
		tabBtn[tabLit]->SetImage(tabImg[tabLit]);
		tabBtn[tabLit]->SetImageOver(tabOverImg[tabLit]);
	}
	if(tab >= 0)
	{
		tabBtn[tab]->SetImage(tabOnImg[tab]);
		tabBtn[tab]->SetImageOver(tabOnImg[tab]);
	}
	tabLit = tab;
}

static void UpdateMenuImages(int oldBtn, int newBtn)
{
	LightTab(TabForMenu(newBtn));
}

// Tabs run right to left from the right margin; DVD is left out when it is turned off,
// and Home on a 4:3 screen (the Home tiles need the wide screen).
static void LayoutTabs()
{
	if(!tabBtn[TAB_HOME])
		return;

	int x = screenwidth - UI_MARGIN - 44;
	for(int i = TAB_COUNT-1; i >= 0; i--)
	{
		bool show = true;
		if(i == TAB_DVD && WiiSettings.dvdDisabled) show = false;
		if(i == TAB_HOME && screenwidth <= 640) show = false;
		tabBtn[i]->SetVisible(show);
		tabBtn[i]->SetState(show ? STATE_DEFAULT : STATE_DISABLED);
		if(!show)
			continue;
		tabBtn[i]->SetPosition(x-4, UI_TOP_Y-4);
		x -= 52;
	}
}

// The grey bar is 84 high; 100 when it also carries the song progress line.
static void SetBarTall(bool tall)
{
	static int now = -1;
	if(!barImg || now == (int)tall)
		return;
	now = tall;
	barImg->SetPosition(0, tall ? 0 : UI_BAR_TALL_H - UI_BAR_H);
}

// Title and path in the top bar. Any thread may call this: the text itself is changed
// by the GUI thread (TopTitleApply), so it is never replaced while being drawn.
static char topTitleWant[128] = { 0 };
static char topPathWant[200] = { 0 };
static volatile bool topTitleDirty = false;

static void SetTopTitle(const char *title, const char *path)
{
	if(!title) title = "";
	if(!path) path = "";
	if(strcmp(title, topTitleWant) == 0 && strcmp(path, topPathWant) == 0)
		return;
	snprintf(topTitleWant, sizeof(topTitleWant), "%s", title);
	snprintf(topPathWant, sizeof(topPathWant), "%s", path);
	topTitleDirty = true;
}

static void TopTitleApply(void *ptr)
{
	if(!topTitleDirty || !topTitle)
		return;
	topTitleDirty = false;
	topTitle->SetText(topTitleWant[0] ? topTitleWant : NULL);
	topPath->SetText(topPathWant[0] ? topPathWant : NULL);
	// a title with no path line under it sits in the middle of the bar
	topTitle->SetPosition(UI_TITLE_X, topPathWant[0] ? UI_TOP_Y-2 : UI_TOP_Y+9);
}

static void SaveFolder()
{
	if(WiiSettings.lockFolders)
		return;

	switch(browser.menu)
	{
		case MENU_BROWSE_VIDEOS:
			strcpy(WiiSettings.videosFolder, browser.dir);
			break;
		case MENU_BROWSE_MUSIC:
			strcpy(WiiSettings.musicFolder, browser.dir);
			break;
		case MENU_BROWSE_ONLINEMEDIA:
			strcpy(WiiSettings.onlinemediaFolder, browser.dir);
			break;
	}
}

static void ChangeMenuNoHistory(int menu)
{
	if(menu == menuCurrent)
		return;

	SaveFolder();
	UpdateMenuImages(menuCurrent, menu);
	menuCurrent = menu;
}

static void ChangeMenu(int menu)
{
	if(menu == menuCurrent)
		return;

	SaveFolder();
	menuUndo = menuPrevious;
	menuPrevious = menuCurrent;
	menuCurrent = menu;
	UpdateMenuImages(menuPrevious, menuCurrent);
}

void UndoChangeMenu()
{
	SaveFolder();
	UpdateMenuImages(menuCurrent, menuPrevious);
	menuCurrent = menuPrevious;
	menuPrevious = menuUndo;
}

static void ChangeMenu(void *ptr, int menu)
{
	GuiButton *b = (GuiButton *)ptr;
	if(b->GetState() == STATE_CLICKED)
	{
		ChangeMenu(menu);
		b->ResetState();
	}
}

static void ChangeMenuVideos(void *ptr) { ChangeMenu(ptr, MENU_BROWSE_VIDEOS); }
static void ChangeMenuMusic(void *ptr) { ChangeMenu(ptr, MENU_BROWSE_MUSIC); }
static void ChangeMenuDVD(void *ptr) { ChangeMenu(ptr, MENU_DVD); }
static void ChangeMenuOnline(void *ptr) { ChangeMenu(ptr, MENU_BROWSE_ONLINEMEDIA); }
static void ChangeMenuSettings(void *ptr) { ChangeMenu(ptr, MENU_SETTINGS); }
static void ChangeMenuHome(void *ptr) { ChangeMenu(ptr, MENU_HOME); }

// Pandora and Radio are both the Online section, opened at a different folder. If Online
// is already on screen, MenuBrowse changes folder (and so reads the station list again).
static void GoOnline(bool pandora)
{
	onlineJump = pandora ? 1 : 2;

	if(menuCurrent == MENU_BROWSE_ONLINEMEDIA)
		return;

	ChangeMenu(MENU_BROWSE_ONLINEMEDIA);
}

static void TabPandora(void *ptr)
{
	GuiButton *b = (GuiButton *)ptr;
	if(b->GetState() == STATE_CLICKED)
	{
		b->ResetState();
		GoOnline(true);
	}
}

static void TabRadio(void *ptr)
{
	GuiButton *b = (GuiButton *)ptr;
	if(b->GetState() == STATE_CLICKED)
	{
		b->ResetState();
		GoOnline(false);
	}
}

// Title for a list screen: the folder's name, with the way to it underneath.
static void BrowseTitle(int menu, bool force)
{
	static char lastDir[MAXPATHLEN] = { 1, 0 };
	static int lastMenu = -1;

	if(!force && menu == lastMenu && strcmp(browser.dir, lastDir) == 0)
		return;
	lastMenu = menu;
	snprintf(lastDir, sizeof(lastDir), "%s", browser.dir);

	const char *section = "Videos";
	if(menu == MENU_BROWSE_MUSIC) section = "Music";
	else if(menu == MENU_BROWSE_ONLINEMEDIA) section = "Radio";

	char dir[MAXPATHLEN];
	snprintf(dir, sizeof(dir), "%s", browser.dir);
	int len = strlen(dir);
	while(len > 0 && dir[len-1] == '/')
		dir[--len] = 0;

	if(menu == MENU_BROWSE_ONLINEMEDIA && PandoraIsFolder(browser.dir))
	{
		SetTopTitle("Pandora", "Your stations");
	}
	else if(menu == MENU_BROWSE_ONLINEMEDIA && YouTubeIsFolder(browser.dir))
	{
		SetTopTitle("YouTube", YouTubeFolderTitle());
	}
	else if(len == 0)
	{
		SetTopTitle(section, menu == MENU_BROWSE_ONLINEMEDIA ? "Internet stations" : "Choose a drive");
	}
	else if(wiitls_is_http_url(dir))
	{
		SetTopTitle(section, dir);
	}
	else
	{
		char path[200];
		int o = 0;
		for(int i = 0; dir[i] && o < (int)sizeof(path)-4; i++)
		{
			if(dir[i] != '/')
				path[o++] = dir[i];
			else if(o > 0 && path[o-1] != ' ')
			{
				path[o++] = ' '; path[o++] = '/'; path[o++] = ' ';
			}
		}
		path[o] = 0;
		char *last = strrchr(dir, '/');
		SetTopTitle((last && last[1]) ? last+1 : dir, path);
	}
	LightTab(TabForMenu(menu)); // Online: Pandora or Radio, by folder
}


/****************************************************************************
 * ResumeGui
 *
 * Signals the GUI thread to start, and resumes the thread. This is called
 * after finishing the removal/insertion of new elements, and after initial
 * GUI setup.
 ***************************************************************************/
//
// tim60: several threads stop the screen to change it (the page, the cover thread, the
// screensaver, the progress window), and there was a single flag for all of them: when the cover
// thread let the screen go on while the page was just waiting for it to stop, the page waited for
// ever. Going from Pandora to the radio list did that (Tim, Dec 28): the playing song's cover came
// up in the same moment as the list, and no list or menu came after it. Now each thread has its
// own hold on the screen, and it goes on when the last one lets go.
#define GUI_HOLDERS 10
static lwp_t guiHolder[GUI_HOLDERS];
static int guiHolders = 0;
static mutex_t guiHoldLock = LWP_MUTEX_NULL;

static void ResetGuiHolds() // (no screen thread is running)
{
	if(guiHoldLock == LWP_MUTEX_NULL)
		LWP_MutexInit(&guiHoldLock, false);
	guiHolders = 0;
}

static void ResumeGui()
{
	if(guiHoldLock == LWP_MUTEX_NULL)
		return;

	LWP_MutexLock(guiHoldLock);
	lwp_t self = LWP_GetSelf();
	for(int i = 0; i < guiHolders; i++)
		if(guiHolder[i] == self)
			guiHolder[i--] = guiHolder[--guiHolders];

	if(guithread != LWP_THREAD_NULL && !guiShutdown && guiHolders == 0)
	{
		guiHalt = 0;
		LWP_ResumeThread (guithread);
	}
	LWP_MutexUnlock(guiHoldLock);
}

/****************************************************************************
 * SuspendGui
 *
 * Signals the GUI thread to stop, and waits for GUI thread to stop
 * This is necessary whenever removing/inserting new elements into the GUI.
 * This eliminates the possibility that the GUI is in the middle of accessing
 * an element that is being changed.
 ***************************************************************************/
static void SuspendGui()
{
	if(guithread == LWP_THREAD_NULL || guiHoldLock == LWP_MUTEX_NULL)
		return;

	LWP_MutexLock(guiHoldLock);
	lwp_t self = LWP_GetSelf();
	bool have = false;
	for(int i = 0; i < guiHolders; i++)
		if(guiHolder[i] == self)
			have = true;
	if(!have && guiHolders < GUI_HOLDERS)
		guiHolder[guiHolders++] = self;
	if(guiHalt != 2)
		guiHalt = 1;
	LWP_MutexUnlock(guiHoldLock);

	// wait for thread to finish
	u64 start = gettime();
	bool said = false;
	while(!LWP_ThreadIsSuspended(guithread))
	{
		usleep(THREAD_SLEEP);
		if(guiHalt == 0)
			guiHalt = 1; // (nobody should have; never wait for a screen that was told to go on)
		if(!said && diff_sec(start, gettime()) >= 5)
		{
			said = true;
			StreamLogNote("a page has waited 5 s for the screen to stop (%d waiting)", guiHolders);
		}
	}
}

static u64 reloadTimer = 0;
int waitReload = 0;
int getMESS;
static int LoadNewFile();

//bool testBoolean = true;
static bool ssFirst = true;
static int lessPos = 0;
static bool changeDirection = true;
bool bannerSSactive = false;
bool ssIsActive = false; // for tiled rendering in ss
static bool doneSafe = true;
//testing overlay
static void ShowAudioVolumeLevelBar();
static void DrawVolumeOverlay();
static void VolumeSliderTimeout();

static GuiImage *thumbImg;
static GuiImage *noThumb = NULL; // tim46: what thumbImg is while no page has a picture (it used to be left pointing at a deleted one, or nowhere)

// Fit the poster or cover into its panel at the right of the list:
// 176 x 252 for a movie poster, 208 x 208 for an album cover.
static void ThumbFit()
{
	if(!thumbImg)
		return;
	if(menuCurrent == MENU_BROWSE_VIDEOS)
		thumbImg->SetScale(UI_POSTER_W, UI_POSTER_H);
	else
		thumbImg->SetScale(UI_COVER, UI_COVER);
}
bool isAnisonFM = false;
bool artSettingsChanged = false; // fixes delay when changing settings in real time.
int thumbHeight = 188;
static GuiArtSaver *artSaver = NULL; // Tim's build: Cover + Reflection / Full Screen Pan screensavers

// tim41: the cover thread (ThumbThread) and the screensaver thread both rearrange the cover
// picture (thumbImg) and suspend and resume the screen to do it. tim40 started a Pandora
// station at once, with its cover already on the card, so the cover thread was loading that
// cover into the panel in the first seconds of the song; pressing 1 then (Tim, 5 s in) had both
// threads at it together: the cover came up full size inside the station list, the screen
// stopped on half a picture and WiiMC froze while the music played on. panelLock lets only one
// of them at a time touch the picture.
static mutex_t panelLock = LWP_MUTEX_NULL;
static volatile bool ssArtUp = false;   // a cover screensaver (Reflection / Pan / visualizer) is up
static volatile bool menusFirstNote = false; // yt11: say in the log when the menus have drawn a picture again
static volatile u64 guiTick = 0;        // the screen's last pass (GuiThread)
static u64 menusSince = 0;              // yt13: when the menus came back after a video
static const char * volatile ssStage = "idle";
static const char * volatile thumbStage = "idle";
static void PanelLock() { if(panelLock != LWP_MUTEX_NULL) LWP_MutexLock(panelLock); }
static void PanelUnlock() { if(panelLock != LWP_MUTEX_NULL) LWP_MutexUnlock(panelLock); }

// Called every few seconds by the link watch while Pandora plays: when the screen has stopped
// updating, say once where the threads that change it are (streamlog.txt).
void ScreenWatchCheck()
{
	static u64 reported = 0;
	u64 t = guiTick;
	BlankGuardReport(); // yt11
	if(!t || ExitRequested || menuMode == 1) // (1: a video is playing; the menus' screen is off)
		return;
	u32 secs = diff_sec(t, gettime());
	if(secs < 15)
	{
		reported = 0;
		return;
	}
	if(reported == t)
		return;
	reported = t;
	StreamLogNote("SCREEN STOPPED %u s ago: held by %d; screen thread %s; screensaver: %s; cover thread: %s",
		secs, guiHolders, guithread != LWP_THREAD_NULL && LWP_ThreadIsSuspended(guithread) ? "suspended" : "running (or busy)",
		ssStage, thumbStage);
}

static void *ScreensaverThread(void *arg)
{
	GuiWindow *oldWindow;

	GuiImageData logoLarge(logo_large_png);
	GuiImage logoLargeImg(&logoLarge);
	logoLargeImg.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	static int logoReset;

	// This isn't really needed, it also brings a small problem if one changes the style from the gui.
	//GuiWindow w(WiiSettings.screensaverArt == ART_SIDE ? logoLargeImg.GetWidth()-140 : logoLargeImg.GetWidth(),
		//		logoLargeImg.GetHeight()+100);
	//GuiWindow w(logoLargeImg.GetWidth()-140, logoLargeImg.GetHeight()+100);
	GuiWindow w(logoLargeImg.GetWidth(), logoLargeImg.GetHeight()+100);
	if((menuCurrent == MENU_BROWSE_MUSIC && WiiSettings.screensaverArt < ART_FULL) || (menuCurrent == MENU_BROWSE_VIDEOS && WiiSettings.bannerLimit == 0))
		w.Append(&logoLargeImg);
	w.SetPosition(screenwidth/2-w.GetWidth()/2, screenheight/2-w.GetHeight()/2);

	int threadsleep;

	while(1)
	{
		LWP_SuspendThread (screensaverthread);

		if(screensaverThreadHalt == 2)
			break;

		ssStage = "starting (waiting for the cover thread)";
		PanelLock();
		ssStage = "starting";
		oldWindow = mainWindow;

		SuspendGui();
		audiobar->Remove(audiobarNowPlayingBtn);

		for(int i=1; i < 4; i++)
			audiobarNowPlaying[i]->SetMaxWidth(logoLargeImg.GetWidth());

		w.Append(audiobarNowPlayingBtn);
		audiobarNowPlayingBtn->SetPosition(2, logoLargeImg.GetHeight()+20);
		for(int i=0; i < 4; i++) // the screensaver is black: light text while it is up
			audiobarNowPlaying[i]->SetColor(UI_TEXT_ON_DARK);

		static bool correctss;
		oldWindow->Remove(thumbImg);

		// Tim's build: full-screen cover screensavers for music. Internet radio always
		// gets the visualizer, whatever Screensaver Art is set to.
		bool artSetting = WiiSettings.screensaverArt == ART_REFLECT || WiiSettings.screensaverArt == ART_PAN
				|| WiiSettings.screensaverArt == ART_VIS;
		bool radioPlaying = audiobarNowPlayingBtn->IsVisible() && wiiAudioOnly()
				&& (strncmp(loadedFile, "http", 4) == 0 || strncmp(loadedFile, "mms", 3) == 0
					|| PandoraIsSong(loadedFile)); // tim33: Pandora songs can play from the card
		bool artMode = thumbImg != NULL && audiobarNowPlayingBtn->IsVisible() && wiiAudioOnly()
			&& (radioPlaying || (artSetting && menuCurrent != MENU_BROWSE_VIDEOS));
		int savedX = w.GetLeft(), savedY = w.GetTop();

		if(artMode) {
			if(!artSaver)
				artSaver = new GuiArtSaver(thumbImg);
			artSaver->SetFallback(thumbImg); // (the page it was made on, and its picture, may be gone)
			selectLoadedFile = true;
			FindFile(); // the playing file's thumbnail is the fallback when it has no embedded art
			foundArt = false;
			w.Remove(&logoLargeImg);
			w.Remove(audiobarNowPlayingBtn);
			w.Remove(thumbImg);
			artSaver->Start(artSetting ? WiiSettings.screensaverArt : ART_VIS);
			artSaver->Poll();
			ssArtUp = true;
			w.Append(artSaver);
			w.SetPosition(0, 0);
			dontdim = true;
			correctss = false;
		} else {
		if(thumbImg != NULL && audiobarNowPlayingBtn->IsVisible() && WiiSettings.screensaverArt) {
			selectLoadedFile = true;
			FindFile();
			if(foundArt) { // found the file
				w.Append(thumbImg);
				thumbImg->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
				switch(WiiSettings.screensaverArt) {
					case ART_TOP:
						//thumbImg->SetPosition(4, -96); // Type Top
						thumbImg->SetPosition(4, -80);
						
						//banner ss
						//hide text info
						if(menuCurrent == MENU_BROWSE_VIDEOS && WiiSettings.bannerLimit != 0) {
							if(audiobarNowPlayingBtn->IsVisible())
								audiobarNowPlayingBtn->SetVisible(false);
						}
					/*	if(menuCurrent == MENU_BROWSE_VIDEOS && WiiSettings.bannerLimit != 0) {
							thumbImg->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
							thumbImg->SetPosition(((thumbImg->GetWidth()*thumbImg->GetScaleX())-screenwidth)/2, (448-screenheight)/2);
							thumbImg->SetScale(448, screenheight-32);
							if(audiobarNowPlayingBtn->IsVisible())
								audiobarNowPlayingBtn->SetVisible(false);
							if (CONF_GetAspectRatio() == CONF_ASPECT_16_9) {
								w.SetPosition(586, 170);
							} else
							w.SetPosition(372, 170);
						} */
						break;
					case ART_SIDE:
						//thumbImg->SetPosition(-189, -16); // Type Side
						thumbImg->SetPosition(-189, -2);
						
						// Only do this once per run?
						w.SetPosition(208, 170);
						
						//banner ss
						//hide text info
						if(menuCurrent == MENU_BROWSE_VIDEOS && WiiSettings.bannerLimit != 0) {
							if(audiobarNowPlayingBtn->IsVisible())
								audiobarNowPlayingBtn->SetVisible(false);
						}
						break;
					case ART_FULL:
						thumbImg->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
						thumbImg->SetPosition(((thumbImg->GetWidth()*thumbImg->GetScaleX())-screenwidth)/2, (448-screenheight)/2);
						thumbImg->SetScale(448, screenheight-32);
						//hide text info
						if(audiobarNowPlayingBtn->IsVisible())
							audiobarNowPlayingBtn->SetVisible(false);
						
						if (CONF_GetAspectRatio() == CONF_ASPECT_16_9) {
							w.SetPosition(586, 170);
						} else
						w.SetPosition(372, 170);
						break;
					case ART_FULL_ALT:
						thumbImg->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
						thumbImg->SetPosition(((thumbImg->GetWidth()*thumbImg->GetScaleX())-screenwidth)/2, (448-screenheight)/2);
						thumbImg->SetScale(448, screenheight-32);
						//hide text info
						if(audiobarNowPlayingBtn->IsVisible())
							audiobarNowPlayingBtn->SetVisible(false);
						
						if (CONF_GetAspectRatio() == CONF_ASPECT_16_9) {
							w.SetPosition(586, 170);
						} else
						w.SetPosition(372, 170);
						break;
				} // 16:9 messes up width, og 0=T -170=S
				w.Remove(&logoLargeImg);
				dontdim = true;
				correctss = true;
				foundArt = false;
			} else if(menuCurrent == MENU_BROWSE_ONLINEMEDIA && audiobarNowPlayingBtn->IsVisible()) {
				selectLoadedFile = true;
				FindFile();
				//This code only hits if the playing file is not highlighted.
				
				w.Append(thumbImg);
				thumbImg->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM); // should be bottom, for poster art being of inconsistent size
				switch(WiiSettings.screensaverArt) {
					case ART_TOP:
						//thumbImg->SetPosition(4, -96); // Type Top
						thumbImg->SetPosition(4, -80);
						
						break;
					case ART_SIDE:
						//thumbImg->SetPosition(-189, -16); // Type Side
						thumbImg->SetPosition(-189, -2);
						
						// Only do this once per run?
						w.SetPosition(208, 170);
						break;
					case ART_FULL:
						thumbImg->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
						thumbImg->SetPosition(((thumbImg->GetWidth()*thumbImg->GetScaleX())-screenwidth)/2, (448-screenheight)/2);
						thumbImg->SetScale(448, screenheight-32);
						//hide text info
						if(audiobarNowPlayingBtn->IsVisible())
							audiobarNowPlayingBtn->SetVisible(false);
						
						if (CONF_GetAspectRatio() == CONF_ASPECT_16_9) {
							w.SetPosition(586, 170);
						} else
						w.SetPosition(372, 170);
						break;
					case ART_FULL_ALT:
						thumbImg->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
						thumbImg->SetPosition(((thumbImg->GetWidth()*thumbImg->GetScaleX())-screenwidth)/2, (448-screenheight)/2);
						thumbImg->SetScale(448, screenheight-32);
						//hide text info
						if(audiobarNowPlayingBtn->IsVisible())
							audiobarNowPlayingBtn->SetVisible(false);
						
						if (CONF_GetAspectRatio() == CONF_ASPECT_16_9) {
							w.SetPosition(586, 170);
						} else
						w.SetPosition(372, 170);
						break;
				} // 16:9 messes up width, og 0=T -170=S
				w.Remove(&logoLargeImg);
				dontdim = true;
				correctss = true;
				foundArt = false;
			} else if (menuCurrent != MENU_BROWSE_VIDEOS){
				w.Remove(thumbImg);
				if(WiiSettings.screensaverArt < ART_FULL)
					w.Append(&logoLargeImg);
				correctss = false;
			}
		}
		
		if(menuCurrent == MENU_BROWSE_VIDEOS && WiiSettings.bannerLimit != 0) {
			// Prevent file thumbs from appearing in the ss
			thumbImg->SetVisible(false);
			
			// If you select 'no' for cover art in ss, you'll get the logo stuck in the BG.
			w.Remove(&logoLargeImg);
			
			// NOTE: when using this variant of the screensaver, it may be best to disable burn-in reduction.
			
			w.Append(thumbImg);
			thumbImg->SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
			thumbImg->SetPosition(((thumbImg->GetWidth()*thumbImg->GetScaleX())-screenwidth)/2, (448-screenheight)/2);
			thumbImg->SetScale(978, 550);
			// Hide text info
			if(audiobarNowPlayingBtn->IsVisible())
				audiobarNowPlayingBtn->SetVisible(false);
		}
		
		if((menuCurrent == MENU_BROWSE_VIDEOS && WiiSettings.bannerLimit == 0 && !thumbImg->IsVisible() && !audiobarNowPlayingBtn->IsVisible() && WiiSettings.screensaverArt < ART_FULL)
			 || !WiiSettings.screensaverArt) {
			w.Remove(thumbImg);
			w.Append(&logoLargeImg);
			correctss = false;
		}
		} // !artMode
		
		mainWindow = &w;
		ResumeGui();
		ssStage = "showing";
		PanelUnlock();
		StreamLogNote("screensaver on%s", artMode ? " (cover screensaver)" : "");

		while(1)
		{
			//hack for reconnecting audio streams
		/*	if(waitReload && reloadTimer == 0)
				reloadTimer = gettime();
			if(waitReload && loadedFile[0] != 0 && diff_sec(reloadTimer, gettime()) > 6) {
				waitReload = 0;
				reloadTimer = 0;
				
				FindNextFile(true);
				
				//LoadNewFile();
				//it keeps crashing but works sometimes.
				
				//wiiLoadFile(loadedFile, NULL);
			}*/
			//if I could just test with a fake button press
			
			
			threadsleep = 1000*1000*6; // 6 sec
			if(menuCurrent == MENU_BROWSE_VIDEOS && WiiSettings.bannerLimit != 0) {
				//VIDEO_WaitVSync();
			//	threadsleep = 1000*100; //works well, but skippy
				threadsleep = CONF_GetAspectRatio() == CONF_ASPECT_4_3 ? 1000*56 : 1000*100;
				//threadsleep = 0;
			}
		/*	static vu16* const _vigReg = (vu16*)0xCC002030;
			if(*_vigReg == 0x120E || *_vigReg == 0x1107) {
				*_vigReg = 0x1001; //0x1001(30fps), 0x120E(480p60fps) 0x1107(480i60fps)
			}*/
		//	thumbImg->Draw();
		//	Menu_Render();

			while(threadsleep > 0)
			{
				if(screensaverThreadHalt != 0 && doneSafe)
					goto done;
				usleep(THREAD_SLEEP);
				threadsleep -= THREAD_SLEEP;
				if(artMode)
				{
					PanelLock();
					artSaver->Poll(); // picks up the next song's cover and tags
					PanelUnlock();
				}
				
				// For video showcase
			/*	if(userInput[0].pad.btns_d & PAD_TRIGGER_Z) {
					StopMPlayerFile(); // end this song
					while(controlledbygui == 2) // wait for song to end
						usleep(THREAD_SLEEP);
					FindNextFile(true); // find next song
				} */
			/*	if(ssUpdateArt) {
					streamtitle_changed = 1;
					//update_art = true;
					ssUpdateArt = false;
				} */
			}

			if(!artMode) {
		//	for(j=1;j<4;++j)
			//	audiobarNowPlaying[j]->GetTextWidth();
			int al;
			int max = 188;
		/*	for(j=1;j<4;++j) {
				if(audiobarNowPlaying[j]->GetTextWidth() > 185) {
					max = audiobarNowPlaying[j]->GetTextWidth();
					break;
				} else {
					max = 185;
					continue;
				}
			}*/
			if(MAX(audiobarNowPlaying[1]->GetTextWidth(), audiobarNowPlaying[2]->GetTextWidth()) > audiobarNowPlaying[3]->GetTextWidth())
				al = MAX(audiobarNowPlaying[1]->GetTextWidth(), audiobarNowPlaying[2]->GetTextWidth());
			else
				al = audiobarNowPlaying[3]->GetTextWidth(); // really grasping at straws here.
			
			// Detect really long titles/artists/albums
			for(int j=1;j<4;++j) {
				if(audiobarNowPlaying[j]->GetTextWidth() > 347)
					al = 336;
			}
			// Current: give me size: 430,507 // Amadeus
			// Limit:   give me size: 340,347
			
			if(al > max)
				max = al;
			
			int x=0,y=0;
/*
			while(x < 30 || x > (screenwidth-w.GetWidth()-30))
				x = (int)(((double)rand() / double(RAND_MAX + 1.0)) * screenwidth);
			while(y < 30 || y > (screenheight-w.GetHeight()-30))
				y = (int)(((double)rand() / double(RAND_MAX + 1.0)) * screenheight);
*/
			if(menuCurrent == MENU_BROWSE_VIDEOS && WiiSettings.bannerLimit != 0) {
				;
			} else {
			if(correctss && WiiSettings.screensaverArt == ART_TOP) {
				while(x < 30 || x > (screenwidth-max-30))
					x = (int)(((double)rand() / double(RAND_MAX + 1.0)) * screenwidth);
				while(y < thumbHeight-72 || y > (screenheight-w.GetHeight()-30))
					y = (int)(((double)rand() / double(RAND_MAX + 1.0)) * screenheight);
			} else if(correctss && WiiSettings.screensaverArt == ART_SIDE) {
				while(x < 210 || x > (screenwidth-max-30))
					x = (int)(((double)rand() / double(RAND_MAX + 1.0)) * screenwidth);
				while(y < thumbHeight-172+30 || y > (screenheight-w.GetHeight()-30))
					y = (int)(((double)rand() / double(RAND_MAX + 1.0)) * screenheight);
			} else {
				while(x < 30 || x > (screenwidth-w.GetWidth()-30))
					x = (int)(((double)rand() / double(RAND_MAX + 1.0)) * screenwidth);
				while(y < 30 || y > (screenheight-w.GetHeight()-30))
					y = (int)(((double)rand() / double(RAND_MAX + 1.0)) * screenheight);
			}
			}
			
			// Sometimes this happens when it shouldn't, fixit
			if(menuCurrent == MENU_BROWSE_VIDEOS && WiiSettings.bannerLimit == 0 && !audiobarNowPlayingBtn->IsVisible() && WiiSettings.screensaverArt < ART_FULL) {
				++logoReset;
				if(logoReset > 1) {
					w.Remove(thumbImg);
				//	if(WiiSettings.screensaverArt != ART_FULL)
						w.Append(&logoLargeImg);
					correctss = false;
					logoReset = 0;
				}
			} else
				logoReset = 0; //check if this fixes it.

			if(menuCurrent == MENU_BROWSE_VIDEOS && WiiSettings.bannerLimit != 0) {
				if (CONF_GetAspectRatio() == CONF_ASPECT_16_9) {
					x = 530;
					y = 170;
				} else {
					x = 420;
					y = 170;
				}
			} else if(WiiSettings.screensaverArt >= ART_FULL && thumbImg != NULL) {
				x = CONF_GetAspectRatio() == CONF_ASPECT_16_9 ? 586 : 372;
				y = 170;
				
				if(WiiSettings.screensaverArt == ART_FULL_ALT)
					x = CONF_GetAspectRatio() == CONF_ASPECT_16_9 ? rand() % (750 + 1 - 422) + 422 :
							rand() % (440 + 1 - 300) + 300;
			}

			if(menuCurrent == MENU_BROWSE_VIDEOS && WiiSettings.bannerLimit != 0) {
				if(!changeDirection)
					++lessPos;
				else
					--lessPos;
				
				if(audiobarNowPlayingBtn->IsVisible())
					audiobarNowPlayingBtn->SetVisible(false);
					//w.Remove(audiobarNowPlayingBtn);
				
				// Hey! This should be a setting
			//	lessPos = 160;
				
				//if(lessPos > 2)
					thumbImg->SetVisible(true);
				w.SetPosition(x-lessPos, y);
			} else
				w.SetPosition(x, y);

			} // !artMode

			if(WiiSettings.inactivityShutdown > 0 && 
				!(wiiAudioOnly() && !wiiIsPaused()) &&
				diff_sec(ssTimer, gettime()) > (u32)(WiiSettings.inactivityShutdown*3600))
			{
				ExitRequested = true;
				ShutdownRequested = true;
			}
		}
done:
		ssStage = "ending (waiting for the cover thread)";
		PanelLock();
		ssStage = "ending";
		SuspendGui();
		w.Remove(audiobarNowPlayingBtn);
		w.Remove(audiobar); // (it has no place here)

		//artwork
		w.Remove(thumbImg);
		if(artMode) {
			w.Remove(artSaver);
			artSaver->Stop();
			w.SetPosition(savedX, savedY);
		}

		// To fix cover art appearing in the credits screen, exit immediately.
		if(creditsThreadHalt == 0)
			creditsThreadHalt = 1;
		if(!pvLook) // (the Pandora pages have pictures of their own)
			oldWindow->Append(thumbImg);
		thumbImg->SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
		thumbImg->SetPosition(-UI_MARGIN, UI_LIST_Y);
		dontdim = false;
		foundArt = false; // doing this in the loop doesn't work right.
		
		//For video tab ss (banner shift)
		ssFirst = true;
		changeDirection = true;
		lessPos = 0;
		bannerSSactive = false;
		ssIsActive = false;
		if(menuCurrent == MENU_BROWSE_VIDEOS && WiiSettings.bannerLimit != 0) {
			thumbImg->SetVisible(false);
		}
		if(!audiobarNowPlayingBtn->IsVisible())
			audiobarNowPlayingBtn->SetVisible(true);

		if(WiiSettings.screensaverArt >= ART_FULL) {
			ThumbFit();
			
			if(!audiobarNowPlayingBtn->IsVisible() && wiiAudioOnly())
				audiobarNowPlayingBtn->SetVisible(true);
		}

		// Fixes volume bar covered by artwork.
		if(pvLook)
			; // (the audio bar has stayed where it was)
		else if(menuCurrent == MENU_BROWSE_MUSIC || (menuCurrent == MENU_BROWSE_ONLINEMEDIA &&
				audiobarNowPlayingBtn->IsVisible() && wiiAudioOnly())) {
			if(creditsThreadHalt != 0)
				oldWindow->Append(audiobar);
		}

		// Check layer order, dolphin fails disconnecting remote in real-time.
		//ShowAudioVolumeLevelBar();

		//dynamic themes
		if(isDynamic) {
			sprintf(curTheme, "%s", "dynamic");
			ChangeTheme();
		}

		if(WiiSettings.screenDim == 1)
			*HW_VIDIM &= ~1 << 7;

		for(int i=1; i < 4; i++)
			audiobarNowPlaying[i]->SetMaxWidth(UI_COVER);

		audiobar->Append(audiobarNowPlayingBtn);
		audiobarNowPlayingBtn->SetPosition(NOWPLAYING_X, pvLook ? 2000 : NOWPLAYING_Y); // (Pandora pages: out of sight)
		audiobarNowPlaying[0]->SetColor(UI_TEXT_SOFT); // back to the menu's dark text
		for(int i=1; i < 4; i++)
			audiobarNowPlaying[i]->SetColor(i == 1 ? UI_TEXT : UI_TEXT_SOFT);
		mainWindow = oldWindow;
		ssArtUp = false;
		ResumeGui();
		ssStage = "idle";
		PanelUnlock();
		StreamLogNote("screensaver off");
		// tim68: no way out of the thread here. StopGuiThreads waits for it to be suspended (at the top of this
		// loop) and then lets it end; when WiiMC was closed with the screensaver up it ended here, and that
		// wait never did (Jan 1, 1:06 am: settings not saved, the exit watchdog had to end WiiMC).
	}
	return NULL;
}

//for debug
//int test_if_work = 0;

extern "C" {
extern unsigned int *xfb[2];
extern u8 whichfb;
extern bool flip_pending;
}

// Prevent hang if loading a file.
static bool isLoadingFile = false;

static void ResumeScreensaverThread()
{
	if(screensaverthread == LWP_THREAD_NULL || guiShutdown)
		return;
	//else if(menuCurrent > MENU_BROWSE_ONLINEMEDIA)
	//	return;
	else if(isLoadingFile)
		return;

	// quick fade for ss
	if(screensaverThreadHalt) {
		if(vmode->fbWidth != 720) { // (this fade draws one 640 picture: not on the 720 screen)
			for(int i = 0; i <= 255; i += 25)
			{
				mainWindow->Draw();
				Menu_DrawRectangle(0,0,screenwidth,screenheight,(GXColor){0, 0, 0, i},1);
				Menu_Render();
			}
			for(int j=0;j < 2;++j)
				VIDEO_ClearFrameBuffer (vmode, xfb[j], COLOR_BLACK);
		}
		// tim52: the three lines below were skipped along with the fade on the 720 screen
		// (tim49 to tim51), so on a wide screen the screensaver never counted as showing:
		// the pointer was drawn over it, and one started with the 1 button was treated
		// as an automatic one (moving the remote ended it).
		// Solution for screensaverThreadHalt not always being accurate.
		ssIsActive = true;
		// Avoid undefined behavior by forcing setting off.
		if(!WiiSettings.screensaverArt)
			WiiSettings.bannerLimit = 0;
	}

	screensaverThreadHalt = 0;
	LWP_ResumeThread(screensaverthread);
}

static bool videoPaused;

extern "C" void DoMPlayerGuiDraw()
{
	if(menuMode != 1)
		return;

	mainWindow->Draw();
//	mainWindow->DrawTooltip();

	if(userInput[0].wpad->ir.valid)
		Menu_DrawImg(userInput[0].wpad->ir.x-48, userInput[0].wpad->ir.y-48,
			96, 96, pointer[0]->GetImage(), userInput[0].wpad->ir.angle, 1, 1, 255, GX_TF_RGBA8);

	DoRumble(0);
	mainWindow->Update(&userInput[3]);
	mainWindow->Update(&userInput[2]);
	mainWindow->Update(&userInput[1]);
	mainWindow->Update(&userInput[0]);

	if(mainWindow->IsVisible() && wiiInDVDMenu())
	{
		mainWindow->SetVisible(false);
		mainWindow->SetState(STATE_DISABLED);
	}
	else if(!mainWindow->IsVisible() && !wiiInDVDMenu())
	{
		mainWindow->SetVisible(true);
		mainWindow->SetState(STATE_DEFAULT);
		HideVideoVolumeLevelBar();
		statusText->SetVisible(false);
	}

	if(videoPaused != wiiIsPaused())
	{
		videoPaused = !videoPaused;
		if(videoPaused)
		{
			videobarPauseImg->SetImage(actionbarPlay);
			videobarPauseTip->SetText("Play");
		}
		else
		{
			videobarPauseImg->SetImage(actionbarPause);
			videobarPauseTip->SetText("Pause");
		}
	}
}

static bool thumbLoad = false;
int banner_pic = 0;
char banner_path[1024] = { 0 };
extern char onlineBNR[];
extern char onlinePLS[];

//Try to avoid crash when loading files and suddenly starting the SS
//static bool isLoadingFile = false;

/****************************************************************************
 * GuiThread
 *
 * Primary GUI thread to allow GUI to respond to state changes, and draws GUI
 ***************************************************************************/
static void *GuiThread (void *arg)
{
	int i;
	ssTimer = 0;
	ssTimer_2 = 0;
	u32 bannerTimer = 16;
	if(CONF_GetAspectRatio() == CONF_ASPECT_16_9)
		bannerTimer = 14;

	while(1)
	{
		if(guiHalt == 1)
			LWP_SuspendThread(guithread);

		if(guiHalt == 2)
			break;
		guiTick = gettime();

		//Tiled rendering might be out of the question pero que tal para el screensaver??
		//if(!screensaverThreadHalt) {
		//if(ssIsActive && menuCurrent == MENU_BROWSE_VIDEOS) { //works well to avoid rare crash in music tab.
		// tim49: on a wide screen the whole interface is drawn 720 pixels across, in two
		// halves, and sent to the TV as it is (it used to be the screensaver only). A unit
		// of the layout is 27/32 of a pixel there (video.h), and nothing is stretched on
		// the way out. A 4:3 screen keeps the single 640-pixel picture below.
		if(CONF_GetAspectRatio() == CONF_ASPECT_16_9) {
		Menu_FrameStart();
		if(vmode->fbWidth == 640) {
			vmode->fbWidth = 720;
			vmode->viWidth = 720;
			for(int j=0;j < 2;++j)
				VIDEO_ClearFrameBuffer (vmode, xfb[j], COLOR_BLACK);
			GX_SetViewport(1.0f/24.0f,1.0f/24.0f,vmode->fbWidth,vmode->efbHeight,0,1);
			f32 yscale = GX_GetYScaleFactor(vmode->efbHeight,vmode->xfbHeight);
			u32 xfbHeight = GX_SetDispCopyYScale(yscale);
			GX_SetScissor(0,0,vmode->fbWidth,vmode->efbHeight);
			GX_SetDispCopySrc(0,0,vmode->fbWidth,vmode->efbHeight);
			//GX_SetDispCopySrc(0, 0, ((640) + 15) & ~15, vmode->efbHeight);
			GX_SetDispCopyDst(vmode->fbWidth,xfbHeight);
			GX_SetFieldMode(GX_DISABLE,((vmode->viHeight==2*vmode->xfbHeight)?GX_ENABLE:GX_DISABLE));
			GX_Flush();
			SetVIscale();
		}
		UpdatePads();
		DoRumble(0); // this path never switched the rumble off: it could run until the screensaver ended
		mainWindow->Update(&userInput[3]);
		mainWindow->Update(&userInput[2]);
		mainWindow->Update(&userInput[1]);
		mainWindow->Update(&userInput[0]);
		
		GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
		GX_SetColorUpdate(GX_TRUE);
		GX_DrawDone();
		if (flip_pending) {
			VIDEO_SetNextFramebuffer(xfb[whichfb]);
			VIDEO_Flush();
			whichfb ^= 1;
			flip_pending = false;
			VIDEO_WaitVSync();
		}
		int half_ht = vmode->efbHeight; // >> 2 causes trouble, but let's not do height.
		// The two halves: screen columns 0-367 and 352-719. The graphics chip's own
		// canvas is 640 across, so for the second half it is moved to start at column
		// 352 of the screen. tim52: these are again the numbers the video player uses
		// for its own two halves (gx_supp.c), which have run on the Wii for years; the
		// 16 columns in the middle are drawn in both halves and the second copy wins.
		// (tim49 to tim51 used halves that did not overlap. The reason given then, that
		// the old ones were 8 pixels out, was a misreading: the Wii rounds the address
		// of a copy down to 32 bytes, so "column 360" was always column 352.)
		static const int tileAt[2] = { 0, 352 }, tileW[2] = { 368, 368 }, tileSc[2] = { 368, 376 }, tileBox[2] = { 0, 352 };
		for (int x = 0; x < 2; x++)
		{
			drawPass = x; // animations and scrolling text move on in the first half only

			GX_SetScissor(tileAt[x], 0, tileSc[x], half_ht);
			GX_SetScissorBoxOffset(tileBox[x], 0);
			GX_SetDispCopySrc(tileAt[x] - tileBox[x], 0, tileW[x], half_ht);

			//! render everything
			mainWindow->Draw();
			DrawVolumeOverlay();

			if(mainWindow->GetState() != STATE_DISABLED)
				mainWindow->DrawTooltip();

			if(userInput[0].wpad->ir.valid && !ssIsActive)
				Menu_DrawImg(userInput[0].wpad->ir.x-48, userInput[0].wpad->ir.y-48,
					96, 96, pointer[0]->GetImage(), userInput[0].wpad->ir.angle, 1, 1, 255, GX_TF_RGBA8);

		if(x == 0 && mainWindow->GetState() != STATE_DISABLED) // (once a frame, not once for each half)
		{
			if((menuCurrent == MENU_BROWSE_MUSIC || (menuCurrent == MENU_BROWSE_ONLINEMEDIA
					&& audiobarNowPlayingBtn->IsVisible() && wiiAudioOnly()))
				&& (userInput[0].wpad->btns_d & WPAD_BUTTON_1) && screensaverThreadHalt != 0)
			{
				// Screensaver button: starts at once (tim42; it used to wait for the release)
				ssStartNow = true;
			}
			else if(userInput[0].wpad->btns_d & (WPAD_BUTTON_1 | WPAD_CLASSIC_BUTTON_X) ||
				userInput[0].pad.btns_d & PAD_TRIGGER_R || userInput[0].cpad.data.down & CTR_BUTTON_R)
			{
				int newMenu = menuCurrent + 1;
				if(newMenu == MENU_DVD && WiiSettings.dvdDisabled)
					newMenu++;
				if(newMenu > MENU_SETTINGS)
					newMenu = MENU_BROWSE_VIDEOS;
				
				// GC controller can crash if screensaver is active.
				if(screensaverThreadHalt != 0)
					ChangeMenu(newMenu);
			}
			else if(pvLook && (userInput[0].wpad->btns_d & WPAD_BUTTON_2))
				; // tim63: channel shuffle on the Pandora pages (MenuPandora)
			else if(userInput[0].wpad->btns_d & (WPAD_BUTTON_2 | WPAD_CLASSIC_BUTTON_Y) ||
					userInput[0].pad.btns_d & PAD_TRIGGER_L || userInput[0].cpad.data.down & CTR_BUTTON_L)
			{
				int newMenu = (menuCurrent == MENU_HOME) ? MENU_SETTINGS : menuCurrent - 1;
				if(newMenu == MENU_DVD && WiiSettings.dvdDisabled)
					newMenu--;
				if(newMenu < MENU_BROWSE_VIDEOS)
					newMenu = MENU_SETTINGS;
				
				// GC controller can crash if screensaver is active.
				if(screensaverThreadHalt != 0)
					ChangeMenu(newMenu);
			}
		}

			u32 xfb_offset = tileAt[x] * VI_DISPLAY_PIX_SZ;
			GX_CopyDisp((void *)((u32)xfb[whichfb] + xfb_offset), GX_TRUE);
		}
		drawPass = 0;
		Menu_FrameDone();
		if(menusFirstNote) // yt11
		{
			menusFirstNote = false;
			StreamLogNote("menus: first picture drawn");
			StreamLogMemory("menus back");
		}
		//VIDEO_SetNextFramebuffer(xfb[whichfb]);
		//VIDEO_Flush();
	}
	else
	{
		//Switch back if needed
		if(vmode->fbWidth == 720) {
			vmode->fbWidth = 640;
		//	vmode->viWidth = Settings.viWidth;
			GX_SetScissorBoxOffset(0, 0);
			GX_SetViewport(1.0f/24.0f,1.0f/24.0f,vmode->fbWidth,vmode->efbHeight,0,1);
			f32 yscale = GX_GetYScaleFactor(vmode->efbHeight,vmode->xfbHeight);
			u32 xfbHeight = GX_SetDispCopyYScale(yscale);
			GX_SetScissor(0,0,vmode->fbWidth,vmode->efbHeight);
			GX_SetDispCopySrc(0,0,vmode->fbWidth,vmode->efbHeight);
			//GX_SetDispCopySrc(0, 0, ((640) + 15) & ~15, vmode->efbHeight);
			GX_SetDispCopyDst(vmode->fbWidth,xfbHeight);
			GX_SetFieldMode(GX_DISABLE,((vmode->viHeight==2*vmode->xfbHeight)?GX_ENABLE:GX_DISABLE));
			GX_Flush();
			if(WiiSettings.viWidth == 1)
				SetVIscale();
			else
				SetVIscaleback();
		}
		
		UpdatePads();
		mainWindow->Draw();
		DrawVolumeOverlay();

		if (mainWindow->GetState() != STATE_DISABLED)
			mainWindow->DrawTooltip();

		if(userInput[0].wpad->ir.valid && !ssIsActive)
			Menu_DrawImg(userInput[0].wpad->ir.x-48, userInput[0].wpad->ir.y-48,
				96, 96, pointer[0]->GetImage(), userInput[0].wpad->ir.angle, 1, 1, 255, GX_TF_RGBA8);
		
		DoRumble(0);
		mainWindow->Update(&userInput[3]);
		mainWindow->Update(&userInput[2]);
		mainWindow->Update(&userInput[1]);
		mainWindow->Update(&userInput[0]);

		if(mainWindow->GetState() != STATE_DISABLED)
		{
			if((menuCurrent == MENU_BROWSE_MUSIC || (menuCurrent == MENU_BROWSE_ONLINEMEDIA
					&& audiobarNowPlayingBtn->IsVisible() && wiiAudioOnly()))
				&& (userInput[0].wpad->btns_d & WPAD_BUTTON_1) && screensaverThreadHalt != 0)
			{
				// Screensaver button: starts at once (tim42; it used to wait for the release)
				ssStartNow = true;
			}
			else if(userInput[0].wpad->btns_d & (WPAD_BUTTON_1 | WPAD_CLASSIC_BUTTON_X) ||
					userInput[0].pad.btns_d & PAD_TRIGGER_R || userInput[0].cpad.data.down & CTR_BUTTON_R)
			{
				int newMenu = menuCurrent + 1;
				if(newMenu == MENU_DVD && WiiSettings.dvdDisabled)
					newMenu++;
				if(newMenu > MENU_SETTINGS)
					newMenu = MENU_BROWSE_VIDEOS;
				
				// GC controller can crash if screensaver is active.
				if(screensaverThreadHalt != 0)
					ChangeMenu(newMenu);
			}
			else if(pvLook && (userInput[0].wpad->btns_d & WPAD_BUTTON_2))
				; // tim63: channel shuffle on the Pandora pages (MenuPandora)
			else if(userInput[0].wpad->btns_d & (WPAD_BUTTON_2 | WPAD_CLASSIC_BUTTON_Y) ||
					userInput[0].pad.btns_d & PAD_TRIGGER_L || userInput[0].cpad.data.down & CTR_BUTTON_L)
			{
				int newMenu = (menuCurrent == MENU_HOME) ? MENU_SETTINGS : menuCurrent - 1;
				if(newMenu == MENU_DVD && WiiSettings.dvdDisabled)
					newMenu--;
				if(newMenu < MENU_BROWSE_VIDEOS)
					newMenu = MENU_SETTINGS;
				
				// GC controller can crash if screensaver is active.
				if(screensaverThreadHalt != 0)
					ChangeMenu(newMenu);
			}
		}
		//! render to screen
		Menu_Render();
	}

		//banner ss
		if(ssTimer_2 == 0)
			ssTimer_2 = gettime();

		if((ssFirst && !screensaverThreadHalt && menuCurrent == MENU_BROWSE_VIDEOS && WiiSettings.bannerLimit != 0) ||
		  (!screensaverThreadHalt && menuCurrent == MENU_BROWSE_VIDEOS && WiiSettings.bannerLimit != 0 &&
		     diff_sec(ssTimer_2, gettime()) > bannerTimer)) {
			//cnt_tes++;
			//printf("disIs: %d", cnt_tes);

			//fade-out effect
			for(i = ssFirst ? 255 : 0; i <= 255; i += 15)
			{
				//Avoid the distortion caused in 4:3 mode, the extra resolution
				//isn't useful if the texture has to be scaled.
				
				//don't bother triggering the first fade
				if(ssFirst) {
					doneSafe = true;
					break;
				}
				
				if(CONF_GetAspectRatio() != CONF_ASPECT_16_9) {
					for(i = ssFirst ? 255 : 0; i <= 255; i += 15)
					{
						doneSafe = false;
						mainWindow->Draw();
						Menu_DrawRectangle(0,0,screenwidth,screenheight,(GXColor){0, 0, 0, i},1);
						Menu_Render();
					}
					doneSafe = true;
					break;
				}
				
				GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
				GX_SetColorUpdate(GX_TRUE);
				GX_DrawDone();
				if (flip_pending) {
					VIDEO_SetNextFramebuffer(xfb[whichfb]);
					VIDEO_Flush();
					whichfb ^= 1;
					flip_pending = false;
					VIDEO_WaitVSync();
				}
				
				int half_ht = vmode->efbHeight; // >> 2 causes trouble, but let's not do height.
				int half_wh = vmode->fbWidth / 2;
				bool pad_wh = (half_wh / 8) % 2;
				int corr_wh = half_wh + (8 * pad_wh);
				int y = 0;
				for (int x = 0; x < 2; x++)
				{
					int hor_offset = (half_wh - (8 * pad_wh)) * x;

					GX_SetScissor(hor_offset, half_ht * y, corr_wh + ((8 * pad_wh) * x), half_ht);
					GX_SetScissorBoxOffset(hor_offset, half_ht * y);
					GX_SetDispCopySrc(0, 0, corr_wh, half_ht);

					doneSafe = false;
					mainWindow->Draw();
					Menu_DrawRectangle(0,0,screenwidth,screenheight,(GXColor){0, 0, 0, i},1);

					u32 xfb_offset = (((vmode->fbWidth * VI_DISPLAY_PIX_SZ) * (vmode->xfbHeight / 2)) * y) + ((half_wh * VI_DISPLAY_PIX_SZ) * x);
					GX_CopyDisp((void *)((u32)xfb[whichfb] + xfb_offset), GX_TRUE);
				}
			}
			doneSafe = true;
			
			//old fade-out effect
		/*	for(i = ssFirst ? 255 : 0; i <= 255; i += 15)
			{
				doneSafe = false;
				mainWindow->Draw();
				Menu_DrawRectangle(0,0,screenwidth,screenheight,(GXColor){0, 0, 0, i},1);
				Menu_Render();
			}
			doneSafe = true; */
			// Avoid burn-in reduction to work in video tab ss.
			dontdim = true;
			
			ssFirst = false;
			thumbLoad = true;
			banner_pic = 1;
			bannerSSactive = true;
			// account for drift
			if(changeDirection)
				lessPos = 0;
			changeDirection ^= 1;
			
			thumbImg->SetVisible(false);
			ssTimer_2 = 0;
		}

		if(ssManual && !ssIsActive)
			ssManual = false;

		if(ssStartNow)
		{
			// tim42 (Tim: "pressing 1 while it is still being held turns on the screensaver and
			// moving the Wiimote wouldn't interrupt that for several seconds"): it starts at once,
			// with 1 still held (it used to wait for the release). If a song is still loading it
			// starts as soon as the song is in, for up to 10 s (the press used to be lost then).
			static u64 askedAt = 0;
			if(!askedAt)
				askedAt = gettime();
			if(slideshow || screensaverThreadHalt == 0 || diff_sec(askedAt, gettime()) >= 10)
			{
				ssStartNow = false; // (already up, or it could not start)
				askedAt = 0;
			}
			else if(!isLoadingFile)
			{
				ssStartNow = false;
				askedAt = 0;
				ssManual = true;
				ssManualAt = gettime();
				ResumeScreensaverThread();
			}
		}
		else if(ssManual)
		{
			// started with the 1 button: only a button press ends it, not moving the remote; and
			// for its first 5 s nothing does, while the remote is being put down (tim42)
			if(diff_msec(ssManualAt, gettime()) >= 5000 &&
				(userInput[0].wpad->btns_d || (userInput[0].pad.btns_d > 0 && userInput[0].pad.btns_d != 0x1000) ||
				userInput[0].cpad.data.down > 0))
			{
				ssManual = false;
				screensaverThreadHalt = 1;
			}
		}
		else if(userInput[0].wpad->data_present > 0 || (userInput[0].pad.btns_d > 0 &&
											userInput[0].pad.btns_d != 0x1000) ||
											userInput[0].pad.stickX < -36 ||
											userInput[0].pad.stickY < -36 ||
											userInput[0].pad.stickX > 36 ||
											userInput[0].pad.stickY > 36 ||
											//3DS Controller
											userInput[0].cpad.data.down > 0)
		{
			if(ssTimer != 0)
			{
				ssTimer = 0;
				screensaverThreadHalt = 1;
			}
		}
		else if(!slideshow)
		{
			if(ssTimer == 0)
				ssTimer = gettime();

			if(diff_sec(ssTimer, gettime()) > (u32)(WiiSettings.screensaverDelay-60)) //-50 for quick test
				ResumeScreensaverThread();
			if(WiiSettings.screenDim == 1 && !dontdim) {
				if(diff_sec(ssTimer, gettime()) > (u32)(WiiSettings.screensaverDelay-60+4)) {
					*HW_VIDIM |= 1 << 7; // Enable dimming
					//*HW_VIDIM |= 1 << 5; //luma = 2
					*HW_VIDIM |= 1 << 4;
					//*HW_VIDIM |= 1 << 3;
					//*HW_VIDIM |= 1 << 2; //chroma = 2
					*HW_VIDIM |= 1 << 1;
					//*HW_VIDIM |= 1 << 0;
				}
			}
		}
		
		// Hack to reconnect radio streams
		if(waitReload && reloadTimer == 0)
			reloadTimer = gettime();
		if(waitReload && loadedFile[0] != 0 && diff_sec(reloadTimer, gettime()) > 72) {
			waitReload = 0;
			reloadTimer = 0;
			
			//if(add_time != 0)
			//	++test_if_work;
			
			//60 doesn't work...
			//65...doesn't work...
			//68...doesn't work...
			//69...works
			//99 secs works but can be better
			
			//LoadNewFile();
			//it keeps crashing but works sometimes.

			//if()
			//	wiiLoadFile("http://shirayuki.org:9200/", NULL);
			//else
			getMESS = 0;
			// Tim's build: this rule reconnects a radio station 72 s after its stream ran dry.
			// A Pandora song is a file, not a station: loading it again would start it over.
			if(PandoraIsSong(loadedFile))
				StreamLogNote("radio reconnect rule came due during a Pandora song: left alone");
			else
			{
				StreamLogNote("reconnecting the stream (72 s after the player stopped waiting for data)");
				wiiLoadFile(loadedFile, NULL);
			}
		}

		VolumeSliderTimeout();
		CheckSleepTimer();
		StreamLogPoll(); // once a second: how is the internet stream doing (streamlog.txt)

		// yt13: Home leaves a video; pressed twice, because the picture takes a moment to change, it
		// also closed WiiMC. So not in the first 2 s after a video.
		if(menusSince && diff_msec(menusSince, gettime()) >= 2000)
			menusSince = 0;
		if(menusSince)
			;
		else if(userInput[0].wpad->btns_d & (WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME) ||
				userInput[0].pad.btns_d & PAD_BUTTON_START || userInput[0].cpad.data.down & CTR_BUTTON_START)
			ExitRequested = true; // exit program
			//ResumeScreensaverThread(); // for quicker testing

		if(ExitRequested)
		{
			// Tim's build: start the exit watchdog first, so nothing below (or a menu
			// that is busy waiting) can leave the app stuck behind a black screen
			ActivateExitThread();
			DisableRumble(); // tim68: nothing below would switch off a motor that is running
			StreamLogNote("closing WiiMC: asked for%s", YouTubePlaying() ? " (a YouTube video is open)" : ""); // yt10
			if(NetworkStarting() >= 0) // tim61
				StreamLogNote("closing WiiMC while the Wii's network is still starting (%d s)", NetworkStarting());

			if(screensaverThreadHalt && vmode->fbWidth == 720) {
				// tim49: no fade on the 720 screen (this one draws a single 640 picture)
			} else if(screensaverThreadHalt) {
				for(i = 0; i <= 255; i += 15)
				{
					mainWindow->Draw();
					Menu_DrawRectangle(0,0,screenwidth,screenheight,(GXColor){0, 0, 0, i},1);
					Menu_Render();
				}
			} else {
				for(i = 0; i <= 255; i += 15)
				{
					GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
					GX_SetColorUpdate(GX_TRUE);
					GX_DrawDone();
					if (flip_pending) {
						VIDEO_SetNextFramebuffer(xfb[whichfb]);
						VIDEO_Flush();
						whichfb ^= 1;
						flip_pending = false;
						VIDEO_WaitVSync();
					}
					int half_ht = vmode->efbHeight; // >> 2 causes trouble, but let's not do height.
					int half_wh = vmode->fbWidth / 2;
					bool pad_wh = (half_wh / 8) % 2;
					int corr_wh = half_wh + (8 * pad_wh);
					int y = 0;
					for (int x = 0; x < 2; x++)
					{
						int hor_offset = (half_wh - (8 * pad_wh)) * x;
						GX_SetScissor(hor_offset, half_ht * y, corr_wh + ((8 * pad_wh) * x), half_ht);
						GX_SetScissorBoxOffset(hor_offset, half_ht * y);
						GX_SetDispCopySrc(0, 0, corr_wh, half_ht);

						mainWindow->Draw();
						Menu_DrawRectangle(0,0,screenwidth,screenheight,(GXColor){0, 0, 0, i},1);
						u32 xfb_offset = (((vmode->fbWidth * VI_DISPLAY_PIX_SZ) * (vmode->xfbHeight / 2)) * y) + ((half_wh * VI_DISPLAY_PIX_SZ) * x);
						GX_CopyDisp((void *)((u32)xfb[whichfb] + xfb_offset), GX_TRUE);
					}
				}
			}
			// Turn off dimming on exit
			if(WiiSettings.screenDim == 1)
				*HW_VIDIM &= ~1 << 7;
			// Clean fallback server
			if(hide_onlinemediafolder)
				WiiSettings.onlinemediaFolder[0] = 0;
			
			// Update message board time
			Playlog_Exit();
			
			guiShutdown = true;
			guiHalt = 1;
			ActivateExitThread();
			SaveFolder();
		}
		usleep(THREAD_SLEEP);
	}
	return NULL;
}

extern "C" void ShutdownGui()
{
	if(menuMode == 1) // prevent MPlayer from shutting down OSD
		return;

	guiShutdown = true;
	CancelAction();
	SuspendGui();

	while(menuMode != 1)
		usleep(100); // wait for GUI mode to switch

	// tim52: the interface's threads have ended. Give the video player the screen it
	// expects, one 640-pixel picture (since tim49 the wide interface leaves it 720 across
	// and set up for its second half, which the player does not undo)
	ResetVideo_Player();
}

static void ResetText()
{
	LoadLanguage();

	videobar->ResetText();
	audiobar->ResetText();

	if(mainWindow)
		mainWindow->ResetText();
}

static int currentFont = FONT_DEFAULT;
static u8 *ext_font_ttf = NULL;

void ChangeLanguage()
{
	char error[128] = {0};

	if(WiiSettings.language < 7 || WiiSettings.language == LANG_KOREAN)
	{
		char filepath[MAXPATHLEN];
		int newFont = 0;

		switch(WiiSettings.language)
		{
			case LANG_KOREAN:
				if(currentFont == FONT_KOREAN) return;
				sprintf(filepath, "%s/ko.ttf", appPath);
				newFont = FONT_KOREAN;
				break;
		#if 0
			case LANG_JAPANESE:
				if(currentFont == FONT_JAPANESE) return;
				sprintf(filepath, "%s/jp.ttf", appPath);
				newFont = FONT_JAPANESE;
				break;
		#endif
			case LANG_ENGLISH:
			case LANG_SPANISH:
			//case LANG_FRENCH:
				//if(currentFont == FONT_GENERIC) return;
				sprintf(filepath, "%s/def.ttf", appPath);
				newFont = FONT_GENERIC;
				break;
		}

		// try to load font
restart:
		FILE *file = fopen (filepath, "rb");

		if(file)
		{
			fseeko(file,0,SEEK_END);
			u32 loadSize = ftello(file);

			if(loadSize == 0)
			{
				if(remove(filepath) == 0)
				{
					goto restart;
				}
				else
				{
					ErrorPrompt("Error opening font file!");
					goto error;
				}
			}

			if(ext_font_ttf)
			{
				SuspendGui();
				mem2_free(ext_font_ttf, MEM2_EXTFONT);
				ext_font_ttf = NULL;
			}

			if(AddMem2Area(loadSize+1024,MEM2_EXTFONT))
			{
				ext_font_ttf = (u8 *)mem2_memalign(32, loadSize, MEM2_EXTFONT); // can be a problem we have to see how to manage it
				if(ext_font_ttf)
				{
					fseeko(file,0,SEEK_SET);
					fread (ext_font_ttf, 1, loadSize, file);
				}
			}
			fclose(file);

			if(ext_font_ttf)
			{
				SuspendGui();
				DeinitFreeType();

				currentFont = newFont;
				if(InitFreeType(ext_font_ttf, loadSize))
				{
					ResetText();
					ResumeGui();
					return;
				}
				else
				{
					sprintf(error, "Could not change language. The font file is corrupted!");
				}
			}
			else
			{
				sprintf(error, "Could not change language. Not enough memory!");
			}
		}
error:
		WiiSettings.language = WiiSettings.language;
		if(WiiSettings.language == LANG_KOREAN || WiiSettings.language == LANG_JAPANESE)
			WiiSettings.language = LANG_ENGLISH;
	}

	if(currentFont != FONT_DEFAULT)
	{
		SuspendGui();
		DeinitFreeType();
		if(ext_font_ttf) mem2_free(ext_font_ttf, MEM2_EXTFONT);
		ext_font_ttf = NULL;
		InitFreeType((u8*)font_ttf, font_ttf_size);
		currentFont = FONT_DEFAULT;
		ResetText();
		ResumeGui();

		if(error[0] != 0)
			ErrorPrompt(error);
	}
	else
	{
		SuspendGui();
		ResetText();
		ResumeGui();
	}
}

void ChangeTheme()
{
	// Tim's build: one light look. The old colour themes swapped dark backgrounds in,
	// which the dark text of the new look cannot be read on, so they are switched off.
	return;

	if(curTheme[1] == 0)
		return;

	SuspendGui();
#if 1
	if(strcmp(curTheme, "random") == 0 || strcmp(curTheme, "dynamic") == 0)
	{
		int val = rand() % 4 + 1;
		if(isRepeat == val) {
			++val;
			if(val > 4)
				val -= 2;
			//printf("give me info: repeated");
		}
		
		isRepeat = val;
		switch(val) {
			case 1: sprintf(curTheme, "%s", "gray"); break;
			case 2: sprintf(curTheme, "%s", "red"); break;
			case 3: sprintf(curTheme, "%s", "green"); break;
			case 4: sprintf(curTheme, "%s", "blue"); break;
			//case 5: sprintf(curTheme, "%s", "blank"); break;
		}
	}
	
	if(strcmp(curTheme, "blue") == 0)
	{
		bg->SetImage(bg_blue_jpg, bg_blue_jpg_size);
		navDivider->SetImage(nav_divider_blue_png);
		btnBottom->SetImage(button_bottom_blue_png);
		btnBottomOver->SetImage(button_bottom_over_blue_png);
		arrowRightSmall->SetImage(arrow_right_small_blue_png);
	}
	else if(strcmp(curTheme, "green") == 0)
	{
		bg->SetImage(bg_green_jpg, bg_green_jpg_size);
		navDivider->SetImage(nav_divider_green_png);
		btnBottom->SetImage(button_bottom_green_png);
		btnBottomOver->SetImage(button_bottom_over_green_png);
		arrowRightSmall->SetImage(arrow_right_small_green_png);
	}
	else if(strcmp(curTheme, "red") == 0)
	{
		bg->SetImage(bg_red_jpg, bg_red_jpg_size);
		navDivider->SetImage(nav_divider_red_png);
		btnBottom->SetImage(button_bottom_red_png);
		btnBottomOver->SetImage(button_bottom_over_red_png);
		arrowRightSmall->SetImage(arrow_right_small_red_png);
	}
	else if(strcmp(curTheme, "gray") == 0) //for dynamic option
	{
		bg->SetImage(bg_jpg, bg_jpg_size);
		navDivider->SetImage(nav_divider_png);
		btnBottom->SetImage(button_bottom_png);
		btnBottomOver->SetImage(button_bottom_over_png);
		arrowRightSmall->SetImage(arrow_right_small_png);
	}
	else if(strcmp(curTheme, "blank") == 0)
	{
		bgImg->SetAlpha(0);
	}
#endif
	ResumeGui();
}

/****************************************************************************
 * WindowPrompt
 *
 * Displays a prompt window to user, with information, an error message, or
 * presenting a user with a choice
 ***************************************************************************/
int
WindowPrompt(const char *title, wchar_t *msg, const char *btn1Label, const char *btn2Label)
{
	if(!mainWindow || ExitRequested)
		return 0;

	int choice = -1;

	GuiWindow promptWindow(556,244);
	promptWindow.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	promptWindow.SetPosition(0, -10);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	GuiImageData dialogBox(dialogue_box_png);
	GuiImage dialogBoxImg(&dialogBox);
	dialogBoxImg.SetAlpha(220);

	GuiText titleTxt(title, 28, UI_TEXT);
	titleTxt.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	titleTxt.SetPosition(0,18);
	GuiText msgTxt(NULL, 20, UI_TEXT);
	msgTxt.SetWText(msg);
	msgTxt.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	msgTxt.SetPosition(0,-20);
	msgTxt.SetWrap(true, 430);

	GuiText btn1Txt(btn1Label, 20, UI_TEXT);
	GuiImage btn1Img(&btnOutline);
	GuiImage btn1ImgOver(&btnOutlineOver);
	GuiButton btn1(btnOutline.GetWidth(), btnOutline.GetHeight());

	if(btn2Label)
	{
		btn1.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
		btn1.SetPosition(20, -40);
	}
	else
	{
		btn1.SetAlignment(ALIGN_CENTRE, ALIGN_BOTTOM);
		btn1.SetPosition(0, -40);
	}

	btn1.SetLabel(&btn1Txt);
	btn1.SetImage(&btn1Img);
	btn1.SetImageOver(&btn1ImgOver);
	btn1.SetTrigger(trigA);
	btn1.SetSelectable(false);
	btn1.SetEffectGrow();

	GuiText btn2Txt(btn2Label, 20, UI_TEXT);
	GuiImage btn2Img(&btnOutline);
	GuiImage btn2ImgOver(&btnOutlineOver);
	GuiButton btn2(btnOutline.GetWidth(), btnOutline.GetHeight());
	btn2.SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM);
	btn2.SetPosition(-20, -40);
	btn2.SetLabel(&btn2Txt);
	btn2.SetImage(&btn2Img);
	btn2.SetImageOver(&btn2ImgOver);
	btn2.SetTrigger(trigA);
	btn2.SetSelectable(false);
	btn2.SetEffectGrow();

	promptWindow.Append(&dialogBoxImg);
	promptWindow.Append(&titleTxt);
	promptWindow.Append(&msgTxt);
	promptWindow.Append(&btn1);

	if(btn2Label)
		promptWindow.Append(&btn2);

	promptWindow.SetEffect(EFFECT_FADE, 50);
	CancelAction();

	bool isDisabled = mainWindow->Find(disabled);

	SuspendGui();
	mainWindow->SetState(STATE_DISABLED);
	if(!isDisabled)
		mainWindow->Append(disabled);
	mainWindow->Append(&promptWindow);
	ResumeGui();

	while(choice == -1)
	{
		usleep(THREAD_SLEEP);

		if(btn1.GetState() == STATE_CLICKED || userInput[0].pad.btns_d == PAD_BUTTON_A ||
				userInput[0].cpad.data.down == CTR_BUTTON_A)
			choice = 1;
		else if(btn2.GetState() == STATE_CLICKED || userInput[0].pad.btns_d == PAD_BUTTON_B ||
				userInput[0].cpad.data.down == CTR_BUTTON_B ||
				userInput[0].wpad->btns_d & WPAD_CLASSIC_BUTTON_B) // Because Wii U Pro Controller...
			choice = 0;

		if(guiShutdown)
			choice = 0;
	}

	promptWindow.SetEffect(EFFECT_FADE, -50);
	while(promptWindow.GetEffect() > 0 && !guiShutdown) usleep(THREAD_SLEEP);
	SuspendGui();
	mainWindow->Remove(&promptWindow);
	if(!isDisabled)
		mainWindow->Remove(disabled);
	mainWindow->SetState(STATE_DEFAULT);
	ResumeGui();
	return choice;
}

int WindowPrompt(const char *title, const char *msg, const char *btn1Label, const char *btn2Label)
{
	wchar_t *tempmsg = charToWideChar(gettext(msg));
	int res = WindowPrompt(title, tempmsg, btn1Label, btn2Label);
	delete[] tempmsg;
	return res;
}

/****************************************************************************
 * ProgressWindow
 *
 * Opens a window, which displays progress to the user. Can either display a
 * progress bar showing % completion, or a throbber that only shows that an
 * action is in progress.
 ***************************************************************************/
static int progsleep = 0;
static UpdateCallback progressCancelCallback = NULL;

static void
ProgressWindow(char *title, char *msg)
{
	GuiWindow promptWindow(556,244);
	promptWindow.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	promptWindow.SetPosition(0, -10);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	GuiImageData dialogBox(dialogue_box_png);
	GuiImage dialogBoxImg(&dialogBox);
	dialogBoxImg.SetAlpha(220);
	
	int baroffset = 556/2 - progressEmpty->GetWidth()/2;
	int bary = progressCancelCallback ? 10 : 40; // (yt1: room for the button)

	GuiImage progressEmptyImg(progressEmpty);
	progressEmptyImg.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	progressEmptyImg.SetPosition(baroffset, bary);
	
	GuiImage progressLeftImg(progressLeft);
	progressLeftImg.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	progressLeftImg.SetPosition(baroffset, bary);
	progressLeftImg.SetVisible(false);
	
	GuiImage progressMidImg(progressMid);
	progressMidImg.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	progressMidImg.SetPosition(baroffset+8, bary);
	progressMidImg.SetTile(0);

	GuiImage progressLineImg(progressLine);
	progressLineImg.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	progressLineImg.SetPosition(baroffset+8, bary);
	progressLineImg.SetVisible(false);

	GuiImage progressRightImg(progressRight);
	progressRightImg.SetAlignment(ALIGN_RIGHT, ALIGN_MIDDLE);
	progressRightImg.SetPosition(-baroffset, bary);
	progressRightImg.SetVisible(false);

	GuiImage throbberImg(throbber[0]);
	throbberImg.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	throbberImg.SetPosition(0, 40);

	GuiText titleTxt(title, 28, UI_TEXT);
	titleTxt.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	titleTxt.SetPosition(0,18);
	GuiText msgTxt(msg, 20, UI_TEXT);
	msgTxt.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	msgTxt.SetPosition(0, 80);

	GuiText cancelBtnTxt("Cancel", 20, UI_TEXT);
	GuiImage cancelBtnImg(&btnOutline);
	GuiImage cancelBtnImgOver(&btnOutlineOver);
	GuiButton cancelBtn(btnOutline.GetWidth(), btnOutline.GetHeight());

	cancelBtn.SetAlignment(ALIGN_CENTRE, ALIGN_BOTTOM);
	cancelBtn.SetPosition(0, -20);
	cancelBtn.SetLabel(&cancelBtnTxt);
	cancelBtn.SetImage(&cancelBtnImg);
	cancelBtn.SetImageOver(&cancelBtnImgOver);
	cancelBtn.SetTrigger(trigA);
	cancelBtn.SetSelectable(false);
	cancelBtn.SetEffectGrow();
	cancelBtn.SetUpdateCallback(progressCancelCallback);
	
	promptWindow.Append(&dialogBoxImg);
	promptWindow.Append(&titleTxt);
	promptWindow.Append(&msgTxt);
	
	if(progressCancelCallback)
	{
		msgTxt.SetPosition(0, 60);
		throbberImg.SetPosition(0, 10);
		promptWindow.Append(&cancelBtn);
	}

	if(showProgress == 1)
	{
		promptWindow.Append(&progressEmptyImg);
		promptWindow.Append(&progressLeftImg);
		promptWindow.Append(&progressMidImg);
		promptWindow.Append(&progressLineImg);
		promptWindow.Append(&progressRightImg);
	}
	else
	{
		promptWindow.Append(&throbberImg);
	}
	
	// wait to see if progress flag changes soon
	progsleep = 400000;

	while(progsleep > 0)
	{
		if(!showProgress)
			break;
		usleep(THREAD_SLEEP);
		progsleep -= THREAD_SLEEP;
	}

	if(!showProgress || progressThreadHalt > 0)
		return;

	SuspendGui();
	int oldState = mainWindow->GetState();
	bool isDisabled = mainWindow->Find(disabled);
	mainWindow->SetState(STATE_DISABLED);
	if(!isDisabled)
		mainWindow->Append(disabled);
	mainWindow->Append(&promptWindow);
	ResumeGui();

	u32 count = 0;
	float done = 0;
	int tile = 0;
	int maxtile = (progressEmpty->GetWidth()-16)/4;

	while(showProgress && progressThreadHalt == 0)
	{
		progsleep = 20000;

		while(progsleep > 0)
		{
			if(!showProgress)
				break;
			usleep(THREAD_SLEEP);
			progsleep -= THREAD_SLEEP;
		}
		
		if(ssTimer != 0) //avoind the screensaver, it causes weird glitches
		{
			ssTimer = 0;
			screensaverThreadHalt = 1;
		}

		if(showProgress == 1)
		{
			done = progressDone/(float)progressTotal;

			if(done > 0.02)
			{
				progressLeftImg.SetVisible(true);
				tile = (maxtile+2)*(done-0.02);
				if(tile > maxtile) tile = maxtile;
				progressMidImg.SetTile(tile);
				progressLineImg.SetPosition(baroffset+8 + tile*4, bary);
				progressLineImg.SetVisible(true);
			}
			
			if(tile == maxtile)
			{
				progressLineImg.SetVisible(false);
				progressRightImg.SetVisible(true);
			}
		}
		else if(showProgress == 2)
		{
			// the next picture of the circle every 50 ms (this loop comes round every 20 ms):
			// one turn in 0.8 s, as before, in 16 steps where it was 8
			throbberImg.SetImage(throbber[(count * 2 / 5) % 16]);
			++count;
		}
	}

	SuspendGui();
	mainWindow->Remove(&promptWindow);
	if(!isDisabled)
		mainWindow->Remove(disabled);
	mainWindow->SetState(oldState);
	ResumeGui();
}

/****************************************************************************
 * tim57: the box for a Pandora station that is starting (startbox.cpp draws
 * it from the state of the start; here: showing it, and its Cancel button)
 ***************************************************************************/
static void StationCancelCallback(void *ptr)
{
	GuiButton *b = (GuiButton *)ptr;
	if(b->GetState() == STATE_CLICKED)
	{
		b->ResetState();
		PandoraStartCancel();
	}
}

static void StationStartWindow()
{
	GuiWindow promptWindow(STARTBOX_W, STARTBOX_H);
	promptWindow.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	promptWindow.SetPosition(0, -12);
	GuiStartBox box;

	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);
	GuiText cancelBtnTxt("Cancel", 18, UI_TEXT);
	GuiImage cancelBtnImg(&btnOutline);
	GuiImage cancelBtnImgOver(&btnOutlineOver);
	GuiButton cancelBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	cancelBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	cancelBtn.SetPosition(0, STARTBOX_BUTTON_Y);
	cancelBtn.SetLabel(&cancelBtnTxt);
	cancelBtn.SetImage(&cancelBtnImg);
	cancelBtn.SetImageOver(&cancelBtnImgOver);
	cancelBtn.SetTrigger(trigA);
	cancelBtn.SetSelectable(false);
	cancelBtn.SetEffectGrow();
	cancelBtn.SetUpdateCallback(StationCancelCallback);

	promptWindow.Append(&box);
	promptWindow.Append(&cancelBtn);

	// Not at once: a station with songs on the card is playing before a box could be read
	// (it waits 1.5 s for those; 0.4 s, as the other progress windows, for the rest)
	PandoraStartInfo si;
	PandoraStartStatus(&si);
	int progsleep = si.kept > 0 ? 1500000 : 400000;
	while(progsleep > 0)
	{
		if(showProgress != 3)
			break;
		usleep(THREAD_SLEEP);
		progsleep -= THREAD_SLEEP;
	}
	if(showProgress != 3 || progressThreadHalt > 0)
		return;

	SuspendGui();
	int oldState = mainWindow->GetState();
	bool isDisabled = mainWindow->Find(disabled);
	mainWindow->SetState(STATE_DISABLED);
	if(!isDisabled)
		mainWindow->Append(disabled);
	mainWindow->Append(&promptWindow);
	ResumeGui();

	while(showProgress == 3 && progressThreadHalt == 0)
	{
		usleep(20000);
		if(ssTimer != 0) // (as the other progress windows: no screensaver over it)
		{
			ssTimer = 0;
			screensaverThreadHalt = 1;
		}
		// no Cancel for a station that is about to play
		bool can = box.CanCancel();
		if(can != cancelBtn.IsVisible())
			cancelBtn.SetVisible(can);
	}

	SuspendGui();
	mainWindow->Remove(&promptWindow);
	if(!isDisabled)
		mainWindow->Remove(disabled);
	mainWindow->SetState(oldState);
	ResumeGui();
}

static void ShowStationStart()
{
	if(!mainWindow || ExitRequested || progressthread == LWP_THREAD_NULL || guiShutdown)
		return;
	if(showProgress != 3)
		CancelAction(); // wait for a progress window that is up to finish
	wiiSpecialLoops(0);
	progressThreadHalt = 0;
	showProgress = 3;
	progressDone = 0;
	progressTotal = 0;
	progressCancelCallback = NULL;
	LWP_ResumeThread(progressthread);
}

static void *ProgressThread (void *arg)
{
	while(1)
	{
		if(progressThreadHalt == 1)
			LWP_SuspendThread (progressthread);
		if(progressThreadHalt == 2)
			return NULL;

		if(showProgress == 3)
			StationStartWindow(); // (tim57)
		else
			ProgressWindow(progressTitle, progressMsg);
		usleep(THREAD_SLEEP);
	}
	return NULL;
}

/****************************************************************************
 * CancelAction
 *
 * Signals the GUI progress window thread to halt, and waits for it to
 * finish. Prevents multiple progress window events from interfering /
 * overriding each other.
 ***************************************************************************/
void
CancelAction()
{
	progressThreadHalt = 1;
	showProgress = 0;
	progressCancelCallback = NULL;

	if(progressthread == LWP_THREAD_NULL)
		return;

	// wait for thread to finish
	while(!LWP_ThreadIsSuspended(progressthread))
		usleep(THREAD_SLEEP);
}

/****************************************************************************
 * ShowProgress
 *
 * Updates the variables used by the progress window for drawing a progress
 * bar. Also resumes the progress window thread if it is suspended.
 ***************************************************************************/
extern "C" {
void
ShowProgress (const char *msg, int done, int total)
{
	if(progressthread == LWP_THREAD_NULL || guiShutdown)
		return;

	if(!mainWindow || ExitRequested)
		return;

	if(total <= 0 || done < 0) // invalid values
		return;

	if(done > total) // this shouldn't happen
		done = total;

	if(showProgress != 1)
		CancelAction(); // wait for previous progress window to finish

	snprintf(progressMsg, 200, "%s", gettext(msg));
	sprintf(progressTitle, "Please Wait");
	progressThreadHalt = 0;
	showProgress = 1;
	progressTotal = total;
	progressDone = done;

	LWP_ResumeThread (progressthread);
}
}
// yt1: the same with a Cancel button (its callback runs on the screen thread)
void
ShowProgress (const char *msg, int done, int total, UpdateCallback cancelCallback)
{
	if(progressthread == LWP_THREAD_NULL || guiShutdown || !mainWindow || ExitRequested || total <= 0 || done < 0)
		return;
	if(showProgress != 1 || progressCancelCallback != cancelCallback)
		CancelAction();
	snprintf(progressMsg, 200, "%s", gettext(msg));
	sprintf(progressTitle, "Please Wait");
	progressCancelCallback = cancelCallback;
	progressThreadHalt = 0;
	showProgress = 1;
	progressTotal = total;
	progressDone = done > total ? total : done;

	LWP_ResumeThread (progressthread);
}

/****************************************************************************
 * ShowAction
 *
 * Shows that an action is underway. Also resumes the progress window thread
 * if it is suspended.
 ***************************************************************************/
void
ShowAction (const char *msg, UpdateCallback cancelCallback)
{
	if(!mainWindow || ExitRequested)
		return;

	if(progressthread == LWP_THREAD_NULL || guiShutdown)
		return;

	if(showProgress != 2)
		CancelAction(); // wait for previous progress window to finish

	// Reduce the loop times for ADX/BRSTM/etc to 0 so that other files load freely
	wiiSpecialLoops(0);
	//loop_ed_point = 0;
	
	snprintf(progressMsg, 200, "%s", gettext(msg));
	sprintf(progressTitle, "Please Wait");
	progressThreadHalt = 0;
	showProgress = 2;
	progressDone = 0;
	progressTotal = 0;
	progressCancelCallback = cancelCallback;
		
	LWP_ResumeThread (progressthread);
}

void
ShowAction (const char *msg)
{
	ShowAction (msg, NULL);
}

void ErrorPrompt(const char *msg)
{
	WindowPrompt("Error", gettext(msg), "OK", NULL);
}

int ErrorPromptRetry(const char *msg)
{
	return WindowPrompt("Error", gettext(msg), "Retry", "Cancel");
}

void ErrorPrompt(wchar_t *msg)
{
	WindowPrompt("Error", msg, "OK", NULL);
}

int ErrorPromptRetry(wchar_t *msg)
{
	return WindowPrompt("Error", msg, "Retry", "Cancel");
}

void InfoPrompt(const char *msg)
{
	WindowPrompt("Information", gettext(msg), "OK", NULL);
}

void InfoPrompt(const char *title, const char *msg)
{
	WindowPrompt(title, gettext(msg), "OK", NULL);
}

void InfoPrompt(wchar_t *msg)
{
	WindowPrompt("Information", msg, "OK", NULL);
}

void InfoPrompt(const char *title, wchar_t *msg)
{
	WindowPrompt(title, msg, "OK", NULL);
}

/****************************************************************************
 * OnScreenKeyboard
 *
 * Opens an on-screen keyboard window, with the data entered being stored
 * into the specified variable.
 ***************************************************************************/
bool OnScreenKeyboard(char *var, u32 maxlen)
{
	int save = -1;

	GuiKeyboard keyboard(var, maxlen);

	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	GuiText okBtnTxt("OK", 20, UI_TEXT);
	GuiImage okBtnImg(&btnOutline);
	GuiImage okBtnImgOver(&btnOutlineOver);
	GuiButton okBtn(btnOutline.GetWidth(), btnOutline.GetHeight());

	okBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	okBtn.SetPosition(25, -25);

	okBtn.SetLabel(&okBtnTxt);
	okBtn.SetImage(&okBtnImg);
	okBtn.SetImageOver(&okBtnImgOver);
	okBtn.SetTrigger(trigA);
	okBtn.SetEffectGrow();

	GuiText cancelBtnTxt("Cancel", 20, UI_TEXT);
	GuiImage cancelBtnImg(&btnOutline);
	GuiImage cancelBtnImgOver(&btnOutlineOver);
	GuiButton cancelBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	cancelBtn.SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM);
	cancelBtn.SetPosition(-25, -25);
	cancelBtn.SetLabel(&cancelBtnTxt);
	cancelBtn.SetImage(&cancelBtnImg);
	cancelBtn.SetImageOver(&cancelBtnImgOver);
	cancelBtn.SetTrigger(trigA);
	cancelBtn.SetEffectGrow();

	keyboard.Append(&okBtn);
	keyboard.Append(&cancelBtn);

	SuspendGui();
	mainWindow->SetState(STATE_DISABLED);
	mainWindow->Append(disabled);
	mainWindow->Append(&keyboard);
	ResumeGui();

	while(save == -1)
	{
		usleep(THREAD_SLEEP);

		if(guiShutdown) // tim68: WiiMC is closing (it waited for this box until the exit watchdog's 6 s were over)
			save = 0;
		else if(okBtn.GetState() == STATE_CLICKED)
			save = 1;
		else if(cancelBtn.GetState() == STATE_CLICKED || userInput[0].pad.btns_d == PAD_BUTTON_B ||
				userInput[0].cpad.data.down & CTR_BUTTON_B ||
				userInput[0].wpad->btns_d & WPAD_CLASSIC_BUTTON_B) // Wii U Pro Controller
			save = 0;
	}

	if(save)
		snprintf(var, maxlen+1, "%s", keyboard.kbtextstr);

	SuspendGui();
	mainWindow->Remove(&keyboard);
	mainWindow->Remove(disabled);
	mainWindow->SetState(STATE_DEFAULT);
	ResumeGui();

	return save;
}

bool OnScreenKeypad(char *var, u32 maxlen, bool enableNegative = false)
{
	int save = -1;

	GuiKeypad keypad(var, maxlen);
	
	if(enableNegative)
		keypad.EnableNegative();

	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	GuiText okBtnTxt("OK", 20, UI_TEXT);
	GuiImage okBtnImg(&btnOutline);
	GuiImage okBtnImgOver(&btnOutlineOver);
	GuiButton okBtn(btnOutline.GetWidth(), btnOutline.GetHeight());

	okBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	okBtn.SetPosition(25, -25);

	okBtn.SetLabel(&okBtnTxt);
	okBtn.SetImage(&okBtnImg);
	okBtn.SetImageOver(&okBtnImgOver);
	okBtn.SetTrigger(trigA);
	okBtn.SetEffectGrow();

	GuiText cancelBtnTxt("Cancel", 20, UI_TEXT);
	GuiImage cancelBtnImg(&btnOutline);
	GuiImage cancelBtnImgOver(&btnOutlineOver);
	GuiButton cancelBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	cancelBtn.SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM);
	cancelBtn.SetPosition(-25, -25);
	cancelBtn.SetLabel(&cancelBtnTxt);
	cancelBtn.SetImage(&cancelBtnImg);
	cancelBtn.SetImageOver(&cancelBtnImgOver);
	cancelBtn.SetTrigger(trigA);
	cancelBtn.SetEffectGrow();

	keypad.Append(&okBtn);
	keypad.Append(&cancelBtn);

	SuspendGui();
	mainWindow->SetState(STATE_DISABLED);
	mainWindow->Append(disabled);
	mainWindow->Append(&keypad);
	ResumeGui();

	while(save == -1)
	{
		usleep(THREAD_SLEEP);

		if(guiShutdown) // tim68: WiiMC is closing (it waited for this box until the exit watchdog's 6 s were over)
			save = 0;
		else if(okBtn.GetState() == STATE_CLICKED)
			save = 1;
		else if(cancelBtn.GetState() == STATE_CLICKED)
			save = 0;
	}

	if(save)
		snprintf(var, maxlen+1, "%s", keypad.kptextstr);

	SuspendGui();
	mainWindow->Remove(&keypad);
	mainWindow->Remove(disabled);
	mainWindow->SetState(STATE_DEFAULT);
	ResumeGui();

	return save;
}

/****************************************************************************
 * SettingWindow
 *
 * Opens a new window, with the specified window element appended. Allows
 * for a customizable prompted setting.
 ***************************************************************************/
static int
SettingWindow(const char *title, GuiWindow *w)
{
	int save = -1;

	GuiWindow promptWindow(556,244);
	promptWindow.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	GuiImageData dialogBox(dialogue_box_png);
	GuiImage dialogBoxImg(&dialogBox);
	dialogBoxImg.SetAlpha(220);

	GuiText titleTxt(title, 28, UI_TEXT);
	titleTxt.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	titleTxt.SetPosition(0,18);

	GuiText okBtnTxt("OK", 20, UI_TEXT);
	GuiImage okBtnImg(&btnOutline);
	GuiImage okBtnImgOver(&btnOutlineOver);
	GuiButton okBtn(btnOutline.GetWidth(), btnOutline.GetHeight());

	okBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	okBtn.SetPosition(20, -25);

	okBtn.SetLabel(&okBtnTxt);
	okBtn.SetImage(&okBtnImg);
	okBtn.SetImageOver(&okBtnImgOver);
	okBtn.SetTrigger(trigA);
	okBtn.SetSelectable(false);
	okBtn.SetEffectGrow();

	GuiText cancelBtnTxt("Cancel", 20, UI_TEXT);
	GuiImage cancelBtnImg(&btnOutline);
	GuiImage cancelBtnImgOver(&btnOutlineOver);
	GuiButton cancelBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	cancelBtn.SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM);
	cancelBtn.SetPosition(-20, -25);
	cancelBtn.SetLabel(&cancelBtnTxt);
	cancelBtn.SetImage(&cancelBtnImg);
	cancelBtn.SetImageOver(&cancelBtnImgOver);
	cancelBtn.SetTrigger(trigA);
	cancelBtn.SetSelectable(false);
	cancelBtn.SetEffectGrow();

	promptWindow.Append(&dialogBoxImg);
	promptWindow.Append(&titleTxt);
	promptWindow.Append(&okBtn);
	promptWindow.Append(&cancelBtn);

	SuspendGui();
	mainWindow->SetState(STATE_DISABLED);
	mainWindow->Append(disabled);
	mainWindow->Append(&promptWindow);
	mainWindow->Append(w);
	ResumeGui();

	while(save == -1)
	{
		usleep(THREAD_SLEEP);

		if(guiShutdown) // tim68: WiiMC is closing (it waited for this box until the exit watchdog's 6 s were over)
			save = 0;
		else if(okBtn.GetState() == STATE_CLICKED)
			save = 1;
		else if(cancelBtn.GetState() == STATE_CLICKED)
			save = 0;
		
		else if(userInput[0].pad.btns_d == PAD_BUTTON_A ||
				userInput[0].cpad.data.down == CTR_BUTTON_A)
			save = 1;
		else if(userInput[0].pad.btns_d == PAD_BUTTON_B ||
				userInput[0].cpad.data.down == CTR_BUTTON_B ||
				userInput[0].wpad->btns_d & WPAD_CLASSIC_BUTTON_B)
			save = 0;
	}
	SuspendGui();
	mainWindow->Remove(&promptWindow);
	mainWindow->Remove(w);
	mainWindow->Remove(disabled);
	mainWindow->SetState(STATE_DEFAULT);
	ResumeGui();
	return save;
}

/****************************************************************************
 * CreditsWindow
 * Display credits, legal copyright and licence
 *
 * THIS MUST NOT BE REMOVED OR DISABLED IN ANY DERIVATIVE WORK
 ***************************************************************************/

//int debug_mem = 0;
char name[] = "Diego A.";

//static vu32* SIPOLL = (vu32*)0xCC006430;

/*int lp0 = 0;
int lp1 = 0;
int lp2 = 0;
int lp3 = 0;
*/

// these are used in cache2.c, move 'em, and name them better geez
int getWeird = 0;
//int getMESS = 0;
int cntReconnect = 0;

static void CreditsWindow()
{
	int i = 0;
	int y = 76;

	GuiWindow *oldWindow = mainWindow;
	GuiWindow creditsWindow(screenwidth, screenheight);

	creditsWindow.Append(bgImg);

	GuiImage logoImg(logo);
	logoImg.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	logoImg.SetPosition(0, 30);

	creditsWindow.Append(&logoImg);

	GuiWindow alignWindow(0, screenheight);
	alignWindow.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	creditsWindow.Append(&alignWindow);

	int numEntries = 15;
	GuiText *txt[numEntries];

	wchar_t appVersion[48];
	swprintf(appVersion, 48, L"%s %s-%s", gettext("Version"), APPVERSION, APPBUILD);

	char iosVersion[30];

	sprintf(iosVersion, "IOS: %d", IOS_GetVersion());

	txt[i] = new GuiText(NULL, 16, UI_TEXT);
	txt[i]->SetWText(appVersion);
	txt[i]->SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	txt[i]->SetPosition((screenwidth/2)-45,30); i++;

	txt[i] = new GuiText(iosVersion, 16, UI_TEXT);
	txt[i]->SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	txt[i]->SetPosition((screenwidth/2)-45,56); i++;

	txt[i] = new GuiText(" ", 16, UI_TEXT);
	txt[i]->SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	txt[i]->SetPosition(0,y); i++; y+=44;

	txt[i] = new GuiText("Programming", 20, UI_TEXT_SOFT);
	txt[i]->SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	txt[i]->SetPosition(-15,y); i++;
	txt[i] = new GuiText(name, 20, UI_TEXT);
	txt[i]->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	txt[i]->SetPosition(15,y); i++; y+=26;

	txt[i] = new GuiText("Tantric", 20, UI_TEXT);
	txt[i]->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	txt[i]->SetPosition(15,y); i++;
	
	txt[i] = new GuiText("|  rodries", 20, UI_TEXT);
	txt[i]->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	txt[i]->SetPosition(15+80,y); i++; y+=26;
	
	txt[i] = new GuiText("Extrems", 20, UI_TEXT);
	txt[i]->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	txt[i]->SetPosition(15,y); i++;
	
	txt[i] = new GuiText("|  FFmpeg", 20, UI_TEXT);
	txt[i]->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	txt[i]->SetPosition(15+80,y); i++; y+=26;
	
	//break
	txt[i] = new GuiText(" ", 20, UI_TEXT);
	txt[i]->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	txt[i]->SetPosition(15,y); i++; y+=26;
	
	txt[i] = new GuiText("Menu artwork", 20, UI_TEXT_SOFT);
	txt[i]->SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	txt[i]->SetPosition(-15,y); i++;
	txt[i] = new GuiText("Sam Mularczyk", 20, UI_TEXT);
	txt[i]->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	txt[i]->SetPosition(15,y); i++; y+=26;
	
	txt[i] = new GuiText("Logo", 20, UI_TEXT_SOFT);
	txt[i]->SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	txt[i]->SetPosition(-15,y); i++;
	txt[i] = new GuiText("Psyche & drmr", 20, UI_TEXT);
	txt[i]->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	txt[i]->SetPosition(15,y); i++; y+=44;

	txt[i] = new GuiText("\0Thanks to", 20, UI_TEXT_SOFT);
	txt[i]->SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	txt[i]->SetPosition(0,y); i++; y+=36;

	txt[i] = new GuiText("\0Yuji Naka", 16, UI_TEXT);
	txt[i]->SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	txt[i]->SetPosition(0,y); i++; y+=20;

	txt[i] = new GuiText("\0Makoto Raiku", 16, UI_TEXT);
	txt[i]->SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	txt[i]->SetPosition(0,y); i++; y+=44;

	txt[i] = new GuiText("\0This is a private build of WiiMC.", 14, UI_TEXT_SOFT);
	txt[i]->SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	txt[i]->SetPosition(0,y);
	txt[i]->SetWrap(true, 500);

	for(i=0; i < numEntries; i++)
		alignWindow.Append(txt[i]);

	UI_BACK_BUTTON();

	creditsWindow.Append(&backBtn);

	SuspendGui();
	mainWindow = &creditsWindow;
	ResumeGui();

	while(creditsThreadHalt == 0)
	{
		usleep(THREAD_SLEEP);
		
		if(backBtn.GetState() == STATE_CLICKED)
			break;
	}

	SuspendGui();
	mainWindow = oldWindow;
	ResumeGui();

	if(isDynamic) {
		sprintf(curTheme, "%s", "dynamic");
		ChangeTheme();
	}

	for(i=0; i < numEntries; i++)
		delete txt[i];

/*	FILE* fp = fopen("sd1:/REGS_VI.bin", "wb");
	fwrite((void*)0xCC002000, 1, 0x40, fp);
	fclose(fp); */
}

static void *CreditsThread(void *arg)
{
	while(1)
	{
		LWP_SuspendThread (creditsthread);

		if(creditsThreadHalt == 2)
			break;

		CreditsWindow();
		usleep(THREAD_SLEEP);
	}
	return NULL;
}

static void ResumeCreditsThread()
{
	if(creditsthread == LWP_THREAD_NULL || guiShutdown)
		return;

	creditsThreadHalt = 0;
	LWP_ResumeThread(creditsthread);
}

static void DisplayCredits(void *ptr)
{
	if(logoBtn->GetState() != STATE_CLICKED)
		return;

	logoBtn->ResetState();
	ResumeCreditsThread();
}

static void UpdateAudiobarModeBtn()
{
	switch(WiiSettings.playOrder)
	{
		case PLAY_SINGLE:
			audiobarModeImg->SetImage(actionbarSingle);
			audiobarModeTip->SetText("Single Play");
			audiobarModeTxt->SetText("Single");
			break;
		case PLAY_CONTINUOUS:
			audiobarModeImg->SetImage(actionbarContinuous);
			audiobarModeTip->SetText("Continuous Play");
			audiobarModeTxt->SetText("Continuous");
			break;
		case PLAY_SHUFFLE:
			audiobarModeImg->SetImage(actionbarShuffle);
			audiobarModeTip->SetText("Shuffle");
			audiobarModeTxt->SetText("Shuffle");
			break;
		case PLAY_LOOP:
			audiobarModeImg->SetImage(actionbarLoop);
			audiobarModeTip->SetText("Loop");
			audiobarModeTxt->SetText("Loop");
			break;
		case PLAY_THROUGH:
			audiobarModeImg->SetImage(actionbarThrough);
			audiobarModeTip->SetText("Through");
			audiobarModeTxt->SetText("Through");
			break;
	}
}

void DisableVideoImg()
{
	if(!videoImg)
		return;

	videoImg->SetVisible(false);
}

void EnableVideoImg()
{
	if(!videoImg)
		return;

	// Tiled rendering messes up screenshot
	//bgImg->SetAlpha(WiiSettings.tiledRender ? 255 : 200);

	videoImg->SetScaleY(screenheight/(float)vmode->efbHeight);
	videoImg->SetVisible(true);
}

bool VideoImgVisible()
{
	if(!videoImg)
		return false;

	return videoImg->IsVisible();
}

u16 numarray[8192];
static bool shuffleOnce = true;
unsigned get_inf = time(0);

static bool BNRonce = true;

//Shuffle ss banners, stackoverflow.com

void ShuffleBanners()
{
	//if(WiiSettings.bannerLimit == 1)
		//return;
	
	WiiSettings.bannerLimit = ParseJPEG();

	int low = 0;
	int	high = WiiSettings.bannerLimit-1;

    int arraylength = high - low + 1; //not sure why, but it's including 0 so the 2 fixes that.
    //numarray[arraylength];

    /* Create array from low and high numbers provided. */
    int i;
    int j = low;
    for (i = 0; i < arraylength; i++)
    {
       numarray[i] = j + i;
     //  printf("%d\t", numarray[i]);
    }

    /* Shuffle array. */
    int temp;
    int randindex;
    for (i = 0; i < arraylength; i++)
    {
        temp = numarray[i];
        randindex = rand_r(&get_inf) % arraylength;
        if (numarray[i] == numarray[randindex])
        {
            i = i - 1;
        }
        else
        {
            numarray[i] = numarray[randindex];
            numarray[randindex] = temp;
        }
    }
}

/****************************************************************************
 * MenuBrowse
 ***************************************************************************/

static BROWSERENTRY *thumbIndex = NULL;
//static bool thumbLoad = false;
int embedded_pic = 0;

char locate_paths[1024] = { 0 };
char actual_path[1024] = { 0 };
char art_disp[256] = { 0 };
char art_disp_2[256] = { 0 };
bool same_dir = false;
bool secure_type = false; // Make sure xml info doesn't stick with other types

char year_txt[32] = { 0 };
char desc_txt[1024] = { 0 };

bool isTunein = false;
bool isYggdrasil = false;
//bool isAnisonFM = false; //moved, NOTE: anison.fm wants to drop http support
bool isCVGM = false;
char linktoArt[8*1024] = { 0 };
char finalArt[8*1024] = { 0 };
char dupeArt[8*1024] = { 0 }; // For verifying updates
char dataofArt[] = "http://yggdrasilradio.net/api/";
char transactionid[16] = { 0 };
static bool yggNoUpdate = false;
//int cnt_trans = 0;
//char dataofArt[] = "http://192.168.0.6:12345/download.json"; //server test
char dataofANISON[] = "http://anison.fm/status.php?widget=true";
char dataofCVGM[] = "http://www.cvgm.net/demovibes/ajax/nowplaying/";
//char defaultArt[] = "http://cdn-radiotime-logos.tunein.com/s120196q.png";
//char datArtTunein[] = "http://feed.tunein.com/profiles/s120196/nowPlaying"; // fails sometimes

//bool use_thumbs = true;
bool artFailed = false; // Used to reduce number of http requests when we know there is no link.

//int debug_space = 0;
//int artCounter = 0;

extern u8 *pos_pic;

// Tim's build (tim37): the cover of the Pandora song that is playing is shown in the panel beside
// the station list. Covers are files on the card since tim35 (pandoraui.cpp), so this is a read
// from the card, never a download.
static char pandoraCover[1100]; // the cover to show now; "" = none, or the panel is wanted for something else
static char pandoraShown[1100]; // the cover that was last loaded into the panel

static void *ThumbThread (void *arg)
{
	GuiImageData *thumb = NULL;
	pandoraCover[0] = 0;
	pandoraShown[0] = 0;
	u64 pandoraChecked = 0;
	char *thumbBuffer = (char *)mem2_malloc(880*1024, MEM2_OTHER);
	thumbLoad = false;
	thumbThreadHalt = 0;
	// tunein json is less than 3KB, adjust?
	char *upArt = (char *)mem2_malloc(1024*8, MEM2_DESC);
	char *dlBNR = (char *)mem2_malloc(4, MEM2_DESC);
	// built-in sites, anison.fm max size is unknown.
	char *upArt_hard = (char *)mem2_malloc(1024*8, MEM2_DESC);

	while(!thumbThreadHalt)
	{
					// Avoid trying to load image if in the settings menu.
					//if(menuCurrent > MENU_BROWSE_ONLINEMEDIA)
						//thumbThreadHalt = 1;

					if(upArt && upArt_hard && isUpdateArt) {
							isUpdateArt = false;

						//NOTE: Changing all sprintf to snprintf gave me constant crashes.
						//Why? Maybe I should remove all snprintf to avoid random crashes?

						// Call art parsing function here.
						//memset solved crash when switching to settings from yggdrasil.
						memset(upArt, 0, 1024*8);
						memset(upArt_hard, 0, 1024*8);
						int read = 0;
						yggNoUpdate = false;
						
						read = (browser.selIndex && browser.selIndex->tunein != NULL) ?
							http_request(browser.selIndex->tunein, NULL, upArt, 1024*8, SILENT) : 0;
							//http_request("https://yggdrasilradio.net/api/", NULL, upArt, 1024*8, SILENT) : 0;
						char *pCh = NULL;
						
						// Skip tunein if specified by settings
						if((isYggdrasil && WiiSettings.yggdrasilQuality > YGG_TUNEIN)
							|| (isAnisonFM && WiiSettings.anisonfmQuality > ANISON_TUNEIN_ANISON))
							read = 0;

						// Modify json to grab the image link.
						if(read > 0) {
							sprintf(linktoArt, "%s", upArt);
							
							pCh = strstr(linktoArt, "http://cdn-album"); // for Tunein
							if(pCh) {
								//sprintf(linktoArt, "%s", pCh);
								snprintf(linktoArt, strlen(linktoArt), "%s", pCh);
								//strtok(linktoArt, "\",");
								char* loc_dot;
								loc_dot = strchr(linktoArt,0x22); // "
								if (loc_dot != NULL) {
									loc_dot-=1; // clip the 'g' in jpg
									*loc_dot = 0;
								} else
									artFailed = true;
							} else
								artFailed = true;
						} else
							artFailed = true;

#if 1

						if(pCh == NULL && isYggdrasil && WiiSettings.yggdrasilQuality > YGG_NONE) {
							artFailed = false;
							int read = 0;
							char ygg_merge[64] = { 0 };
							if(artFirst)
								transactionid[0] = 0;
							//char ygg_trans[8*1024] = { 0 };
							sprintf(ygg_merge, "%s?transactionid=%s", dataofArt, transactionid);
							read = http_request(ygg_merge, NULL, upArt_hard, 1024*8, SILENT); // use Yggdrasil site
							if(read > 0) {
								sprintf(linktoArt, "%s", upArt_hard);
								//sprintf(ygg_trans, "%s", upArt_hard);
							} else
								yggNoUpdate = true;

							//search for transactionid
							if(linktoArt[0] > 0) {
								char *dCh = strstr(linktoArt, "\"transactionid\"");
								if(dCh) {
									dCh+=18;
									snprintf(transactionid, 16, "%s", dCh);
									char* loc_dot;
									loc_dot = strchr(transactionid,'"');
									if (loc_dot != NULL) {
										*loc_dot = 0;
									}
									//printf("give me info: %sx%d,,", transactionid, read);
									//++cnt_trans;
									//printf("give me info: %dx%dx%s,,", cnt_trans, read, transactionid);
								}
							}
							
							if(WiiSettings.yggdrasilQuality != YGG_HI) {
								// For thumbs
								char *dCh = strstr(linktoArt, "songi"); // for site, thumb (more compatible)
								//dCh+=9;
								
								if(dCh) {
									dCh+=9;
									snprintf(linktoArt, strlen(linktoArt), "%s", dCh);
									char* loc_dot;
									loc_dot = strchr(linktoArt,',');
									if (loc_dot != NULL)
										*loc_dot = 0;
									else
										artFailed = true;
								} else
									artFailed = true;
							} else {
								// For full-res site
								char *dCh = strstr(linktoArt, "\"image\"");
								
								if(dCh) {
									dCh+=10;
									snprintf(linktoArt, strlen(linktoArt), "%s", dCh);
									char* loc_dot;
									loc_dot = strchr(linktoArt,'"'); // " gets both jpg and png
									if (loc_dot != NULL) {
									//	loc_dot-=1; // clip the 'g' in jpg
										*loc_dot = 0;
									} else
										artFailed = true;
								} else
									artFailed = true;
							}
						}
						else if(pCh == NULL && isAnisonFM && WiiSettings.anisonfmQuality > ANISON_TUNEIN_ONLY) {
							artFailed = false;
							int read = 0;
							read = http_request(dataofANISON, NULL, upArt_hard, 1024*8, SILENT); // use ANISON.FM site
							if(read > 0) {
								sprintf(linktoArt, "%s", upArt_hard);
							}
							
							char *dCh = strstr(linktoArt, "catalog");
							//dCh+=9;
							
							if(dCh) {
								dCh+=9;
								snprintf(linktoArt, strlen(linktoArt), "%s", dCh);
								char* loc_dot;
								loc_dot = strchr(linktoArt,'\\'); //0x5C
								if (loc_dot != NULL)
									*loc_dot = 0;
								else
									artFailed = true;
							} else
								artFailed = true;
						}
						else if(pCh == NULL && isCVGM) {
							artFailed = false;
							int read = 0;
							read = http_request(dataofCVGM, NULL, upArt_hard, 1024*8, SILENT); // use CVGM site
							if(read > 0) {
								sprintf(linktoArt, "%s", upArt_hard);
							}
							// NOTE: for some reason hot/thumb/ is getting added to the final link but it doesn't match
							// when I download the html file, site art works by chopping off those 10 characters.
							char *dCh = strstr(linktoArt, "><img src");
							//dCh+=32; // +10 for just the title
							
							if(dCh) {
								dCh+=32;
								snprintf(linktoArt, strlen(linktoArt), "%s", dCh);
								char* loc_dot;
								loc_dot = strchr(linktoArt,'"');
								if (loc_dot != NULL)
									*loc_dot = 0;
								else
									artFailed = true;
							} else
								artFailed = true;
						}
#endif
						//printf("give me info: %s", linktoArt);
						//test links
						//http://yggdrasilradio.net/images/albumart/az_B6177_Beatless_Tokyo Performance Doll.jpg
						//http://yggdrasilradio.net/images/albumart/az_B5275__Kawada Mami.jpg
						
						if(pCh == NULL && isYggdrasil) {
							switch(WiiSettings.yggdrasilQuality) {
								case YGG_HI:
									sprintf(finalArt, "http://yggdrasilradio.net/images/albumart/%s", linktoArt); // site highest quality
									//TODO: test -- no longer append g to url.
									//clipping .jpg and adding 'g' fixes reconnection after no image.
									//this creates a small issue because not every file has the correct ext.
									//e.g. http://yggdrasilradio.net/images/albumart/az_B71819__Kimura%20Yuki.na
									break;
								case YGG_THUMB_LARGE:
									sprintf(finalArt, "http://yggdrasilradio.net/images/albumart/largethumbs/%s.jpg", linktoArt); // site thumbs
									break;
								case YGG_TUNEIN:
								case YGG_THUMB:
									sprintf(finalArt, "http://yggdrasilradio.net/images/albumart/thumbs/%s.jpg", linktoArt); // site thumbs
									break;
							}
						} else if(pCh == NULL && isAnisonFM) {
							switch(WiiSettings.anisonfmQuality)
							{
								case ANISON_TUNEIN_ANISON:	sprintf(finalArt, "http://anison.fm/resources/poster/200/%s.jpg", linktoArt);
									break;
								case ANISON_JUST_ANISON:
								case ANISON_POSTER:
								case ANISON_POSTER_HI:
									sprintf(finalArt, "http://anison.fm/resources/poster/%d/%s.jpg", WiiSettings.anisonfmQuality, linktoArt);
									break;
							}
							//sprintf(finalArt, "http://anison.fm/resources/poster/200/%s.jpg", linktoArt); // anime poster
						} else if(pCh == NULL && isCVGM)
							sprintf(finalArt, "http://www.cvgm.net/static/media/screens%s", linktoArt); // site thumbs
						else
							sprintf(finalArt, "%sg", linktoArt); // tunein
						
						//printf("give me info: %s", finalArt);
						//artFailed = false;
						if(artFailed) {
							if(browser.selIndex && browser.selIndex->image)
								sprintf(finalArt, "%s", browser.selIndex->image);
							//else
								//finalArt[0] = '\0';
							artFailed = false;
						}
						
						// Only update art if the url is different.
						char * ach;
						ach = strstr (finalArt, dupeArt);
						//if(artFirst || (ach == NULL && !artFailed)) //not quite there
						if(ach == NULL || artFirst)
							update_art = true;
						if(yggNoUpdate)
							update_art = false;
						sprintf(dupeArt, "%s", finalArt);
						artFirst = false;
						
						//audiobarNowPlaying[0]->SetText(finalArt);
						//audiobarNowPlaying[1]->SetText(dupeArt);
						
						// Stress test
						//update_art = true; // always download art
						//++artCounter;
						// Report: #2620 runs, no problem so far (~4 hours)
					}
					
		// Twice a second (not while the screensaver is up, which uses the picture itself): which
		// Pandora cover belongs in the panel? A different one than is there -> load it.
		if(screensaverThreadHalt && (thumbLoad || diff_msec(pandoraChecked, gettime()) > 500))
		{
			static PandoraSong ps;
			pandoraChecked = gettime();
			pandoraCover[0] = 0;
			if(menuCurrent == MENU_BROWSE_ONLINEMEDIA && !thumbIndex && !embedded_pic && !banner_pic
				&& PandoraSongInfo(loadedFile, &ps))
			{
				if(PandoraCoverFile(&ps, pandoraCover, sizeof(pandoraCover)) != 1)
					pandoraCover[0] = 0; // not on the card (yet), or the song has none
			}
			if(strcmp(pandoraCover, pandoraShown) != 0)
				thumbLoad = true;
		}

		if(thumbBuffer && thumbLoad)
		{
			thumbLoad = false;

			// the Pandora cover in the panel is still the right picture (the list was scrolled,
			// say): leave it there instead of taking it down and loading it again
			if(pandoraCover[0] && thumb && strcmp(pandoraCover, pandoraShown) == 0
				&& !thumbIndex && !embedded_pic && !banner_pic)
			{
				usleep(THREAD_SLEEP);
				continue;
			}
			pandoraShown[0] = 0;

			thumbStage = "waiting for the screensaver";
			PanelLock();
			thumbStage = "taking the old picture down";
			SuspendGui();
			//Only enable this if fades are off
			if(!cover_fade || !screensaverThreadHalt) {
				thumbImg->SetVisible(false);
				thumbImg->SetImage(NULL);
			}
			ResumeGui();

			if(thumb)
			{
				if(cover_fade != 0 && screensaverThreadHalt) {
					thumbImg->SetEffect(EFFECT_FADE, -cover_fade);
					// If the images load fast enough, the fade is useless
					u64 fadeStart = gettime(); // tim41: at most 2 s (the picture may not be drawn at all)
					do {
						usleep(50);
						//for some reason EFFECT_FADE is not reset when exiting ssaver
						if(!thumbImg->IsVisible())
							break;
					} while (thumbImg->GetEffect() == EFFECT_FADE && diff_msec(fadeStart, gettime()) < 2000);
				}

				SuspendGui(); // tim41: not while the screen may still be drawing it
				thumbImg->SetImage(NULL);
				ResumeGui();
				delete thumb;
				thumb = NULL;
			}
			thumbStage = "loading";
			PanelUnlock();

			bool pandoraPic = !thumbIndex && !embedded_pic && !banner_pic && pandoraCover[0];
			if(thumbIndex || embedded_pic || banner_pic || pandoraPic)
			{
				BROWSERENTRY *loadIndex = thumbIndex;
				int read = 0;
				if(pandoraPic)
				{
					// (none of the branches below applies: they need a row, or a banner)
					read = LoadFile(thumbBuffer, 880*1024, pandoraCover, SILENT);
					strcpy(pandoraShown, pandoraCover); // also when it would not load: no retry twice a second
				}
				//if(!bannerSSactive && loadIndex->image && wiitls_is_http_url(loadIndex->image)) {
				// Tim's build: loadIndex is NULL when only the playing song's own cover is due
				// (embedded_pic) and the selected row has no picture. Every branch that reads
				// the row now checks for that; it crashed here in tim31 (DSI, DAR 0000001C).
				if(!bannerSSactive && loadIndex && loadIndex->image && browser.selIndex && wiitls_is_http_url(browser.selIndex->file)) {
					//read = http_request(loadIndex->image, NULL, thumbBuffer, 200*1024, SILENT);
					//read = http_request("https://cdn-albums.tunein.com/gn/B3XTN3P0BRg.jpg", NULL, thumbBuffer, 200*1024, SILENT);

					//if((isTunein || isYggdrasil || isAnisonFM || isCVGM) && !artFailed) {
					if(isTunein || isYggdrasil || isAnisonFM || isCVGM) {
						read = http_request(finalArt, NULL, thumbBuffer, 880*1024, SILENT);
						// If art downloading fails fallback to xml image.
						if(read < 1) {
							read = loadIndex->image[0] == 'h' ? http_request(loadIndex->image, NULL, thumbBuffer, 880*1024, SILENT)
							//load from sd or usb
							: LoadFile(thumbBuffer, 880*1024, loadIndex->image, SILENT);
						}
					} else
						read = loadIndex->image[0] == 'h' ? http_request(loadIndex->image, NULL, thumbBuffer, 880*1024, SILENT)
							//load from sd or usb
							: LoadFile(thumbBuffer, 880*1024, loadIndex->image, SILENT);
					
					// Reset flag
					//artFailed = false;
					
					LoadThumbsFileHTTP(loadIndex->xml);
					
					if (WiiSettings.numThumb > 0) {
						sprintf(year_txt, "%s", WiiSettings.yearNum);
						sprintf(desc_txt, "%s", WiiSettings.descTxt);
						
						WiiSettings.numThumb = 0;
						if(WiiSettings.descTxt && WiiSettings.yearNum) {
						// PLX XMLs would leak otherwise
							mem2_free(WiiSettings.descTxt, MEM2_DESC);
							mem2_free(WiiSettings.yearNum, MEM2_DESC);
						}
					}
					loadIndex->year = mem2_strdup(year_txt, MEM2_DESC);
					loadIndex->desc = mem2_strdup(desc_txt, MEM2_DESC);
					mem2_free(loadIndex->year, MEM2_DESC);
					mem2_free(loadIndex->desc, MEM2_DESC);
					secure_type = false;
				} else if(!bannerSSactive && loadIndex && loadIndex->image && strncmp(loadIndex->image, "smb", 3) == 0) // SMB crashes
					read = 0;
				else if(!bannerSSactive && loadIndex && loadIndex->image && loadIndex->xml) {
					StripExt(loadIndex->image);
					StripExt(loadIndex->xml);
					snprintf(art_disp, sizeof(art_disp), "%s", loadIndex->image); // Copy regular path (Tim's build: a % in a file name was read as a format)
					char *slash = strrchr(loadIndex->image, '/');
					if(slash) snprintf(loadIndex->image, 256, "%s", slash+1);
					char *slash_2 = strrchr(loadIndex->xml, '/');
					if(slash_2) snprintf(loadIndex->xml, 256, "%s", slash_2+1);
					snprintf(art_disp_2, sizeof(art_disp_2), "%s", loadIndex->xml); // For LoadThumbsFile to always load xml
					
					sprintf(locate_paths, "%s%s.xml", WiiSettings.artworkFolder, art_disp_2);
				//	usleep(6000);
					LoadThumbsFile(locate_paths);
				/*	LoadThumbsFile(locate_paths);
					LoadThumbsFile(locate_paths);
					LoadThumbsFile(locate_paths);
					LoadThumbsFile(locate_paths); */
					//memset(locate_paths,0,strlen(locate_paths));
					//printf("THUMBS: %s", locate_paths);
					if (WiiSettings.numThumb > 0) {
						int rand_jpg = rand_r(&get_inf) % (WiiSettings.numThumb + 1 - 1) + 1;
						if(forceArtVal > 0)
							rand_jpg = forceArtVal > WiiSettings.numThumb ? 1 : forceArtVal;
						
						/* art_disp_2 has the og title(without the _xx appended)
						 * so it's the best way to maintain the actual_path fresh. */
						sprintf(actual_path, "%s%s_%02d.jpg", WiiSettings.artworkFolder, art_disp_2, rand_jpg);
						sprintf(year_txt, "%s", WiiSettings.yearNum);
						sprintf(desc_txt, "%s", WiiSettings.descTxt);
						mem2_free(WiiSettings.descTxt, MEM2_DESC);
						mem2_free(WiiSettings.yearNum, MEM2_DESC);
						
					//	++get_num;
				//		printf("THUMBS: %s", actual_path);
						WiiSettings.numThumb = 0;
						same_dir = false;
						secure_type = false;
					} else {
						// Try to look for regular art.
						sprintf(actual_path, "%s%s.jpg", WiiSettings.artworkFolder, loadIndex->image);
						struct stat st;
						if(stat(actual_path, &st) == 0) {
							same_dir = false;
							secure_type = true;
						} else
							same_dir = true;
					}
					if (same_dir) {
						sprintf(actual_path, "%s.jpg", art_disp);
						same_dir = false;
						secure_type = true;
					}
					loadIndex->year = mem2_strdup(year_txt, MEM2_DESC);
					loadIndex->desc = mem2_strdup(desc_txt, MEM2_DESC);
					{
						// Tim's build: free the old string; this used to leak a little of the
						// browser memory pool on every thumbnail load
						char *newImage = mem2_strdup(actual_path, MEM2_BROWSER);
						if(newImage) {
							char *oldImage = loadIndex->image;
							loadIndex->image = newImage;
							mem2_free(oldImage, MEM2_BROWSER);
						}
					}
					read = LoadFile(thumbBuffer, 880*1024, actual_path, SILENT);
					// Tim's build: no JPG next to the file -> show the cover embedded in the MP3,
					// or the poster embedded in the MP4
					if(read <= 0 && (menuCurrent == MENU_BROWSE_MUSIC || menuCurrent == MENU_BROWSE_VIDEOS) && loadIndex->file && loadIndex->type != TYPE_FOLDER)
					{
						static char songPath[MAXPATHLEN + MAXJOLIET + 8];
						GetFullPath(loadIndex, songPath);
						read = ArtSaverReadCover(songPath, (u8 *)thumbBuffer, 880*1024);
					}
					mem2_free(loadIndex->year, MEM2_DESC);
					mem2_free(loadIndex->desc, MEM2_DESC);
					//memset(art_disp,0,strlen(art_disp));
					//memset(art_disp_2,0,strlen(art_disp_2));
					//memset(actual_path,0,strlen(actual_path));
				//	printf("THUMBS: %s", loadIndex->year);
				
				
				}
				//banner pic
					if(banner_pic == 1) {
						//http banners
						if(WiiSettings.onlineBanners) {
							int BNRread = 0;
							BNRread = http_request(onlineBNR, NULL, dlBNR, 4, SILENT);
							if(BNRonce) {
								BNRonce = false;
								if(BNRread) {
									uint16_t value = (dlBNR[0] << 8) | dlBNR[1];
									WiiSettings.bannerLimit = value;
									
									// remove the file from the link
									char* loc_dot;
									loc_dot = strrchr(onlineBNR, 0x2F); // /
									if (loc_dot != NULL)
										*loc_dot = 0;
								}
							}
						}
						//testing every banner
				//		if(cnt_tes > WiiSettings.bannerLimit) {
				//			cnt_tes = 0;
				//			shuffleOnce = true;
				//		}
						if(shuffleOnce) {
							ShuffleBanners();
							shuffleOnce = false;
						}
						if(!WiiSettings.onlineBanners) {
						#if 0
							sprintf(banner_path,"%s%04d.jpg", WiiSettings.bannerFolder, numarray[cnt_tes]);
							read = LoadFile(thumbBuffer, 880*1024, banner_path, SILENT);
						#else
							// Do it regardless of name
							DIR *dir;
							struct dirent *entry;
							dir = opendir(WiiSettings.bannerFolder);
							if (dir!=NULL) {
								u32 index = 0;
								
								while ((entry = readdir(dir)))
								{
									size_t length = strlen(entry->d_name);
									int i = 0;
									while(entry->d_name[i] != 0)
									{
										if(entry->d_name[i] == 0x2F) { // assume dir
											length = 0;
											break;
										}
										++i;
									}
									if(length < 4)
										continue;
									
									if (numarray[cnt_tes]==index++)
										break;
								}
								
								sprintf(banner_path,"%s%s", WiiSettings.bannerFolder, entry->d_name);
								closedir(dir);
								read = LoadFile(thumbBuffer, 880*1024, banner_path, SILENT);
								
								if(cnt_tes > (WiiSettings.bannerLimit-2)) {
									cnt_tes = 0;
									shuffleOnce = true;
								}
							}
						#endif
						} else {
							sprintf(banner_path,"%s/%04d.jpg", onlineBNR, numarray[cnt_tes]);
							read = http_request(banner_path, NULL, thumbBuffer, 880*1024, SILENT);
						}
						cnt_tes++;
						//read = LoadFile(thumbBuffer, 880*1024, "sd1:/apps/wiimc/Toradora!_03.jpg", SILENT);
						//banner_pic = 0;
						
						// avoid embedded pictures from showing up.
						if(embedded_pic) {
							embedded_pic = 0; // pos_pic is a permanent buffer now; nothing to free
						}
					}

				//if(read > 0 && loadIndex == thumbIndex) // file loaded and index has not changed
				if((read > 0 && loadIndex == thumbIndex) || (pos_pic && embedded_pic) || (read > 0 && banner_pic)) // file loaded and index has not changed
				{
					if(!embedded_pic)
						thumb = new GuiImageData((u8 *)thumbBuffer, read, GX_TF_RGBA8);
					else {
						thumb = new GuiImageData((u8 *)pos_pic, 1.5*1024*1024, GX_TF_RGBA8);
						embedded_pic = 0; // Tim's build: only clear the flag when the picture was used,
						                  // so a song that starts during a JPG load keeps its art
					}
					banner_pic = 0;
					
					bool panelOk = false;
					if(thumb->GetImage())
					{
						thumbStage = "waiting for the screensaver";
						PanelLock();
						thumbStage = "putting the picture up";
						panelOk = true;
					}
					if(panelOk)
					{
						//Store current height for screensaver
						thumbHeight = thumb->GetHeight();
						SuspendGui();
						thumbImg->SetImage(thumb);
						ThumbFit();
						
						//Fade in effect makes scrolling through art not flashy
						if(cover_fade != 0 && screensaverThreadHalt)
							thumbImg->SetEffect(EFFECT_FADE, cover_fade);
						
						//For ss set to full (tim41: not the cover screensavers, which draw their own picture;
						// this made the Pandora cover come up full size inside the station list)
						if((!screensaverThreadHalt && !ssArtUp && WiiSettings.screensaverArt >= ART_FULL) ||
							(!screensaverThreadHalt && menuCurrent == MENU_BROWSE_VIDEOS && WiiSettings.bannerLimit != 0)) {
							thumbImg->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
							thumbImg->SetPosition(((thumbImg->GetWidth()*thumbImg->GetScaleX())-screenwidth)/2, (448-screenheight)/2);
							thumbImg->SetScale(448, screenheight-32);
						}
						
						//Video tab screensaver = banners
						if(!screensaverThreadHalt && menuCurrent == MENU_BROWSE_VIDEOS && WiiSettings.bannerLimit != 0) {
							thumbImg->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
							thumbImg->SetPosition(((thumbImg->GetWidth()*thumbImg->GetScaleX())-screenwidth)/2, (448-screenheight)/2);
							thumbImg->SetScale(978, 550);
							
							//fade-in effect
							for(int j = 255; j >= 0; j -= 15)
							{
								//Avoid issue with scaling in 4:3 mode
								if(CONF_GetAspectRatio() != CONF_ASPECT_16_9) {
									for(int j = 255; j >= 0; j -= 15)
									{
										mainWindow->Draw();
										Menu_DrawRectangle(0,0,screenwidth,screenheight,(GXColor){0, 0, 0, j},1);
										Menu_Render();
									}
									break;
								}
								GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
								GX_SetColorUpdate(GX_TRUE);
								GX_DrawDone();
								if (flip_pending) {
									VIDEO_SetNextFramebuffer(xfb[whichfb]);
									VIDEO_Flush();
									whichfb ^= 1;
									flip_pending = false;
									VIDEO_WaitVSync();
								}
		
								int half_ht = vmode->efbHeight; // >> 2 causes trouble, but let's not do height.
								int half_wh = vmode->fbWidth / 2;
								bool pad_wh = (half_wh / 8) % 2;
								int corr_wh = half_wh + (8 * pad_wh);
								int y = 0;
								for (int x = 0; x < 2; x++)
								{
									int hor_offset = (half_wh - (8 * pad_wh)) * x;

									GX_SetScissor(hor_offset, half_ht * y, corr_wh + ((8 * pad_wh) * x), half_ht);
									GX_SetScissorBoxOffset(hor_offset, half_ht * y);
									GX_SetDispCopySrc(0, 0, corr_wh, half_ht);

									mainWindow->Draw();
									Menu_DrawRectangle(0,0,screenwidth,screenheight,(GXColor){0, 0, 0, j},1);

          							u32 xfb_offset = (((vmode->fbWidth * VI_DISPLAY_PIX_SZ) * (vmode->xfbHeight / 2)) * y) + ((half_wh * VI_DISPLAY_PIX_SZ) * x);
									GX_CopyDisp((void *)((u32)xfb[whichfb] + xfb_offset), GX_TRUE);
								}
							}
						}
						
						// Should work but because of the 768px difference I increase it depending on size.
						//thumbImg->SetScaleX(thumbImg->GetWidth() == 256 ? (float)192/thumbImg->GetWidth() : (float)138/thumbImg->GetWidth());
						
						//printf("get that width: %.4f", thumbImg->GetScaleX());
						thumbHeight *= thumbImg->GetScaleY();
						//banner ss, I think this was to avoid a glitch
						//but it makes the banner ss black screen unless cover art is loaded.
					//	if(!screensaverThreadHalt && menuCurrent == MENU_BROWSE_VIDEOS)
					//		;
					//	else
						thumbImg->SetVisible(true);
						
						if(WiiSettings.descTxt != NULL && !secure_type)  // NOTE: Is this necessary?
							fileInfo->SetText(WiiSettings.descTxt);
						if(WiiSettings.yearNum != NULL && !secure_type)
							fileYear->SetText(WiiSettings.yearNum);
						
						ResumeGui();
						thumbStage = "idle";
						PanelUnlock();
					}
					else
					{
						delete thumb;
						thumb = NULL;
						thumbStage = "idle";
					}
				}
			}
		}
		usleep(THREAD_SLEEP);
	}
	if(thumb) delete thumb;
	if(thumbBuffer) mem2_free(thumbBuffer, MEM2_OTHER);
	if(upArt) mem2_free(upArt, MEM2_DESC);
	if(dlBNR) mem2_free(dlBNR, MEM2_DESC);
	if(upArt_hard) mem2_free(upArt_hard, MEM2_DESC);
	//if(pos_pic) mem2_free(pos_pic, MEM2_OTHER);
	return NULL;
}

static int LoadNewFile()
{
	if(!ChangeInterface(loadedFile, NOTSILENT))
		return 0;

	isLoadingFile = true;
	wiitls_clear_error();

	ResetVideos();
	DisableVideoImg();
	LoadMPlayerFile();
	artFirst = true; // For radio stream

	audiobarNowPlaying[1]->SetText(NULL);
	audiobarNowPlaying[2]->SetText(NULL);
	audiobarNowPlaying[3]->SetText(NULL);
	
	//dynamic themes, this is too much
/*	if(isDynamic) {
		sprintf(curTheme, "%s", "dynamic");
		ChangeTheme();
	} */

	// wait until MPlayer is ready to take control (or return control)
	while(!guiShutdown && controlledbygui != 1)
		usleep(THREAD_SLEEP);

	if(guiShutdown)
	{
		browserMusic.selIndex = NULL;
		PopulateVideoPlaylist();
		
		isLoadingFile = false;
		return 1; // playing a video
	}

	// failed or we are playing audio
	ResumeDeviceThread();

	if(!wiiAudioOnly())
	{
		browserMusic.selIndex = NULL;

		if(wii_error == 1)
			ErrorPrompt("This video is too large for the Wii (maximum 1280x1024). Re-encode it at 480p.");
		else if(wiitls_is_https_url(loadedFile) && wiitls_last_error()[0])
			ErrorPrompt(wiitls_last_error());
		else
			ErrorPrompt("Error loading file!");

		isLoadingFile = false;
		return 0;
	}

	// we are playing audio

	// clear any play icons
	BROWSERENTRY *i = browser.first;
	while(i)
	{
		if(i->icon == ICON_PLAY)
		{
			if(menuCurrent == MENU_BROWSE_ONLINEMEDIA)
				i->icon = ICON_NONE;
			else if(MusicPlaylistFind(i))
				i->icon = ICON_FILE_CHECKED;
			else
				i->icon = ICON_FILE;
		}
		i = i->next;
	}

	FindFile(); // try to find this file
	findLoadedFile = 2; // trigger browser to update

	wiiSetVolume(WiiSettings.volume);

	if(wiiIsPaused())
		wiiPause(); // unpause playback

	// update the audio bar
	if(wiiGetTimeLength() > 0)
	{
		audiobarProgressBtn->SetVisible(true);
		audiobarProgressBtn->SetState(STATE_DEFAULT);
		audiobarProgressMidImg->SetVisible(true);
	}
	else // this is a stream - hide progress bar
	{
		audiobarProgressBtn->SetVisible(false);
		audiobarProgressBtn->SetState(STATE_DISABLED);
		audiobarProgressLeftImg->SetVisible(false);
		audiobarProgressMidImg->SetVisible(false);
		audiobarProgressLineImg->SetVisible(false);
		audiobarProgressRightImg->SetVisible(false);
	}
	isLoadingFile = false;
	return 2; // playing audio
}

static void HideAudioVolumeLevelBar();

// Stops the song that is playing and sets loadedFile to the station's first song.
// False when that failed (the reason has been shown). LoadNewFile then plays it.
static void ShowStationStart(); // (with the other progress windows)
static bool stationStartCancelled = false; // the last station start was given up by the user

static bool StartPandoraStation(const char *token, const char *name)
{
	// tim57: the station that is playing now, to go back to if this start is cancelled
	char before[64] = "", beforeName[96] = "";
	bool hadBefore = wiiAudioOnly() && PandoraPlaying(before, sizeof(before)) && strcmp(before, token) != 0
		&& PandoraStationName(before, beforeName, sizeof(beforeName));
	stationStartCancelled = false;

	if(!mainWindow->Find(disabled))
		mainWindow->Append(disabled);
	mainWindow->SetState(STATE_DISABLED);
	// tim57: a box that says what is happening and how long is left, with Cancel
	// (was "Starting Pandora station..." and a turning circle)
	PandoraStartBegin(token, name);
	ShowStationStart();
	// tim66: the music goes on until the new station's first song is on the card
	if(wiiAudioOnly() && !PandoraFetchFirst(token, name))
	{
		bool given = PandoraStartCancelled();
		static char why[256];
		snprintf(why, sizeof(why), "%s", PandoraStartProblem());
		CancelAction();
		PandoraStartEnd();
		mainWindow->Remove(disabled);
		mainWindow->SetState(STATE_DEFAULT);
		stationStartCancelled = true; // (nothing has changed: nothing to load)
		StreamLogNote("station change: %s; the music was not touched", given ? "cancelled by the user" : "failed");
		if(!given)
			ErrorPrompt(why);
		return false;
	}
	// tim45: Dec 16, switching straight from Classical Christmas Radio to Eivor Radio
	// (songs on the card for it) left the old song playing to its end and the
	// screen not answering. The song that is playing is now stopped before the new
	// station is set up, and each step is noted in streamlog.txt.
	if(wiiAudioOnly())
	{
		u64 t0 = gettime();
		StreamLogNote("station change: stopping the song that is playing");
		StopMPlayerFile();
		while(controlledbygui == 2 && diff_sec(t0, gettime()) < 10)
			usleep(THREAD_SLEEP);
		if(controlledbygui == 2)
			StreamLogNote("station change: the song did NOT stop in 10 s");
		else
			StreamLogNote("station change: the song stopped in %d ms", (int)diff_msec(t0, gettime()));
	}
	bool ok = PandoraStartStation(token, name);
	bool cancelled = !ok && PandoraStartCancelled();
	CancelAction();
	PandoraStartEnd();
	mainWindow->Remove(disabled);
	mainWindow->SetState(STATE_DEFAULT);
	if(cancelled)
	{
		// back to the station that was playing, when songs of it are on the card (it starts at
		// once, with its next song); otherwise nothing plays
		int kept = hadBefore ? PandoraStationReady(before) : 0;
		StreamLogNote("station change: cancelled by the user; %s", kept > 0 ? "going back to the station before" :
			hadBefore ? "no songs on the card for the station before, so nothing plays" : "nothing was playing before");
		bool back = kept > 0 && StartPandoraStation(before, beforeName);
		stationStartCancelled = true;
		return back;
	}
	if(!ok)
	{
		ErrorPrompt(PandoraStartProblem());
		// tim59: the music goes on with the station before, when songs of it are on the card
		if(hadBefore && PandoraStationReady(before) > 0)
			return StartPandoraStation(before, beforeName);
	}
	return ok;
}

/****************************************************************************
 * YouTube (yt1): the menu's side. The work is done by a thread of its own
 * (youtube/ytplay.cpp); these show how far it is, with a Cancel button.
 ***************************************************************************/
static volatile bool youtubeCancelled = false;

static void YouTubeCancelCallback(void *ptr)
{
	GuiButton *b = (GuiButton *)ptr;
	if(b->GetState() == STATE_CLICKED)
	{
		b->ResetState();
		youtubeCancelled = true;
	}
}

static void YouTubeBox(bool on)
{
	if(on)
	{
		youtubeCancelled = false;
		if(!mainWindow->Find(disabled))
			mainWindow->Append(disabled);
		mainWindow->SetState(STATE_DISABLED);
	}
	else
	{
		CancelAction();
		mainWindow->Remove(disabled);
		mainWindow->SetState(STATE_DEFAULT);
	}
}

// The network is up and the thread is free. False: cancelled, or no network
static bool YouTubeFree()
{
	if(!InitializeNetwork(NOTSILENT))
		return false;
	if(YouTubePlaying()) // a video is open, waiting behind the menu
	{
		ShowAction("Closing the last video...", YouTubeCancelCallback);
		StopMPlayerFile();
		u64 t0 = gettime();
		while(YouTubePlaying() && diff_sec(t0, gettime()) < 10)
			usleep(THREAD_SLEEP);
	}
	YouTubeCancel(); // whatever is still going on
	while(YouTubeBusy() || YouTubePlaying())
	{
		if(youtubeCancelled || ExitRequested)
			return false;
		ShowAction("Closing the last video...", YouTubeCancelCallback);
		usleep(THREAD_SLEEP);
	}
	return true;
}

// Waits for the job; false when it failed (the reason has been shown) or was cancelled
static bool YouTubeWait(const char *msg, const char *msg2)
{
	int percent, st;
	while((st = YouTubeLook(&percent)) == YOUTUBE_WORKING && !youtubeCancelled && !ExitRequested)
	{
		if(percent < 0)
			ShowAction(msg, YouTubeCancelCallback);
		else
			ShowProgress(msg2, percent, 100, YouTubeCancelCallback);
		usleep(THREAD_SLEEP);
	}
	if(st != YOUTUBE_READY)
		YouTubeCancel();
	YouTubeBox(false);
	if(st == YOUTUBE_FAILED && !youtubeCancelled)
		ErrorPrompt(YouTubeError());
	return st == YOUTUBE_READY;
}

static bool SearchYouTube(const char *words)
{
	YouTubeBox(true);
	if(!YouTubeFree())
	{
		YouTubeBox(false);
		return false;
	}
	YouTubeBeginSearch(words);
	return YouTubeWait("Searching YouTube...", "");
}

// Gets the video ready and sets loadedFile. LoadNewFile then plays it.
static bool StartYouTubeVideo(const char *file, const char *title)
{
	char f[64], t[128];
	snprintf(f, sizeof(f), "%s", file); // (the list may change meanwhile)
	snprintf(t, sizeof(t), "%s", title);
	YouTubeBox(true);
	if(!YouTubeFree())
	{
		YouTubeBox(false);
		return false;
	}
	YouTubeBeginVideo(f);
	if(!YouTubeWait("Asking YouTube for the video...", "Getting the video ready..."))
		return false;
	snprintf(loadedFile, 1024, "%s", f);
	snprintf(loadedFileDisplay, 128, "%s", YouTubeTitle()[0] ? YouTubeTitle() : t);
	return true;
}

static GuiFileBrowser *fileBrowser = NULL;

void UpdateBrowser()
{
	if(!fileBrowser)
		return;
	
	fileBrowser->TriggerUpdate();
}

static void MenuBrowse(int menu)
{
	ShutoffRumble();
	ResetFiles();

	switch(menu)
	{
		case MENU_BROWSE_VIDEOS:
			strcpy(browser.dir, WiiSettings.videosFolder);
			break;
		case MENU_BROWSE_MUSIC:
			strcpy(browser.dir, WiiSettings.musicFolder);
			break;
		case MENU_BROWSE_ONLINEMEDIA:
			// the Pandora and Radio tabs open this section at their own folder
			if(onlineJump == 1)
				strcpy(browser.dir, PANDORA_FOLDER "/");
			else if(onlineJump == 2)
				browser.dir[0] = 0;
			else
				strcpy(browser.dir, WiiSettings.onlinemediaFolder);
			break;
		default:
			return;
	}

	browser.menu = menu;
	onlineJump = 0;
	BrowseTitle(menu, true);

	GuiTrigger trigPlus;
	trigPlus.SetButtonOnlyTrigger(-1, WPAD_BUTTON_PLUS | WPAD_CLASSIC_BUTTON_PLUS, PAD_BUTTON_Y, CTR_BUTTON_Y);

	GuiTrigger trigMinus;
	trigMinus.SetButtonOnlyTrigger(-1, WPAD_BUTTON_MINUS | WPAD_CLASSIC_BUTTON_MINUS, PAD_BUTTON_X, CTR_BUTTON_X);

	// "Back" in the top left corner: up one folder (B does the same); from the top of a
	// section it goes to the Home screen
	GuiText upOneLevelTxt("Back", 15, UI_TEXT);
	upOneLevelTxt.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	upOneLevelTxt.SetPosition(44, 0);
	GuiImage upOneLevelImg(uiPillB);
	GuiImage upOneLevelImgOver(uiPillBOver);
	GuiButton upOneLevelBtn(uiPillB->GetWidth(), uiPillB->GetHeight());
	upOneLevelBtn.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	upOneLevelBtn.SetPosition(UI_MARGIN-4, UI_TOP_Y-4);
	upOneLevelBtn.SetLabel(&upOneLevelTxt);
	upOneLevelBtn.SetImage(&upOneLevelImg);
	upOneLevelBtn.SetImageOver(&upOneLevelImgOver);
	upOneLevelBtn.SetTrigger(trigA);
	upOneLevelBtn.SetTrigger(trigB);
	upOneLevelBtn.SetSelectable(false);

	if(isDynamic) {
		sprintf(curTheme, "%s", "dynamic");
		ChangeTheme();
	}
	
	UI_RESUME_BUTTON();

	int play = -1;
	const int pagesize = UI_ROWS; // eight rows on every list screen
	char origname[1024]; // store original filename when performing searches

	// Right of the list: the poster (Videos), or the cover with the song's name under it
	// (Music, Pandora, Radio). The list takes the rest of the width.
	int panelW = UI_COVER;
	if(menu == MENU_BROWSE_VIDEOS)
		panelW = WiiSettings.artwork ? UI_POSTER_W : 0;
	int listW = UI_ROW_W(UI_CONTENT_W - UI_SCROLL_W - (panelW ? panelW + 16 : 0));

	fileBrowser = new GuiFileBrowser(listW, pagesize);

	if(menu == MENU_BROWSE_ONLINEMEDIA || (WiiSettings.artwork && (menu == MENU_BROWSE_VIDEOS || menu == MENU_BROWSE_MUSIC)))
	{
		thumbIndex = NULL; // Tim's build: the rows it pointed to belong to the screen before
		LWP_CreateThread (&thumbthread, ThumbThread, NULL, thumbstack, TSTACK, 60);
	}

	// Music: keep the ".." row (Select All with +) on screen while scrolling
	fileBrowser->pinFirst = (menu == MENU_BROWSE_MUSIC);

	fileBrowser->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	fileBrowser->SetPosition(UI_MARGIN, UI_LIST_Y);

	// + and - on the remote, also shown as two buttons at the right of the grey bar (wide
	// screens only - no room on 4:3). Music: add the song to the queue / clear the queue.
	// Pandora: like / dislike (Tim's build), shown while a Pandora song plays.
	const bool pills = screenwidth > 640;
	const int pillW = pills ? uiPillPlusS->GetWidth() : 0;
	const int pillH = pills ? uiPillPlusS->GetHeight() : 0;
	const int pillX = screenwidth - UI_MARGIN - 140 - 8 - 104 - 4; // left of "1 Screensaver"
	GuiText plusTxt(menu == MENU_BROWSE_MUSIC ? "Queue" : "Like", 15, UI_TEXT);
	plusTxt.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	plusTxt.SetPosition(44, 0);
	plusTxt.SetMaxWidth(56);
	GuiText minusTxt(menu == MENU_BROWSE_MUSIC ? "Clear" : "Dislike", 15, UI_TEXT);
	minusTxt.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	minusTxt.SetPosition(44, 0);
	minusTxt.SetMaxWidth(56);
	GuiImage plusImg(uiPillPlusS);
	GuiImage plusImgOver(uiPillPlusSOver);
	GuiImage minusImg(uiPillMinusS);
	GuiImage minusImgOver(uiPillMinusSOver);

	GuiButton playlistAddBtn(pillW, pillH);
	playlistAddBtn.SetTrigger(&trigPlus);
	playlistAddBtn.SetSelectable(false);

	GuiButton playlistResetBtn(pillW, pillH);
	playlistResetBtn.SetTrigger(&trigMinus);
	playlistResetBtn.SetSelectable(false);

	GuiButton pandoraUpBtn(pillW, pillH);
	pandoraUpBtn.SetTrigger(&trigPlus);
	pandoraUpBtn.SetSelectable(false);
	GuiButton pandoraDownBtn(pillW, pillH);
	pandoraDownBtn.SetTrigger(&trigMinus);
	pandoraDownBtn.SetSelectable(false);

	if(pills)
	{
		GuiButton *plusBtn = (menu == MENU_BROWSE_MUSIC) ? &playlistAddBtn : &pandoraUpBtn;
		GuiButton *minusBtn = (menu == MENU_BROWSE_MUSIC) ? &playlistResetBtn : &pandoraDownBtn;
		plusBtn->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
		plusBtn->SetPosition(pillX, UI_CTRL_Y-4);           // + on the right, - on the left:
		plusBtn->SetImage(&plusImg);
		plusBtn->SetImageOver(&plusImgOver);
		plusBtn->SetLabel(&plusTxt);
		plusBtn->SetTrigger(trigA);
		minusBtn->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
		minusBtn->SetPosition(pillX - 112, UI_CTRL_Y-4);    // the way they sit on the Wii Remote
		minusBtn->SetImage(&minusImg);
		minusBtn->SetImageOver(&minusImgOver);
		minusBtn->SetLabel(&minusTxt);
		minusBtn->SetTrigger(trigA);
		if(menu != MENU_BROWSE_MUSIC)
		{
			plusBtn->SetVisible(false);
			minusBtn->SetVisible(false);
		}
	}

	BROWSERENTRY *currentIndex = NULL;

	if(menu == MENU_BROWSE_ONLINEMEDIA)
	{
		if(!browserOnlineMedia.first)
		{
			// check if file exists
			struct stat buf;
			char filepath[1024];
			sprintf(filepath, "%s/onlinemedia.xml", appPath);

			if(stat(filepath, &buf) == 0)
				ErrorPrompt("Online media file is invalid.");
			//else
			//	ErrorPrompt("Online media file not found.");

			sprintf(filepath, "%s", onlinePLS);
			strcpy(browser.dir, filepath);
			hide_onlinemediafolder = true;
			
		//	if(menuPrevious == MENU_BROWSE_ONLINEMEDIA)
		//		menuPrevious = MENU_BROWSE_VIDEOS;
		//	UndoChangeMenu();
		//	goto done;
		}

		thumbImg = new GuiImage;
		thumbImg->SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
		thumbImg->SetVisible(false);
		thumbImg->SetPosition(-UI_MARGIN, UI_LIST_Y);
		mainWindow->Append(thumbImg);
		
		// PLX desc/year
		fileYear = new GuiText(NULL, 16, UI_TEXT_SOFT);
		fileYear->SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM);
		fileYear->SetPosition(-UI_MARGIN, -(UI_BAR_TALL_H+4));
		
		fileInfo = new GuiText(NULL, 14, UI_TEXT);
		fileInfo->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
		fileInfo->SetPosition(screenwidth - UI_MARGIN - UI_COVER, -(UI_BAR_TALL_H+24));
		fileInfo->SetWrap(true, UI_COVER);
		mainWindow->Append(fileInfo);
		mainWindow->Append(fileYear);
	} else if ((menu == MENU_BROWSE_VIDEOS || menu == MENU_BROWSE_MUSIC) && WiiSettings.artwork) {
		thumbImg = new GuiImage;
		thumbImg->SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
		thumbImg->SetVisible(false);
		thumbImg->SetPosition(-UI_MARGIN, UI_LIST_Y);
		mainWindow->Append(thumbImg);
		
		fileYear = new GuiText(NULL, 16, UI_TEXT_SOFT);
		fileYear->SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM);
	//	fileYear->SetVisible(false);
		fileYear->SetPosition(-UI_MARGIN, -(UI_BAR_TALL_H+4));
		// description
		fileInfo = new GuiText(NULL, 14, UI_TEXT);
		fileInfo->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	//	fileInfo->SetVisible(false);
		fileInfo->SetPosition(screenwidth - UI_MARGIN - UI_COVER, -(UI_BAR_TALL_H+24));
		fileInfo->SetWrap(true, UI_COVER);
		mainWindow->Append(fileInfo);
		mainWindow->Append(fileYear);
	}

	if(VideoImgVisible() && menu != MENU_BROWSE_MUSIC) // a video is loaded
	{
		if(!nowPlaying->IsVisible())
		{
			// This fixes the filenames with a "."
			if(!WiiSettings.hideExtensions)
				StripExt(loadedFileDisplay);
			
			nowPlaying->SetText(loadedFileDisplay);
			nowPlaying->SetVisible(true);
		}

		backBtn.SetLabel(nowPlaying, 1);
		mainWindow->Append(&backBtn);
	}
	ResumeGui();

	// populate initial directory listing

	// check if USB drive is not yet mounted - delay if not
	static bool firstLoad = true;
	if(firstLoad && strncmp(browser.dir, "usb", 3) == 0 && !ChangeInterface(browser.dir, false))
	{
		firstLoad = false; // only do this on initial application load
		
		// wait to see if USB mounts soon
		int progsleep = 400000;

		while(progsleep > 0 && !guiShutdown)
		{
			if(ChangeInterface(browser.dir, false))
				break;
			usleep(THREAD_SLEEP);
			progsleep -= THREAD_SLEEP;
		}

		// still not mounted - wait an additional 8 seconds
		if(!ChangeInterface(browser.dir, false))
		{
			mainWindow->Append(disabled);
			mainWindow->SetState(STATE_DISABLED);
			ShowAction("Loading...");
			u64 start = gettime();
			usleep(THREAD_SLEEP);

			while(diff_sec(start, gettime()) < 8 && !guiShutdown)
			{
				if(ChangeInterface(browser.dir, false))
					break;
				usleep(THREAD_SLEEP);
			}
		}
	}

	if(wiitls_is_http_url(browser.dir))
	{
		mainWindow->Append(disabled);
		mainWindow->SetState(STATE_DISABLED);
		ShowAction("Loading...");
	}

	BrowserChangeFolder(false);

	if(mainWindow->Find(disabled))
	{
		CancelAction();
		mainWindow->Remove(disabled);
		mainWindow->SetState(STATE_DEFAULT);
	}

	if(findLoadedFile == 2)
	{
		findLoadedFile = 0;
		fileBrowser->TriggerUpdate();
	}

	SuspendGui();
	mainWindow->Append(fileBrowser);
	mainWindow->Append(&upOneLevelBtn);
	ResumeGui();

	if(menu == MENU_BROWSE_MUSIC || menu == MENU_BROWSE_ONLINEMEDIA)
	{
		SuspendGui();
		audiobar->SetState(STATE_DEFAULT);
		HideAudioVolumeLevelBar();

		if(menu == MENU_BROWSE_MUSIC) // add playlist functionality
		{
			audiobarPlaylistBtn->SetVisible(true);
			audiobarModeBtn->SetVisible(true);
			audiobarBackwardBtn->SetVisible(true);
			audiobarForwardBtn->SetVisible(true);
			audiobarPlaylistBtn->SetState(STATE_DEFAULT);
			audiobarModeBtn->SetState(STATE_DEFAULT);
			audiobarBackwardBtn->SetState(STATE_DEFAULT);
			audiobarForwardBtn->SetState(STATE_DEFAULT);
			audiobarPauseBtn->SetPosition(104-4, UI_AUDIO_ROW);   // restart, pause, next
			audiobarForwardBtn->SetPosition(156-4, UI_AUDIO_ROW);
			mainWindow->Append(&playlistAddBtn);
			mainWindow->Append(&playlistResetBtn);
			UpdateAudiobarModeBtn();
			mainWindow->Append(audiobar);
		}
		else // hide playlist functionality for online media area
		{
			mainWindow->Append(&pandoraUpBtn);
			mainWindow->Append(&pandoraDownBtn);
			audiobarPauseBtn->SetPosition(52-4, UI_AUDIO_ROW);     // pause, then skip (Pandora)
			audiobarForwardBtn->SetPosition(104-4, UI_AUDIO_ROW);
			audiobarPlaylistBtn->SetVisible(false);
			audiobarModeBtn->SetVisible(false);
			audiobarBackwardBtn->SetVisible(false);
			audiobarForwardBtn->SetVisible(false);
			audiobarPlaylistBtn->SetState(STATE_DISABLED);
			audiobarModeBtn->SetState(STATE_DISABLED);
			audiobarBackwardBtn->SetState(STATE_DISABLED);
			audiobarForwardBtn->SetState(STATE_DISABLED);

			if(wiiAudioOnly())
				mainWindow->Append(audiobar);
		}
		
		if(wiiGetTimeLength() == 0)
		{
			audiobarProgressBtn->SetVisible(false);
			audiobarProgressBtn->SetState(STATE_DISABLED);
			audiobarProgressLeftImg->SetVisible(false);
			audiobarProgressMidImg->SetVisible(false);
		}
		ResumeGui();
	}

	while(menuCurrent == menu && !guiShutdown)
	{
		usleep(THREAD_SLEEP);

		char youtubeWhy[220];
		if(menu == MENU_BROWSE_ONLINEMEDIA && YouTubeTakeError(youtubeWhy, sizeof(youtubeWhy))) // yt1: a video broke off
			ErrorPrompt(youtubeWhy);

		BrowseTitle(menu, false);
		SetBarTall(menuWindow->Find(audiobar));

		// the Pandora or Radio tab was picked while this section is already on screen:
		// go to that folder (for Pandora this also reads the station list again)
		if(onlineJump == 1 && menu == MENU_BROWSE_ONLINEMEDIA && screenwidth > 640)
			goto done; // tim46: Pandora has pages of its own (WiiMenu goes there)
		if(onlineJump && menu == MENU_BROWSE_ONLINEMEDIA)
		{
			const char *want = (onlineJump == 1) ? PANDORA_FOLDER "/" : "";
			onlineJump = 0;
			fileBrowser->SetState(STATE_DISABLED);
			strcpy(browser.dir, want);
			BrowserChangeFolder(false);
			fileBrowser->ResetState();
			continue;
		}

		if(findLoadedFile == 2)
		{
			findLoadedFile = 0;
			fileBrowser->TriggerUpdate();
		}

		// devices were inserted or removed - update the filebrowser!
		if(devicesChanged)
		{
			devicesChanged = false;

			// video is no longer loaded - remove back button
			if(mainWindow->Find(&backBtn) && !VideoImgVisible())
			{
				SuspendGui();
				mainWindow->Remove(&backBtn);
				ResumeGui();
			}

			if(!ChangeInterface(browser.dir, SILENT))
			{
				fileBrowser->SetState(STATE_DISABLED);
	
				if(!BrowserChangeFolder(false))
					goto done;
	
				fileBrowser->ResetState();
			}
		}

		// up one level
		if(upOneLevelBtn.GetState() == STATE_CLICKED)
		{
			upOneLevelBtn.ResetState();

			// from the top of a section, Back goes to the Home screen
			if(screenwidth > 640 && (browser.dir[0] == 0 ||
				(menu == MENU_BROWSE_ONLINEMEDIA && PandoraIsFolder(browser.dir))))
			{
				ChangeMenu(MENU_HOME);
				continue;
			}

			if(browser.selIndex && browser.selIndex->file && wiitls_is_http_url(browser.selIndex->file))
			{
				mainWindow->Append(disabled);
				mainWindow->SetState(STATE_DISABLED);
				ShowAction("Loading...");
			}
			if(browser.dir[0] != 0)
			{
				fileBrowser->SetState(STATE_DISABLED);
				browser.selIndex = browser.first;
				if(!BrowserChangeFolder())
				{
					CancelAction();
					mainWindow->Remove(disabled);
					mainWindow->SetState(STATE_DEFAULT);
					goto done;
				}
			}
			fileBrowser->ResetState();
			CancelAction();
			mainWindow->Remove(disabled);
			mainWindow->SetState(STATE_DEFAULT);
		}

		// update file browser based on arrow buttons
		// request guiShutdown if A button pressed on a file
		for(int i=0; i<pagesize; i++)
		{
			if(fileBrowser->fileList[i]->GetState() == STATE_CLICKED)
			{
				fileBrowser->fileList[i]->ResetState();

				// check corresponding browser entry
				if(menu == MENU_BROWSE_ONLINEMEDIA && screenwidth > 640 && browser.dir[0] == 0 && browser.selIndex &&
					browser.selIndex->file && browser.selIndex->type == TYPE_FOLDER && strcmp(browser.selIndex->file, PANDORA_FOLDER) == 0)
				{
					onlineJump = 1; // the Pandora folder in the radio list
					goto done;
				}
				if(!browser.selIndex || !browser.selIndex->file || browser.selIndex->type == TYPE_FOLDER)
				{
					fileBrowser->SetState(STATE_DISABLED);

					if(!BrowserChangeFolder())
						goto done;

					fileBrowser->ResetState();
					continue;
				}

				if(browser.selIndex->type == TYPE_SEARCH)
				{
					char query[100] = {0};
					char escquery[100*3+1];
					OnScreenKeyboard(query, 100);

					if(query[0] == 0)
						continue;

					if(YouTubeIsSearch(browser.selIndex->file)) // yt1
					{
						if(SearchYouTube(query))
						{
							fileBrowser->SetState(STATE_DISABLED);
							strcpy(browser.dir, YOUTUBE_FOLDER "/");
							BrowserChangeFolder(false);
							BrowseTitle(menu, true); // the heading says what was searched for
							fileBrowser->ResetState();
						}
						continue;
					}

					strcpy(origname, browser.selIndex->file); // save original URL
					url_escape_string(escquery, query); // escape the string for use in a URL

					//check original url for first asterisk, wildcard
					bool wild = false;
					char *dCh = strstr(browser.selIndex->file, "*");
					if(dCh != NULL)
						wild = true; // append query replacing asterisk
					if(wild) {
						char* loc_ast;
						loc_ast = strrchr(browser.selIndex->file,'*');
						if (loc_ast != NULL)
						*loc_ast = 0;
					}

					// append query to search URL
					char tmp[1024];
					if(wild)
						snprintf(tmp, 1024, "%s%s%s", browser.selIndex->file, escquery, dCh+1);
					else
						snprintf(tmp, 1024, "%s%s", browser.selIndex->file, escquery);
					mem2_free(browser.selIndex->file, MEM2_BROWSER);
					browser.selIndex->file = mem2_strdup(tmp, MEM2_BROWSER);
				}

				// this is a file
				char ext[7];
				GetExt(browser.selIndex->file, ext);
				int numItems = 0;

				// Tim's build: a Pandora station - fetch its first songs and play
				bool pandoraStation = strncmp(browser.selIndex->file, PANDORA_PREFIX, strlen(PANDORA_PREFIX)) == 0;
				if(pandoraStation)
				{
					char name[128];
					GetDisplay(browser.selIndex, name, 128);
					if(!StartPandoraStation(browser.selIndex->file + strlen(PANDORA_PREFIX), name))
						continue;
				}
				bool youtubeVideo = YouTubeIsVideo(browser.selIndex->file); // yt1
				if(youtubeVideo)
				{
					char name[128];
					GetDisplay(browser.selIndex, name, 128);
					if(!StartYouTubeVideo(browser.selIndex->file, name))
						continue;
				}

				/*if(strncmp(browser.selIndex->file, "http://www.youtube.", 19) == 0)
				{
					if(!mainWindow->Find(disabled))
						mainWindow->Append(disabled);
					mainWindow->SetState(STATE_DISABLED);
					ShowAction("Loading...");

					char url[MAXPATHLEN + 1];

					if(LoadYouTubeFile(browser.selIndex->file, url))
					{
						snprintf(loadedFileDisplay, 128, "%s", browser.selIndex->display);
						strcpy(loadedFile, url);
						int res = LoadNewFile();
						strcpy(loadedFile, browser.selIndex->file);
						CancelAction();

						if(res == 1) // loaded a video file
							goto done;
					}
					CancelAction();
					mainWindow->Remove(disabled);
					mainWindow->SetState(STATE_DEFAULT);
					ErrorPrompt("Error loading YouTube file!");
					continue;
				}*/

				// identified as a playlist, or file is an unrecognized audio or video extension or allowed protocol
				// parse as a playlist
				if(!pandoraStation && !IsAllowedExt(ext) && 
					(browser.selIndex->type == TYPE_PLAYLIST ||
					IsPlaylistExt(ext) || 
					!IsAllowedProtocol(browser.selIndex->file) || 
					(wiitls_is_http_url(browser.selIndex->file) && !IsInternetStream(browser.selIndex->file)
						&& !browser.selIndex->isStream))
					)
				{
					if(wiitls_is_http_url(browser.selIndex->file))
					{
						mainWindow->Append(disabled);
						mainWindow->SetState(STATE_DISABLED);
						ShowAction("Loading...");
					}

					fileBrowser->SetState(STATE_DISABLED);
					numItems = BrowserChangeFolder();

					if(numItems > 1)
					{
						char ext2[7];
						GetExt(browser.first->next->file, ext2);
						// let's load this one file
						if(numItems == 2 && IsPlaylistExt(ext) && !IsPlaylistExt(ext2)) 
						{
							snprintf(loadedFile, 1024, "%s", browser.first->next->file);
							GetDisplay(browser.first->next, loadedFileDisplay, 128);
							// go up one level
							browser.selIndex = 0;
							BrowserChangeFolder();
							fileBrowser->ResetState();
						}
						else
						{
							CancelAction();
							mainWindow->Remove(disabled);
							mainWindow->SetState(STATE_DEFAULT);
							fileBrowser->ResetState();
							continue;
						}
					}
					else if(browser.selIndex->type != TYPE_FILE)
					{
						CancelAction();
						mainWindow->Remove(disabled);
						mainWindow->SetState(STATE_DEFAULT);

						if(browser.selIndex->type == TYPE_SEARCH)
						{
							strcpy(browser.selIndex->file, origname); // restore original URL
							InfoPrompt("No Results Found", "Your search did not match any media files.");
						}
						fileBrowser->ResetState();
						continue;
					}
				}

				if(numItems == 0 && !pandoraStation && !youtubeVideo) // these two have set loadedFile already
				{
					if(menuCurrent == MENU_BROWSE_VIDEOS) 
					{
						char aux[1024];
						GetFullPath(browser.selIndex, aux);
						if(strcmp(loadedFile, aux) == 0)
						{
							ResumeMPlayerFile();
							// wait until MPlayer is ready to take control (or return control)
							while(!guiShutdown && controlledbygui != 1)
								usleep(THREAD_SLEEP);

							goto done;
						}
					}

					GetFullPath(browser.selIndex, loadedFile);
					GetDisplay(browser.selIndex, loadedFileDisplay, 128);
				}

				browserMusic.selIndex = MusicPlaylistFindIndex(loadedFile);

				if(!mainWindow->Find(disabled))
					mainWindow->Append(disabled);
				mainWindow->SetState(STATE_DISABLED);

				ShowAction("Loading...");
				u64 loadStart = gettime();
				if(pandoraStation)
					StreamLogNote("station change: loading the first song");
				int res = LoadNewFile();
				if(youtubeVideo && res != 1)
				{
					StreamLogNote("YouTube: the player did not start the video (%d)", res);
					YouTubeCancel();
				}
				if(pandoraStation)
					StreamLogNote("station change: first song %s after %d ms", res == 2 ? "playing" : "NOT playing",
						(int)diff_msec(loadStart, gettime()));
				CancelAction();

				if(res == 1) // loaded a video file
					goto done;

				mainWindow->Remove(disabled);
				mainWindow->SetState(STATE_DEFAULT);

				if(res == 2) // loaded an audio-only file
				{
					selectLoadedFile = true;
					FindFile();

					// show the audio bar, if it is not up yet
					if(!menuWindow->Find(audiobar)) // (tim69: not mainWindow, which may be the screensaver)
					{
						SuspendGui();
						menuWindow->Remove(&backBtn);
						menuWindow->Append(audiobar);
						
				// Trigger a refresh to avoid audiobar clipping some files.
				//ChangeMenuNoHistory(MENU_BROWSE_ONLINEMEDIA);
				//selectLoadedFile = true;
				//FindFile();
				//UpdateBrowser();
						
						ResumeGui();
						break;
					}
				}
				else if(mainWindow->Find(&backBtn) && !VideoImgVisible()) // video is no longer loaded
				{
					// remove back button
					SuspendGui();
					mainWindow->Remove(&backBtn);
					ResumeGui();
					break;
				}
			}

			if((menu == MENU_BROWSE_ONLINEMEDIA && update_art) || (menu == MENU_BROWSE_ONLINEMEDIA && browser.selIndex != currentIndex)
				|| ((WiiSettings.artwork && (menu == MENU_BROWSE_VIDEOS || menu == MENU_BROWSE_MUSIC)) && browser.selIndex != currentIndex))
			{	
				currentIndex = browser.selIndex;
				thumbIndex = NULL;
				// Tunein dynamic art
				if(!update_art) {
					isTunein = false;
					isYggdrasil = false;
					isAnisonFM = false;
					isCVGM = false;
					artTimer = 0;
					transactionid[0] = 0;
				}
				
				if(WiiSettings.descTxt != NULL) {
				//	WiiSettings.descTxt = NULL; //crashes
					fileInfo->SetText(NULL);
					memset(WiiSettings.descTxt, 0, sizeof(WiiSettings.descTxt));
				}
				if(WiiSettings.yearNum != NULL) {
				//	WiiSettings.yearNum = NULL;
					fileYear->SetText(NULL);
					memset(WiiSettings.yearNum, 0, sizeof(WiiSettings.yearNum));
				}
				
			//	ShowAreaInfo(MEM2_DESC);
				//ClearMem2Area(MEM2_DESC);

				if(currentIndex && currentIndex->image)
				{
					char ext[7];
					GetExt(currentIndex->image, ext);
					if(IsImageExt(ext))	thumbIndex = browser.selIndex;
				}
				thumbLoad = true;
				update_art = false;
			}
		}
		//timer for banner ss
		

		if(menu == MENU_BROWSE_ONLINEMEDIA && !VideoImgVisible() && mainWindow->Find(&backBtn)) // yt1: its video has been closed
		{
			SuspendGui();
			mainWindow->Remove(&backBtn);
			ResumeGui();
			backBtn.ResetState();
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			backBtn.ResetState();
			ResumeMPlayerFile(); // go back to MPlayer

			// wait until MPlayer is ready to take control (or return control)
			while(!guiShutdown && controlledbygui != 1)
				usleep(THREAD_SLEEP);
		}

		if(playlistAddBtn.GetState() == STATE_CLICKED)
		{
			playlistAddBtn.ResetState();
			BROWSERENTRY *addIndex = browser.selIndex;

			// Select All: + on the ".." row queues every song in this folder,
			// or unqueues them all if they are already queued.
			if(addIndex && addIndex == browser.first && browser.first->next)
			{
				bool allQueued = true;
				for(BROWSERENTRY *e = browser.first->next; e; e = e->next)
				{
					if(e->type != TYPE_FOLDER && e->icon != ICON_FILE_CHECKED)
					{
						allQueued = false;
						break;
					}
				}

				ShowAction(allQueued ? "Removing folder from playlist..." : "Adding folder to playlist...");
				for(BROWSERENTRY *e = browser.first->next; e; e = e->next)
				{
					if(e->type == TYPE_FOLDER)
						continue;
					if(allQueued)
						MusicPlaylistDequeue(e);
					else if(e->icon != ICON_FILE_CHECKED)
						MusicPlaylistEnqueue(e);
				}
				CancelAction();
				fileBrowser->TriggerUpdate();
			}
			else if(addIndex && addIndex != browser.first)
			{
				if(addIndex->icon == ICON_FILE_CHECKED || 
					addIndex->icon == ICON_FOLDER_CHECKED)
				{
					MusicPlaylistDequeue(addIndex);
				}
				else
				{
					ShowAction("Adding files to playlist...");
					MusicPlaylistEnqueue(addIndex);
					CancelAction();
				}
				fileBrowser->TriggerUpdate();
			}
		}

		if(playlistResetBtn.GetState() == STATE_CLICKED)
		{
			playlistResetBtn.ResetState();

			ResetMusic();

			if ((browser.dir[0] != 0)
			    && (strcmp(browser.first->display, "Exit Playlist") == 0))
			{
				fileBrowser->SetState(STATE_DISABLED);
				browser.selIndex = browser.first;
				if(!BrowserChangeFolder())
				{
					CancelAction();
					mainWindow->Remove(disabled);
					mainWindow->SetState(STATE_DEFAULT);
					goto done;
				}
			}
			fileBrowser->ResetState();
			CancelAction();
			mainWindow->Remove(disabled);
			mainWindow->SetState(STATE_DEFAULT);
		}

		if(!mainWindow->Find(audiobar))
			continue; // updating audio bar elements is not required

		if(audiobarPauseBtn->GetState() == STATE_CLICKED)
		{
			audiobarPauseBtn->ResetState();

			if(wiiAudioOnly())
			{
				wiiPause();
			}
			else if(browserMusic.numEntries > 0)
			{
				// start playlist
				if(!mainWindow->Find(disabled))
					mainWindow->Append(disabled);
				mainWindow->SetState(STATE_DISABLED);
				ShowAction("Loading...");

				FindNextFile(false);
				LoadNewFile();

				CancelAction();
				mainWindow->Remove(disabled);
				mainWindow->SetState(STATE_DEFAULT);
			}
		}

		if(!wiiIsPlaying() || wiiIsPaused() || !wiiAudioOnly())
		{
			if(play != 1)
			{
				audiobarPauseImg->SetImage(actionbarPlayW);
				audiobarPauseTip->SetText("Play");
				play = 1;
			}
		}
		else
		{
			if(play != 0)
			{
				audiobarPauseImg->SetImage(actionbarPauseW);
				audiobarPauseTip->SetText("Pause");
				play = 0;
			}
		}

		if(wiiAudioOnly() || (browserMusic.numEntries > 0 && menu == MENU_BROWSE_MUSIC))
		{
			if(audiobarPauseBtn->GetAlpha() == 128 || audiobarPauseBtn->GetState() == STATE_DISABLED)
			{
				audiobarPauseBtn->SetState(STATE_DEFAULT);
				audiobarPauseBtn->SetAlpha(255);
			}
		}
		else
		{		
			if(audiobarPauseBtn->GetAlpha() == 255 || audiobarPauseBtn->GetState() != STATE_DISABLED)
			{
				audiobarPauseBtn->SetState(STATE_DISABLED);
				audiobarPauseBtn->SetAlpha(128);
			}
		}
		
		if(wiiAudioOnly())
		{
			if(wiiGetTimeLength() > 0)
			{
				if(audiobarProgressBtn->GetAlpha() == 128)
				{
					audiobarProgressBtn->SetState(STATE_DEFAULT);
					audiobarProgressBtn->SetAlpha(255);
				}
			}
			else
			{
				if(audiobarProgressBtn->GetState() != STATE_DISABLED)
				{
					audiobarProgressBtn->SetState(STATE_DISABLED);
					audiobarProgressBtn->SetAlpha(128);
					audiobarProgressLeftImg->SetVisible(false);
					audiobarProgressMidImg->SetTile(0);
					audiobarProgressLineImg->SetVisible(false);
					audiobarProgressRightImg->SetVisible(false);
				}
			}
		}
		else
		{
			if(audiobarProgressBtn->GetAlpha() == 255 || audiobarProgressBtn->GetState() != STATE_DISABLED)
			{
				audiobarProgressBtn->SetState(STATE_DISABLED);
				audiobarProgressBtn->SetAlpha(128);
				audiobarProgressLeftImg->SetVisible(false);
				audiobarProgressMidImg->SetTile(0);
				audiobarProgressLineImg->SetVisible(false);
				audiobarProgressRightImg->SetVisible(false);
			}
		}

		if(menu == MENU_BROWSE_ONLINEMEDIA)
		{
			// Tim's build: Pandora controls - skip button on the audio bar, + / - for thumbs
			bool pandora = wiiAudioOnly() && PandoraIsSong(loadedFile);
			bool skip = false;

			if(pills && pandoraUpBtn.IsVisible() != pandora)
			{
				pandoraUpBtn.SetVisible(pandora);
				pandoraDownBtn.SetVisible(pandora);
			}

			// The skip button: there, lit and working while a Pandora song plays. (Until tim28
			// the queue code further down switched it off again on every pass, because the
			// music queue is empty here: it showed greyed out and did not react.)
			if(audiobarForwardBtn->IsVisible() != pandora || (pandora && audiobarForwardBtn->GetAlpha() != 255))
			{
				audiobarForwardBtn->SetVisible(pandora);
				audiobarForwardBtn->SetState(pandora ? STATE_DEFAULT : STATE_DISABLED);
				audiobarForwardBtn->SetAlpha(pandora ? 255 : 128);
			}
			if(audiobarForwardBtn->GetState() == STATE_CLICKED)
			{
				audiobarForwardBtn->ResetState();
				skip = pandora;
			}
			if(pandoraUpBtn.GetState() == STATE_CLICKED)
			{
				pandoraUpBtn.ResetState();
				if(pandora)
				{
					ShowAction("Thumbs up...");
					int r = PandoraRateCurrent(true);
					CancelAction();
					if(r < 0)
						ErrorPrompt(PandoraError());
					else
						nowPlayingSet = false; // show the thumbs up
				}
			}
			if(pandoraDownBtn.GetState() == STATE_CLICKED)
			{
				pandoraDownBtn.ResetState();
				if(pandora)
				{
					ShowAction("Thumbs down - skipping...");
					int r = PandoraRateCurrent(false);
					CancelAction();
					if(r < 0)
						ErrorPrompt(PandoraError());
					skip = true;
				}
			}
			if(skip)
			{
				if(!mainWindow->Find(disabled))
					mainWindow->Append(disabled);
				mainWindow->SetState(STATE_DISABLED);
				ShowAction("Next song...");
				StopMPlayerFile(); // end this song
				while(controlledbygui == 2) // wait for song to end
					usleep(THREAD_SLEEP);
				if(!FindNextFile(true))
				{
					CancelAction();
					ErrorPrompt(PandoraError());
				}
				else
					CancelAction();
				mainWindow->Remove(disabled);
				mainWindow->SetState(STATE_DEFAULT);
			}
			continue;
		}

		if(audiobarPlaylistBtn->GetState() == STATE_CLICKED)
		{
			audiobarPlaylistBtn->ResetState();
			SuspendParseThread();
			MusicPlaylistLoad();
			FindFile();
			fileBrowser->TriggerUpdate();
		}

		if(audiobarBackwardBtn->GetState() == STATE_CLICKED)
		{
			audiobarBackwardBtn->ResetState();
			wiiSeekPos(0);
		}

		if(audiobarForwardBtn->GetState() == STATE_CLICKED)
		{
			audiobarForwardBtn->ResetState();

			if(browserMusic.numEntries > 0)
			{
				if(wiiAudioOnly())
				{
					StopMPlayerFile(); // end this song
					while(controlledbygui == 2) // wait for song to end
						usleep(THREAD_SLEEP);
					FindNextFile(true); // find next song
				}
				else
				{
					// start playlist
					if(!mainWindow->Find(disabled))
						mainWindow->Append(disabled);
					mainWindow->SetState(STATE_DISABLED);
					ShowAction("Loading...");

					FindNextFile(false);
					LoadNewFile();

					CancelAction();
					mainWindow->Remove(disabled);
					mainWindow->SetState(STATE_DEFAULT);
				}
			}
		}

		if(audiobarModeBtn->GetState() == STATE_CLICKED)
		{
			audiobarModeBtn->ResetState();
			WiiSettings.playOrder++;
			if(WiiSettings.playOrder > PLAY_THROUGH)
				WiiSettings.playOrder = PLAY_SINGLE;

			UpdateAudiobarModeBtn();
		}

		if(menu == MENU_BROWSE_ONLINEMEDIA)
		{
			// Online: the forward button is Pandora's skip, looked after above
		}
		else if(browserMusic.numEntries > 0)
		{
			if(browserMusic.numEntries == 1)
			{
				if(audiobarForwardBtn->GetAlpha() == 255 || audiobarForwardBtn->GetState() != STATE_DISABLED)
				{
					audiobarForwardBtn->SetState(STATE_DISABLED);
					audiobarForwardBtn->SetAlpha(128);
				}
			}
			else if(audiobarForwardBtn->GetAlpha() == 128)
			{
				audiobarForwardBtn->SetState(STATE_DEFAULT);
				audiobarForwardBtn->SetAlpha(255);
			}
		}
		else
		{
			if(audiobarForwardBtn->GetAlpha() == 255 || audiobarForwardBtn->GetState() != STATE_DISABLED)
			{
				audiobarForwardBtn->SetState(STATE_DISABLED);
				audiobarForwardBtn->SetAlpha(128);
			}
		}

		if(wiiAudioOnly())
		{
			audiobarNowPlayingBtn->SetState(STATE_DEFAULT);

			if(wiiGetTimeLength() > 0)
			{
				if(audiobarBackwardBtn->GetAlpha() == 128)
				{
					audiobarBackwardBtn->SetState(STATE_DEFAULT);
					audiobarBackwardBtn->SetAlpha(255);
				}
			}
			else
			{
				if(audiobarBackwardBtn->GetState() != STATE_DISABLED)
				{
					audiobarBackwardBtn->SetState(STATE_DISABLED);
					audiobarBackwardBtn->SetAlpha(128);
				}
			}
		}
		else
		{
			if(audiobarBackwardBtn->GetState() != STATE_DISABLED)
			{
				audiobarBackwardBtn->SetState(STATE_DISABLED);
				audiobarBackwardBtn->SetAlpha(128);
			}

			if(audiobarNowPlayingBtn->IsVisible())
				audiobarNowPlayingBtn->SetVisible(false);
		}
	}
done:
	SuspendParseThread(); // halt parsing
	SuspendGui();
	if(menu == MENU_BROWSE_ONLINEMEDIA || (WiiSettings.artwork && (menu == MENU_BROWSE_VIDEOS || menu == MENU_BROWSE_MUSIC)))
	{
		thumbThreadHalt = 1;
		LWP_JoinThread(thumbthread, NULL);
		thumbthread = LWP_THREAD_NULL;
		mainWindow->Remove(thumbImg);
		delete thumbImg;
		thumbImg = noThumb;
		// Prevent year/desc to remain stuck in some cases
		mainWindow->Remove(fileYear);
		mainWindow->Remove(fileInfo);
	}
	mainWindow->Remove(fileBrowser);
	mainWindow->Remove(&upOneLevelBtn);
	delete fileBrowser;
	fileBrowser = NULL;

	if(VideoImgVisible())
		mainWindow->Remove(&backBtn);

	mainWindow->Remove(audiobar);

	if(menu == MENU_BROWSE_MUSIC) // remove playlist functionality
	{
		mainWindow->Remove(&playlistAddBtn);
		mainWindow->Remove(&playlistResetBtn);
	}
	else if(menu == MENU_BROWSE_ONLINEMEDIA)
	{
		mainWindow->Remove(&pandoraUpBtn);
		mainWindow->Remove(&pandoraDownBtn);
		audiobarForwardBtn->SetVisible(false);
	}

	if(guiShutdown)
		SaveFolder();
}

/****************************************************************************
 * tim46: the Pandora pages, in blue, after Tim's photos of Pandora on his
 * Roku: the stations as thumbnails with when each was last played, the song
 * that is playing with its cover, and an opening screen. Wide screens only;
 * on 4:3 Pandora is the list it was. What they draw is in pandoraview.cpp;
 * the stations, dates and pictures come from pandoraui.cpp.
 ***************************************************************************/
enum { PVI_TAB, PVI_TAB_OVER, PVI_TAB_ON, PVI_ROUND, PVI_ROUND_OVER, PVI_ROUND_ON, PVI_VOLUME, PVI_NEXT, PVI_PAUSE, PVI_PLAY,
	PVI_ONE, PVI_ONE_OVER, PVI_TRACK, PVI_LEFT, PVI_MID, PVI_RIGHT, PVI_LINE, PVI_BACK, PVI_BACK_OVER,
	PVI_SHUF_L, PVI_SHUF_L_OVER, PVI_SHUF_L_ON, PVI_SHUF_I, PVI_SHUF_I_OVER, PVI_SHUF_I_ON,
	PVI_MINUS_L, PVI_MINUS_L_OVER, PVI_PLUS_L, PVI_PLUS_L_OVER, PVI_MINUS_I, PVI_MINUS_I_OVER, PVI_PLUS_I, PVI_PLUS_I_OVER,
	PVI_ICON, PVI_ICON_ON = PVI_ICON + TAB_COUNT, PVI_COUNT };
static GuiImageData *pvData[PVI_COUNT];

// Turns the parts that every page shares (tabs, title, volume, pause, progress line...) blue,
// or back. Call with the GUI suspended.
static void PandoraLook(bool on)
{
	static const u8 *png[PVI_COUNT] = { pv_tab_png, pv_tab_over_png, pv_tab_on_png, pv_round_png, pv_round_over_png, pv_round_on_png,
		pv_volume_png, pv_next_png, pv_pause_png, pv_play_png, pv_pill_one_png, pv_pill_one_over_png, pv_prog_track_png,
		pv_prog_left_png, pv_prog_mid_png, pv_prog_right_png, pv_prog_line_png, pv_pill_b_png, pv_pill_b_over_png,
		pv_shuf_l_png, pv_shuf_l_over_png, pv_shuf_l_on_png, pv_shuf_i_png, pv_shuf_i_over_png, pv_shuf_i_on_png,
		pv_minus_l_png, pv_minus_l_over_png, pv_plus_l_png, pv_plus_l_over_png,
		pv_minus_i_png, pv_minus_i_over_png, pv_plus_i_png, pv_plus_i_over_png,
		pv_t_home_png, pv_t_videos_png, pv_t_music_png, pv_t_pandora_png, pv_t_radio_png, pv_t_dvd_png, pv_t_settings_png,
		pv_t_pandora_on_png };
	static GuiImage *img[TAB_COUNT*3 + 10];
	static int n = 0;

	if(on == pvLook)
		return;
	if(on)
	{
		for(int i = 0; i < PVI_COUNT; i++)
			pvData[i] = new GuiImageData(png[i]);
		n = 0;
		for(int i = 0; i < TAB_COUNT; i++)
		{
			bool here = i == TAB_PANDORA;
			GuiImage *a = img[n++] = new GuiImage(pvData[here ? PVI_TAB_ON : PVI_TAB]);
			GuiImage *b = img[n++] = new GuiImage(pvData[here ? PVI_TAB_ON : PVI_TAB_OVER]);
			GuiImage *ic = img[n++] = new GuiImage(pvData[here ? PVI_ICON_ON : PVI_ICON + i]);
			ic->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
			tabBtn[i]->SetImage(a);
			tabBtn[i]->SetImageOver(b);
			tabBtn[i]->SetIcon(ic);
		}
		GuiButton *btn[4] = { audiobarVolumeBtn, audiobarPauseBtn, audiobarForwardBtn, audiobarSaverBtn };
		static const int look[4][2] = { { PVI_ROUND, PVI_ROUND_OVER }, { PVI_ROUND_ON, PVI_ROUND_OVER },
			{ PVI_ROUND, PVI_ROUND_OVER }, { PVI_ONE, PVI_ONE_OVER } };
		for(int i = 0; i < 4; i++)
		{
			btn[i]->SetImage(img[n++] = new GuiImage(pvData[look[i][0]]));
			btn[i]->SetImageOver(i == 1 ? NULL : (img[n++] = new GuiImage(pvData[look[i][1]])));
		}
		audiobarVolumeImg->SetImage(pvData[PVI_VOLUME]);
		audiobarForwardImg->SetImage(pvData[PVI_NEXT]);
		audiobarPauseImg->SetImage(pvData[PVI_PAUSE]);
		audiobarProgressImg->SetImage(pvData[PVI_TRACK]);
		audiobarProgressLeftImg->SetImage(pvData[PVI_LEFT]);
		audiobarProgressMidImg->SetImage(pvData[PVI_MID]);
		audiobarProgressRightImg->SetImage(pvData[PVI_RIGHT]);
		audiobarProgressLineImg->SetImage(pvData[PVI_LINE]);
		bgImg->SetVisible(false);
		barImg->SetVisible(false);
		audiobarNowPlayingBtn->SetPosition(NOWPLAYING_X, 2000); // the pages show the song their own way
	}
	else
	{
		for(int i = 0; i < TAB_COUNT; i++)
		{
			tabBtn[i]->SetImage(tabImg[i]);
			tabBtn[i]->SetImageOver(tabOverImg[i]);
			tabBtn[i]->SetIcon(NULL);
		}
		audiobarVolumeBtn->SetImage(volBtnBg);
		audiobarVolumeBtn->SetImageOver(volBtnBgOver);
		audiobarPauseBtn->SetImage(pauseBtnImg);
		audiobarPauseBtn->SetImageOver(pauseBtnOver);
		audiobarForwardBtn->SetImage(forwardBtnImg);
		audiobarForwardBtn->SetImageOver(forwardBtnOver);
		audiobarSaverBtn->SetImage(saverBtnImg);
		audiobarSaverBtn->SetImageOver(saverBtnOver);
		audiobarVolumeImg->SetImage(actionbarVolume);
		audiobarForwardImg->SetImage(actionbarForward);
		audiobarPauseImg->SetImage(actionbarPlayW);
		audiobarProgressImg->SetImage(progressTrackData);
		audiobarProgressLeftImg->SetImage(progressLeft);
		audiobarProgressMidImg->SetImage(progressMid);
		audiobarProgressRightImg->SetImage(progressRight);
		audiobarProgressLineImg->SetImage(progressLine);
		bgImg->SetVisible(true);
		barImg->SetVisible(true);
		audiobarNowPlayingBtn->SetPosition(NOWPLAYING_X, NOWPLAYING_Y);
		for(int i = 0; i < n; i++)
			delete img[i];
		n = 0;
		for(int i = 0; i < PVI_COUNT; i++)
		{
			delete pvData[i];
			pvData[i] = NULL;
		}
	}
	topTitle->SetColor(on ? UI_TEXT_ON_DARK : UI_TEXT);
	topPath->SetColor(on ? (GXColor){207, 220, 255, 255} : UI_TEXT_SOFT);
	audiobarSaverTxt->SetColor(on ? UI_TEXT_ON_DARK : UI_TEXT);
	audiobarTimeDone->SetColor(on ? UI_TEXT_ON_DARK : UI_TEXT);
	audiobarTimeTotal->SetColor(on ? UI_TEXT_ON_DARK : UI_TEXT);
	pvLook = on;
	if(!on)
	{
		tabLit = -1;
		LightTab(TabForMenu(menuCurrent));
	}
}

static void *PandoraPicThread(void *arg) // reads the pictures the pages want from the card
{
	GuiPandoraView *view = (GuiPandoraView *)arg;
	while(!thumbThreadHalt)
	{
		bool did = false;
		if(!ssArtUp && !ssIsActive)
			did = view->LoadPictures();
		usleep(did ? 5000 : 100000);
	}
	return NULL;
}

static void MenuPandora()
{
	static bool begun = false;  // Pandora has been opened since WiiMC started
	static u64 listAsked = 0;

	ShutoffRumble();
	ResetFiles();
	strcpy(browser.dir, PANDORA_FOLDER "/");
	browser.menu = MENU_BROWSE_ONLINEMEDIA;
	onlineJump = 0;

	if(!WiiSettings.pandoraEmail[0] || !WiiSettings.pandoraPassword[0])
	{
		ErrorPrompt("Enter your Pandora email and password in Settings > Online Media first.");
		ChangeMenu(MENU_HOME);
		return;
	}

	GuiPandoraView *view = new GuiPandoraView();
	GuiPandoraBack back(view);

	thumbImg = new GuiImage; // not shown here; the screensaver wants one
	thumbImg->SetVisible(false);

	GuiTrigger trigPlus;
	trigPlus.SetButtonOnlyTrigger(-1, WPAD_BUTTON_PLUS | WPAD_CLASSIC_BUTTON_PLUS, PAD_BUTTON_Y, CTR_BUTTON_Y);
	GuiTrigger trigMinus;
	trigMinus.SetButtonOnlyTrigger(-1, WPAD_BUTTON_MINUS | WPAD_CLASSIC_BUTTON_MINUS, PAD_BUTTON_X, CTR_BUTTON_X);

	SuspendGui();
	PandoraLook(true);

	GuiText upTxt("Back", 15, UI_TEXT_ON_DARK);
	upTxt.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	upTxt.SetPosition(44, 0);
	GuiImage upImg(pvData[PVI_BACK]);
	GuiImage upImgOver(pvData[PVI_BACK_OVER]);
	GuiButton upBtn(upImg.GetWidth(), upImg.GetHeight());
	upBtn.SetPosition(UI_MARGIN-4, UI_TOP_Y-4);
	upBtn.SetLabel(&upTxt);
	upBtn.SetImage(&upImg);
	upBtn.SetImageOver(&upImgOver);
	upBtn.SetTrigger(trigA);
	upBtn.SetTrigger(trigB);
	upBtn.SetSelectable(false);

	// dislike and like: with their names on the song's page, as symbols beside the stations
	GuiImage minusL(pvData[PVI_MINUS_L]), minusLO(pvData[PVI_MINUS_L_OVER]), minusI(pvData[PVI_MINUS_I]), minusIO(pvData[PVI_MINUS_I_OVER]);
	GuiImage plusL(pvData[PVI_PLUS_L]), plusLO(pvData[PVI_PLUS_L_OVER]), plusI(pvData[PVI_PLUS_I]), plusIO(pvData[PVI_PLUS_I_OVER]);
	GuiText minusTxt("Dislike", 15, UI_TEXT_ON_DARK);
	minusTxt.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	minusTxt.SetPosition(68, 0);
	GuiText plusTxt("Like", 15, UI_TEXT_ON_DARK);
	plusTxt.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	plusTxt.SetPosition(68, 0);
	GuiButton downBtn(minusL.GetWidth(), minusL.GetHeight());
	downBtn.SetTrigger(&trigMinus);
	downBtn.SetTrigger(trigA);
	downBtn.SetSelectable(false);
	downBtn.SetVisible(false);
	GuiButton likeBtn(plusL.GetWidth(), plusL.GetHeight());
	likeBtn.SetTrigger(&trigPlus);
	likeBtn.SetTrigger(trigA);
	likeBtn.SetSelectable(false);
	likeBtn.SetVisible(false);

	// tim63: channel shuffle: beside the tabs over the stations, in the bar on the song's page; white when on
	GuiTrigger trigTwo;
	trigTwo.SetButtonOnlyTrigger(-1, WPAD_BUTTON_2, 0, 0);
	GuiImage shufL(pvData[PVI_SHUF_L]), shufLO(pvData[PVI_SHUF_L_OVER]), shufLN(pvData[PVI_SHUF_L_ON]);
	GuiImage shufI(pvData[PVI_SHUF_I]), shufIO(pvData[PVI_SHUF_I_OVER]), shufIN(pvData[PVI_SHUF_I_ON]);
	GuiText shufTxt("Shuffle", 15, UI_TEXT_ON_DARK);
	shufTxt.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	shufTxt.SetPosition(68, 0);
	GuiButton shufBtn(shufI.GetWidth(), shufI.GetHeight());
	shufBtn.SetTrigger(&trigTwo);
	shufBtn.SetTrigger(trigA);
	shufBtn.SetSelectable(false);
	u64 shufSaid = 0; // when it was switched

	audiobar->SetState(STATE_DEFAULT);
	HideAudioVolumeLevelBar();
	audiobarPlaylistBtn->SetVisible(false);
	audiobarModeBtn->SetVisible(false);
	audiobarBackwardBtn->SetVisible(false);
	audiobarForwardBtn->SetVisible(false);
	audiobarPlaylistBtn->SetState(STATE_DISABLED);
	audiobarModeBtn->SetState(STATE_DISABLED);
	audiobarBackwardBtn->SetState(STATE_DISABLED);
	audiobarForwardBtn->SetState(STATE_DISABLED);

	mainWindow->Insert(&back, 2); // over the background (0: a paused video, 1: the grey page)
	mainWindow->Remove(topBar);   // the opening screen has only the Back button
	mainWindow->Remove(bottomBar);
	mainWindow->Append(view);
	mainWindow->Append(&upBtn);
	mainWindow->Append(&downBtn);
	mainWindow->Append(&likeBtn);
	mainWindow->ChangeFocus(view);
	ResumeGui();

	thumbThreadHalt = 0;
	LWP_CreateThread(&thumbthread, PandoraPicThread, view, thumbstack, TSTACK, 55);

	int laid = -1;           // the mode the buttons are laid out for
	int seen = -1;           // version of the station list on screen
	int play = -1;
	u64 heard = 0;           // when music was last playing
	u64 polled = 0;
	static PandoraSong ps;   // (large: not on the stack)
	static char station[64], name[128];
	char title[128] = "";
	int said = 0; // (tim66) the round of signing in that the opening screen has told of

	if(PandoraListState(NULL, 0) != PANDORA_LIST_READY)
	{
		if(!NetworkIsReady() && !InitializeNetwork(NOTSILENT))
		{
			ChangeMenu(MENU_HOME);
			goto leave;
		}
		PandoraListStart(false);
		listAsked = gettime();
	}
	else if(listAsked && diff_sec(listAsked, gettime()) > 30*60)
	{
		PandoraListStart(true); // the list from before is used meanwhile
		listAsked = gettime();
	}
	else if(!listAsked)
		listAsked = gettime(); // (it was read at launch)

	while(menuCurrent == MENU_BROWSE_ONLINEMEDIA && !guiShutdown)
	{
		usleep(THREAD_SLEEP);

		if(onlineJump == 2)
			break; // the Radio tab: WiiMenu goes there
		if(onlineJump == 1) // the Pandora tab, while here: back to the stations, and read the list again
		{
			onlineJump = 0;
			if(view->Mode() != PV_OPENING)
			{
				view->SetMode(PV_STATIONS);
				PandoraListStart(true);
				listAsked = gettime();
			}
		}

		// ---- opening
		int start = -1; // station to start
		bool autoStart = false;
		if(view->Mode() == PV_OPENING)
		{
			char err[256];
			int st = PandoraListState(err, sizeof(err));
			if(upBtn.GetState() == STATE_CLICKED)
			{
				upBtn.ResetState();
				ChangeMenu(MENU_HOME);
				continue;
			}
			if(st == PANDORA_LIST_FAILED || st == PANDORA_LIST_NONE)
			{
				ErrorPrompt(err[0] ? err : "Couldn't reach Pandora.");
				ChangeMenu(MENU_HOME);
				continue;
			}
			if(st != PANDORA_LIST_READY)
			{
				// tim66: the connection broke and it is trying again by itself
				if(PandoraListTry() > said)
				{
					said = PandoraListTry();
					if(said > 1)
						view->SetOpeningText("The connection dropped. Trying again");
				}
				continue;
			}

			seen = PandoraListVersion();
			SuspendGui();
			view->ReadStations();
			view->SetMode(PV_STATIONS);
			mainWindow->Append(bottomBar);
			mainWindow->Append(topBar);
			mainWindow->Append(&shufBtn);
			ResumeGui();
			PandoraArtShow(0, true);

			// Tim: "when Pandora first opens it should begin playing the last channel that was
			// most recently opened". Once after WiiMC starts, and only when nothing else is
			// playing (or paused, in the case of a video).
			if(!begun)
			{
				begun = true;
				if(!wiiAudioOnly() && !VideoImgVisible())
				{
					char last[64];
					snprintf(last, sizeof(last), "%s", WiiSettings.pandoraRecent);
					last[strcspn(last, ",")] = 0;
					start = view->Find(last);
					if(start < 0 && view->Count() > 0)
						start = 0; // none on this Wii yet: the one Pandora says was played last
					autoStart = true;
				}
			}
		}

		// ---- Back: from the song to the stations, from the stations to the Home screen
		if(upBtn.GetState() == STATE_CLICKED)
		{
			upBtn.ResetState();
			if(view->Mode() == PV_PLAYING)
				view->SetMode(PV_STATIONS);
			else
			{
				ChangeMenu(MENU_HOME);
				continue;
			}
		}

		// ---- a station, or the song in the bar, was picked
		int c = view->TakeClick();
		if(c == -2 && PandoraIsSong(loadedFile))
			view->SetMode(PV_PLAYING);
		else if(c >= 0)
			start = c;

		if(start >= 0 && view->Station(start, station, name))
		{
			char now[64];
			if(!autoStart && PandoraPlaying(now, sizeof(now)) && strcmp(now, station) == 0 && wiiAudioOnly())
				view->SetMode(PV_PLAYING); // it is playing already: show it
			else
			{
				if(autoStart)
					StreamLogNote("Pandora opened: starting the last station, \"%s\"", name);
				if(StartPandoraStation(station, name))
				{
					browserMusic.selIndex = NULL;
					if(!mainWindow->Find(disabled))
						mainWindow->Append(disabled);
					mainWindow->SetState(STATE_DISABLED);
					ShowAction("Loading...");
					u64 t0 = gettime();
					StreamLogNote("station change: loading the first song");
					int res = LoadNewFile();
					StreamLogNote("station change: first song %s after %d ms", res == 2 ? "playing" : "NOT playing",
						(int)diff_msec(t0, gettime()));
					CancelAction();
					if(res == 1)
						break;
					mainWindow->Remove(disabled);
					mainWindow->SetState(STATE_DEFAULT);
					if(res == 2 && !autoStart && !stationStartCancelled) // (cancelled: stay with the stations)
						view->SetMode(PV_PLAYING);
					polled = 0;
				}
				mainWindow->ChangeFocus(view);
			}
		}

		// ---- channel shuffle
		if(shufBtn.GetState() == STATE_CLICKED)
		{
			shufBtn.ResetState();
			WiiSettings.pandoraShuffle = !WiiSettings.pandoraShuffle;
			PandoraShuffleSwitched();
			SaveSettings(SILENT);
			shufSaid = gettime();
			polled = 0;
		}
		if(shufSaid && diff_sec(shufSaid, gettime()) >= 5)
			shufSaid = 0;

		// ---- what is playing
		bool playing = wiiAudioOnly();
		if(playing)
			heard = gettime();
		// (for a moment between two songs nothing plays: leave everything as it is)
		bool audio = playing || (heard && diff_sec(heard, gettime()) < 4 && PandoraIsSong(loadedFile));
		bool pandora = audio && PandoraIsSong(loadedFile);
		if(polled == 0 || diff_msec(polled, gettime()) >= 200)
		{
			polled = gettime();
			char now[64] = "";
			if(pandora)
				PandoraPlaying(now, sizeof(now));
			view->SetPlaying(now);
			if(!audio)
				view->SetSong(NULL);
			else if(PandoraSongInfo(loadedFile, &ps))
				view->SetSong(&ps);
			else if(!pandora) // music from the Music section goes on playing here
			{
				memset(&ps, 0, sizeof(ps));
				snprintf(ps.trackToken, sizeof(ps.trackToken), "file:%.500s", loadedFile);
				snprintf(ps.title, sizeof(ps.title), "%s", loadedFileDisplay);
				view->SetSong(&ps);
			}
			if(!pandora && view->Mode() == PV_PLAYING)
				view->SetMode(PV_STATIONS); // the music has stopped

			// new dates or a new order: at once unless the user is moving around in the stations
			int v = PandoraListVersion();
			if(v != seen && (view->Mode() != PV_STATIONS || !view->Moved()))
			{
				seen = v;
				view->ReadStations();
			}

			if(shufSaid) // it was just switched: say so for a moment
			{
				char every[64];
				snprintf(every, sizeof(every), "A new channel every %d songs", WiiSettings.pandoraShuffleSongs);
				SetTopTitle(WiiSettings.pandoraShuffle ? "Shuffle is on" : "Shuffle is off",
					WiiSettings.pandoraShuffle ? every : "Stays on one channel");
			}
			else if(view->Mode() == PV_PLAYING)
			{
				char tk[64], line[128];
				if(!view->Station(view->Find(now), tk, title))
					snprintf(title, sizeof(title), "Pandora");
				PandoraShuffleText(line, sizeof(line));
				SetTopTitle(title, line[0] ? line : "Pandora");
			}
			else
			{
				view->SelectedName(title);
				SetTopTitle("Pandora", title);
			}
		}

		// ---- the buttons in the bar
		int want = (audio ? 1 : 0) + (pandora ? 2 : 0) + (view->Mode() == PV_PLAYING ? 4 : 0) + (WiiSettings.pandoraShuffle ? 8 : 0);
		if(want != laid)
		{
			laid = want;
			bool song = view->Mode() == PV_PLAYING;
			SuspendGui();
			int x = (song ? 92 : 404) - UI_MARGIN - 4;
			audiobarPauseBtn->SetPosition(x, UI_AUDIO_ROW);
			audiobarForwardBtn->SetPosition(x + 52, UI_AUDIO_ROW);
			audiobarForwardBtn->SetVisible(pandora);
			audiobarForwardBtn->SetState(pandora ? STATE_DEFAULT : STATE_DISABLED);
			audiobarForwardBtn->SetAlpha(255);
			downBtn.SetImage(song ? &minusL : &minusI);
			downBtn.SetImageOver(song ? &minusLO : &minusIO);
			downBtn.SetLabel(song ? &minusTxt : NULL);
			downBtn.SetSize(song ? minusL.GetWidth() : minusI.GetWidth(), minusL.GetHeight());
			downBtn.SetPosition(song ? 414 : 504, UI_CTRL_Y-4);
			likeBtn.SetImage(song ? &plusL : &plusI);
			likeBtn.SetImageOver(song ? &plusLO : &plusIO);
			likeBtn.SetLabel(song ? &plusTxt : NULL);
			likeBtn.SetSize(song ? plusL.GetWidth() : plusI.GetWidth(), plusL.GetHeight());
			likeBtn.SetPosition(song ? 550 : 588, UI_CTRL_Y-4);
			downBtn.SetVisible(pandora);
			likeBtn.SetVisible(pandora);
			bool shuf = WiiSettings.pandoraShuffle != 0;
			shufBtn.SetImage(song ? (shuf ? &shufLN : &shufL) : (shuf ? &shufIN : &shufI));
			shufBtn.SetImageOver(shuf ? NULL : (song ? &shufLO : &shufIO));
			shufTxt.SetColor(shuf ? (GXColor){0x15, 0x2F, 0xB4, 255} : UI_TEXT_ON_DARK);
			shufBtn.SetLabel(song ? &shufTxt : NULL);
			shufBtn.SetSize(song ? shufL.GetWidth() : shufI.GetWidth(), shufL.GetHeight());
			shufBtn.SetPosition(song ? 270 : 370, song ? UI_CTRL_Y-4 : UI_TOP_Y-4);
			topTitle->SetMaxWidth(song ? UI_TITLE_W : 370 - UI_TITLE_X); // (room for the button)
			topPath->SetMaxWidth(song ? UI_TITLE_W : 370 - UI_TITLE_X);
			// tim69: on the page itself (menuWindow). While the screensaver is up, mainWindow is the screensaver:
			// after a pause between two songs the bar was put on top of the cover, and stayed there
			if(audio && !menuWindow->Find(audiobar))
			{
				menuWindow->Append(audiobar);
				audiobarProgressBtn->SetVisible(true);
				audiobarProgressBtn->SetState(STATE_DEFAULT);
				audiobarProgressBtn->SetAlpha(255);
				audiobarProgressMidImg->SetVisible(true);
				audiobarPauseBtn->SetState(STATE_DEFAULT);
				audiobarPauseBtn->SetAlpha(255);
			}
			else if(!audio)
				menuWindow->Remove(audiobar);
			ResumeGui();
			play = -1;
		}

		if(!mainWindow->Find(audiobar))
			continue;

		if(audiobarPauseBtn->GetState() == STATE_CLICKED)
		{
			audiobarPauseBtn->ResetState();
			if(playing)
				wiiPause();
		}
		int nowPlay = (playing && (!wiiIsPlaying() || wiiIsPaused())) ? 1 : 0;
		if(nowPlay != play)
		{
			play = nowPlay;
			audiobarPauseImg->SetImage(pvData[play ? PVI_PLAY : PVI_PAUSE]);
			audiobarPauseTip->SetText(play ? "Play" : "Pause");
		}

		bool skip = false;
		if(audiobarForwardBtn->GetState() == STATE_CLICKED)
		{
			audiobarForwardBtn->ResetState();
			skip = pandora;
		}
		if(likeBtn.GetState() == STATE_CLICKED)
		{
			likeBtn.ResetState();
			if(pandora)
			{
				ShowAction("Thumbs up...");
				int r = PandoraRateCurrent(true);
				CancelAction();
				if(r < 0)
					ErrorPrompt(PandoraError());
				polled = 0; // (the song's line says "liked" now)
			}
		}
		if(downBtn.GetState() == STATE_CLICKED)
		{
			downBtn.ResetState();
			if(pandora)
			{
				ShowAction("Thumbs down - skipping...");
				int r = PandoraRateCurrent(false);
				CancelAction();
				if(r < 0)
					ErrorPrompt(PandoraError());
				skip = true;
			}
		}
		if(skip)
		{
			if(!mainWindow->Find(disabled))
				mainWindow->Append(disabled);
			mainWindow->SetState(STATE_DISABLED);
			ShowAction("Next song...");
			StopMPlayerFile(); // end this song
			while(controlledbygui == 2) // wait for song to end
				usleep(THREAD_SLEEP);
			bool ok = FindNextFile(true);
			CancelAction();
			if(!ok)
				ErrorPrompt(PandoraError());
			mainWindow->Remove(disabled);
			mainWindow->SetState(STATE_DEFAULT);
			polled = 0;
		}
	}

leave:
	PandoraArtShow(0, false);
	SuspendParseThread();
	thumbThreadHalt = 1;
	SuspendGui();
	LWP_JoinThread(thumbthread, NULL);
	thumbthread = LWP_THREAD_NULL;
	mainWindow->Remove(disabled);
	mainWindow->SetState(STATE_DEFAULT);
	mainWindow->Remove(audiobar);
	mainWindow->Remove(&downBtn);
	mainWindow->Remove(&likeBtn);
	mainWindow->Remove(&shufBtn);
	topTitle->SetMaxWidth(UI_TITLE_W);
	topPath->SetMaxWidth(UI_TITLE_W);
	mainWindow->Remove(&upBtn);
	mainWindow->Remove(view);
	mainWindow->Remove(&back);
	mainWindow->Append(bottomBar);
	mainWindow->Append(topBar);
	audiobarForwardBtn->SetVisible(false);
	PandoraLook(false);
	delete view;
	delete thumbImg;
	thumbImg = noThumb;
	HideAudioVolumeLevelBar();

	if(guiShutdown)
		SaveFolder();
}

static void MenuDVD()
{
	ResumeGui();
	int device = -1;

	if(USBStorage_IsDVD())
	{
		if (ChangeInterface(DEVICE_DVD, -1, SILENT))
			device = DEVICE_DVD;
		else
			device = DEVICE_USB;
	}
	else if (ChangeInterface(DEVICE_DVD, -1, NOTSILENT))
	{
		device = DEVICE_DVD;
	}

	if (device == -1)
	{
		if(menuPrevious == MENU_DVD)
			menuPrevious = MENU_BROWSE_VIDEOS;
		UndoChangeMenu(); // go back to last menu
		return;
	}

	if(!wiiPlayingDVD())
	{
		if(WiiSettings.dvdMenu == 0)
			sprintf(loadedFile, "dvdnav://");
		else if(WiiSettings.dvdMenu == 1)
			sprintf(loadedFile, "dvd://"); // the main (longest) title
		else
			sprintf(loadedFile, "dvd://%d", WiiSettings.dvdMenu); // tim48: the title number chosen in Settings (it was ignored for a disc)

		if (device == DEVICE_DVD)
			sprintf(loadedDevice, "/dev/di");
		else
			sprintf(loadedDevice, "/dev/usb");

		sprintf(loadedFileDisplay, "DVD");
		mainWindow->SetState(STATE_DISABLED);
		mainWindow->Append(disabled);
		ShowAction("Loading...");
		ResetVideos();
		DisableVideoImg();
		LoadMPlayerFile();

		// wait until MPlayer is ready to take or return control
		while(!guiShutdown && controlledbygui != 1)
			usleep(THREAD_SLEEP);

		CancelAction();
		SuspendGui();

		if(!guiShutdown) // load failed
		{
			if(menuPrevious == MENU_DVD)
				menuPrevious = MENU_BROWSE_VIDEOS;
			UndoChangeMenu(); // go back to last menu
			mainWindow->Remove(disabled);
			mainWindow->SetState(STATE_DEFAULT);
			ErrorPrompt("Unrecognized DVD format!");
		}
	}
	else
	{
		UI_RESUME_BUTTON();

		SuspendGui();
		mainWindow->Append(&backBtn);
		ResumeGui();

		while(menuCurrent == MENU_DVD && !guiShutdown)
		{
			if(backBtn.GetState() == STATE_CLICKED)
			{
				backBtn.ResetState();
				ResumeMPlayerFile(); // go back to MPlayer

				// wait until MPlayer is ready to take control (or return control)
				while(!guiShutdown && controlledbygui != 1)
					usleep(THREAD_SLEEP);

				break;
			}
			usleep(THREAD_SLEEP);
		}
		CancelAction();
		SuspendGui();
		mainWindow->Remove(&backBtn);
	}
}

/****************************************************************************
 * tim58: the list on a Settings page. On a wide screen it is the page in
 * three columns (settingsview.cpp); on a 4:3 screen the list as it was.
 ***************************************************************************/
static const int settingsGroup[SV_GROUPS] = { MENU_SETTINGS_GLOBAL, MENU_SETTINGS_VIDEOS, MENU_SETTINGS_MUSIC, MENU_SETTINGS_DVD,
	MENU_SETTINGS_ONLINEMEDIA, MENU_SETTINGS_NETWORK, MENU_SETTINGS_SUBTITLES, MENU_SETTINGS_ABOUT };
static int settingsLast = MENU_SETTINGS_GLOBAL; // the group that was open last
static int settingsFrom = MENU_HOME;            // where Back goes from there
static bool settingsChanged = false;            // something was changed: save when Settings is left

static inline bool SettingsWide() { return screenwidth > 640; }

class SettingsList
{
	public:
		SettingsList(int menu, int rows, OptionList *l)
		{
			plain = NULL;
			view = NULL;
			if(SettingsWide())
			{
				int main = (menu == MENU_SETTINGS_NETWORK_SMB || menu == MENU_SETTINGS_NETWORK_FTP) ? MENU_SETTINGS_NETWORK : menu == MENU_SETTINGS_SHUFFLE ? MENU_SETTINGS_ONLINEMEDIA : menu, g = 0;
				for(int i = 0; i < SV_GROUPS; i++)
					if(settingsGroup[i] == main)
						g = i;
				settingsLast = main;
				view = new GuiSettingsView(g, menu, l);
			}
			else
			{
				plain = new GuiOptionBrowser(screenwidth, rows, l);
				plain->SetPosition(0, UI_LIST_Y);
			}
			El()->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
		}
		~SettingsList() { delete plain; delete view; }
		GuiElement *El() { return view ? (GuiElement *)view : (GuiElement *)plain; }
		void SetCol1Position(int x) { if(plain) plain->SetCol1Position(x); }
		void TriggerUpdate() { if(view) view->TriggerUpdate(); else plain->TriggerUpdate(); }
		void SetFullText(int option, char *text, bool canClear) { if(view) view->SetFullText(option, text, canClear); }
		int GetClickedOption()
		{
			int ret;
			if(view)
			{
				int g = view->TakeGroup();
				if(g >= 0)
					ChangeMenuNoHistory(settingsGroup[g]);
				ret = view->GetClickedOption();
			}
			else
				ret = plain->GetClickedOption();
			if(ret >= 0)
				settingsChanged = true;
			return ret;
		}
	private:
		GuiOptionBrowser *plain;
		GuiSettingsView *view;
		SettingsList(const SettingsList &);
};

// Back from a group: on a wide screen to where Settings was opened from
static void SettingsBack()
{
	if(SettingsWide())
		ChangeMenu(settingsFrom == MENU_DVD && WiiSettings.dvdDisabled ? (int)MENU_HOME : settingsFrom); // (DVD may just have been switched off)
	else
		ChangeMenuNoHistory(MENU_SETTINGS);
}

static void MenuSettingsGlobal()
{
	int ret;
	int i = 0;
	bool firstRun = true;
	OptionList options;
	char nulo[1] = {'\0'};

	sprintf(options.name[i++], "Language");
	sprintf(options.name[i++], "Volume");
	sprintf(options.name[i++], "File Extensions");
	sprintf(options.name[i++], "Exit Action");
	sprintf(options.name[i++], "Wii Remote Rumble");
	sprintf(options.name[i++], "Sleep Timer");
	sprintf(options.name[i++], "Screensaver Delay");
	sprintf(options.name[i++], "Inactivity Shutdown");
	sprintf(options.name[i++], "Browser Folders");
	sprintf(options.name[i++], "Starting Area");
	sprintf(options.name[i++], "Artwork Viewer");
	sprintf(options.name[i++], "Art Folder");
	sprintf(options.name[i++], "Screensaver Banners");
	sprintf(options.name[i++], "Banner Folder");
	sprintf(options.name[i++], "JPEG Resample");
	sprintf(options.name[i++], "Night Filter");
	sprintf(options.name[i++], "Screen Burn-in Reduction");
	
	if(hide240p)
		sprintf(options.name[i++], nulo);
	else
		sprintf(options.name[i++], "Double Strike");
	
	if(VIDEO_HaveComponentCable() && !hide576p)
		sprintf(options.name[i++], "Force 576p");
	else
		sprintf(options.name[i++], nulo);
	sprintf(options.name[i++], "Enhanced Resolution");

	options.length = i;

	for(i=0; i < options.length; i++)
	{
		options.value[i][0] = 0;
		options.icon[i] = 0;
	}

	GuiText titleTxt(SettingsWide() ? "Settings" : "Settings - Global", 21, UI_TEXT);
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(UI_TITLE_X, UI_TOP_Y+9);
	titleTxt.SetMaxWidth(UI_TITLE_W);

	UI_BACK_BUTTON();

	SettingsList optionBrowser(MENU_SETTINGS_GLOBAL, 7, &options);
	optionBrowser.SetFullText(11, WiiSettings.artworkFolder, true);
	optionBrowser.SetFullText(13, WiiSettings.bannerFolder, true);

	SuspendGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	mainWindow->Append(optionBrowser.El());
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	int ssDelay[] = { 120, 300, 600, 900, 1800, 3600 };
	int ssNum = sizeof(ssDelay) / sizeof(int);
	int ssDelayNum = 1;

	for(i=0; i < ssNum; i++)
		if(WiiSettings.screensaverDelay == ssDelay[i])
			ssDelayNum = i;

	while(menuCurrent == MENU_SETTINGS_GLOBAL && !guiShutdown)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		switch (ret)
		{
			case 0:
				switch (WiiSettings.language) {
					case LANG_ENGLISH:
						WiiSettings.language = LANG_SPANISH;
						break;
					case LANG_SPANISH:
						WiiSettings.language = LANG_KOREAN;
						break;
				//	case LANG_FRENCH:
				//		WiiSettings.language = LANG_KOREAN;
				//		break;
					case LANG_KOREAN:
						WiiSettings.language = LANG_ENGLISH;
						break;
				//	case LANG_JAPANESE:
				//		WiiSettings.language = LANG_ENGLISH;
				//		break;
				}
			//WiiSettings.language++;
			/*	if(WiiSettings.language == LANG_GERMAN)
					++WiiSettings.language;
				else if(WiiSettings.language >= LANG_LENGTH)
					WiiSettings.language = 0; */
				break;
			case 1:
				WiiSettings.volume += 10;
				if(WiiSettings.volume > 100)
					WiiSettings.volume = 0;
				wiiSetVolume(WiiSettings.volume);
				break;
			case 2:
				WiiSettings.hideExtensions ^= 1;
				break;
			case 3:
				WiiSettings.exitAction++;
				if(WiiSettings.exitAction > EXIT_LOADER)
					WiiSettings.exitAction = 0;
				break;
			case 4:
				WiiSettings.rumble ^= 1;
				break;
			case 5:
				ResetSleepTimer();
				WiiSettings.sleepTimer += 30;
				if(WiiSettings.sleepTimer > 180)
					WiiSettings.sleepTimer = 0;
				break;
			case 6:
				ssDelayNum++;
				if(ssDelayNum == ssNum) ssDelayNum = 0;
				WiiSettings.screensaverDelay = ssDelay[ssDelayNum];
				break;
			case 7:
				WiiSettings.inactivityShutdown++;
				if(WiiSettings.inactivityShutdown > 8)
					WiiSettings.inactivityShutdown = 0;
				break;
			case 8:
				WiiSettings.lockFolders ^= 1;
				break;
			case 9:
				// Home, Videos, Music, DVD, Online Media, and round again
				if(WiiSettings.startArea == MENU_HOME)
					WiiSettings.startArea = MENU_BROWSE_VIDEOS;
				else
					WiiSettings.startArea++;
				if(WiiSettings.startArea == MENU_DVD && WiiSettings.dvdDisabled)
					WiiSettings.startArea++;
				if(WiiSettings.startArea > MENU_BROWSE_ONLINEMEDIA)
					WiiSettings.startArea = MENU_HOME;
				break;
			case 10:
				WiiSettings.artwork ^= 1;
				break;
			case 11:
				OnScreenKeyboard(WiiSettings.artworkFolder, MAXPATHLEN);
				CleanupPath(WiiSettings.artworkFolder);
				break;
			case 12:
			//	char limit[8];
			//	sprintf(limit, "%04d", WiiSettings.bannerLimit);
				if(WiiSettings.bannerLimit != 0)
					WiiSettings.bannerLimit = 0;
				else
					WiiSettings.bannerLimit = 1;
				
				// count all files so one doesn't need to recall the amount each time
			#if 0
				if(WiiSettings.bannerLimit > 0 && WiiSettings.bannerFolder != NULL) {
					u32 parseVal = ParseJPEG();
					
					if(parseVal > 0)
						sprintf(limit, "%04d", parseVal);
				}
			#endif
			#if 0
				if(OnScreenKeypad(limit, 4, true))
				{
					if(limit[0] == 0)
					{
						WiiSettings.bannerLimit = 0;
					}
					else
					{
						int bannerValue = atoi(limit);
						WiiSettings.bannerLimit = bannerValue;
					}
				}
			#endif
				break;
			case 13:
				OnScreenKeyboard(WiiSettings.bannerFolder, MAXPATHLEN);
				CleanupPath(WiiSettings.bannerFolder);
				break;
			case 14:
				WiiSettings.jpegQuality ^= 1;
				break;
			case 15:
				WiiSettings.night ^= 1;
				if (WiiSettings.night == 1) {
					WiiSettings.videoDf = 0;
					nightfade_cb();
				} else
					nofade_cb();
				break;
			case 16:
				WiiSettings.screenDim ^= 1;
				break;
			case 17:
				if(WiiSettings.force576p == 1) {
					Set576pOff();
					WiiSettings.force576p = 0;
				}
				WiiSettings.doubleStrike ^= 1;
				if(WiiSettings.doubleStrike == 1) {
					SetDoubleStrike();
					WiiSettings.videoDf = 0; // Not necessary but if enabled when 240p gets turned off it will do nothing so reset it
				} else {
					SetDoubleStrikeOff();
					WiiSettings.videoDf = 0;
				}
				if(WiiSettings.viWidth == 1)
						SetVIscale();
					else
						SetVIscaleback();
				break;
			case 18:
				if(WiiSettings.doubleStrike == 1) {
					SetDoubleStrikeOff();
					WiiSettings.doubleStrike = 0;
					WiiSettings.videoDf = 0;
				}
				WiiSettings.force576p ^= 1;
				if(WiiSettings.force576p == 1) {
					Set576p();
				} else {
					Set576pOff();
				}
				if(WiiSettings.viWidth == 1)
						SetVIscale();
					else
						SetVIscaleback();
				break;
			case 19:
				//WiiSettings.tiledRender ^= 1;
				WiiSettings.tiledRender++;
				if (WiiSettings.tiledRender > 2)
					WiiSettings.tiledRender = 0;
				if (WiiSettings.tiledRender == 1)
					wiiSetTiledVar();
				else if (WiiSettings.tiledRender == 2)
					wiiSetTiledAuto();
				else if (!WiiSettings.tiledRender)
					wiiSetTiledOFF();
				break;
		}

		if(ret >= 0 || firstRun)
		{
			firstRun = false;

			switch(WiiSettings.language)
			{
				//case LANG_JAPANESE:				sprintf(options.value[0], "Japanese"); break;
				case LANG_ENGLISH:				sprintf(options.value[0], "English"); break;
				//only support languages that can have all text translated
				//case LANG_GERMAN:				sprintf(options.value[0], "Deutsch"); break;
				//case LANG_FRENCH:				sprintf(options.value[0], "Français"); break;
				case LANG_SPANISH:				sprintf(options.value[0], "Español"); break;
				/*case LANG_ITALIAN:				sprintf(options.value[0], "Italiano"); break;
				case LANG_DUTCH:				sprintf(options.value[0], "Dutch"); break;
				case LANG_SIMP_CHINESE:			sprintf(options.value[0], "Chinese (Simplified)"); break;
				case LANG_TRAD_CHINESE:			sprintf(options.value[0], "Chinese (Traditional)"); break;*/
				case LANG_KOREAN:				sprintf(options.value[0], "Korean"); break;
				/*case LANG_ROMANIAN:				sprintf(options.value[0], "Romanian"); break;
				case LANG_ESTONIAN:				sprintf(options.value[0], "Estonian"); break;
				case LANG_PORTUGUESE: 			sprintf(options.value[0], "Portuguese"); break;
				case LANG_BRAZILIAN_PORTUGUESE: sprintf(options.value[0], "Brazilian Portuguese"); break;
				case LANG_HUNGARIAN:			sprintf(options.value[0], "Hungarian"); break;
				case LANG_POLISH:				sprintf(options.value[0], "Polish"); break;
				case LANG_RUSSIAN:				sprintf(options.value[0], "Russian"); break;
				case LANG_SLOVAK:				sprintf(options.value[0], "Slovak"); break;
				case LANG_TAMIL:				sprintf(options.value[0], "Tamil"); break;
				case LANG_SWEDISH:				sprintf(options.value[0], "Swedish"); break;
				case LANG_DANISH:				sprintf(options.value[0], "Danish"); break;
				case LANG_BULGARIAN:			sprintf(options.value[0], "Bulgarian"); break;*/
			}
			
			sprintf (options.value[1], "%d%%", WiiSettings.volume);
			sprintf(options.value[2], "%s", WiiSettings.hideExtensions ? "Hide" : "Show");

			switch(WiiSettings.exitAction)
			{
				case EXIT_AUTO:		sprintf(options.value[3], "Auto"); break;
				case EXIT_WIIMENU:	sprintf(options.value[3], "Return to Wii Menu"); break;
				case EXIT_POWEROFF:	sprintf(options.value[3], "Power Off Wii"); break;
				case EXIT_LOADER:	sprintf(options.value[3], "Return to Loader"); break;
			}

			sprintf(options.value[4], "%s", WiiSettings.rumble ? "On" : "Off");

			if(WiiSettings.sleepTimer > 0)
				sprintf(options.value[5], "%d %s", WiiSettings.sleepTimer, gettext("min"));
			else
				sprintf(options.value[5], "Off");

			sprintf(options.value[6], "%d %s", (int)(WiiSettings.screensaverDelay/60), gettext("min"));
			
			if(WiiSettings.inactivityShutdown > 0)
				sprintf(options.value[7], "%d %s", WiiSettings.inactivityShutdown, gettext("hours"));
			else
				sprintf(options.value[7], "Off");
			
			sprintf(options.value[8], "%s", WiiSettings.lockFolders ? "Static" : "Use Last Browsed");
			
			switch(WiiSettings.startArea)
			{
				case MENU_BROWSE_VIDEOS: 		sprintf(options.value[9], "Videos"); break;
				case MENU_BROWSE_MUSIC: 		sprintf(options.value[9], "Music"); break;
				case MENU_DVD: 					sprintf(options.value[9], "DVD"); break;
				case MENU_BROWSE_ONLINEMEDIA: 	sprintf(options.value[9], "Online Media"); break;
				case MENU_HOME: 				sprintf(options.value[9], "Home"); break;
			}
			
			sprintf(options.value[10], "%s", WiiSettings.artwork ? "On" : "Off");
			snprintf(options.value[11], 60, "%s", WiiSettings.artworkFolder);
			sprintf(options.value[12], "%s, #%04d", WiiSettings.bannerLimit > 0 ?
													"On" : "Off", WiiSettings.bannerLimit);
			snprintf(options.value[13], 60, "%s", WiiSettings.bannerFolder);
			sprintf(options.value[14], "%s", WiiSettings.jpegQuality ? "On" : "Off");
			sprintf(options.value[15], "%s", WiiSettings.night ? "On" : "Off");
			sprintf(options.value[16], "%s", WiiSettings.screenDim ? "On" : "Off");
			sprintf(options.value[17], "%s", WiiSettings.doubleStrike ? "On" : "Off");
			sprintf(options.value[18], "%s", WiiSettings.force576p ? "On" : "Off");
			//sprintf(options.value[16], "%s", WiiSettings.tiledRender ? "On" : "Off");
			switch(WiiSettings.tiledRender)
			{
				case 0:
					sprintf (options.value[19], "Off"); break;
				case 1:
					sprintf (options.value[19], "On"); break;
				case 2:
					sprintf (options.value[19], "Auto"); break;
			}

			optionBrowser.TriggerUpdate();
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			SettingsBack();
		}
	}
	ChangeLanguage();
	SuspendGui();
	SetSleepTimer();
	mainWindow->Remove(optionBrowser.El());
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
}

static void ScreenZoomWindowUpdate(void *ptr, float h, float v)
{
	GuiButton *b = (GuiButton *)ptr;
	if(b->GetState() == STATE_CLICKED)
	{
		if (h!=0.0)
			WiiSettings.videoZoomHor = ((int)((WiiSettings.videoZoomHor+h)/fabs(h)+0.5))*fabs(h);
		if (v!=0.0)
			WiiSettings.videoZoomVert = ((int)((WiiSettings.videoZoomVert+v)/fabs(v)+0.5))*fabs(v);

		char zoom[10];
		sprintf(zoom, "%.2f%%", WiiSettings.videoZoomHor*100);
		settingText->SetText(zoom);
		sprintf(zoom, "%.2f%%", WiiSettings.videoZoomVert*100);
		settingText2->SetText(zoom);
		b->ResetState();

	}
}

static void ScreenZoomWindowLeftClick(void *ptr) { ScreenZoomWindowUpdate(ptr, -0.01, 0); }
static void ScreenZoomWindowRightClick(void *ptr) { ScreenZoomWindowUpdate(ptr, +0.01, 0); }
static void ScreenZoomWindowUpClick(void *ptr) { ScreenZoomWindowUpdate(ptr, 0, +0.01); }
static void ScreenZoomWindowDownClick(void *ptr) { ScreenZoomWindowUpdate(ptr, 0, -0.01); }

static void ScreenZoomWindow()
{
	GuiWindow *w = new GuiWindow(200,200);
	w->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	
	GuiImageData arrowLeft(arrow_left_png);
	GuiImage arrowLeftImg(&arrowLeft);
	GuiImageData arrowLeftOver(arrow_left_over_png);
	GuiImage arrowLeftOverImg(&arrowLeftOver);
	GuiButton arrowLeftBtn(arrowLeft.GetWidth(), arrowLeft.GetHeight());
	arrowLeftBtn.SetImage(&arrowLeftImg);
	arrowLeftBtn.SetImageOver(&arrowLeftOverImg);
	arrowLeftBtn.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	arrowLeftBtn.SetPosition(46, 0);
	arrowLeftBtn.SetTrigger(0, trigA);
	arrowLeftBtn.SetTrigger(1, trigLeft);
	arrowLeftBtn.SetSelectable(false);
	arrowLeftBtn.SetUpdateCallback(ScreenZoomWindowLeftClick);

	GuiImageData arrowRight(arrow_right_png);
	GuiImage arrowRightImg(&arrowRight);
	GuiImageData arrowRightOver(arrow_right_over_png);
	GuiImage arrowRightOverImg(&arrowRightOver);
	GuiButton arrowRightBtn(arrowRight.GetWidth(), arrowRight.GetHeight());
	arrowRightBtn.SetImage(&arrowRightImg);
	arrowRightBtn.SetImageOver(&arrowRightOverImg);
	arrowRightBtn.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	arrowRightBtn.SetPosition(136, 0);
	arrowRightBtn.SetTrigger(0, trigA);
	arrowRightBtn.SetTrigger(1, trigRight);
	arrowRightBtn.SetSelectable(false);
	arrowRightBtn.SetUpdateCallback(ScreenZoomWindowRightClick);

	GuiImageData arrowUp(arrow_up_png);
	GuiImage arrowUpImg(&arrowUp);
	GuiImageData arrowUpOver(arrow_up_over_png);
	GuiImage arrowUpOverImg(&arrowUpOver);
	GuiButton arrowUpBtn(arrowUp.GetWidth(), arrowUp.GetHeight());
	arrowUpBtn.SetImage(&arrowUpImg);
	arrowUpBtn.SetImageOver(&arrowUpOverImg);
	arrowUpBtn.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	arrowUpBtn.SetPosition(-76, -27);
	arrowUpBtn.SetTrigger(0, trigA);
	arrowUpBtn.SetTrigger(1, trigUp);
	arrowUpBtn.SetSelectable(false);
	arrowUpBtn.SetUpdateCallback(ScreenZoomWindowUpClick);

	GuiImageData arrowDown(arrow_down_png);
	GuiImage arrowDownImg(&arrowDown);
	GuiImageData arrowDownOver(arrow_down_over_png);
	GuiImage arrowDownOverImg(&arrowDownOver);
	GuiButton arrowDownBtn(arrowDown.GetWidth(), arrowDown.GetHeight());
	arrowDownBtn.SetImage(&arrowDownImg);
	arrowDownBtn.SetImageOver(&arrowDownOverImg);
	arrowDownBtn.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	arrowDownBtn.SetPosition(-76, 27);
	arrowDownBtn.SetTrigger(0, trigA);
	arrowDownBtn.SetTrigger(1, trigDown);
	arrowDownBtn.SetSelectable(false);
	arrowDownBtn.SetUpdateCallback(ScreenZoomWindowDownClick);

	GuiImageData screenPosition(screen_position_png);
	GuiImage screenPositionImg(&screenPosition);
	screenPositionImg.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	screenPositionImg.SetPosition(0, 0);

	settingText = new GuiText(NULL, 20, UI_TEXT);
	settingText2 = new GuiText(NULL, 20, UI_TEXT);
	char zoom[10];
	sprintf(zoom, "%.2f%%", WiiSettings.videoZoomHor*100);
	settingText->SetText(zoom);
	settingText->SetPosition(90, 0);
	sprintf(zoom, "%.2f%%", WiiSettings.videoZoomVert*100);
	settingText2->SetText(zoom);
	settingText2->SetPosition(-76, 0);

	float currentZoomHor = WiiSettings.videoZoomHor;
	float currentZoomVert = WiiSettings.videoZoomVert;

	w->Append(&arrowLeftBtn);
	w->Append(&arrowRightBtn);
	w->Append(&arrowUpBtn);
	w->Append(&arrowDownBtn);
	w->Append(&screenPositionImg);
	w->Append(settingText);
	w->Append(settingText2);

	if(!SettingWindow("Screen Zoom",w))
	{
		// undo changes
		WiiSettings.videoZoomHor = currentZoomHor;
		WiiSettings.videoZoomVert = currentZoomVert;
	}

	delete(w);
	delete(settingText);
	delete(settingText2);
}

static void ScreenPositionWindowUpdate(void *ptr, int x, int y)
{
	GuiButton *b = (GuiButton *)ptr;
	if(b->GetState() == STATE_CLICKED)
	{
		WiiSettings.videoXshift += x;
		WiiSettings.videoYshift += y;

		char shift[32]; // (was 10: two numbers of 4 digits or more ran past its end)
		snprintf(shift, sizeof(shift), "%i, %i", WiiSettings.videoXshift, WiiSettings.videoYshift);
		settingText->SetText(shift);
		b->ResetState();
	}
}

static void ScreenPositionWindowLeftClick(void *ptr) { ScreenPositionWindowUpdate(ptr, -1, 0); }
static void ScreenPositionWindowRightClick(void *ptr) { ScreenPositionWindowUpdate(ptr, +1, 0); }
static void ScreenPositionWindowUpClick(void *ptr) { ScreenPositionWindowUpdate(ptr, 0, -1); }
static void ScreenPositionWindowDownClick(void *ptr) { ScreenPositionWindowUpdate(ptr, 0, +1); }

static void ScreenPositionWindow()
{
	GuiWindow *w = new GuiWindow(120,120);
	w->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	w->SetPosition(0, 0);

	GuiImageData arrowLeft(arrow_left_png);
	GuiImage arrowLeftImg(&arrowLeft);
	GuiImageData arrowLeftOver(arrow_left_over_png);
	GuiImage arrowLeftOverImg(&arrowLeftOver);
	GuiButton arrowLeftBtn(arrowLeft.GetWidth(), arrowLeft.GetHeight());
	arrowLeftBtn.SetImage(&arrowLeftImg);
	arrowLeftBtn.SetImageOver(&arrowLeftOverImg);
	arrowLeftBtn.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	arrowLeftBtn.SetTrigger(0, trigA);
	arrowLeftBtn.SetTrigger(1, trigLeft);
	arrowLeftBtn.SetSelectable(false);
	arrowLeftBtn.SetUpdateCallback(ScreenPositionWindowLeftClick);

	GuiImageData arrowRight(arrow_right_png);
	GuiImage arrowRightImg(&arrowRight);
	GuiImageData arrowRightOver(arrow_right_over_png);
	GuiImage arrowRightOverImg(&arrowRightOver);
	GuiButton arrowRightBtn(arrowRight.GetWidth(), arrowRight.GetHeight());
	arrowRightBtn.SetImage(&arrowRightImg);
	arrowRightBtn.SetImageOver(&arrowRightOverImg);
	arrowRightBtn.SetAlignment(ALIGN_RIGHT, ALIGN_MIDDLE);
	arrowRightBtn.SetTrigger(0, trigA);
	arrowRightBtn.SetTrigger(1, trigRight);
	arrowRightBtn.SetSelectable(false);
	arrowRightBtn.SetUpdateCallback(ScreenPositionWindowRightClick);

	GuiImageData arrowUp(arrow_up_png);
	GuiImage arrowUpImg(&arrowUp);
	GuiImageData arrowUpOver(arrow_up_over_png);
	GuiImage arrowUpOverImg(&arrowUpOver);
	GuiButton arrowUpBtn(arrowUp.GetWidth(), arrowUp.GetHeight());
	arrowUpBtn.SetImage(&arrowUpImg);
	arrowUpBtn.SetImageOver(&arrowUpOverImg);
	arrowUpBtn.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	arrowUpBtn.SetTrigger(0, trigA);
	arrowUpBtn.SetTrigger(1, trigUp);
	arrowUpBtn.SetSelectable(false);
	arrowUpBtn.SetUpdateCallback(ScreenPositionWindowUpClick);

	GuiImageData arrowDown(arrow_down_png);
	GuiImage arrowDownImg(&arrowDown);
	GuiImageData arrowDownOver(arrow_down_over_png);
	GuiImage arrowDownOverImg(&arrowDownOver);
	GuiButton arrowDownBtn(arrowDown.GetWidth(), arrowDown.GetHeight());
	arrowDownBtn.SetImage(&arrowDownImg);
	arrowDownBtn.SetImageOver(&arrowDownOverImg);
	arrowDownBtn.SetAlignment(ALIGN_CENTRE, ALIGN_BOTTOM);
	arrowDownBtn.SetTrigger(0, trigA);
	arrowDownBtn.SetTrigger(1, trigDown);
	arrowDownBtn.SetSelectable(false);
	arrowDownBtn.SetUpdateCallback(ScreenPositionWindowDownClick);

	GuiImageData screenPosition(screen_position_png);
	GuiImage screenPositionImg(&screenPosition);
	screenPositionImg.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);

	settingText = new GuiText(NULL, 20, (GXColor){0, 0, 0, 255});
	char shift[32]; // (was 10)
	snprintf(shift, sizeof(shift), "%i, %i", WiiSettings.videoXshift, WiiSettings.videoYshift);
	settingText->SetText(shift);

	int currentX = WiiSettings.videoXshift;
	int currentY = WiiSettings.videoYshift;

	w->Append(&arrowLeftBtn);
	w->Append(&arrowRightBtn);
	w->Append(&arrowUpBtn);
	w->Append(&arrowDownBtn);
	w->Append(&screenPositionImg);
	w->Append(settingText);

	if(!SettingWindow("Screen Position",w))
	{
		WiiSettings.videoXshift = currentX; // undo changes
		WiiSettings.videoYshift = currentY;
	}

	delete(w);
	delete(settingText);
}

static void LanguageWindow(char *lang)
{
	GuiWindow promptWindow(556,352);
	promptWindow.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	GuiImageData dialogBox(dialogue_box_large_png);
	GuiImage dialogBoxImg(&dialogBox);
	dialogBoxImg.SetAlpha(220);

	GuiText titleTxt(NULL, 28, UI_TEXT);

	if(lang == WiiSettings.subtitleLanguage)
		titleTxt.SetText("Subtitle Language");
	else
		titleTxt.SetText("Audio Language");

	titleTxt.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	titleTxt.SetPosition(0,18);

	GuiText okBtnTxt("OK", 20, UI_TEXT);
	GuiImage okBtnImg(&btnOutline);
	GuiImage okBtnImgOver(&btnOutlineOver);
	GuiButton okBtn(btnOutline.GetWidth(), btnOutline.GetHeight());

	okBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	okBtn.SetPosition(20, -25);

	okBtn.SetLabel(&okBtnTxt);
	okBtn.SetImage(&okBtnImg);
	okBtn.SetImageOver(&okBtnImgOver);
	okBtn.SetTrigger(trigA);
	okBtn.SetSelectable(false);
	okBtn.SetEffectGrow();

	GuiText cancelBtnTxt("Cancel", 20, UI_TEXT);
	GuiImage cancelBtnImg(&btnOutline);
	GuiImage cancelBtnImgOver(&btnOutlineOver);
	GuiButton cancelBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	cancelBtn.SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM);
	cancelBtn.SetPosition(-20, -25);
	cancelBtn.SetLabel(&cancelBtnTxt);
	cancelBtn.SetImage(&cancelBtnImg);
	cancelBtn.SetImageOver(&cancelBtnImgOver);
	cancelBtn.SetTrigger(trigA);
	cancelBtn.SetSelectable(false);
	cancelBtn.SetEffectGrow();

	int i;
	OptionList options;
	sprintf(options.name[0], "Default");

	for(i=1; i < LANGUAGE_SIZE; i++)
		sprintf(options.name[i], "%s (%s)", languages[i].language, languages[i].abbrev);

	options.length = i;

	for(i=0; i < options.length; i++)
	{
		options.value[i][0] = 0;
		options.icon[i] = 0;
	}

	GuiOptionBrowser optionBrowser(544, 6, &options);
	optionBrowser.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	optionBrowser.SetPosition(6, 70);
	optionBrowser.TriggerUpdate();

	promptWindow.Append(&dialogBoxImg);
	promptWindow.Append(&titleTxt);
	promptWindow.Append(&optionBrowser);
	promptWindow.Append(&okBtn);
	promptWindow.Append(&cancelBtn);

	SuspendGui();
	mainWindow->SetState(STATE_DISABLED);
	mainWindow->Append(disabled);
	mainWindow->Append(&promptWindow);
	ResumeGui();

	int save = -1;

	while(save == -1)
	{
		usleep(THREAD_SLEEP);

		if(guiShutdown) // tim68: WiiMC is closing (it waited for this box until the exit watchdog's 6 s were over)
			save = 0;
		else if(okBtn.GetState() == STATE_CLICKED)
			save = 1;
		else if(cancelBtn.GetState() == STATE_CLICKED)
			save = 0;
		else if(optionBrowser.GetClickedOption() >= 0)
			save = 1;
	}

	if(save && optionBrowser.GetSelectedOption() >= 0)
		strcpy(lang, languages[optionBrowser.GetSelectedOption()].abbrev);

	SuspendGui();
	mainWindow->Remove(&promptWindow);
	mainWindow->Remove(disabled);
	mainWindow->SetState(STATE_DEFAULT);
	ResumeGui();
}

static void MenuSettingsVideos()
{
	int ret;
	int i = 0;
	bool firstRun = true;
	OptionList options;
	char nulo[1] = {'\0'};
	
	sprintf(options.name[i++], "Screen Zoom");
	sprintf(options.name[i++], "Screen Position");
	sprintf(options.name[i++], "Frame Dropping");
	sprintf(options.name[i++], "Aspect Ratio");
	sprintf(options.name[i++], "Cache Fill");
	sprintf(options.name[i++], "Audio Language");
	sprintf(options.name[i++], "Audio Delay");
	sprintf(options.name[i++], "Auto-Resume");
	sprintf(options.name[i++], "Auto-Play Next Video");
	sprintf(options.name[i++], "Skip Backward");
	sprintf(options.name[i++], "Skip Forward");
	sprintf(options.name[i++], "Videos Folder");
    if (CONF_GetAspectRatio() == CONF_ASPECT_16_9)
       sprintf(options.name[i++], nulo);
    else
        sprintf(options.name[i++], "Force Fullscreen in 4:3");
	sprintf(options.name[i++], "Volume Normalizer");
	sprintf(options.name[i++], "Deflicker");
	sprintf(options.name[i++], "Set VI Width to 720");
	sprintf(options.name[i++], "Skip Deblocking Filter");
	//sprintf(options.name[i++], "Delay Frame");

	options.length = i;

	for(i=0; i < options.length; i++)
	{
		options.value[i][0] = 0;
		options.icon[i] = 0;
	}

	GuiText titleTxt(SettingsWide() ? "Settings" : "Settings - Videos", 21, UI_TEXT);
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(UI_TITLE_X, UI_TOP_Y+9);
	titleTxt.SetMaxWidth(UI_TITLE_W);

	UI_BACK_BUTTON();

	SettingsList optionBrowser(MENU_SETTINGS_VIDEOS, 7, &options);
	optionBrowser.SetFullText(11, WiiSettings.videosFolder, true);

	SuspendGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	mainWindow->Append(optionBrowser.El());
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();
	
	int skip[] = { 5, 10, 15, 30, 60, 120, 300, 600, 1200 };
	int skipNum = sizeof(skip) / sizeof(int);
	int bwSkip = 0;
	int fwSkip = 2;

	for(i=0; i < skipNum; i++)
	{
		if(WiiSettings.skipBackward == skip[i])
			bwSkip = i;
		if(WiiSettings.skipForward == skip[i])
			fwSkip = i;
	}

	while(menuCurrent == MENU_SETTINGS_VIDEOS && !guiShutdown)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		switch (ret)
		{
			case 0:
				ScreenZoomWindow();
				break;
			case 1:
				ScreenPositionWindow();
				break;
			case 2:
				WiiSettings.frameDropping++;
				if (WiiSettings.frameDropping > 2)
					WiiSettings.frameDropping = 0;
				break;
			case 3:
				if(WiiSettings.aspectRatio > 2.34)
					WiiSettings.aspectRatio = -2;
				else if(WiiSettings.aspectRatio > 1.84)
					WiiSettings.aspectRatio = 2.35;
				else if(WiiSettings.aspectRatio > 1.77)
					WiiSettings.aspectRatio = 1.85;
				else if(WiiSettings.aspectRatio > 1.32)
					WiiSettings.aspectRatio = 1.7778;
				else if(WiiSettings.aspectRatio > -2.01)
					WiiSettings.aspectRatio = 1.3333;
				else
					WiiSettings.aspectRatio = -2;
				break;
			case 4:
				WiiSettings.cacheFill += 10;
				if (WiiSettings.cacheFill > 100)
					WiiSettings.cacheFill = 10;
				break;
			case 5:
				LanguageWindow(WiiSettings.audioLanguage);
				break;
			case 6:
				char delay[8];
				sprintf(delay, "%.2f", WiiSettings.audioDelay);
				if(OnScreenKeypad(delay, 7, true))
				{
					if(delay[0] == 0)
						WiiSettings.audioDelay = 0;
					else
						WiiSettings.audioDelay = atof(delay);
				}
				break;
			case 7:
				WiiSettings.autoResume ^= 1;
				break;
			case 8:
				//WiiSettings.autoPlayNextVideo ^= 1;
				WiiSettings.autoPlayNextVideo++;
				if (WiiSettings.autoPlayNextVideo > AUTOPLAY_CONTINUOUS)
					WiiSettings.autoPlayNextVideo = AUTOPLAY_OFF;
				break;
			case 9:
				bwSkip++;
				if(bwSkip == skipNum) bwSkip = 0;
				WiiSettings.skipBackward = skip[bwSkip];
				break;
			case 10:
				fwSkip++;
				if(fwSkip == skipNum) fwSkip = 0;
				WiiSettings.skipForward = skip[fwSkip];
				break;
			case 11:
				OnScreenKeyboard(WiiSettings.videosFolder, MAXPATHLEN);
				CleanupPath(WiiSettings.videosFolder);
				break;
			case 12:
				WiiSettings.videoFull ^= 1;
				wiiSetVidFull();
				break;
			case 13:
				WiiSettings.audioNorm += 1;
				if (WiiSettings.audioNorm > 2)
					WiiSettings.audioNorm = 0;
				wiiSetVolNorm();
				/* Only clear filters if they are enabled. */
				if (WiiSettings.audioNorm == 0)
					wiiSetVolNorm0();
				break;
			case 14:
				WiiSettings.videoDf ^= 1;
				if (WiiSettings.night == 1) { // turn off night filter
					nofade_cb();
					WiiSettings.night = 0;
					WiiSettings.videoDf ^= 1;
				}
				if (WiiSettings.doubleStrike == 1) // No df in 240p mode
					WiiSettings.videoDf = 0;
				if (WiiSettings.videoDf == 1)
					SetDf();
				else
					SetDfOff();
				break;
			case 15:
				WiiSettings.viWidth ^= 1;
				if(WiiSettings.viWidth == 1)
					SetVIscale();
				else
					SetVIscaleback();
				break;
			case 16:
				WiiSettings.skipLoop ^= 1;
				break;
		}

		if(ret >= 0 || firstRun)
		{
			firstRun = false;
			sprintf (options.value[0], "%.2f%%, %.2f%%", WiiSettings.videoZoomHor*100, WiiSettings.videoZoomVert*100);
			sprintf (options.value[1], "%d, %d", WiiSettings.videoXshift, WiiSettings.videoYshift);

			switch(WiiSettings.frameDropping)
			{
				case FRAMEDROPPING_AUTO:
					sprintf (options.value[2], "Auto"); break;
				case FRAMEDROPPING_ALWAYS:
					sprintf (options.value[2], "Always"); break;
				case FRAMEDROPPING_DISABLED:
					sprintf (options.value[2], "Disabled"); break;
			}

			if(WiiSettings.aspectRatio > 2.34)
				sprintf (options.value[3], "2.35:1");
			else if(WiiSettings.aspectRatio > 1.84)
				sprintf (options.value[3], "1.85:1");
			else if(WiiSettings.aspectRatio > 1.77)
				sprintf (options.value[3], "16:9");
			else if(WiiSettings.aspectRatio > 1.32)
				sprintf (options.value[3], "4:3");
			else
				sprintf (options.value[3], "Auto");

			sprintf (options.value[4], "%d%%", WiiSettings.cacheFill);
			strcpy(options.value[5], languages[GetLangIndex(WiiSettings.audioLanguage)].language);
			sprintf (options.value[6], "%.1f %s", WiiSettings.audioDelay, gettext("sec"));
			sprintf (options.value[7], "%s", WiiSettings.autoResume ? "On" : "Off");
			//sprintf (options.value[8], "%s", WiiSettings.autoPlayNextVideo ? "On" : "Off");
			switch(WiiSettings.autoPlayNextVideo)
			{
				case AUTOPLAY_OFF:
					sprintf (options.value[8], "Off"); break;
				case AUTOPLAY_ON:
					sprintf (options.value[8], "Through"); break;
				case AUTOPLAY_SHUFFLE:
					sprintf (options.value[8], "Shuffle"); break;
				case AUTOPLAY_LOOP:
					sprintf (options.value[8], "Loop"); break;
				case AUTOPLAY_CONTINUOUS:
					sprintf (options.value[8], "Continuous"); break;
			}

			sprintf (options.value[9], "%d %s", WiiSettings.skipBackward, gettext("sec"));
			sprintf (options.value[10], "%d %s", WiiSettings.skipForward, gettext("sec"));
			snprintf(options.value[11], 60, "%s", WiiSettings.videosFolder);
			sprintf (options.value[12], "%s", WiiSettings.videoFull ? "On" : "Off");
			sprintf (options.value[13], "%d", WiiSettings.audioNorm);
			sprintf (options.value[14], "%s", WiiSettings.videoDf ? "On" : "Off");
			sprintf (options.value[15], "%s", WiiSettings.viWidth ? "On" : "Off");
			sprintf (options.value[16], "%s", WiiSettings.skipLoop ? "On" : "Off");
			//sprintf (options.value[17], "%d", WiiSettings.videoDelay);

			optionBrowser.TriggerUpdate();
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			SettingsBack();
		}
	}
	SuspendGui();
	mainWindow->Remove(optionBrowser.El());
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
}

static void MenuSettingsMusic()
{
	int ret;
	int i = 0;
	bool firstRun = true;
	OptionList options;

	sprintf(options.name[i++], "Play Order");
	sprintf(options.name[i++], "Screensaver Art");
	sprintf(options.name[i++], "Internal Loops");
	sprintf(options.name[i++], "Music Folder");

	options.length = i;
		
	for(i=0; i < options.length; i++)
	{
		options.value[i][0] = 0;
		options.icon[i] = 0;
	}

	GuiText titleTxt(SettingsWide() ? "Settings" : "Settings - Music", 21, UI_TEXT);
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(UI_TITLE_X, UI_TOP_Y+9);
	titleTxt.SetMaxWidth(UI_TITLE_W);

	UI_BACK_BUTTON();

	SettingsList optionBrowser(MENU_SETTINGS_MUSIC, 7, &options);
	optionBrowser.SetFullText(3, WiiSettings.musicFolder, true);

	SuspendGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	mainWindow->Append(optionBrowser.El());
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	while(menuCurrent == MENU_SETTINGS_MUSIC && !guiShutdown)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		switch (ret)
		{
			case 0:
				WiiSettings.playOrder++;
				if(WiiSettings.playOrder > PLAY_THROUGH)
					WiiSettings.playOrder = 0;
				break;
			case 1:
				WiiSettings.screensaverArt++;
				if(WiiSettings.screensaverArt > ART_VIS)
					WiiSettings.screensaverArt = 0;
				break;
			case 2:
				char limit[8];
				sprintf(limit, "%04d", WiiSettings.nativeLoops);
				if(OnScreenKeypad(limit, 4, true))
				{
					if(limit[0] == 0)
					{
						WiiSettings.nativeLoops = 0;
					}
					else
					{
						int bannerValue = atoi(limit);
						WiiSettings.nativeLoops = bannerValue;
					}
				}
				break;
			case 3:
				OnScreenKeyboard(WiiSettings.musicFolder, MAXPATHLEN);
				CleanupPath(WiiSettings.musicFolder);
				break;
		}

		if(ret >= 0 || firstRun)
		{
			firstRun = false;

			switch(WiiSettings.playOrder)
			{
				case PLAY_SINGLE:		sprintf(options.value[0], "Single"); break;
				case PLAY_CONTINUOUS:	sprintf(options.value[0], "Continuous"); break;
				case PLAY_SHUFFLE:		sprintf(options.value[0], "Shuffle"); break;
				case PLAY_LOOP:			sprintf(options.value[0], "Loop"); break;
				case PLAY_THROUGH:		sprintf(options.value[0], "Through"); break;
			}
			switch(WiiSettings.screensaverArt)
			{
				case ART_NONE:		sprintf(options.value[1], "Off"); break;
				case ART_TOP:		sprintf(options.value[1], "Top"); break;
				case ART_SIDE:		sprintf(options.value[1], "Side"); break;
				case ART_FULL:		sprintf(options.value[1], "Full"); break;
				case ART_FULL_ALT:	sprintf(options.value[1], "Full Alt"); break;
				case ART_REFLECT:	sprintf(options.value[1], "Cover + Reflection"); break;
				case ART_PAN:		sprintf(options.value[1], "Full Screen Pan"); break;
				case ART_VIS:		sprintf(options.value[1], "Visualizer"); break;
			}
			sprintf(options.value[2], "%04d", WiiSettings.nativeLoops);
			snprintf(options.value[3], 60, "%s", WiiSettings.musicFolder);

			optionBrowser.TriggerUpdate();
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			SettingsBack();
		}
	}
	SuspendGui();
	mainWindow->Remove(optionBrowser.El());
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
}

static void MenuSettingsDVD()
{
	int ret;
	int i = 0;
	bool firstRun = true;
	char nulo[1] = {'\0'};
	OptionList options;

	sprintf(options.name[i++], "DVD Menu");
	sprintf(options.name[i++], "DVD Support");
	if(CONF_GetProgressiveScan() && VIDEO_HaveComponentCable())
		sprintf(options.name[i++], "Interlacing");
	else
		sprintf(options.name[i++], nulo);

	options.length = i;

	for(i=0; i < options.length; i++)
	{
		options.value[i][0] = 0;
		options.icon[i] = 0;
	}

	GuiText titleTxt(SettingsWide() ? "Settings" : "Settings - DVD", 21, UI_TEXT);
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(UI_TITLE_X, UI_TOP_Y+9);
	titleTxt.SetMaxWidth(UI_TITLE_W);

	UI_BACK_BUTTON();

	SettingsList optionBrowser(MENU_SETTINGS_DVD, 7, &options);

	SuspendGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	mainWindow->Append(optionBrowser.El());
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	while(menuCurrent == MENU_SETTINGS_DVD && !guiShutdown)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		switch (ret)
		{
			case 0:
				//WiiSettings.dvdMenu ^= 1;
			/*	++WiiSettings.dvdMenu;
				if(WiiSettings.dvdMenu > 12)
					WiiSettings.dvdMenu = 0;
				*/
				char title[4];
				sprintf(title, "%02d", WiiSettings.dvdMenu);
				if(OnScreenKeypad(title, 2, true))
				{
					if(title[0] == 0)
					{
						WiiSettings.dvdMenu = 0;
					}
					else
					{
						int dvdValue = atoi(title);
						WiiSettings.dvdMenu = dvdValue;
					}
				}
				break;
			case 1:
				WiiSettings.dvdDisabled ^= 1;
				break;
		/*	case 2:
				++WiiSettings.dvdSyncType;
				if(WiiSettings.dvdSyncType > 2)
					WiiSettings.dvdSyncType = 0;
				break;*/
			case 2:
				++WiiSettings.interlaceHandle;
				if(WiiSettings.interlaceHandle > 2)
					WiiSettings.interlaceHandle = 0;
				break;
		}

		if(ret >= 0 || firstRun)
		{
			firstRun = false;
			//sprintf(options.value[0], "%s", WiiSettings.dvdMenu ? "Show" : "Skip to Main Title");
			switch(WiiSettings.dvdMenu)
			{
				case 0:	sprintf(options.value[0], "Show"); break;
				case 1:	sprintf(options.value[0], "Skip to Main Title"); break;
			/*	case 2:	sprintf(options.value[0], "2"); break;
				case 3:	sprintf(options.value[0], "3"); break;
				case 4:	sprintf(options.value[0], "4"); break;
				case 5:	sprintf(options.value[0], "5"); break;
				case 6:	sprintf(options.value[0], "6"); break;
				case 7:	sprintf(options.value[0], "7"); break;
				case 8:	sprintf(options.value[0], "8"); break;
				case 9:	sprintf(options.value[0], "9"); break;
				case 10:sprintf(options.value[0], "10"); break;
				case 11:sprintf(options.value[0], "11"); break;
				case 12:sprintf(options.value[0], "12"); break; */
			}
			if(WiiSettings.dvdMenu > 1)
				sprintf(options.value[0], "%d", WiiSettings.dvdMenu);
			
			sprintf(options.value[1], "%s", WiiSettings.dvdDisabled ? "Disabled" : "Enabled");
		/*	switch(WiiSettings.dvdSyncType)
			{
				case 0:	sprintf(options.value[2], "Mixed"); break;
				case 1:	sprintf(options.value[2], "TFF"); break;
				case 2:	sprintf(options.value[2], "BFF"); break;
			}*/
			switch(WiiSettings.interlaceHandle)
			{
				case 0:	sprintf(options.value[2], "Original"); break;
				case 1:	sprintf(options.value[2], "TV"); break;
				case 2:	sprintf(options.value[2], "Blur"); break;
			}
			optionBrowser.TriggerUpdate();
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			SettingsBack();
		}
	}
	SuspendGui();
	mainWindow->Remove(optionBrowser.El());
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);

	LayoutTabs(); // DVD may have been switched on or off
	tabLit = -1;
	LightTab(TAB_SETTINGS);
}

static void MenuSettingsOnlineMedia()
{
	int ret;
	int i = 0;
	bool firstRun = true;
	OptionList options;
	char nulo[1] = {'\0'};

	sprintf(options.name[i++], "Cache Fill");
	if(!hide_onlinemediafolder)
		sprintf(options.name[i++], "Online Media Folder");
	else
		sprintf(options.name[i++], nulo);
	if(isYggdrasil)
		sprintf(options.name[i++], "Yggdrasil Radio");
	else
		sprintf(options.name[i++], nulo);
	if(isAnisonFM)
		sprintf(options.name[i++], "ANISON.FM");
	else
		sprintf(options.name[i++], nulo);
	sprintf(options.name[i++], "Banner Screensaver");
	sprintf(options.name[i++], "Pandora Email");
	sprintf(options.name[i++], "Pandora Password");
	sprintf(options.name[i++], "Pandora Channel Shuffle");
	sprintf(options.name[i++], "Songs per Channel");
	sprintf(options.name[i++], "Shuffle From");
	sprintf(options.name[i++], "Shuffle Channels");
	int picks = -1, pickTotal = -1;

	options.length = i;

	for(i=0; i < options.length; i++)
	{
		options.value[i][0] = 0;
		options.icon[i] = 0;
	}

	GuiText titleTxt(SettingsWide() ? "Settings" : "Settings - Online Media", 21, UI_TEXT);
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(UI_TITLE_X, UI_TOP_Y+9);
	titleTxt.SetMaxWidth(UI_TITLE_W);

	UI_BACK_BUTTON();

	SettingsList optionBrowser(MENU_SETTINGS_ONLINEMEDIA, 7, &options);
	optionBrowser.SetFullText(1, WiiSettings.onlinemediaFolder, true);
	optionBrowser.SetFullText(5, WiiSettings.pandoraEmail, false);

	SuspendGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	mainWindow->Append(optionBrowser.El());
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	while(menuCurrent == MENU_SETTINGS_ONLINEMEDIA && !guiShutdown)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		switch (ret)
		{
			case 0:
				WiiSettings.onlineCacheFill += 5;

				if(WiiSettings.onlineCacheFill > 100)
					WiiSettings.onlineCacheFill = 5;
				break;
			case 1:
				OnScreenKeyboard(WiiSettings.onlinemediaFolder, MAXPATHLEN);
				if(!IsOnlineMediaPath(WiiSettings.onlinemediaFolder))
					CleanupPath(WiiSettings.onlinemediaFolder);
				break;
			case 2:
				++WiiSettings.yggdrasilQuality;
				if(WiiSettings.yggdrasilQuality > 4)
					WiiSettings.yggdrasilQuality = 0;
				
				//thumbs 
			/*	if(WiiSettings.yggdrasilQuality < YGG_HI)
					use_thumbs = true;
				else
					use_thumbs = false; */
				
				artSettingsChanged = true;
				break;
			case 3:
				switch(WiiSettings.anisonfmQuality)
				{
					case ANISON_TUNEIN_ONLY:
						WiiSettings.anisonfmQuality = ANISON_TUNEIN_ANISON;
						artSettingsChanged = true;
						break;
					case ANISON_TUNEIN_ANISON:
						WiiSettings.anisonfmQuality = ANISON_JUST_ANISON;
						artSettingsChanged = true;
						break;
					case ANISON_JUST_ANISON:
						WiiSettings.anisonfmQuality = ANISON_POSTER;
						artSettingsChanged = true;
						break;
					case ANISON_POSTER:
						WiiSettings.anisonfmQuality = ANISON_POSTER_HI;
						artSettingsChanged = true;
						break;
					case ANISON_POSTER_HI:
						WiiSettings.anisonfmQuality = ANISON_TUNEIN_ONLY;
						artSettingsChanged = true;
						break;
				}
				// mix it up by putting 200px covers before posters.
				break;
			case 4:
				WiiSettings.onlineBanners += 1;
				if(WiiSettings.onlineBanners > 1)
					WiiSettings.onlineBanners = 0;
				break;
			case 5:
				OnScreenKeyboard(WiiSettings.pandoraEmail, sizeof(WiiSettings.pandoraEmail) - 1);
				PandoraSignOut(); // sign in again with the new details
				// WiiMC normally writes settings only on a clean exit; a crash or power-off after
				// this would bring back the old sign-in details next time, so save them now
				SaveSettings(SILENT);
				break;
			case 6:
			{
				char pw[128] = {0}; // start empty: the saved password is never shown
				OnScreenKeyboard(pw, sizeof(pw) - 1);
				if(pw[0])
				{
					snprintf(WiiSettings.pandoraPassword, sizeof(WiiSettings.pandoraPassword), "%s", pw);
					PandoraSignOut();
					SaveSettings(SILENT); // see the note on the email row
				}
				memset(pw, 0, sizeof(pw));
				break;
			}
			case 7:
				WiiSettings.pandoraShuffle = !WiiSettings.pandoraShuffle;
				PandoraShuffleSwitched();
				break;
			case 8:
			{
				static const int steps[] = { 3, 5, 8, 10 };
				int next = steps[0];
				for(int k = 3; k >= 0; k--)
					if(steps[k] > WiiSettings.pandoraShuffleSongs)
						next = steps[k];
				WiiSettings.pandoraShuffleSongs = next;
				break;
			}
			case 9:
				WiiSettings.pandoraShuffleAll = (WiiSettings.pandoraShuffleAll + 1) % 3;
				PandoraPicksChanged();
				break;
			case 10:
				if(pickTotal > 0)
					ChangeMenuNoHistory(MENU_SETTINGS_SHUFFLE);
				else
					ErrorPrompt("The stations have not been read from Pandora yet. Open Pandora first.");
				break;
		}

		int total, n = PandoraPickCount(&total); // (the list may come in while this page is open)
		bool counted = n != picks || total != pickTotal;
		picks = n;
		pickTotal = total;

		if(ret >= 0 || firstRun || counted)
		{
			firstRun = false;

			sprintf (options.value[0], "%d%%", WiiSettings.onlineCacheFill);

			/*if(WiiSettings.youtubeFormat == 5)
				sprintf(options.value[1], "Low (400x240)");
			else if(WiiSettings.youtubeFormat == 43)
				sprintf(options.value[1], "Medium (480x360)");
			else
				sprintf(options.value[1], "High (854x480)");*/

			snprintf(options.value[1], 60, "%s", WiiSettings.onlinemediaFolder);
			
			switch(WiiSettings.yggdrasilQuality)
			{
				case YGG_NONE:			sprintf(options.value[2], "Tunein"); break;
				case YGG_TUNEIN:		sprintf(options.value[2], "Tunein+Yggdrasil"); break;
				case YGG_THUMB:			sprintf(options.value[2], "LQ"); break;
				case YGG_THUMB_LARGE:	sprintf(options.value[2], "HQ"); break;
				case YGG_HI:			sprintf(options.value[2], "Highest Resolution"); break;
			}
			//sprintf (options.value[2], "%d", WiiSettings.yggdrasilQuality);
			
			switch(WiiSettings.anisonfmQuality)
			{
				case ANISON_TUNEIN_ONLY:	sprintf(options.value[3], "Tunein"); break;
				case ANISON_TUNEIN_ANISON:	sprintf(options.value[3], "Tunein+ANISON.FM"); break;
				case ANISON_JUST_ANISON:	sprintf(options.value[3], "Cover 200px"); break;
				case ANISON_POSTER:			sprintf(options.value[3], "Poster 150px"); break;
				case ANISON_POSTER_HI:		sprintf(options.value[3], "Poster 300px"); break;
			}
			//sprintf (options.value[3], "%d", WiiSettings.anisonfmQuality);
			sprintf(options.value[4], "%s", WiiSettings.onlineBanners ? "On" : "Off");
			snprintf(options.value[5], 60, "%s", WiiSettings.pandoraEmail[0] ? WiiSettings.pandoraEmail : "(not set)");
			sprintf(options.value[6], "%s", WiiSettings.pandoraPassword[0] ? "********" : "(not set)");
			sprintf(options.value[7], "%s", WiiSettings.pandoraShuffle ? "On" : "Off");
			sprintf(options.value[8], "%d", WiiSettings.pandoraShuffleSongs);
			sprintf(options.value[9], "%s", WiiSettings.pandoraShuffleAll == 2 ? "Channels I choose" : WiiSettings.pandoraShuffleAll ? "All channels" : "Played before");
			if(total > 0 && WiiSettings.pandoraShuffleAll == 2)
				sprintf(options.value[10], "%d of %d", n, total);
			else
				sprintf(options.value[10], "Choose");
			optionBrowser.TriggerUpdate();
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			SettingsBack();
		}
	}
	SuspendGui();
	mainWindow->Remove(optionBrowser.El());
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
}

/****************************************************************************
 * MenuSettingsShuffle (tim72)
 * The channels that take part in Pandora's channel shuffle, by name, each On
 * or Off. Opened from Online Media.
 ***************************************************************************/
static void MenuSettingsShuffle()
{
	static PandoraPick pick[MAX_OPTIONS - 2];
	static OptionList options;
	bool firstRun = true, changed = false;
	int ret, count = PandoraPicks(pick, MAX_OPTIONS - 2);

	memset(&options, 0, sizeof(options));
	sprintf(options.name[0], "Turn all on");
	sprintf(options.name[1], "Turn all off");
	for(int i = 0; i < count; i++)
	{
		snprintf(options.name[i + 2], sizeof(options.name[0]), "%s", pick[i].name);
		// (a name cut in the middle of a letter with an accent)
		for(int l = strlen(options.name[i + 2]); l == sizeof(options.name[0]) - 1 && l > 0 && (options.name[i + 2][l - 1] & 0x80); l = strlen(options.name[i + 2]))
			options.name[i + 2][l - 1] = 0;
	}
	options.length = count + 2;

	GuiText titleTxt("Shuffle Channels", 21, UI_TEXT);
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(UI_TITLE_X, UI_TOP_Y+9);
	titleTxt.SetMaxWidth(UI_TITLE_W);

	UI_BACK_BUTTON();

	SettingsList optionBrowser(MENU_SETTINGS_SHUFFLE, 7, &options);

	SuspendGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	mainWindow->Append(optionBrowser.El());
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	while(menuCurrent == MENU_SETTINGS_SHUFFLE && !guiShutdown)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();
		if(ret == 0 || ret == 1)
		{
			PandoraPickSet(NULL, ret == 0);
			for(int i = 0; i < count; i++)
				pick[i].on = ret == 0;
			changed = true;
		}
		else if(ret >= 2 && ret < count + 2)
		{
			pick[ret - 2].on = !pick[ret - 2].on;
			PandoraPickSet(pick[ret - 2].token, pick[ret - 2].on);
			changed = true;
		}

		if(ret >= 0 || firstRun)
		{
			firstRun = false;
			for(int i = 0; i < count; i++)
				strcpy(options.value[i + 2], pick[i].on ? "On" : "Off");
			optionBrowser.TriggerUpdate();
		}

		if(backBtn.GetState() == STATE_CLICKED)
			ChangeMenuNoHistory(MENU_SETTINGS_ONLINEMEDIA);
	}
	if(changed)
	{
		WiiSettings.pandoraShuffleAll = 2;
		PandoraPicksChanged();
	}
	SuspendGui();
	mainWindow->Remove(optionBrowser.El());
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
}

static void MenuSettingsNetwork()
{
	int ret;
	int i = 0;
	OptionList options;
	
	// find all currently set SMB/FTP entries
	int map[MAX_OPTIONS];
	
	for(int j=0; j < MAX_SHARES; j++)
	{
		if(WiiSettings.smbConf[j].share[0] != 0)
		{
			options.icon[i] = ICON_SMB;
			options.value[i][0] = 0;
			map[i] = j;

			if(WiiSettings.smbConf[j].displayname[0] != 0)
				sprintf(options.name[i], "%s", WiiSettings.smbConf[j].displayname);
			else
				snprintf(options.name[i], 60, "%s", WiiSettings.smbConf[j].share);
			i++;
		}
	}
	for(int j=0; j < MAX_SHARES; j++)
	{
		if(WiiSettings.ftpConf[j].ip[0] != 0)
		{
			options.icon[i] = ICON_FTP;
			options.value[i][0] = 0;
			map[i] = j + MAX_SHARES;

			if(WiiSettings.ftpConf[j].displayname[0] != 0)
				sprintf(options.name[i], "%s", WiiSettings.ftpConf[j].displayname);
			else
				snprintf(options.name[i], 60, "%s@%s/%s", WiiSettings.ftpConf[j].user, WiiSettings.ftpConf[j].ip, WiiSettings.ftpConf[j].folder);
			i++;
		}
	}

	if(SettingsWide())
	{
		static const char *add[2] = { "Add SMB Share", "Add FTP Site" };
		for(int j=0; j < 2; j++, i++)
		{
			sprintf(options.name[i], "%s", add[j]);
			options.value[i][0] = 0;
			options.icon[i] = 0;
			map[i] = -1 - j;
		}
	}

	options.length = i;

	GuiText titleTxt(SettingsWide() ? "Settings" : "Settings - Network", 21, UI_TEXT);
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(UI_TITLE_X, UI_TOP_Y+9);
	titleTxt.SetMaxWidth(UI_TITLE_W);

	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);
	GuiImageData iconSMB(icon_smb_png);
	GuiImageData iconFTP(icon_ftp_png);

	UI_BACK_BUTTON();

	GuiText addsmbBtnTxt("Add SMB Share", 20, UI_TEXT);
	addsmbBtnTxt.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	GuiImage addsmbBtnImg(&btnOutline);
	GuiImage addsmbBtnImgOver(&btnOutlineOver);
	GuiButton addsmbBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	addsmbBtn.SetAlignment(ALIGN_CENTRE, ALIGN_BOTTOM);
	addsmbBtn.SetPosition(-130, -90);
	addsmbBtn.SetLabel(&addsmbBtnTxt);
	addsmbBtn.SetImage(&addsmbBtnImg);
	addsmbBtn.SetImageOver(&addsmbBtnImgOver);
	addsmbBtn.SetTrigger(trigA);
	addsmbBtn.SetEffectGrow();
	
	GuiText addftpBtnTxt("Add FTP Site", 20, UI_TEXT);
	addftpBtnTxt.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	GuiImage addftpBtnImg(&btnOutline);
	GuiImage addftpBtnImgOver(&btnOutlineOver);
	GuiButton addftpBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	addftpBtn.SetAlignment(ALIGN_CENTRE, ALIGN_BOTTOM);
	addftpBtn.SetPosition(130, -90);
	addftpBtn.SetLabel(&addftpBtnTxt);
	addftpBtn.SetImage(&addftpBtnImg);
	addftpBtn.SetImageOver(&addftpBtnImgOver);
	addftpBtn.SetTrigger(trigA);
	addftpBtn.SetEffectGrow();

	SettingsList optionBrowser(MENU_SETTINGS_NETWORK, 6, &options);
	optionBrowser.SetCol1Position(30);
	optionBrowser.TriggerUpdate();

	SuspendGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	if(!SettingsWide())
	{
		w.Append(&addsmbBtn);
		w.Append(&addftpBtn);
	}
	if(options.length > 0)
		mainWindow->Append(optionBrowser.El());
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	while(menuCurrent == MENU_SETTINGS_NETWORK && !guiShutdown)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		if(ret >= 0 && map[ret] < 0)
		{
			netEditIndex = -1;
			ChangeMenuNoHistory(map[ret] == -1 ? MENU_SETTINGS_NETWORK_SMB : MENU_SETTINGS_NETWORK_FTP);
		}
		else if((ret >= 0 && map[ret] < MAX_SHARES) || addsmbBtn.GetState() == STATE_CLICKED)
		{
			if(ret >= 0) netEditIndex = map[ret];
			else netEditIndex = -1;
			ChangeMenuNoHistory(MENU_SETTINGS_NETWORK_SMB);
		}
		else if((ret >= 0 && map[ret] >= MAX_SHARES) || addftpBtn.GetState() == STATE_CLICKED)
		{
			if(ret >= 0) netEditIndex = map[ret] - MAX_SHARES;
			else netEditIndex = -1;
			ChangeMenuNoHistory(MENU_SETTINGS_NETWORK_FTP);
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			SettingsBack();
		}
	}
	SuspendGui();
	mainWindow->Remove(optionBrowser.El());
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
}

static void MenuSettingsNetworkSMB()
{
	int ret;
	int i = 0;
	bool firstRun = true;
	OptionList options;
	wchar_t titleStr[100];
	char shareName[100];
	bool ip_failed = false; //try to use disp name for IP lookup

	sprintf(options.name[i++], "Display Name");
	sprintf(options.name[i++], "Share IP");
	sprintf(options.name[i++], "Share Name");
	sprintf(options.name[i++], "Username");
	sprintf(options.name[i++], "Password");

	if(SettingsWide() && netEditIndex >= 0) // (on a 4:3 screen a button under the list)
		sprintf(options.name[i++], "Delete this share");

	options.length = i;
	
	for(i=0; i < options.length; i++)
	{
		options.value[i][0] = 0;
		options.icon[i] = 0;
	}
	
	if(netEditIndex < 0)
		sprintf(shareName, "New Share");
	else if(WiiSettings.smbConf[netEditIndex].displayname[0] != 0)
		sprintf(shareName, "%s", WiiSettings.smbConf[netEditIndex].displayname);
	else
		sprintf(shareName, "%s", WiiSettings.smbConf[netEditIndex].share);

	if(SettingsWide()) // (there is less room beside the tabs)
		swprintf(titleStr, 100, L"%s", gettext(netEditIndex < 0 ? "New SMB Share" : "SMB Share"));
	else
		swprintf(titleStr, 100, L"%s - %s", gettext("Settings - Network"), gettext(shareName));

	GuiText titleTxt(NULL, 21, UI_TEXT);
	titleTxt.SetWText(titleStr);
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(UI_TITLE_X, UI_TOP_Y+9);
	titleTxt.SetMaxWidth(UI_TITLE_W);

	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	UI_BACK_BUTTON();
	
	GuiText deleteBtnTxt("Delete", 20, UI_TEXT);
	GuiImage deleteBtnImg(&btnOutline);
	GuiImage deleteBtnImgOver(&btnOutlineOver);
	GuiButton deleteBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	deleteBtn.SetAlignment(ALIGN_CENTRE, ALIGN_BOTTOM);
	deleteBtn.SetPosition(0, -90);
	deleteBtn.SetLabel(&deleteBtnTxt);
	deleteBtn.SetImage(&deleteBtnImg);
	deleteBtn.SetImageOver(&deleteBtnImgOver);
	deleteBtn.SetTrigger(trigA);
	deleteBtn.SetEffectGrow();

	SettingsList optionBrowser(MENU_SETTINGS_NETWORK_SMB, 6, &options);

	SuspendGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);

	if(netEditIndex < 0)
	{
		// find a share to put the data into
		for(i=0; i < MAX_SHARES; i++)
		{
			if(WiiSettings.smbConf[i].share[0] == 0)
			{
				netEditIndex = i;
				break;
			}
		}
	}
	else
	{
		if(!SettingsWide())
			w.Append(&deleteBtn);
	}
	
	optionBrowser.SetFullText(0, WiiSettings.smbConf[netEditIndex].displayname, false);
	optionBrowser.SetFullText(1, WiiSettings.smbConf[netEditIndex].ip, false);
	optionBrowser.SetFullText(2, WiiSettings.smbConf[netEditIndex].share, false);
	optionBrowser.SetFullText(3, WiiSettings.smbConf[netEditIndex].user, false);
	mainWindow->Append(optionBrowser.El());
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	while(menuCurrent == MENU_SETTINGS_NETWORK_SMB && !guiShutdown)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		switch (ret)
		{
			case 0:
				OnScreenKeyboard(WiiSettings.smbConf[netEditIndex].displayname, 40);
				break;

			case 1:
				if(WiiSettings.smbConf[netEditIndex].displayname[0] != 0 && wiiIP[0] != 0)
				{
					u32 useDisp = getipbyname(WiiSettings.smbConf[netEditIndex].displayname);
					u8 oct1 = useDisp >> 24;
					u8 oct2 = useDisp >> 16;
					u8 oct3 = useDisp >> 8;
					u8 oct4 = useDisp;
					//printf("DEV IP: 0x%X,,", useDisp);
					
					if(oct1 == 0 && oct2 == 0 && oct3 == 0 && oct4 == 0) {
						ip_failed = true;
						WiiSettings.smbConf[netEditIndex].ip[0] = 0;
					}
					
					char dispIP[16] = {0};
					sprintf(dispIP, "%d.%d.%d.%d", oct1, oct2, oct3, oct4);
					
					strcpy(WiiSettings.smbConf[netEditIndex].ip, dispIP);
				}
				//if getting the IP from display name failed, IP will be 0.0.0.
				if(WiiSettings.smbConf[netEditIndex].ip[0] == 0 || ip_failed)
				{
					// pre-populate IP
					if(wiiIP[0] != 0)
					{
						strcpy(WiiSettings.smbConf[netEditIndex].ip, wiiIP);
						char *dot = strrchr(WiiSettings.smbConf[netEditIndex].ip,'.');
						if (dot != NULL) *++dot = 0; // strip last octet
					}
				}

				OnScreenKeyboard(WiiSettings.smbConf[netEditIndex].ip, 80);
				break;

			case 2:
				OnScreenKeyboard(WiiSettings.smbConf[netEditIndex].share, 40);
				break;

			case 3:
				OnScreenKeyboard(WiiSettings.smbConf[netEditIndex].user, 20);
				break;

			case 4:
				char tmp[14] = { 0 };
				if(OnScreenKeyboard(tmp, 14))
					strcpy(WiiSettings.smbConf[netEditIndex].pwd, tmp);
				break;
		}

		if(ret >= 0 || firstRun)
		{
			firstRun = false;
			snprintf(options.value[0], 40, "%s", WiiSettings.smbConf[netEditIndex].displayname);
			snprintf(options.value[1], 40, "%s", WiiSettings.smbConf[netEditIndex].ip);
			snprintf(options.value[2], 40, "%s", WiiSettings.smbConf[netEditIndex].share);
			snprintf(options.value[3], 40, "%s", WiiSettings.smbConf[netEditIndex].user);
			sprintf(options.value[4], "********");
			optionBrowser.TriggerUpdate();
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			ChangeMenuNoHistory(MENU_SETTINGS_NETWORK);
		}
		if(deleteBtn.GetState() == STATE_CLICKED || ret == 5)
		{
			deleteBtn.ResetState();
			if (WindowPrompt("Delete Share", gettext("Are you sure that you want to delete this share?"), "OK", "Cancel"))
			{
				WiiSettings.smbConf[netEditIndex].displayname[0] = 0;
				WiiSettings.smbConf[netEditIndex].ip[0] = 0;
				WiiSettings.smbConf[netEditIndex].share[0] = 0;
				WiiSettings.smbConf[netEditIndex].user[0] = 0;
				WiiSettings.smbConf[netEditIndex].pwd[0] = 0;
				ChangeMenuNoHistory(MENU_SETTINGS_NETWORK);
			}
		}
	}
	SuspendGui();
	mainWindow->Remove(optionBrowser.El());
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
	CloseShare(netEditIndex+1);
}

static bool isnumeric(char *str)
{
	while(*str)
	{
		if(!isdigit(*str)) return false;
		str++;
	}
	return true;
}

static void MenuSettingsNetworkFTP()
{
	int ret;
	int i = 0;
	bool firstRun = true;
	OptionList options;
	wchar_t titleStr[100];
	char siteName[100];

	sprintf(options.name[i++], "Display Name");
	sprintf(options.name[i++], "IP");
	sprintf(options.name[i++], "Folder");
	sprintf(options.name[i++], "Username");
	sprintf(options.name[i++], "Password");
	sprintf(options.name[i++], "Port");
	sprintf(options.name[i++], "Mode");

	if(SettingsWide() && netEditIndex >= 0) // (on a 4:3 screen a button under the list)
		sprintf(options.name[i++], "Delete this site");

	options.length = i;
		
	for(i=0; i < options.length; i++)
	{
		options.value[i][0] = 0;
		options.icon[i] = 0;
	}

	if(netEditIndex < 0)
		sprintf(siteName, "New Site");
	else if(WiiSettings.ftpConf[netEditIndex].displayname[0] != 0)
		sprintf(siteName, "%s", WiiSettings.ftpConf[netEditIndex].displayname);
	else
		snprintf(siteName, 100, "%s@%s:%d/%s", 
		WiiSettings.ftpConf[netEditIndex].user, 
		WiiSettings.ftpConf[netEditIndex].ip,
		WiiSettings.ftpConf[netEditIndex].port,
		WiiSettings.ftpConf[netEditIndex].folder);

	if(SettingsWide())
		swprintf(titleStr, 100, L"%s", gettext(netEditIndex < 0 ? "New FTP Site" : "FTP Site"));
	else
		swprintf(titleStr, 100, L"%s - %s", gettext("Settings - Network"), gettext(siteName));

	GuiText titleTxt(NULL, 21, UI_TEXT);
	titleTxt.SetWText(titleStr);
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(UI_TITLE_X, UI_TOP_Y+9);
	titleTxt.SetMaxWidth(UI_TITLE_W);

	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	UI_BACK_BUTTON();
	
	GuiText deleteBtnTxt("Delete", 20, UI_TEXT);
	GuiImage deleteBtnImg(&btnOutline);
	GuiImage deleteBtnImgOver(&btnOutlineOver);
	GuiButton deleteBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	deleteBtn.SetAlignment(ALIGN_CENTRE, ALIGN_BOTTOM);
	deleteBtn.SetPosition(0, -90);
	deleteBtn.SetLabel(&deleteBtnTxt);
	deleteBtn.SetImage(&deleteBtnImg);
	deleteBtn.SetImageOver(&deleteBtnImgOver);
	deleteBtn.SetTrigger(trigA);
	deleteBtn.SetEffectGrow();

	int size = 7;

	if(netEditIndex >= 0)
		size = 6;

	SettingsList optionBrowser(MENU_SETTINGS_NETWORK_FTP, size, &options);

	SuspendGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	
	if(netEditIndex < 0)
	{
		// find a site to put the data into
		for(i=0; i < MAX_SHARES; i++)
		{
			if(WiiSettings.ftpConf[i].ip[0] == 0)
			{
				netEditIndex = i;
				break;
			}
		}
	}
	else
	{
		if(!SettingsWide())
			w.Append(&deleteBtn);
	}
	optionBrowser.SetFullText(0, WiiSettings.ftpConf[netEditIndex].displayname, false);
	optionBrowser.SetFullText(1, WiiSettings.ftpConf[netEditIndex].ip, false);
	optionBrowser.SetFullText(2, WiiSettings.ftpConf[netEditIndex].folder, false);
	optionBrowser.SetFullText(3, WiiSettings.ftpConf[netEditIndex].user, false);
	mainWindow->Append(optionBrowser.El());
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	while(menuCurrent == MENU_SETTINGS_NETWORK_FTP && !guiShutdown)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		switch (ret)
		{
			case 0:
				OnScreenKeyboard(WiiSettings.ftpConf[netEditIndex].displayname, 40);
				break;
			case 1:
				OnScreenKeyboard(WiiSettings.ftpConf[netEditIndex].ip, 80);
				break;
			case 2:
				OnScreenKeyboard(WiiSettings.ftpConf[netEditIndex].folder, 80);
				break;
			case 3:
				OnScreenKeyboard(WiiSettings.ftpConf[netEditIndex].user, 20);
				break;
			case 4:
				char tmp[20];
				tmp[0] = 0;
				if(OnScreenKeyboard(tmp, 20))
					strcpy(WiiSettings.ftpConf[netEditIndex].pwd, tmp);
				break;
			case 5:
				char tmpPort[6];
				sprintf(tmpPort, "%d", WiiSettings.ftpConf[netEditIndex].port);
				if(OnScreenKeypad(tmpPort, 5))
				{
					if(tmpPort[0] == 0)
						ErrorPrompt("Port cannot be blank!");
					else if(!isnumeric(tmpPort))
						ErrorPrompt("Port is not a number!");
					else
					{
						int port = atoi(tmpPort);
						if(port < 4 || port > 49151)
							ErrorPrompt("Port is outside the allowed range (4-49151)!");
						else
							WiiSettings.ftpConf[netEditIndex].port = port;
					}
				}
				break;
			case 6:
				//WiiSettings.ftpConf[netEditIndex].passive ^= 1;
				break;
		}

		if(ret >= 0 || firstRun)
		{
			firstRun = false;
			snprintf(options.value[0], 40, "%s", WiiSettings.ftpConf[netEditIndex].displayname);
			snprintf(options.value[1], 40, "%s", WiiSettings.ftpConf[netEditIndex].ip);
			snprintf(options.value[2], 40, "%s", WiiSettings.ftpConf[netEditIndex].folder);
			snprintf(options.value[3], 40, "%s", WiiSettings.ftpConf[netEditIndex].user);
			sprintf(options.value[4], "********");
			sprintf(options.value[5], "%d", WiiSettings.ftpConf[netEditIndex].port);
			sprintf(options.value[6], "%s", WiiSettings.ftpConf[netEditIndex].passive ? "Passive" : "Active");
			optionBrowser.TriggerUpdate();
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			ChangeMenuNoHistory(MENU_SETTINGS_NETWORK);
		}
		if(deleteBtn.GetState() == STATE_CLICKED || ret == 7)
		{
			deleteBtn.ResetState();
			if (WindowPrompt("Delete Site", gettext("Are you sure that you want to delete this site?"), "OK", "Cancel"))
			{
				WiiSettings.ftpConf[netEditIndex].displayname[0] = 0;
				WiiSettings.ftpConf[netEditIndex].ip[0] = 0;
				WiiSettings.ftpConf[netEditIndex].folder[0] = 0;
				WiiSettings.ftpConf[netEditIndex].user[0] = 0;
				WiiSettings.ftpConf[netEditIndex].pwd[0] = 0;
				WiiSettings.ftpConf[netEditIndex].port = 21;
				WiiSettings.ftpConf[netEditIndex].passive = 0;
				ChangeMenuNoHistory(MENU_SETTINGS_NETWORK);
			}
		}
	}
	SuspendGui();
	mainWindow->Remove(optionBrowser.El());
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
	CloseFTP(netEditIndex+1);
}

static int GetCodepageIndex()
{
	if(WiiSettings.subtitleCodepage[0] == 0)
		return 0;

	for(int i=1; i < CODEPAGE_SIZE; i++)
		if(strcmp(WiiSettings.subtitleCodepage, codepages[i].cpname) == 0)
			return i;
	return 0;
}

static void CodepageWindow()
{
	GuiWindow promptWindow(556,352);
	promptWindow.SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	GuiImageData btnOutline(button_png);
	GuiImageData btnOutlineOver(button_over_png);

	GuiImageData dialogBox(dialogue_box_large_png);
	GuiImage dialogBoxImg(&dialogBox);
	dialogBoxImg.SetAlpha(220);

	GuiText titleTxt("Subtitle Codepage", 28, UI_TEXT);
	titleTxt.SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	titleTxt.SetPosition(0,18);

	GuiText okBtnTxt("OK", 20, UI_TEXT);
	GuiImage okBtnImg(&btnOutline);
	GuiImage okBtnImgOver(&btnOutlineOver);
	GuiButton okBtn(btnOutline.GetWidth(), btnOutline.GetHeight());

	okBtn.SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	okBtn.SetPosition(20, -25);

	okBtn.SetLabel(&okBtnTxt);
	okBtn.SetImage(&okBtnImg);
	okBtn.SetImageOver(&okBtnImgOver);
	okBtn.SetTrigger(trigA);
	okBtn.SetSelectable(false);
	okBtn.SetEffectGrow();

	GuiText cancelBtnTxt("Cancel", 20, UI_TEXT);
	GuiImage cancelBtnImg(&btnOutline);
	GuiImage cancelBtnImgOver(&btnOutlineOver);
	GuiButton cancelBtn(btnOutline.GetWidth(), btnOutline.GetHeight());
	cancelBtn.SetAlignment(ALIGN_RIGHT, ALIGN_BOTTOM);
	cancelBtn.SetPosition(-20, -25);
	cancelBtn.SetLabel(&cancelBtnTxt);
	cancelBtn.SetImage(&cancelBtnImg);
	cancelBtn.SetImageOver(&cancelBtnImgOver);
	cancelBtn.SetTrigger(trigA);
	cancelBtn.SetSelectable(false);
	cancelBtn.SetEffectGrow();

	int i;
	OptionList options;
	sprintf(options.name[0], "Default");

	for(i=1; i < CODEPAGE_SIZE; i++)
		sprintf(options.name[i], "%s (%s)", codepages[i].cpname, codepages[i].language);

	options.length = i;

	for(i=0; i < options.length; i++)
	{
		options.value[i][0] = 0;
		options.icon[i] = 0;
	}

	GuiOptionBrowser optionBrowser(544, 6, &options);
	optionBrowser.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	optionBrowser.SetPosition(6, 70);
	optionBrowser.TriggerUpdate();

	promptWindow.Append(&dialogBoxImg);
	promptWindow.Append(&titleTxt);
	promptWindow.Append(&optionBrowser);
	promptWindow.Append(&okBtn);
	promptWindow.Append(&cancelBtn);

	SuspendGui();
	mainWindow->SetState(STATE_DISABLED);
	mainWindow->Append(disabled);
	mainWindow->Append(&promptWindow);
	ResumeGui();

	int save = -1;

	while(save == -1)
	{
		usleep(THREAD_SLEEP);

		if(guiShutdown) // tim68: WiiMC is closing (it waited for this box until the exit watchdog's 6 s were over)
			save = 0;
		else if(okBtn.GetState() == STATE_CLICKED)
			save = 1;
		else if(cancelBtn.GetState() == STATE_CLICKED)
			save = 0;
		else if(optionBrowser.GetClickedOption() >= 0)
			save = 1;
	}

	if(save && optionBrowser.GetSelectedOption() >= 0)
		strcpy(WiiSettings.subtitleCodepage, codepages[optionBrowser.GetSelectedOption()].cpname);

	SuspendGui();
	mainWindow->Remove(&promptWindow);
	mainWindow->Remove(disabled);
	mainWindow->SetState(STATE_DEFAULT);
	ResumeGui();
}

static void MenuSettingsSubtitles()
{
	int ret;
	int i = 0;
	bool firstRun = true;
	OptionList options;

	sprintf(options.name[i++], "Visibility");
	sprintf(options.name[i++], "Monospaced");
	sprintf(options.name[i++], "Delay");
	sprintf(options.name[i++], "Language");
	sprintf(options.name[i++], "Codepage");
	sprintf(options.name[i++], "Color");
	sprintf(options.name[i++], "Size");

	options.length = i;
		
	for(i=0; i < options.length; i++)
	{
		options.value[i][0] = 0;
		options.icon[i] = 0;
	}

	GuiText titleTxt(SettingsWide() ? "Settings" : "Settings - Subtitles", 21, UI_TEXT);
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(UI_TITLE_X, UI_TOP_Y+9);
	titleTxt.SetMaxWidth(UI_TITLE_W);

	UI_BACK_BUTTON();

	SettingsList optionBrowser(MENU_SETTINGS_SUBTITLES, 7, &options);

	SuspendGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	mainWindow->Append(optionBrowser.El());
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	if(!subtitleFontFound)
		InfoPrompt("Subtitle font file not found. Using internal.");

	while(menuCurrent == MENU_SETTINGS_SUBTITLES && !guiShutdown)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		switch (ret)
		{
			case 0:
				WiiSettings.subtitleVisibility ^= 1;
				break;
			case 1:
				WiiSettings.monofont ^= 1;
				if (WiiSettings.monofont)
					wiiUseAltFont();
				else
					wiiMainFont();
				break;
			case 2:
				char delay[8];
				sprintf(delay, "%.2f", WiiSettings.subtitleDelay);
				if(OnScreenKeypad(delay, 7, true))
				{
					if(delay[0] == 0)
					{
						WiiSettings.subtitleDelay = 0;
					}
					else
					{
						float delayValue = atof(delay);
						if(delayValue >= -60 && delayValue <= 60)
							WiiSettings.subtitleDelay = delayValue;
						else
							ErrorPrompt("Invalid subtitle delay.");
					}
				}
				break;
			case 3:
				LanguageWindow(WiiSettings.subtitleLanguage);
				break;
			case 4:
				CodepageWindow();
				break;
			case 5:
				if(strcmp(WiiSettings.subtitleColor, "FFFFFF00") == 0) // white
					sprintf(WiiSettings.subtitleColor, "00000000"); // black
				else if(strcmp(WiiSettings.subtitleColor, "00000000") == 0) // black
					sprintf(WiiSettings.subtitleColor, "FFFF0000"); // yellow
				else if(strcmp(WiiSettings.subtitleColor, "FFFF0000") == 0) // yellow
					sprintf(WiiSettings.subtitleColor, "FF000000"); // red
				else
					sprintf(WiiSettings.subtitleColor, "FFFFFF00"); // white
				break;
			case 6:
				WiiSettings.subtitleSize += 0.5;
				if(WiiSettings.subtitleSize > 5)
					WiiSettings.subtitleSize = 1;
				break;
		}

		if(ret >= 0 || firstRun)
		{
			firstRun = false;

			sprintf(options.value[0], "%s", WiiSettings.subtitleVisibility ? "On" : "Off");
			sprintf(options.value[1], "%s", WiiSettings.monofont ? "On" : "Off");
			sprintf(options.value[2], "%.2f %s", WiiSettings.subtitleDelay, gettext("sec"));
			strcpy(options.value[3], languages[GetLangIndex(WiiSettings.subtitleLanguage)].language);
			if(GetCodepageIndex() == 0)
				sprintf(options.value[4], "Default");
			else
				sprintf(options.value[4], "%s (%s)", codepages[GetCodepageIndex()].cpname, codepages[GetCodepageIndex()].language);

			if(strcmp(WiiSettings.subtitleColor, "FFFFFF00") == 0)
				sprintf(options.value[5], "White");
			else if(strcmp(WiiSettings.subtitleColor, "00000000") == 0)
				sprintf(options.value[5], "Black");
			else if(strcmp(WiiSettings.subtitleColor, "FFFF0000") == 0)
				sprintf(options.value[5], "Yellow");
			else
				sprintf(options.value[5], "Red");

			sprintf(options.value[6], "%.1f", WiiSettings.subtitleSize);

			optionBrowser.TriggerUpdate();
		}

		if(backBtn.GetState() == STATE_CLICKED)
		{
			SettingsBack();
		}
	}
	SuspendGui();
	mainWindow->Remove(optionBrowser.El());
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
}

/****************************************************************************
 * tim58: "About WiiMC" (wide screens): the build, and the credits
 ***************************************************************************/
static void MenuSettingsAbout()
{
	OptionList options;
	int i = 0;
	sprintf(options.name[i++], "Version");
	sprintf(options.name[i++], "System");
	sprintf(options.name[i++], "Credits");
	options.length = i;
	for(i=0; i < options.length; i++)
		options.icon[i] = 0;
	snprintf(options.value[0], 60, "%s-%s", APPVERSION, APPBUILD);
	snprintf(options.value[1], 60, "IOS %d", (int)IOS_GetVersion());
	options.value[2][0] = 0;

	GuiText titleTxt("Settings", 21, UI_TEXT);
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(UI_TITLE_X, UI_TOP_Y+9);
	titleTxt.SetMaxWidth(UI_TITLE_W);

	UI_BACK_BUTTON();

	SettingsList optionBrowser(MENU_SETTINGS_ABOUT, 7, &options);

	SuspendGui();
	GuiWindow w(screenwidth, screenheight);
	w.Append(&backBtn);
	mainWindow->Append(optionBrowser.El());
	mainWindow->Append(&w);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	bool changed = settingsChanged;
	while(menuCurrent == MENU_SETTINGS_ABOUT && !guiShutdown)
	{
		usleep(THREAD_SLEEP);

		if(optionBrowser.GetClickedOption() == 2)
			ResumeCreditsThread();
		settingsChanged = changed; // (nothing here changes a setting)

		if(backBtn.GetState() == STATE_CLICKED)
			SettingsBack();
	}
	SuspendGui();
	mainWindow->Remove(optionBrowser.El());
	mainWindow->Remove(&w);
	mainWindow->Remove(&titleTxt);
}

/****************************************************************************
 * MenuSettings
 ***************************************************************************/
static void MenuSettings()
{
	if(SettingsWide())
	{
		// tim58: the groups are always there beside their settings, so there is no page of its own
		// for them: on to the group that was open last. (The Settings tab brings us here from a
		// group too; Back must still go to where Settings was opened from.)
		if(menuPrevious < MENU_SETTINGS || menuPrevious == MENU_HOME)
			settingsFrom = menuPrevious;
		if(settingsFrom == MENU_DVD && WiiSettings.dvdDisabled)
			settingsFrom = MENU_HOME;
		menuCurrent = settingsLast;
		return;
	}

	int ret;
	int i = 0;
	
	OptionList options;

	sprintf(options.name[i++], "Global");
	sprintf(options.name[i++], "Videos");
	sprintf(options.name[i++], "Music");
	sprintf(options.name[i++], "DVD");
	sprintf(options.name[i++], "Online Media");
	sprintf(options.name[i++], "Network");
	sprintf(options.name[i++], "Subtitles");

	options.length = i;

	for(i=0; i < options.length; i++)
	{
		options.value[i][0] = 0;
		options.icon[i] = 0;
	}

	GuiText titleTxt("Settings", 21, UI_TEXT);
	titleTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	titleTxt.SetPosition(UI_TITLE_X, UI_TOP_Y+9);
	titleTxt.SetMaxWidth(UI_TITLE_W);

	UI_BACK_BUTTON();

	GuiOptionBrowser optionBrowser(screenwidth, 8, &options);
	optionBrowser.SetPosition(0, UI_LIST_Y);
	optionBrowser.TriggerUpdate();

	SuspendGui();
	mainWindow->Append(&optionBrowser);
	mainWindow->Append(&backBtn);
	mainWindow->Append(&titleTxt);
	ResumeGui();

	while(menuCurrent == MENU_SETTINGS && !guiShutdown)
	{
		usleep(THREAD_SLEEP);

		ret = optionBrowser.GetClickedOption();

		switch (ret)
		{
			case 0:
				ChangeMenuNoHistory(MENU_SETTINGS_GLOBAL);
				break;
			case 1:
				ChangeMenuNoHistory(MENU_SETTINGS_VIDEOS);
				break;
			case 2:
				ChangeMenuNoHistory(MENU_SETTINGS_MUSIC);
				break;
			case 3:
				ChangeMenuNoHistory(MENU_SETTINGS_DVD);
				break;
			case 4:
				ChangeMenuNoHistory(MENU_SETTINGS_ONLINEMEDIA);
				break;
			case 5:
				ChangeMenuNoHistory(MENU_SETTINGS_NETWORK);
				break;
			case 6:
				ChangeMenuNoHistory(MENU_SETTINGS_SUBTITLES);
				break;
		}

		if(backBtn.GetState() == STATE_CLICKED)
			ChangeMenu(menuPrevious);
	}
	SuspendGui();
	mainWindow->Remove(&optionBrowser);
	mainWindow->Remove(&backBtn);
	mainWindow->Remove(&titleTxt);
}
extern unsigned guiDelay;

static void VideoProgressCallback(void *ptr)
{
	GuiButton *b = (GuiButton *)ptr;

	double total = wiiGetTimeLength();
	double done = wiiGetTimePos();
	double percent = 0;
	double percent_2 = 0; // This fixes the seekbar delay when tiled rendering.
	
	if(total > 0)
		percent = done/total;
	
	if(b->GetState() == STATE_CLICKED)
	{
		if(b->GetStateChan() >= 0)
		{
			guiDelay = 4;
			percent_2 = (userInput[b->GetStateChan()].wpad->ir.x - b->GetLeft())/560.0;
			if(percent_2 > 1.0) percent_2 = 1.0;
			else if(percent_2 < 0) percent_2 = 0;
			done = total*percent_2;
			ShutoffRumble();
			wiiSeekPos((int)done);
		}
		b->ResetState();
	}
	
	if(percent <= 0.02)
	{
		videobarProgressLeftImg->SetVisible(false);
		videobarProgressMidImg->SetTile(0);
		videobarProgressLineImg->SetVisible(false);
		videobarProgressRightImg->SetVisible(false);
	}
	else if(percent >= 0.99)
	{
		videobarProgressLeftImg->SetVisible(true);
		videobarProgressMidImg->SetTile(136);
		videobarProgressLineImg->SetVisible(false);
		videobarProgressRightImg->SetVisible(true);
	}
	else
	{
		int tile = 136*percent;
		videobarProgressLeftImg->SetVisible(true);
		videobarProgressMidImg->SetTile(tile);
		videobarProgressLineImg->SetPosition(8 + tile*4, 60);
		videobarProgressLineImg->SetVisible(true);
		videobarProgressRightImg->SetVisible(false);
	}
	char time[50] = { 0 };
	char frames[32] = { 0 };
	char mem[32] = { 0 };
	char fps[32] = { 0 };
	wiiGetTimeDisplay(time);
	wiiGetDroppedFrames(frames);
	wiiGetMemory(mem);
	wiiGetFPS(fps);

	if(time[0] == 0)
		videobarTime->SetText(NULL);
	else
		videobarTime->SetText(time);

	if(WiiSettings.debug == 2)
		videobarDropped->SetText(frames);
	else if (WiiSettings.debug == 3) {
		videobarDropped->SetText(frames);
		videobarMemory->SetText(mem);
	} else if (WiiSettings.debug == 4) {
		videobarDropped->SetText(frames);
		videobarMemory->SetText(mem);
		videobarFPS->SetText(fps);  // Also includes width/height/samplerate/channels
	}
}

static void VideoVolumeLevelCallback(void *ptr)
{
	GuiButton *b = (GuiButton *)ptr;

	if(b->GetState() == STATE_CLICKED)
	{
		if(b->GetStateChan() >= 0)
		{
			WiiSettings.volume = 100 - 100*((userInput[b->GetStateChan()].wpad->ir.y-5 - b->GetTop())/140.0);

			if(WiiSettings.volume > 94)
				WiiSettings.volume = 100;
			else if(WiiSettings.volume < 8)
				WiiSettings.volume = 0;

			wiiSetVolume(WiiSettings.volume);
		}
		b->ResetState();
	}

	float percent = WiiSettings.volume/100.0;
	int tile = 32*percent;

	if(percent < 0.05)
	{
		videobarVolumeLevelBottomImg->SetVisible(false);
		videobarVolumeLevelLineImg->SetVisible(false);
		videobarVolumeLevelTopImg->SetVisible(false);
	}
	else if(percent > 0.95)
	{
		videobarVolumeLevelBottomImg->SetVisible(true);
		videobarVolumeLevelLineImg->SetVisible(false);
		videobarVolumeLevelTopImg->SetVisible(true);
		tile = 32;
	}
	else
	{
		videobarVolumeLevelBottomImg->SetVisible(true);
		videobarVolumeLevelLineImg->SetPosition(20, -90-tile*4);
		videobarVolumeLevelLineImg->SetVisible(true);
		videobarVolumeLevelTopImg->SetVisible(false);
	}
	videobarVolumeLevelMidImg->SetTileVertical(tile);
	videobarVolumeLevelMidImg->SetPosition(20, -90-tile*4);
}

bool VideoVolumeLevelBarVisible()
{
	return videobarVolumeLevelBtn->IsVisible();
}

void ShowVideoVolumeLevelBar()
{
	videobarVolumeLevelBtn->SetVisible(true);
	videobarVolumeLevelBtn->SetState(STATE_DEFAULT);
}

void HideVideoVolumeLevelBar()
{
	videobarVolumeLevelBtn->SetVisible(false);
	videobarVolumeLevelBtn->SetState(STATE_DISABLED);
	videobarVolumeLevelTopImg->SetVisible(false);
	videobarVolumeLevelMidImg->SetTileVertical(0);
	videobarVolumeLevelLineImg->SetVisible(false);
	videobarVolumeLevelBottomImg->SetVisible(false);
}

static void VideoVolumeCallback(void *ptr)
{
	GuiButton *b = (GuiButton *)ptr;
	if(b->GetState() == STATE_CLICKED)
	{
		b->ResetState();

		// show/hide volume level bar
		if(videobarVolumeLevelBtn->IsVisible())
			HideVideoVolumeLevelBar();
		else
			ShowVideoVolumeLevelBar();
	}
}

static void VideoBackwardCallback(void *ptr)
{
	GuiButton *b = (GuiButton *)ptr;
	if(b->GetState() == STATE_CLICKED)
	{
		b->ResetState();
		ShutoffRumble();
		wiiRewind();
	}
}

static void VideoPauseCallback(void *ptr)
{
	GuiButton *b = (GuiButton *)ptr;
	if(b->GetState() == STATE_CLICKED)
	{
		b->ResetState();
		ShutoffRumble();
		wiiPause();
	}
}

static void VideoForwardCallback(void *ptr)
{
	GuiButton *b = (GuiButton *)ptr;
	if(b->GetState() == STATE_CLICKED)
	{
		b->ResetState();
		ShutoffRumble();
		wiiFastForward();
	}
}

static void AudioProgressCallback(void *ptr)
{
	GuiButton *b = (GuiButton *)ptr;

	double total = wiiGetTimeLength();
	double done = wiiGetTimePos();
	double percent = 0;
	double percent_2 = 0;

	if(!wiiAudioOnly())
		total = 0; // values are from a loaded video - do not show!

	if(total > 0)
		percent = done/total;

	// time played and length, at the two ends of the line (only touched when a second passes)
	{
		static int shownDone = -2, shownTotal = -2;
		int d = (total > 0 || (wiiAudioOnly() && done > 0)) ? (int)done : -1;
		int t = total > 0 ? (int)total : -1;
		char tm[16];
		if(d != shownDone)
		{
			shownDone = d;
			if(d >= 3600) sprintf(tm, "%d:%02d:%02d", d/3600, (d/60)%60, d%60);
			else sprintf(tm, "%d:%02d", d/60, d%60);
			audiobarTimeDone->SetText(d >= 0 ? tm : NULL);
		}
		if(t != shownTotal)
		{
			shownTotal = t;
			if(t >= 3600) sprintf(tm, "%d:%02d:%02d", t/3600, (t/60)%60, t%60);
			else sprintf(tm, "%d:%02d", t/60, t%60);
			audiobarTimeTotal->SetText(t >= 0 ? tm : NULL);
		}
	}

	if(b->GetState() == STATE_CLICKED)
	{
		if(b->GetStateChan() >= 0)
		{
/*			percent = (userInput[b->GetStateChan()].wpad->ir.x - b->GetLeft())/360.0;
			if(percent > 1.0) percent = 1.0;
			else if(percent < 0) percent = 0;
			done = total*percent;
			wiiSeekPos((int)done);*/

			// Figure out why above is glitchin'
			// the idea of percent_2 is to skip the progress bar
			// stuff from below and go directly to showing the current position.
			percent_2 = (userInput[b->GetStateChan()].wpad->ir.x - b->GetLeft())/(double)audioProgressW;
			if(percent_2 > 1.0) percent_2 = 1.0;
			else if(percent_2 < 0) percent_2 = 0;
			done = total*percent_2;
			wiiSeekPos((int)done);
		}
		b->ResetState();
	}

	if(percent <= 0.01)
	{
		audiobarProgressLeftImg->SetVisible(false);
		audiobarProgressMidImg->SetTile(0);
		audiobarProgressLineImg->SetVisible(false);
		audiobarProgressRightImg->SetVisible(false);
	}
	else if(percent <= 0.03)
	{
		audiobarProgressLeftImg->SetVisible(true);
		audiobarProgressMidImg->SetTile(0);
		audiobarProgressLineImg->SetPosition(audioProgressX+8, 10);
		audiobarProgressLineImg->SetVisible(true);
		audiobarProgressRightImg->SetVisible(false);
	}
	else if(percent >= 0.98)
	{
		audiobarProgressLeftImg->SetVisible(true);
		audiobarProgressMidImg->SetTile(audioProgressTiles);
		audiobarProgressLineImg->SetVisible(false);
		audiobarProgressRightImg->SetVisible(true);
	}
	else
	{
		audiobarProgressLeftImg->SetVisible(true);
		int tile = audioProgressTiles*percent;
		audiobarProgressMidImg->SetTile(tile);
		audiobarProgressLineImg->SetPosition(audioProgressX + 8 + tile*4, 10);
		audiobarProgressLineImg->SetVisible(true);
		audiobarProgressRightImg->SetVisible(false);
	}
}

static void AudioVolumeLevelCallback(void *ptr)
{
	GuiButton *b = (GuiButton *)ptr;

	if(b->GetState() == STATE_CLICKED)
	{
		if(b->GetStateChan() >= 0)
		{
			WiiSettings.volume = 100 - 100*((userInput[b->GetStateChan()].wpad->ir.y-5 - b->GetTop())/140.0);

			if(WiiSettings.volume > 94)
				WiiSettings.volume = 100;
			else if(WiiSettings.volume < 8)
				WiiSettings.volume = 0;

			wiiSetVolume(WiiSettings.volume);
		}
		volUsed = gettime();
		b->ResetState();
	}

	float percent = WiiSettings.volume/100.0;
	int tile = 32*percent;

	if(percent < 0.05)
	{
		audiobarVolumeLevelBottomImg->SetVisible(false);
		audiobarVolumeLevelLineImg->SetVisible(false);
		audiobarVolumeLevelTopImg->SetVisible(false);
	}
	else if(percent > 0.95)
	{
		audiobarVolumeLevelBottomImg->SetVisible(true);
		audiobarVolumeLevelLineImg->SetVisible(false);
		audiobarVolumeLevelTopImg->SetVisible(true);
		tile = 32;
	}
	else
	{
		audiobarVolumeLevelBottomImg->SetVisible(true);
		audiobarVolumeLevelLineImg->SetPosition(VOL_X, VOL_Y-tile*4);
		audiobarVolumeLevelLineImg->SetVisible(true);
		audiobarVolumeLevelTopImg->SetVisible(false);
	}
	audiobarVolumeLevelMidImg->SetTileVertical(tile);
	audiobarVolumeLevelMidImg->SetPosition(VOL_X, VOL_Y-tile*4);
}

#define VOL_TIMEOUT 60  // seconds

static void ShowAudioVolumeLevelBar()
{
	volUsed = gettime();
	volPanelImg->SetVisible(true);
	audiobarVolumeLevelBtn->SetVisible(true);
	audiobarVolumeLevelBtn->SetState(STATE_DEFAULT);

	// the slider opens over the list: rows under it leave the pointer alone meanwhile
	guiBlockOwner = bottomBar;
	guiBlockX = UI_MARGIN-2;
	guiBlockY = screenheight-64-164;
	guiBlockW = 48;
	guiBlockH = 164;
}

// The slider is drawn once more after everything else, so that it is on top of the list.
static void DrawVolumeOverlay()
{
	if(!volPanelImg || !volPanelImg->IsVisible() || mainWindow != menuWindow ||
		mainWindow->GetState() == STATE_DISABLED)
		return;

	volPanelImg->Draw();
	audiobarVolumeLevelBtn->Draw();
	audiobarVolumeLevelTopImg->Draw();
	audiobarVolumeLevelMidImg->Draw();
	audiobarVolumeLevelLineImg->Draw();
	audiobarVolumeLevelBottomImg->Draw();
}

// "1 Screensaver" in the audio bar: the same as the 1 button on the remote
static void AudioSaverCallback(void *ptr)
{
	GuiButton *b = (GuiButton *)ptr;
	if(b->GetState() == STATE_CLICKED)
	{
		b->ResetState();
		if(screensaverThreadHalt != 0)
			ssStartNow = true;
	}
}

static void HideAudioVolumeLevelBar()
{
	guiBlockW = 0;
	if(volPanelImg)
		volPanelImg->SetVisible(false);
	audiobarVolumeLevelBtn->SetVisible(false);
	audiobarVolumeLevelBtn->SetState(STATE_DISABLED);
	audiobarVolumeLevelTopImg->SetVisible(false);
	audiobarVolumeLevelMidImg->SetTileVertical(0);
	audiobarVolumeLevelLineImg->SetVisible(false);
	audiobarVolumeLevelBottomImg->SetVisible(false);
}

// tim65: the slider closes by itself a minute after it was last used (Tim, Dec 31: it "never goes away
// on its own"). Moving the pointer on it counts as use; a remote lying still and pointing at it does not.
// It also closes when a box opens: the box switches the page off, DrawVolumeOverlay stops with it, and
// the time of the song was then drawn over the slider. Once a pass, from the screen's thread.
static void VolumeSliderTimeout()
{
	static float lastX = 0, lastY = 0;
	if(!volPanelImg || !volPanelImg->IsVisible())
		return;
	int chan = audiobarVolumeLevelBtn->GetStateChan();
	if(audiobarVolumeLevelBtn->GetState() == STATE_SELECTED && chan >= 0 && chan < 4 && userInput[chan].wpad->ir.valid)
	{
		float x = userInput[chan].wpad->ir.x, y = userInput[chan].wpad->ir.y;
		if(fabsf(x - lastX) > 3 || fabsf(y - lastY) > 3)
		{
			lastX = x;
			lastY = y;
			volUsed = gettime();
		}
	}
	if(diff_sec(volUsed, gettime()) >= VOL_TIMEOUT || (mainWindow == menuWindow && mainWindow->GetState() == STATE_DISABLED))
		HideAudioVolumeLevelBar();
}

static void AudioVolumeCallback(void *ptr)
{
	GuiButton *b = (GuiButton *)ptr;
	if(b->GetState() == STATE_CLICKED)
	{
		b->ResetState();

		// show/hide volume level bar
		if(audiobarVolumeLevelBtn->IsVisible())
			HideAudioVolumeLevelBar();
		else
			ShowAudioVolumeLevelBar();
	}
}

//int debug_space = 0;

static void AudioNowPlayingCallback(void *ptr)
{
	if(nowPlayingSet)
		return;

	if(!wiiAudioOnly())
	{
		if(audiobarNowPlayingBtn->IsVisible())
			audiobarNowPlayingBtn->SetVisible(false);
		return;
	}
	else
	{
		if((!audiobarNowPlayingBtn->IsVisible() && WiiSettings.screensaverArt >= ART_FULL && !screensaverThreadHalt) ||
				menuCurrent == MENU_BROWSE_VIDEOS)
			audiobarNowPlayingBtn->SetVisible(false);
		else
			audiobarNowPlayingBtn->SetVisible(true);
	}

	double total = wiiGetTimeLength();

	
/*	ShowAreaInfo(MEM2_OTHER); // Check gui and other
							char debug_txtmem[32];
							sprintf(debug_txtmem, "m1(%.4f) m2(%.4f) oth(%d)",
							((float)((char*)SYS_GetArena1Hi()-(char*)SYS_GetArena1Lo()))/0x100000,
							((float)((char*)SYS_GetArena2Hi()-(char*)SYS_GetArena2Lo()))/0x100000, debug_space);
							audiobarNowPlaying[0]->SetText(debug_txtmem);
	*/
	if(embedded_pic)
		thumbLoad = true;
	
	// Update art after 8 secs
	if(artTimer == 0)
		artTimer = gettime();
	//if((isTunein || isYggdrasil || isAnisonFM || isCVGM) && diff_sec(artTimer, gettime()) > (u32) 8) {
	if(diff_sec(artTimer, gettime()) > (u32) 8) {
		//BROWSERENTRY *loadIndex = thumbIndex;
		//streamtitle_changed = 1;
		if(isTunein || isYggdrasil || isAnisonFM || isCVGM) {
			isUpdateArt = true;
			//artTimer = 0;
		//} else if(browser.selIndex->icon == ICON_PLAY && browser.selIndex->image != NULL) {
		} else if(browser.selIndex && browser.selIndex->file && strstr(browser.selIndex->file, loadedFile) != NULL && browser.selIndex->image != NULL) {
			//streamtitle_changed = 1;
			//++thishow;
			//printf("how many: %d", thishow);
			
			if(WiiSettings.artwork && streamname[0] == 0x59 && streamname[1] == 0x67) // Yg
						isYggdrasil = true;
					else
						isYggdrasil = false;
					if(WiiSettings.artwork && browser.selIndex->tunein != NULL)
						isTunein = true;
					else
						isTunein = false;
					if(WiiSettings.artwork && streamname[0] == 0x41 && streamname[1] == 0x4E) // AN
						isAnisonFM = true;
					else
						isAnisonFM = false;
					if(WiiSettings.artwork && streamname[0] == 0x43 && streamname[1] == 0x56) // CV
						isCVGM = true;
					else
						isCVGM = false;
					
					// Starting point
					if(isTunein || isAnisonFM || isYggdrasil || isCVGM) {
					//	isUpdateArt = true;
					//	update_art = true;
						if(artSettingsChanged || (isYggdrasil && yggNoUpdate)) // for transactionid
							isUpdateArt = true;
						else
							update_art = true;
						artSettingsChanged = false;
					}
		}
		//if(wiitls_is_http_url(loadedFile)) //use to limit
		artTimer = 0;
	}

	// Tim's build: Pandora sends the song details with the song
	{
		static PandoraSong ps; // static: only the GUI thread runs this
		if(PandoraSongInfo(loadedFile, &ps))
		{
			nowPlayingSet = true;
			audiobarNowPlaying[1]->SetText(ps.title);
			audiobarNowPlaying[2]->SetText(ps.artist);
			static char line[200];
			snprintf(line, sizeof(line), "%s%s%s", ps.album, ps.album[0] && ps.rating ? "  -  " : "",
				ps.rating ? "Thumbs up" : "");
			audiobarNowPlaying[3]->SetText(line[0] ? line : NULL);
			return;
		}
	}

	// display ICY data
	if(total <= 0.01)
	{
		if(wiitls_is_http_url(loadedFile))
		{
			if(streamtitle_changed)
			{
				//ShowAreaInfo(MEM2_OTHER);
				//ShowAreaInfo(MEM2_GUI);
				//char debug_txtmem[32];
				//sprintf(debug_txtmem, "%d", debug_space);
				//audiobarNowPlaying[0]->SetText(debug_txtmem);

				if(streamtitle[0] != 0)
				{
					artTimer = 0;
					// Avoid showing art on other (not playing) entries.
					if(browser.selIndex && browser.selIndex->file && strstr(browser.selIndex->file, loadedFile) != NULL && browser.selIndex->image != NULL) {
					
					if(WiiSettings.artwork && streamname[0] == 0x59 && streamname[1] == 0x67) // Yg
						isYggdrasil = true;
					else
						isYggdrasil = false;
					if(WiiSettings.artwork && browser.selIndex->tunein != NULL)
						isTunein = true;
					else
						isTunein = false;
					if(WiiSettings.artwork && streamname[0] == 0x41 && streamname[1] == 0x4E) // AN
						isAnisonFM = true;
					else
						isAnisonFM = false;
					if(WiiSettings.artwork && streamname[0] == 0x43 && streamname[1] == 0x56) // CV
						isCVGM = true;
					else
						isCVGM = false;
					
					// Starting point
					if(isTunein || isAnisonFM || isYggdrasil || isCVGM)
						isUpdateArt = true;
					}
					
					char *dash = strchr(streamtitle,'-');  
					if(dash != NULL)
					{
						char artist[128];
						snprintf(artist, dash-streamtitle+1, "%s", streamtitle);
						audiobarNowPlaying[1]->SetText(artist);
						++dash;
						while(dash[0] == ' ') ++dash;
						if(strlen(dash) == 0) dash = NULL;
						audiobarNowPlaying[2]->SetText(dash);
					}
					else
					{
						audiobarNowPlaying[1]->SetText(streamtitle);
						audiobarNowPlaying[2]->SetText(NULL);
					}
				}
				else
				{
					audiobarNowPlaying[1]->SetText("Internet Stream");
					audiobarNowPlaying[2]->SetText(NULL);
				}
				streamtitle_changed = 0;
			}
			if(streamname_changed)
			{
				if(streamname[0] != 0)
					audiobarNowPlaying[3]->SetText(streamname);
				else
					audiobarNowPlaying[3]->SetText(NULL);
				
				streamname_changed = 0;
			}
		}
		return;
	}

	if(!nowPlayingSet && total > 0)
	{
		nowPlayingSet = true;
		char *title = NULL;
		char *artist = NULL;
		char *album = NULL;
		char *year = NULL;
		int i;

		audiobarNowPlaying[2]->SetText(NULL);
		audiobarNowPlaying[3]->SetText(NULL);

		title=wiiGetMetaTitle();
		if(title != NULL)
		{
			for(i=strlen(title)-1; i >= 0; i--)	if(title[i] == ' ') title[i] = '\0'; else break;

			if(strlen(title) > 0)
				audiobarNowPlaying[1]->SetText(title);
			
			/*if(strlen(title) > 0)
				adjustSS = strlen(title);
			else
				adjustSS = 0;*/
		}
		if(!title || title[0] == 0)
		{
			char tmp[MAXJOLIET+1];
			char *start = strrchr(loadedFile,'/');
			if(start != NULL) // start up starting part of path
				strcpy(tmp, &start[1]);
			else
				strcpy(tmp, loadedFile);
			StripExt(tmp);
			audiobarNowPlaying[1]->SetText(tmp);
		}

		artist = wiiGetMetaArtist();
		if(artist != NULL)
		{
			for(i=strlen(artist)-1; i >= 0; i--) if(artist[i] == ' ') artist[i] = '\0'; else break;
			
			if(strlen(artist) > 0)
				audiobarNowPlaying[2]->SetText(artist);
			
			//show mem
		/*	char debug_txtmem[64] = {0};
			sprintf(debug_txtmem, "m1(%.4f) m2(%.4f)",
			((float)((char*)SYS_GetArena1Hi()-(char*)SYS_GetArena1Lo()))/0x100000,
			((float)((char*)SYS_GetArena2Hi()-(char*)SYS_GetArena2Lo()))/0x100000);
			audiobarNowPlaying[2]->SetText(debug_txtmem); */
		}

		album = wiiGetMetaAlbum();
		if(album != NULL)
		{
			for(i=strlen(album)-1; i >= 0; i--) if(album[i] == ' ') album[i] = '\0'; else break;
		}

		year = wiiGetMetaYear();
		if(year != NULL)
		{
			for(i=strlen(year)-1; i >= 0; i--) if(year[i] == ' ') year[i] = '\0'; else break;
		}

		if(album && strlen(album) > 0 && year && strlen(year) > 0)
		{
			char *txt=(char*)mem2_malloc(sizeof(char)*1024, MEM2_GUI);

			if(txt)
			{
				sprintf(txt, "%s (%s)", album, year);
				audiobarNowPlaying[3]->SetText(txt);
				mem2_free(txt, MEM2_GUI);
			}
		}
		else if(album && strlen(album) > 0)
		{
			audiobarNowPlaying[3]->SetText(album);
		}
		else if(year && strlen(year) > 0)
		{
			audiobarNowPlaying[3]->SetText(year);
		}

		if(year) free(year);
		if(album) free(album);
		if(artist) free(artist);
		if(title) free(title);
	}
}

static void SetupGui()
{	
	static bool guiSetup = false;
	
	if(guiSetup)
		return;

	// pointers

	pointerImg[0] = player1_point_png;
	pointerImg[1] = player2_point_png;
	pointerImg[2] = player3_point_png;
	pointerImg[3] = player4_point_png;
	pointerGrabImg[0] = grab_png;
	pointerGrabImg[1] = grab_png;
	pointerGrabImg[2] = grab_png;
	pointerGrabImg[3] = grab_png;
	pointer[0] = new GuiImageData(pointerImg[0]);
	pointer[1] = new GuiImageData(pointerImg[1]);
	pointer[2] = new GuiImageData(pointerImg[2]);
	pointer[3] = new GuiImageData(pointerImg[3]);

	// triggers

	trigA = new GuiTrigger;
	trigA->SetSimpleTrigger(-1, WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A, PAD_BUTTON_A, CTR_BUTTON_A);

	trigHeldA = new GuiTrigger;
	trigHeldA->SetHeldTrigger(-1, WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A, PAD_BUTTON_A, CTR_BUTTON_A);

	trigB = new GuiTrigger;
	trigB->SetButtonOnlyTrigger(-1, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, CTR_BUTTON_B);
	
	trigLeft = new GuiTrigger;
	trigLeft->SetButtonOnlyTrigger(-1, WPAD_BUTTON_LEFT | WPAD_CLASSIC_BUTTON_LEFT, PAD_BUTTON_LEFT, CTR_BUTTON_LEFT);
		
	trigRight = new GuiTrigger;
	trigRight->SetButtonOnlyTrigger(-1, WPAD_BUTTON_RIGHT | WPAD_CLASSIC_BUTTON_RIGHT, PAD_BUTTON_RIGHT, CTR_BUTTON_RIGHT);
	
	trigUp = new GuiTrigger;
	trigUp->SetButtonOnlyTrigger(-1, WPAD_BUTTON_UP | WPAD_CLASSIC_BUTTON_UP, PAD_BUTTON_UP, CTR_BUTTON_UP);

	trigDown = new GuiTrigger;
	trigDown->SetButtonOnlyTrigger(-1, WPAD_BUTTON_DOWN | WPAD_CLASSIC_BUTTON_DOWN, PAD_BUTTON_DOWN, CTR_BUTTON_DOWN);

	trigPlus = new GuiTrigger;
	trigPlus->SetButtonOnlyTrigger(-1, WPAD_BUTTON_PLUS | WPAD_CLASSIC_BUTTON_PLUS, PAD_BUTTON_Y, CTR_BUTTON_Y);

	trigMinus = new GuiTrigger;
	trigMinus->SetButtonOnlyTrigger(-1, WPAD_BUTTON_MINUS | WPAD_CLASSIC_BUTTON_MINUS, PAD_BUTTON_X, CTR_BUTTON_X);

	// images
	static const u8 *const throbberPng[16] = { throbber_png, throbber_1_png, throbber_2_png, throbber_3_png,
		throbber_4_png, throbber_5_png, throbber_6_png, throbber_7_png, throbber_8_png, throbber_9_png,
		throbber_10_png, throbber_11_png, throbber_12_png, throbber_13_png, throbber_14_png, throbber_15_png };
	for(int i = 0; i < 16; i++)
		throbber[i] = new GuiImageData(throbberPng[i]);
	progressLeft = new GuiImageData(progressbar_left_png);
	progressMid = new GuiImageData(progressbar_mid_png);
	progressRight = new GuiImageData(progressbar_right_png);
	progressEmpty = new GuiImageData(progressbar_empty_png);
	progressShortEmpty = new GuiImageData(progressbar_short_empty_png);
	progressLongEmpty = new GuiImageData(progressbar_long_empty_png);
	progressLine = new GuiImageData(progressbar_line_png);
	volumeTop = new GuiImageData(volume_top_png);
	volumeMid = new GuiImageData(volume_mid_png);
	volumeBottom = new GuiImageData(volume_bottom_png);
	volumeEmpty = new GuiImageData(volume_empty_png);
	volumeLine = new GuiImageData(volume_line_png);
	
	bg = new GuiImageData(bg_jpg, GX_TF_RGBA8);
	bg->SetImage(bg_jpg, bg_jpg_size);
	
	// When using 854x screenwidth, this becomes garbled.
	disabled = new GuiImage(768,screenheight,(GXColor){0, 0, 0, 100});
	if(screenwidth > 640)
		disabled->SetScaleX(1.112f);
	actionbarLeft = new GuiImageData(actionbar_left_png);	
	actionbarMid = new GuiImageData(actionbar_mid_png);
	actionbarRight = new GuiImageData(actionbar_right_png);
	actionbarBackward = new GuiImageData(actionbar_backward_png);
	actionbarPause = new GuiImageData(actionbar_pause_png);
	actionbarPlay = new GuiImageData(actionbar_play_png);
	actionbarPauseW = new GuiImageData(actionbar_pause_w_png);
	actionbarPlayW = new GuiImageData(actionbar_play_w_png);
	actionbarForward = new GuiImageData(actionbar_forward_png);
	actionbarRotate = new  GuiImageData(actionbar_continuous_png);
	actionbarSingle = new GuiImageData(actionbar_single_png);
	actionbarContinuous = new GuiImageData(actionbar_continuous_png);
	actionbarShuffle = new GuiImageData(actionbar_shuffle_png);
	actionbarLoop = new GuiImageData(actionbar_loop_png);	
	actionbarClose = new GuiImageData(actionbar_close_png);
	actionbarPlaylist = new GuiImageData(actionbar_playlist_png);
	actionbarVolume = new GuiImageData(actionbar_volume_png);
	actionbarThrough = new GuiImageData(actionbar_through_png);

	// video bar

	videobarLeftImg = new GuiImage(actionbarLeft);
	videobarMidImg = new GuiImage(actionbarMid);
	videobarMidImg->SetPosition(40, 0);
	videobarMidImg->SetTile(24); // 20x24 = 480
	videobarRightImg = new GuiImage(actionbarRight);
	videobarRightImg->SetPosition(520, 0);

	videobarProgressImg = new GuiImage(progressLongEmpty);
	videobarProgressLeftImg = new GuiImage(progressLeft);
	videobarProgressLeftImg->SetPosition(0, 60);
	videobarProgressLeftImg->SetVisible(false);
	videobarProgressMidImg = new GuiImage(progressMid);
	videobarProgressMidImg->SetPosition(8, 60);
	videobarProgressMidImg->SetTile(0);
	videobarProgressLineImg = new GuiImage(progressLine);
	videobarProgressLineImg->SetPosition(8, 60);
	videobarProgressRightImg = new GuiImage(progressRight);
	videobarProgressRightImg->SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	videobarProgressRightImg->SetPosition(0, 60);
	videobarProgressRightImg->SetVisible(false);
	videobarVolumeImg = new GuiImage(actionbarVolume);
	videobarVolumeImg->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	videobarBackwardImg = new GuiImage(actionbarBackward);
	videobarBackwardImg->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	videobarPauseImg = new GuiImage(actionbarPause);
	videobarPauseImg->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	videobarForwardImg = new GuiImage(actionbarForward);
	videobarForwardImg->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	
	videobarVolumeLevelImg = new GuiImage(volumeEmpty);
	videobarVolumeLevelImg->SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	videobarVolumeLevelTopImg = new GuiImage(volumeTop);
	videobarVolumeLevelTopImg->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	videobarVolumeLevelTopImg->SetPosition(20, -220);
	videobarVolumeLevelTopImg->SetVisible(false);
	videobarVolumeLevelMidImg = new GuiImage(volumeMid);
	videobarVolumeLevelMidImg->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	videobarVolumeLevelMidImg->SetTileVertical(0);
	videobarVolumeLevelLineImg = new GuiImage(volumeLine);
	videobarVolumeLevelLineImg->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	videobarVolumeLevelLineImg->SetPosition(20, 0);
	videobarVolumeLevelLineImg->SetVisible(false);
	videobarVolumeLevelBottomImg = new GuiImage(volumeBottom);
	videobarVolumeLevelBottomImg->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	videobarVolumeLevelBottomImg->SetPosition(20, -90);
	videobarVolumeLevelBottomImg->SetVisible(false);
	
	videobarVolumeTip = new GuiTooltip("Volume");
	videobarBackwardTip = new GuiTooltip("Skip Backward");
	videobarPauseTip = new GuiTooltip("Pause");
	videobarForwardTip = new GuiTooltip("Skip Forward");
	
	videobarProgressBtn = new GuiButton(videobarProgressImg->GetWidth(), videobarProgressImg->GetHeight());
	videobarProgressBtn->SetImage(videobarProgressImg);
	videobarProgressBtn->SetPosition(0, 60);
	videobarProgressBtn->SetTrigger(trigA);
	videobarProgressBtn->SetSelectable(false);
	videobarProgressBtn->SetUpdateCallback(VideoProgressCallback);
	
	videobarVolumeLevelBtn = new GuiButton(videobarVolumeLevelImg->GetWidth(), videobarVolumeLevelImg->GetHeight());
	videobarVolumeLevelBtn->SetImage(videobarVolumeLevelImg);
	videobarVolumeLevelBtn->SetPosition(20, -90);
	videobarVolumeLevelBtn->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	videobarVolumeLevelBtn->SetTrigger(trigA);
	videobarVolumeLevelBtn->SetSelectable(false);
	videobarVolumeLevelBtn->SetVisible(false);
	videobarVolumeLevelBtn->SetState(STATE_DISABLED);
	videobarVolumeLevelBtn->SetUpdateCallback(VideoVolumeLevelCallback);

	videobarVolumeBtn = new GuiButton(40, 40);
	videobarVolumeBtn->SetPosition(10, 4);
	videobarVolumeBtn->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	videobarVolumeBtn->SetImage(videobarVolumeImg);
	//videobarVolumeBtn->SetTooltip(videobarVolumeTip);
	videobarVolumeBtn->SetTrigger(trigA);
	videobarVolumeBtn->SetSelectable(false);
	videobarVolumeBtn->SetUpdateCallback(VideoVolumeCallback);
	videobarVolumeBtn->SetEffectGrow();

	videobarBackwardBtn = new GuiButton(40, 40);
	videobarBackwardBtn->SetPosition(-60, 4);
	videobarBackwardBtn->SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	videobarBackwardBtn->SetImage(videobarBackwardImg);
	//videobarBackwardBtn->SetTooltip(videobarBackwardTip);
	videobarBackwardBtn->SetTrigger(trigA);
	videobarBackwardBtn->SetSelectable(false);
	videobarBackwardBtn->SetUpdateCallback(VideoBackwardCallback);
	videobarBackwardBtn->SetEffectGrow();

	videobarPauseBtn = new GuiButton(40, 40);
	videobarPauseBtn->SetPosition(0, 4);
	videobarPauseBtn->SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	videobarPauseBtn->SetImage(videobarPauseImg);
	//videobarPauseBtn->SetTooltip(videobarPauseTip);
	videobarPauseBtn->SetTrigger(trigA);
	videobarPauseBtn->SetSelectable(false);
	videobarPauseBtn->SetUpdateCallback(VideoPauseCallback);
	videobarPauseBtn->SetEffectGrow();
	
	videobarForwardBtn = new GuiButton(40, 40);
	videobarForwardBtn->SetPosition(60, 4);
	videobarForwardBtn->SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	videobarForwardBtn->SetImage(videobarForwardImg);
	//videobarForwardBtn->SetTooltip(videobarForwardTip);
	videobarForwardBtn->SetTrigger(trigA);
	videobarForwardBtn->SetSelectable(false);
	videobarForwardBtn->SetUpdateCallback(VideoForwardCallback);
	videobarForwardBtn->SetEffectGrow();
	
	videobarTime = new GuiText(NULL, 16, UI_TEXT);
	videobarTime->SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	videobarTime->SetPosition(-20, 14);
	
	videobarDropped = new GuiText(NULL, 16, UI_TEXT);
	videobarDropped->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	videobarDropped->SetPosition(50, 12);
	
	videobarMemory = new GuiText(NULL, 14, UI_TEXT);
	videobarMemory->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	videobarMemory->SetPosition(50, 0);
	
	videobarFPS = new GuiText(NULL, 14, UI_TEXT);
	videobarFPS->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	videobarFPS->SetPosition(50, 28);

	videobar = new GuiWindow(560, 80);

	videobar->Append(videobarLeftImg);
	videobar->Append(videobarMidImg);
	videobar->Append(videobarRightImg);
	videobar->Append(videobarProgressBtn);
	videobar->Append(videobarProgressLeftImg);
	videobar->Append(videobarProgressMidImg);
	videobar->Append(videobarProgressLineImg);
	videobar->Append(videobarProgressRightImg);
	videobar->Append(videobarVolumeBtn);
	videobar->Append(videobarVolumeLevelBtn);
	videobar->Append(videobarVolumeLevelTopImg);
	videobar->Append(videobarVolumeLevelMidImg);
	videobar->Append(videobarVolumeLevelLineImg);
	videobar->Append(videobarVolumeLevelBottomImg);
	videobar->Append(videobarBackwardBtn);
	videobar->Append(videobarPauseBtn);
	videobar->Append(videobarForwardBtn);
	videobar->Append(videobarTime);
	videobar->Append(videobarDropped);
	videobar->Append(videobarMemory);
	videobar->Append(videobarFPS);

	videobar->SetAlignment(ALIGN_CENTRE, ALIGN_BOTTOM);
	videobar->SetPosition(0, -30);
	
	// audio bar (tim27 layout): the song's progress line across the grey bar, and under it
	// a row of round buttons. It is as wide as the page content; x is from the left margin.
	// The volume button is not part of it: that one is in bottomBar, on every screen.
	{
	int cw = UI_CONTENT_W;
	int row = UI_CTRL_Y - (screenheight - UI_BAR_TALL_H) - 4; // top of a 52 px button picture

	uiRound = new GuiImageData(round_png);
	uiRoundOver = new GuiImageData(round_over_png);
	uiRoundPrimary = new GuiImageData(round_primary_png);
	uiPillB = new GuiImageData(pill_b_png);
	uiPillBOver = new GuiImageData(pill_b_over_png);
	uiPillHome = new GuiImageData(pill_home_png);
	uiPillHomeOver = new GuiImageData(pill_home_over_png);
	uiPillOne = new GuiImageData(pill_one_png);
	uiPillOneOver = new GuiImageData(pill_one_over_png);
	uiPillPlusS = new GuiImageData(pill_plus_s_png);
	uiPillPlusSOver = new GuiImageData(pill_plus_s_over_png);
	uiPillMinusS = new GuiImageData(pill_minus_s_png);
	uiPillMinusSOver = new GuiImageData(pill_minus_s_over_png);
	uiPillPlain = new GuiImageData(pill_plain_png);
	uiPillPlainOver = new GuiImageData(pill_plain_over_png);
	uiPillPlainS = new GuiImageData(pill_plain_s_png);
	uiPillPlainSOver = new GuiImageData(pill_plain_s_over_png);

	GuiImageData *progressTrack = new GuiImageData(screenwidth > 640 ? progress_track_wide_png : progress_track_std_png);
	progressTrackData = progressTrack;
	audioProgressW = progressTrack->GetWidth();
	audioProgressX = (cw - audioProgressW)/2;
	audioProgressTiles = (audioProgressW - 16)/4;

	audiobarProgressImg = new GuiImage(progressTrack);
	audiobarProgressLeftImg = new GuiImage(progressLeft);
	audiobarProgressLeftImg->SetPosition(audioProgressX, 10);
	audiobarProgressLeftImg->SetVisible(false);
	audiobarProgressMidImg = new GuiImage(progressMid);
	audiobarProgressMidImg->SetPosition(audioProgressX+8, 10);
	audiobarProgressMidImg->SetTile(0);
	audiobarProgressLineImg = new GuiImage(progressLine);
	audiobarProgressLineImg->SetPosition(audioProgressX+12, 10);
	audiobarProgressLineImg->SetVisible(false);
	audiobarProgressRightImg = new GuiImage(progressRight);
	audiobarProgressRightImg->SetPosition(audioProgressX+audioProgressW-8, 10);
	audiobarProgressRightImg->SetVisible(false);

	audiobarTimeDone = new GuiText(NULL, 14, UI_TEXT);
	audiobarTimeDone->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	audiobarTimeDone->SetPosition(0, 9);
	audiobarTimeTotal = new GuiText(NULL, 14, UI_TEXT);
	audiobarTimeTotal->SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	audiobarTimeTotal->SetPosition(0, 9);

	audiobarPlaylistImg = new GuiImage(actionbarPlaylist);
	audiobarPlaylistImg->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	audiobarBackwardImg = new GuiImage(actionbarBackward);
	audiobarBackwardImg->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	audiobarPauseImg = new GuiImage(actionbarPlayW);
	audiobarPauseImg->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	audiobarForwardImg = new GuiImage(actionbarForward);
	audiobarForwardImg->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);
	audiobarModeImg = new GuiImage;
	audiobarModeImg->SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	audiobarModeImg->SetPosition(10, 0);
	audiobarVolumeImg = new GuiImage(actionbarVolume);
	audiobarVolumeImg->SetAlignment(ALIGN_CENTRE, ALIGN_MIDDLE);

	// volume slider: opens above the volume button (positions are from the bottom of the screen)
	audiobarVolumeLevelImg = new GuiImage(volumeEmpty);
	audiobarVolumeLevelImg->SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	audiobarVolumeLevelTopImg = new GuiImage(volumeTop);
	audiobarVolumeLevelTopImg->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	audiobarVolumeLevelTopImg->SetPosition(VOL_X, VOL_Y-130);
	audiobarVolumeLevelTopImg->SetVisible(false);
	audiobarVolumeLevelMidImg = new GuiImage(volumeMid);
	audiobarVolumeLevelMidImg->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	audiobarVolumeLevelMidImg->SetTileVertical(0);
	audiobarVolumeLevelLineImg = new GuiImage(volumeLine);
	audiobarVolumeLevelLineImg->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	audiobarVolumeLevelLineImg->SetPosition(VOL_X, 0);
	audiobarVolumeLevelLineImg->SetVisible(false);
	audiobarVolumeLevelBottomImg = new GuiImage(volumeBottom);
	audiobarVolumeLevelBottomImg->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	audiobarVolumeLevelBottomImg->SetPosition(VOL_X, VOL_Y);
	audiobarVolumeLevelBottomImg->SetVisible(false);

	audiobarPlaylistTip = new GuiTooltip("Queue");
	audiobarBackwardTip = new GuiTooltip("Restart");
	audiobarPauseTip = new GuiTooltip("Play");
	audiobarForwardTip = new GuiTooltip("Next");
	audiobarModeTip = new GuiTooltip("Single Play");
	audiobarVolumeTip = new GuiTooltip("Volume");
	audiobarPlaylistTip->SetPosition(0, -26);
	audiobarBackwardTip->SetPosition(0, -26);
	audiobarPauseTip->SetPosition(0, -26);
	audiobarForwardTip->SetPosition(0, -26);
	audiobarModeTip->SetPosition(0, -26);
	audiobarVolumeTip->SetPosition(0, -26);

	audiobarModeTxt = new GuiText(NULL, 15, UI_TEXT);
	audiobarModeTxt->SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	audiobarModeTxt->SetPosition(46, 0);
	audiobarModeTxt->SetMaxWidth(92);

	UpdateAudiobarModeBtn();

	audiobarProgressBtn = new GuiButton(audiobarProgressImg->GetWidth(), audiobarProgressImg->GetHeight());
	audiobarProgressBtn->SetImage(audiobarProgressImg);
	audiobarProgressBtn->SetPosition(audioProgressX, 10);
	audiobarProgressBtn->SetTrigger(trigA);
	audiobarProgressBtn->SetSelectable(false);
	audiobarProgressBtn->SetState(STATE_DISABLED);
	audiobarProgressBtn->SetAlpha(128);
	audiobarProgressBtn->SetUpdateCallback(AudioProgressCallback);

	// round buttons: a 44 px circle in a 52 px picture (room for the focus ring)
	audiobarBackwardBtn = new GuiButton(52, 52);
	audiobarBackwardBtn->SetPosition(52-4, row);
	audiobarBackwardBtn->SetImage(new GuiImage(uiRound));
	audiobarBackwardBtn->SetImageOver(new GuiImage(uiRoundOver));
	audiobarBackwardBtn->SetIcon(audiobarBackwardImg);
	audiobarBackwardBtn->SetTooltip(audiobarBackwardTip);
	audiobarBackwardBtn->SetTrigger(trigA);
	audiobarBackwardBtn->SetState(STATE_DISABLED);
	audiobarBackwardBtn->SetAlpha(128);

	audiobarPauseBtn = new GuiButton(52, 52);
	audiobarPauseBtn->SetPosition(104-4, row);
	audiobarPauseBtn->SetImage(pauseBtnImg = new GuiImage(uiRoundPrimary));
	audiobarPauseBtn->SetImageOver(pauseBtnOver = new GuiImage(uiRoundOver));
	audiobarPauseBtn->SetIcon(audiobarPauseImg);
	audiobarPauseBtn->SetTooltip(audiobarPauseTip);
	audiobarPauseBtn->SetTrigger(trigA);
	audiobarPauseBtn->SetState(STATE_DISABLED);
	audiobarPauseBtn->SetAlpha(128);

	audiobarForwardBtn = new GuiButton(52, 52);
	audiobarForwardBtn->SetPosition(156-4, row);
	audiobarForwardBtn->SetImage(forwardBtnImg = new GuiImage(uiRound));
	audiobarForwardBtn->SetImageOver(forwardBtnOver = new GuiImage(uiRoundOver));
	audiobarForwardBtn->SetIcon(audiobarForwardImg);
	audiobarForwardBtn->SetTooltip(audiobarForwardTip);
	audiobarForwardBtn->SetTrigger(trigA);
	audiobarForwardBtn->SetState(STATE_DISABLED);
	audiobarForwardBtn->SetAlpha(128);

	// play order: a pill with the picture and the name of the order
	audiobarModeBtn = new GuiButton(uiPillPlain->GetWidth(), uiPillPlain->GetHeight());
	audiobarModeBtn->SetPosition(208-4, row);
	audiobarModeBtn->SetImage(new GuiImage(uiPillPlain));
	audiobarModeBtn->SetImageOver(new GuiImage(uiPillPlainOver));
	audiobarModeBtn->SetIcon(audiobarModeImg);
	audiobarModeBtn->SetLabel(audiobarModeTxt);
	audiobarModeBtn->SetTrigger(trigA);

	audiobarPlaylistBtn = new GuiButton(52, 52);
	audiobarPlaylistBtn->SetPosition(356-4, row);
	audiobarPlaylistBtn->SetImage(new GuiImage(uiRound));
	audiobarPlaylistBtn->SetImageOver(new GuiImage(uiRoundOver));
	audiobarPlaylistBtn->SetIcon(audiobarPlaylistImg);
	audiobarPlaylistBtn->SetTooltip(audiobarPlaylistTip);
	audiobarPlaylistBtn->SetTrigger(trigA);

	// "1 Screensaver" at the right end (wide screens: there is no room for it on 4:3)
	audiobarSaverTxt = new GuiText("Screensaver", 15, UI_TEXT);
	audiobarSaverTxt->SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	audiobarSaverTxt->SetPosition(44, 0);
	audiobarSaverTxt->SetMaxWidth(92);
	audiobarSaverBtn = new GuiButton(uiPillOne->GetWidth(), uiPillOne->GetHeight());
	audiobarSaverBtn->SetPosition(cw-140-4, row);
	audiobarSaverBtn->SetImage(saverBtnImg = new GuiImage(uiPillOne));
	audiobarSaverBtn->SetImageOver(saverBtnOver = new GuiImage(uiPillOneOver));
	audiobarSaverBtn->SetLabel(audiobarSaverTxt);
	audiobarSaverBtn->SetTrigger(trigA);
	audiobarSaverBtn->SetSelectable(false);
	audiobarSaverBtn->SetUpdateCallback(AudioSaverCallback);
	if(screenwidth <= 640)
	{
		audiobarSaverBtn->SetVisible(false);
		audiobarSaverBtn->SetState(STATE_DISABLED);
	}

	audiobarVolumeLevelBtn = new GuiButton(audiobarVolumeLevelImg->GetWidth(), audiobarVolumeLevelImg->GetHeight());
	audiobarVolumeLevelBtn->SetImage(audiobarVolumeLevelImg);
	audiobarVolumeLevelBtn->SetPosition(VOL_X, VOL_Y);
	audiobarVolumeLevelBtn->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	audiobarVolumeLevelBtn->SetTrigger(trigA);
	audiobarVolumeLevelBtn->SetSelectable(false);
	audiobarVolumeLevelBtn->SetVisible(false);
	audiobarVolumeLevelBtn->SetState(STATE_DISABLED);
	audiobarVolumeLevelBtn->SetUpdateCallback(AudioVolumeLevelCallback);

	// the volume button: far left of the grey bar, the same place on every screen
	volBtnBg = new GuiImage(uiRound);
	volBtnBgOver = new GuiImage(uiRoundOver);
	audiobarVolumeBtn = new GuiButton(52, 52);
	audiobarVolumeBtn->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	audiobarVolumeBtn->SetPosition(UI_MARGIN-4, row);
	audiobarVolumeBtn->SetImage(volBtnBg);
	audiobarVolumeBtn->SetImageOver(volBtnBgOver);
	audiobarVolumeBtn->SetIcon(audiobarVolumeImg);
	audiobarVolumeBtn->SetTooltip(audiobarVolumeTip);
	audiobarVolumeBtn->SetTrigger(trigA);
	audiobarVolumeBtn->SetSelectable(false);
	audiobarVolumeBtn->SetUpdateCallback(AudioVolumeCallback);

	// what is playing: under the cover, to the right of the list
	audiobarNowPlaying[0] = new GuiText("now playing", 14, UI_TEXT_SOFT);
	audiobarNowPlaying[0]->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	audiobarNowPlaying[0]->SetPosition(0, 0);
	
	for(int i=1; i < 4; i++)
	{
		audiobarNowPlaying[i] = new GuiText(NULL, 16, i == 1 ? UI_TEXT : UI_TEXT_SOFT);
		audiobarNowPlaying[i]->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
		audiobarNowPlaying[i]->SetPosition(0, 20*i-2);
		audiobarNowPlaying[i]->SetMaxWidth(UI_COVER);
	}

	audiobarNowPlayingBtn = new GuiButton(UI_COVER, 84);
	audiobarNowPlayingBtn->SetPosition(NOWPLAYING_X, NOWPLAYING_Y);
	audiobarNowPlayingBtn->SetLabel(audiobarNowPlaying[0], 0);
	audiobarNowPlayingBtn->SetLabel(audiobarNowPlaying[1], 1);
	audiobarNowPlayingBtn->SetLabel(audiobarNowPlaying[2], 2);
	audiobarNowPlayingBtn->SetLabel(audiobarNowPlaying[3], 3);
	audiobarNowPlayingBtn->SetSelectable(false);
	audiobarNowPlayingBtn->SetClickable(false);
	audiobarNowPlayingBtn->SetUpdateCallback(AudioNowPlayingCallback);
	audiobarNowPlayingBtn->SetVisible(false);

	audiobar2 = new GuiWindow(cw, UI_BAR_TALL_H);
	audiobar2->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	audiobar2->SetPosition(UI_MARGIN, 0);

	audiobar2->Append(audiobarProgressBtn);
	audiobar2->Append(audiobarProgressLeftImg);
	audiobar2->Append(audiobarProgressMidImg);
	audiobar2->Append(audiobarProgressLineImg);
	audiobar2->Append(audiobarProgressRightImg);
	audiobar2->Append(audiobarTimeDone);
	audiobar2->Append(audiobarTimeTotal);
	audiobar2->Append(audiobarBackwardBtn);
	audiobar2->Append(audiobarPauseBtn);
	audiobar2->Append(audiobarForwardBtn);
	audiobar2->Append(audiobarModeBtn);
	audiobar2->Append(audiobarPlaylistBtn);
	audiobar2->Append(audiobarSaverBtn);

	audiobar = new GuiWindow(screenwidth, UI_BAR_TALL_H);
	audiobar->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	audiobar->SetPosition(0, 0);
	audiobar->Append(audiobar2);

	audiobar->Append(audiobarNowPlayingBtn);
	}

	statusText = new GuiText(NULL, 24, UI_TEXT_ON_DARK); // drawn over the video
	statusText->SetVisible(false);

	noThumb = new GuiImage;
	noThumb->SetVisible(false);
	thumbImg = noThumb;

	// setup menu window
	menuWindow = new GuiWindow(screenwidth, screenheight);

	videoImg = new GuiImage();
	videoImg->SetImage(videoScreenshot, vmode->fbWidth, vmode->viHeight);
	videoImg->SetScaleX(GridLayoutW()/vmode->fbWidth); // the paused picture, stretched to the width of the screen
	videoImg->SetVisible(false);
	menuWindow->Append(videoImg);

	bgImg = new GuiImage(bg);
	bgImg->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	if(screenwidth > 640)
		bgImg->SetScaleX(1.112f);
	bgImg->SetAlpha(255); // was 200 over black, which would turn the light background grey
	
	//for dolphin
	//sprintf(curTheme, "%s", "red");

	//For arg themes
	ChangeTheme();

	menuWindow->Append(bgImg);

	// ---- grey bar along the bottom with the volume control at its left end: every screen
	bottomBar = new GuiWindow(screenwidth, UI_BAR_TALL_H);
	bottomBar->SetFocus(-1); // never takes the focus: that belongs to the list (d-pad)
	bottomBar->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	barImg = new GuiImage(new GuiImageData(bar_png));
	barImg->SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	SetBarTall(false);
	volPanelImg = new GuiImage(new GuiImageData(vol_panel_png));
	volPanelImg->SetAlignment(ALIGN_LEFT, ALIGN_BOTTOM);
	volPanelImg->SetPosition(UI_MARGIN-2, -64);
	volPanelImg->SetVisible(false);
	bottomBar->Append(barImg);
	bottomBar->Append(audiobarVolumeBtn);
	bottomBar->Append(volPanelImg);
	bottomBar->Append(audiobarVolumeLevelBtn);
	bottomBar->Append(audiobarVolumeLevelTopImg);
	bottomBar->Append(audiobarVolumeLevelMidImg);
	bottomBar->Append(audiobarVolumeLevelLineImg);
	bottomBar->Append(audiobarVolumeLevelBottomImg);
	menuWindow->Append(bottomBar);

	// ---- top bar: title (right of each screen's own Back button) and the section tabs
	topBar = new GuiWindow(screenwidth, 64);
	topBar->SetFocus(-1); // as above

	topTitle = new GuiText(NULL, 21, UI_TEXT);
	topTitle->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	topTitle->SetPosition(UI_TITLE_X, UI_TOP_Y+9);
	topTitle->SetMaxWidth(UI_TITLE_W);
	topPath = new GuiText(NULL, 14, UI_TEXT_SOFT);
	topPath->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	topPath->SetPosition(UI_TITLE_X, UI_TOP_Y+26);
	topPath->SetMaxWidth(UI_TITLE_W);
	GuiButton *topTitleBtn = new GuiButton(0, 0); // carries the two lines; never clicked
	topTitleBtn->SetLabel(topTitle, 0);
	topTitleBtn->SetLabel(topPath, 1);
	topTitleBtn->SetSelectable(false);
	topTitleBtn->SetClickable(false);
	topTitleBtn->SetUpdateCallback(TopTitleApply);
	topBar->Append(topTitleBtn);

	{
		static const u8 *tabPng[TAB_COUNT][3] = {
			{ tab_home_png, tab_home_over_png, tab_home_on_png },
			{ tab_videos_png, tab_videos_over_png, tab_videos_on_png },
			{ tab_music_png, tab_music_over_png, tab_music_on_png },
			{ tab_pandora_png, tab_pandora_over_png, tab_pandora_on_png },
			{ tab_radio_png, tab_radio_over_png, tab_radio_on_png },
			{ tab_dvd_png, tab_dvd_over_png, tab_dvd_on_png },
			{ tab_settings_png, tab_settings_over_png, tab_settings_on_png } };
		static const char *tabName[TAB_COUNT] = { "Home", "Videos", "Music", "Pandora", "Radio", "DVD", "Settings" };
		static const UpdateCallback tabGo[TAB_COUNT] = { ChangeMenuHome, ChangeMenuVideos, ChangeMenuMusic,
			TabPandora, TabRadio, ChangeMenuDVD, ChangeMenuSettings };

		for(int i = 0; i < TAB_COUNT; i++)
		{
			tabImg[i] = new GuiImage(new GuiImageData(tabPng[i][0]));
			tabOverImg[i] = new GuiImage(new GuiImageData(tabPng[i][1]));
			tabOnImg[i] = new GuiImage(new GuiImageData(tabPng[i][2]));
			tabTip[i] = new GuiTooltip(tabName[i]);
			tabTip[i]->SetAlignment(ALIGN_RIGHT, ALIGN_TOP); // under the tab, right edges in line
			tabTip[i]->SetPosition(-4, 54);
			tabBtn[i] = new GuiButton(52, 52);
			tabBtn[i]->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
			tabBtn[i]->SetImage(tabImg[i]);
			tabBtn[i]->SetImageOver(tabOverImg[i]);
			tabBtn[i]->SetTooltip(tabTip[i]);
			tabBtn[i]->SetTrigger(trigA);
			tabBtn[i]->SetSelectable(false);
			tabBtn[i]->SetUpdateCallback(tabGo[i]);
			topBar->Append(tabBtn[i]);
		}
		// the old names, for code that still uses them
		videosBtn = tabBtn[TAB_VIDEOS];
		musicBtn = tabBtn[TAB_MUSIC];
		dvdBtn = tabBtn[TAB_DVD];
		onlineBtn = tabBtn[TAB_RADIO];
		settingsBtn = tabBtn[TAB_SETTINGS];
	}
	LayoutTabs();
	menuWindow->Append(topBar);

	// the WiiMC name: on the Home screen only (MenuHome puts it there). A on it: credits.
	logoBtnTip = new GuiTooltip ("Credits");
	logo = new GuiImageData (logo_png);
	logoBtnImg = new GuiImage (logo);
	logoBtn = new GuiButton(logo->GetWidth(), logo->GetHeight());
	logoBtn->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	logoBtn->SetPosition(UI_MARGIN, 20);
	logoBtn->SetImage(logoBtnImg);
	logoBtn->SetTrigger(trigA);
	logoBtn->SetSelectable(false);
	logoBtn->SetUpdateCallback(DisplayCredits);

	// name of the paused video, left of the Resume button in the grey bar
	nowPlaying = new GuiText(NULL, 16, UI_TEXT);
	nowPlaying->SetAlignment(ALIGN_RIGHT, ALIGN_MIDDLE);
	nowPlaying->SetPosition(-(uiPillPlainS->GetWidth()+8), 0);
	nowPlaying->SetMaxWidth(screenwidth - 2*UI_MARGIN - 52 - uiPillPlainS->GetWidth() - 24);
	nowPlaying->SetVisible(false);

	// setup MPlayer window
	mplayerWindow = new GuiWindow(screenwidth, screenheight);
	mplayerWindow->Append(videobar);
	mplayerWindow->Append(statusText);

	guiSetup = true;
}

static void StartGuiThreads()
{
	showProgress = 0;
	ResetGuiHolds();
	guiHalt = 1;
	progressThreadHalt = 1;
	screensaverThreadHalt = 1;
	creditsThreadHalt = 1;

	if(panelLock == LWP_MUTEX_NULL)
		LWP_MutexInit(&panelLock, false);
	LWP_CreateThread (&guithread, GuiThread, NULL, guistack, GSTACK, 60);
	LWP_CreateThread (&progressthread, ProgressThread, NULL, progressstack, GUITH_STACK, 60);
	LWP_CreateThread (&screensaverthread, ScreensaverThread, NULL, screensaverstack, SSTACK, 60);
	LWP_CreateThread (&creditsthread, CreditsThread, NULL, creditsstack, GUITH_STACK, 60);
}

static void StopGuiThreads()
{
	showProgress = 0;
	progressThreadHalt = 2;

	if(progressthread != LWP_THREAD_NULL)
	{
		if(LWP_ThreadIsSuspended(progressthread))
			LWP_ResumeThread (progressthread);
		
		// wait for thread to finish
		LWP_JoinThread(progressthread, NULL);
		progressthread = LWP_THREAD_NULL;
	}

	screensaverThreadHalt = 2;

	if(screensaverthread != LWP_THREAD_NULL)
	{
		while(!LWP_ThreadIsSuspended(screensaverthread))
			usleep(THREAD_SLEEP);

		LWP_ResumeThread (screensaverthread);

		// wait for thread to finish
		LWP_JoinThread(screensaverthread, NULL);
		screensaverthread = LWP_THREAD_NULL;
	}

	creditsThreadHalt = 2;

	if(creditsthread != LWP_THREAD_NULL)
	{
		while(!LWP_ThreadIsSuspended(creditsthread))
			usleep(THREAD_SLEEP);

		LWP_ResumeThread (creditsthread);

		// wait for thread to finish
		LWP_JoinThread(creditsthread, NULL);
		creditsthread = LWP_THREAD_NULL;
	}

	guiHalt = 2;

	if(guithread != LWP_THREAD_NULL)
	{
		if(LWP_ThreadIsSuspended(guithread))
			LWP_ResumeThread (guithread);
		
		// wait for thread to finish
		LWP_JoinThread(guithread, NULL);
		guithread = LWP_THREAD_NULL;
	}
}

/****************************************************************************
 * Menu
 ***************************************************************************/

/****************************************************************************
 * Tim's build (tim27): the Home screen - six big tiles, one per section.
 * Wide screens only; on 4:3 WiiMC starts in a section as before.
 ***************************************************************************/
static void MenuHome()
{
	static const char *names[6] = { "Videos", "Music", "Pandora", "Radio", "DVD", "Settings" };
	static const char *subs[6] = { "Drive and SD card", "Your library", "Your stations",
		"Internet stations", "Play a disc", "Sound and picture" };
	const u8 *icons[6] = { home_videos_png, home_music_png, home_pandora_png, home_radio_png,
		home_dvd_png, home_settings_png };

	HideAudioVolumeLevelBar();
	SetBarTall(false);

	GuiImageData tileData(tile_png);
	GuiImageData tileOverData(tile_over_png);
	GuiImageData *iconData[6];
	GuiImage *tileImg[6], *tileImgOver[6], *tileIcon[6];
	GuiText *tileTxt[6], *tileTxtOver[6], *tileSub[6];
	GuiButton *tile[6];

	const int tw = 248, th = 128, gapy = 14;
	const int gapx = (UI_CONTENT_W - 3*tw)/2;

	for(int i = 0; i < 6; i++)
	{
		iconData[i] = new GuiImageData(icons[i]);
		tileImg[i] = new GuiImage(&tileData);
		tileImgOver[i] = new GuiImage(&tileOverData);
		tileIcon[i] = new GuiImage(iconData[i]);
		// tim48: the icon in its round well at the left, the name and one line beside it
		tileIcon[i]->SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
		tileIcon[i]->SetPosition(4+16, 0);
		tileTxt[i] = new GuiText(names[i], 22, UI_TEXT);
		tileTxt[i]->SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
		tileTxt[i]->SetPosition(4+96, -12);
		tileTxtOver[i] = new GuiText(names[i], 22, UI_TEXT_BLUE);
		tileTxtOver[i]->SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
		tileTxtOver[i]->SetPosition(4+96, -12);
		tileSub[i] = new GuiText(subs[i], 14, UI_TEXT_SOFT);
		tileSub[i]->SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
		tileSub[i]->SetPosition(4+96, 14);
		tileSub[i]->SetMaxWidth(tw - 96 - 12);

		tile[i] = new GuiButton(tw+8, th+8);
		tile[i]->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
		tile[i]->SetPosition(UI_MARGIN + (i%3)*(tw+gapx) - 4, (i/3)*(th+gapy));
		tile[i]->SetImage(tileImg[i]);
		tile[i]->SetImageOver(tileImgOver[i]);
		tile[i]->SetIcon(tileIcon[i]);
		tile[i]->SetLabel(tileTxt[i], 0);
		tile[i]->SetLabelOver(tileTxtOver[i], 0);
		tile[i]->SetLabel(tileSub[i], 1);
		tile[i]->SetTrigger(trigA);
	}

	if(WiiSettings.dvdDisabled)
	{
		tile[4]->SetState(STATE_DISABLED);
		tile[4]->SetAlpha(110);
	}

	// The tiles sit in a window of their own: it gets the focus, so the d-pad moves
	// from tile to tile (and one tile is picked out to begin with).
	GuiWindow tilesWin(screenwidth, 2*th + gapy + 8);
	tilesWin.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	tilesWin.SetPosition(0, 72-4);
	for(int i = 0; i < 6; i++)
		tilesWin.Append(tile[i]);

	GuiText hintTxt("Choose where to go", 16, UI_TEXT_SOFT);
	hintTxt.SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
	hintTxt.SetPosition(-UI_MARGIN, 28);

	// in the grey bar: Exit (the HOME button does the same), and what is playing
	GuiText exitTxt("Exit", 15, UI_TEXT);
	exitTxt.SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	exitTxt.SetPosition(70, 0);
	GuiImage exitImg(uiPillHome);
	GuiImage exitImgOver(uiPillHomeOver);
	GuiButton exitBtn(uiPillHome->GetWidth(), uiPillHome->GetHeight());
	exitBtn.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	exitBtn.SetPosition(UI_MARGIN+52-4, UI_CTRL_Y-4);
	exitBtn.SetLabel(&exitTxt);
	exitBtn.SetImage(&exitImg);
	exitBtn.SetImageOver(&exitImgOver);
	exitBtn.SetSelectable(false);
	exitBtn.SetTrigger(trigA);

	char playing[160] = { 0 };
	GuiText playingLbl("Now playing", 13, UI_TEXT_SOFT);
	playingLbl.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	playingLbl.SetPosition(UI_MARGIN+52+uiPillHome->GetWidth()+8, UI_CTRL_Y+4);
	playingLbl.SetVisible(false);
	GuiText playingTxt(NULL, 16, UI_TEXT);
	playingTxt.SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	playingTxt.SetPosition(UI_MARGIN+52+uiPillHome->GetWidth()+8, UI_CTRL_Y+20);
	playingTxt.SetMaxWidth(screenwidth - 2*UI_MARGIN - 52 - uiPillHome->GetWidth() - 16);

	SuspendGui();
	menuWindow->Remove(topBar);
	menuWindow->Append(logoBtn);
	menuWindow->Append(&hintTxt);
	menuWindow->Append(&tilesWin);
	menuWindow->Append(&exitBtn);
	menuWindow->Append(&playingLbl);
	menuWindow->Append(&playingTxt);
	ResumeGui();

	while(menuCurrent == MENU_HOME && !guiShutdown)
	{
		usleep(THREAD_SLEEP);

		// tim55: the tile picked out to begin with (by no controller: channel -1) stayed lit when
		// the pointer went to another one
		int pointed = -1;
		for(int i = 0; i < 6; i++)
			if(tile[i]->GetState() == STATE_SELECTED && tile[i]->GetStateChan() >= 0)
				pointed = i;
		for(int i = 0; i < 6 && pointed >= 0; i++)
			if(i != pointed && tile[i]->GetState() == STATE_SELECTED && tile[i]->GetStateChan() < 0)
				tile[i]->ResetState();

		for(int i = 0; i < 6; i++)
		{
			if(tile[i]->GetState() != STATE_CLICKED)
				continue;
			tile[i]->ResetState();

			switch(i)
			{
				case 0: ChangeMenu(MENU_BROWSE_VIDEOS); break;
				case 1: ChangeMenu(MENU_BROWSE_MUSIC); break;
				case 2: GoOnline(true); break;
				case 3: GoOnline(false); break;
				case 4: ChangeMenu(MENU_DVD); break;
				case 5: ChangeMenu(MENU_SETTINGS); break;
			}
		}

		if(exitBtn.GetState() == STATE_CLICKED)
		{
			exitBtn.ResetState();
			ExitRequested = true;
		}

		// the song or station that is playing (music keeps going on this screen)
		const char *now = wiiAudioOnly() ? loadedFileDisplay : "";
		if(strncmp(now, playing, sizeof(playing)-1) != 0)
		{
			snprintf(playing, sizeof(playing), "%s", now);
			SuspendGui();
			playingTxt.SetText(playing[0] ? playing : NULL);
			playingLbl.SetVisible(playing[0] != 0);
			ResumeGui();
		}
	}

	SuspendGui();
	menuWindow->Remove(logoBtn);
	menuWindow->Remove(&hintTxt);
	menuWindow->Remove(&tilesWin);
	menuWindow->Remove(&exitBtn);
	menuWindow->Remove(&playingLbl);
	menuWindow->Remove(&playingTxt);
	menuWindow->Append(topBar);

	for(int i = 0; i < 6; i++)
	{
		delete tile[i];
		delete tileImg[i];
		delete tileImgOver[i];
		delete tileIcon[i];
		delete tileTxt[i];
		delete tileTxtOver[i];
		delete tileSub[i];
		delete iconData[i];
	}
}

void WiiMenu()
{
	static bool firstboot = true;
	if(guiTick)
		guiTick = gettime(); // (yt13: or the log says that the screen had stopped, for as long as the video played)
	menuMode = 0; // switch to normal GUI mode
	guiShutdown = false;
	FrameTimer = 1;

	SetupGui(); // only once

	// Blacken the screen if we autoboot a file
	if(firstboot)
	{
		if(loadedFile[0] != 0)
		{
			VIDEO_SetBlack(TRUE);
		}
	}

	mainWindow = menuWindow;
	mainWindow->Remove(disabled);
	mainWindow->SetState(STATE_DEFAULT);

	selectLoadedFile = videoImg->IsVisible();

	StartGuiThreads();
	EnableRumble();
	if(!firstboot)
	{
		menusSince = gettime();
		StreamLogNote("menus: started again"); // yt10 (after a video)
		menusFirstNote = true;
	}

	usleep(2000);
	// Load settings (only happens once)
	if(!LoadSettings())
	{
		if(!SaveSettings(NOTSILENT))
		{
			ExitRequested = true;
			return;
		}
	}

	if(menuCurrent == -1)
	{
		int start = WiiSettings.startArea;
		if(start == MENU_HOME && screenwidth <= 640)
			start = MENU_BROWSE_VIDEOS; // the Home tiles need the wide screen
		menuCurrent = start;
		menuPrevious = (start == MENU_HOME) ? MENU_BROWSE_VIDEOS : start;
		menuUndo = menuPrevious;
	}
	
	PandoraWarmUp(); // Tim's build (tim40): sign in to Pandora in the background, so its stations are ready
	LayoutTabs(); // the settings are loaded now: is DVD switched off?
	UpdateMenuImages(-1, menuCurrent);

	// Init MPlayer path and vars (only happens once)
	if(!InitMPlayer())
	{
		ExitRequested = true;
		return;
	}
	
	// Try to autoboot the file sent by the plugin
	if(firstboot)
	{
		firstboot = false;

		if(loadedFile[0] != 0)
		{
			guiShutdown = true;
			sleep(2); // USB mount delay

			LoadNewFile();

			SuspendParseThread();
			SuspendGui();
		}
		VIDEO_SetBlack(FALSE);
	}
	
	usleep(500);
	ResumeGui();

	ResumeDeviceThread();
	ResumeParseThread();

	usleep(500);

	static bool checkIOS = true;

	if(checkIOS)
	{
		u32 ios = IOS_GetVersion();

		if(!SupportedIOS(ios))
			ErrorPrompt("The current IOS is unsupported. Functionality and/or stability may be adversely affected.");
		//else if(!SaneIOS(ios))
			//ErrorPrompt("The current IOS has been altered (fake-signed). Functionality and/or stability may be adversely affected.");
	}

	checkIOS = false;

	while(!guiShutdown)
	{
		// between screens: slider away; Settings and DVD have their own (or no) title
		HideAudioVolumeLevelBar();
		if(menuCurrent == MENU_DVD)
		{
			SetTopTitle("DVD", NULL);
			SetBarTall(false);
		}
		else if(menuCurrent >= MENU_SETTINGS && menuCurrent != MENU_HOME)
		{
			SetTopTitle(NULL, NULL);
			SetBarTall(false);
		}

		switch (menuCurrent)
		{
			case MENU_HOME:
				MenuHome();
				break;
			case MENU_BROWSE_VIDEOS:
			case MENU_BROWSE_MUSIC:
			case MENU_BROWSE_ONLINEMEDIA:				
				if(menuCurrent == MENU_BROWSE_ONLINEMEDIA && screenwidth > 640 &&
					(onlineJump == 1 || (onlineJump == 0 && PandoraIsFolder(WiiSettings.onlinemediaFolder))))
					MenuPandora();
				else
					MenuBrowse(menuCurrent);
				break;
			case MENU_DVD:
				MenuDVD();
				break;
			case MENU_SETTINGS:
				MenuSettings();
				break;
			case MENU_SETTINGS_GLOBAL:
				MenuSettingsGlobal();
				break;
			case MENU_SETTINGS_VIDEOS:
				MenuSettingsVideos();
				break;
			case MENU_SETTINGS_MUSIC:
				MenuSettingsMusic();
				break;
			case MENU_SETTINGS_ONLINEMEDIA:
				MenuSettingsOnlineMedia();
				break;
			case MENU_SETTINGS_SHUFFLE:
				MenuSettingsShuffle();
				break;
			case MENU_SETTINGS_DVD:
				MenuSettingsDVD();
				break;
			case MENU_SETTINGS_NETWORK:
				MenuSettingsNetwork();
				break;
			case MENU_SETTINGS_NETWORK_SMB:
				MenuSettingsNetworkSMB();
				break;
			case MENU_SETTINGS_NETWORK_FTP:
				MenuSettingsNetworkFTP();
				break;
			case MENU_SETTINGS_SUBTITLES:
				MenuSettingsSubtitles();
				break;
			case MENU_SETTINGS_ABOUT:
				MenuSettingsAbout();
				break;
			default: // unrecognized menu
				MenuBrowse(MENU_BROWSE_VIDEOS);
				break;
		}

		// leaving settings area
		if(menuPrevious >= MENU_SETTINGS && menuPrevious != MENU_HOME &&
			(menuCurrent < MENU_SETTINGS || menuCurrent == MENU_HOME))
		{
			ResumeGui();
			if(WiiSettings.saveExit == 0)
				SaveSettings(NOTSILENT);
			else if(SettingsWide() && settingsChanged)
				SaveSettings(SILENT); // tim58: the page says so; it was only on a clean exit from WiiMC
			settingsChanged = false;
			SuspendGui();
		}

		usleep(THREAD_SLEEP);
	}

	StopGuiThreads();
	DisableRumble();
	mainWindow = NULL;
	nowPlaying->SetVisible(false);
	StopDeviceThread();
	StopParseThread();

	if(ExitRequested)
		SaveSettings(SILENT);
}

bool BufferingStatusSet()
{
	return statusText->IsVisible();
}

void SetBufferingStatus(int s)
{
	if(s == 0)
	{
		statusText->SetVisible(false);
		return;
	}

	statusText->SetVisible(true);
	wchar_t txt[50];
	swprintf(txt, 50, L"%s (%02d%%)", gettext("Buffering"), s);
	statusText->SetWText(txt);
}

/****************************************************************************
 * MPlayer Menu
 ***************************************************************************/
void MPlayerMenu()
{
	guiShutdown = false;
	mainWindow = mplayerWindow;

	mainWindow->SetVisible(false);
	mainWindow->SetState(STATE_DISABLED);

	HideVideoVolumeLevelBar();
	
	if(wiitls_is_http_url(loadedFile))
	{
		videobar->Remove(videobarBackwardBtn);
		videobar->Remove(videobarForwardBtn);
	}
	else
	{
		videobar->Append(videobarBackwardBtn);
		videobar->Append(videobarForwardBtn);
	}
	
	menuMode = 1; // switch to MPlayer GUI mode
	EnableRumble();

	videobarPauseImg->SetImage(actionbarPause);
	videobarPauseTip->SetText("Pause");

	while(controlledbygui == 0)
	{
		CheckSleepTimer();
		usleep(500000);

		if(isInserted[DEVICE_DVD] && dvdLastUsed && wiiIsPaused() && 
			diff_sec(dvdLastUsed, gettime()) > 60)
		{
			DI_StopMotor();
			dvdLastUsed = 0;
			ISO9660_Unmount("dvd:");
		}
	}

	DisableRumble();
	mainWindow = NULL;
}
