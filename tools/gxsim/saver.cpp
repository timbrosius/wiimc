// Test scenes drawn by WiiMC's real interface code on the software GX.
#include <gccore.h>
#include <math.h>
#include <string>
#include "libwiigui/gui.h"
#include "video.h"
#include "wiimc.h"
#include "filelist.h"
#include "pandoraview.h"
#include "settings.h"
SWiiSettings WiiSettings; bool bannerSSactive = false;
const char *gettext(const char *m) { return m; }
extern "C" { void sim_clear(float, float, float); void sim_save(const char *); extern float simRight, simBottom; extern int simW; }
int screenwidth = 854, screenheight = 480;
#ifdef NEW
f32 gridTex = 27.0f/32.0f; int gridFb = 720; int drawPass = 0;
#endif
Mtx GXmodelView2D;
GXRModeObj vm = {0, 720, 480, 480}; GXRModeObj *vmode = &vm;
u32 FrameTimer = 0; GuiTrigger userInput[4];
void RequestRumble(int) {} double wiiGetTimePos() { return 72; }
extern "C" {
void *_mem2_memalign(u8 al, u32 n, const int, const char *, int) { return memalign(al < 8 ? 32 : al, n); }
void *_mem2_malloc(u32 n, const int, const char *, int) { return malloc(n); }
void _mem2_free(void *p, const int, const char *, int) { free(p); }
void *_mem2_calloc(u32 a, u32 b, const int, const char *, int) { return calloc(a, b); }
char *_mem2_strdup(const char *s, const int, const char *, int) { return strdup(s); }
}
// ---- pandoraui stand-ins (as in the tim46 simulator)
static const char*N[]={"Enya Radio","Cannons + more","Classical Christmas Radio","Calm Meditation Radio","Christmas Canon (2003 Version) Radio","Faouzia + more","Dua Lipa Radio","AURORA + more","Medieval Tavern Radio","Ace Of Base Radio","Shuffle","\xC3\x89""dith Piaf Radio","Blackmore's Night Radio","Eiv\xC3\xB8r Radio","A-Ha Radio","Barenaked Ladies + more","BLACKPINK Radio"};
extern "C"{int nst=17;
int PandoraTiles(PandoraTile*o,int m){int n=nst<m?nst:m;for(int i=0;i<n;i++){memset(&o[i],0,sizeof o[i]);sprintf(o[i].token,"T%d",i);strcpy(o[i].name,N[i%17]);o[i].last=i<13?i:0;o[i].shuffle=i==10;}return n;}
void PandoraWhen(double l,char*o,int s){static const char*W[]={"2 days ago","Today","","Yesterday","2 days ago","5 days ago","9 days ago","10 days ago","11 days ago","13 days ago","","2 months ago","1 year ago"};snprintf(o,s,"%s",l>=0&&l<13?W[(int)l]:"");}
int artv=1;int PandoraArtFile(const char*t,char*o,int s){int i=atoi(t+1);if(i%8==5)return 0;snprintf(o,s,"/tmp/pvart/%d.jpg",i%9);return artv;}
void PandoraArtShow(int,bool){}
int PandoraCoverFile(const PandoraSong*,char*o,int s){snprintf(o,s,"/tmp/pvart/8.jpg");return 1;}
bool PandoraPrevious(PandoraSong*o,char*c,int s){memset(o,0,sizeof*o);strcpy(o->trackToken,"prev");strcpy(o->title,"O Holy Night (Live at the Royal Albert Hall)");snprintf(c,s,"/tmp/pvart/7.jpg");return true;}}

static GuiWindow *root;
static std::vector<GuiElement *> all;
static GuiImage *Img(const u8 *png, int x, int y, GuiElement *parent = NULL, int ah = ALIGN_LEFT, int av = ALIGN_TOP)
{
	GuiImage *i = new GuiImage(new GuiImageData(png));
	i->SetParent(parent ? parent : root); i->SetAlignment(ah, av); i->SetPosition(x, y); all.push_back(i); return i;
}
static GuiText *Txt(const char *t, int size, GXColor c, int x, int y, GuiElement *parent = NULL, int ah = ALIGN_LEFT, int av = ALIGN_TOP, int max = 0)
{
	GuiText *g = new GuiText(t, size, c);
	g->SetParent(parent ? parent : root); g->SetAlignment(ah, av); g->SetPosition(x, y); if (max) g->SetMaxWidth(max); all.push_back(g); return g;
}
static void DrawAll() { for (GuiElement *e : all) e->Draw(); all.clear(); }
static const GXColor T = {0x3F, 0x45, 0x4C, 255}, T2 = {0x5A, 0x60, 0x68, 255}, BT = {0x0B, 0x6F, 0xA4, 255}, W = {255, 255, 255, 255}, SOFT = {207, 220, 255, 255};

static void Light()
{
	sim_clear(0xEE, 0xF1, 0xF4);
#ifdef NEW
	{ GuiImage *bg = new GuiImage(new GuiImageData(bg_jpg, bg_jpg_size)); bg->SetParent(root); bg->SetScaleX(1.112f); bg->Draw(); }
#endif
	// top bar: Back, title, the seven tabs
	GuiImage *back = Img(pill_b_png, 36, 12); Txt("Back", 15, T, 44, 0, back, ALIGN_LEFT, ALIGN_MIDDLE);
	Txt("Music", 21, T, 144, 14); Txt("sd1:/Music/Christmas", 14, T2, 144, 42);
	const u8 *tabs[7] = {tab_home_png, tab_videos_png, tab_music_on_png, tab_pandora_png, tab_radio_png, tab_dvd_png, tab_settings_png};
	for (int i = 0; i < 7; i++) Img(tabs[i], 854 - 40 - 44 - 52*(6-i) - 4, 12);
	// rows
	const char *names[8] = {"..", "Bing Crosby - White Christmas", "Brenda Lee - Rockin' Around the Christmas Tree", "Enya - Amid the Falling Snow", "Mariah Carey - All I Want for Christmas Is You", "Nat King Cole - The Christmas Song", "Vince Guaraldi Trio - Linus and Lucy", "Wham! - Last Christmas (illustrated 1984 version)"};
	int rowW = 512, rx = 36;
	for (int r = 0; r < 8; r++) {
		int y = 76 + r*36; bool on = r == 3;
		GuiImage *l = Img(on ? row_over_left_png : row_left_png, rx, y);
		GuiImage *m = Img(on ? row_over_mid_png : row_mid_png, rx + 20, y); m->SetTile((rowW - 40) / 16);
		Img(on ? row_over_right_png : row_right_png, rx + 20 + ((rowW - 40) / 16) * 16, y);
		Img(r == 0 ? icon_folder_png : icon_file_png, 16, 0, l, ALIGN_LEFT, ALIGN_MIDDLE);
		Txt(names[r], 17, on ? BT : T, 48, 0, l, ALIGN_LEFT, ALIGN_MIDDLE, rowW - 64);
	}
	// scroll column
	Img(scroll_up_png, 556, 80); Img(scroll_track_png, 556, 116); Img(scroll_thumb_png, 560, 150); Img(scroll_down_png, 556, 332);
	// loading circle, as the old code shows it (a picture turned in steps of 45 degrees)
#ifdef NEW
	const u8 *th[4] = {throbber_png, throbber_2_png, throbber_4_png, throbber_6_png};
	for (int k = 0; k < 4; k++) Img(th[k], 610 + k*56, 90);
#else
	for (int k = 0; k < 4; k++) { GuiImage *t = Img(throbber_png, 610 + k*56, 90); t->SetAngle(45 * k); }
#endif
	// text sizes
	const char *sample = "Hamburgefonstiv 0123456789 illlII";
	int sizes[6] = {12, 13, 14, 15, 17, 21}; int y = 150;
	for (int i = 0; i < 6; i++) { Txt(sample, sizes[i], T, 610, y); y += sizes[i] + 9; }
	// bottom bar
	Img(bar_png, -1, 380);
	GuiImage *vol = Img(round_png, 36, 414); Img(actionbar_volume_png, 0, 0, vol, ALIGN_CENTRE, ALIGN_MIDDLE);
	Img(progress_track_wide_png, 87, 390);
	int px = 300; const u8 *ic[4] = {actionbar_backward_png, actionbar_pause_png, actionbar_forward_png, actionbar_shuffle_png};
#ifdef NEW
	ic[1] = actionbar_pause_w_png;
#endif
	for (int i = 0; i < 4; i++) { GuiImage *b = Img(i == 1 ? round_primary_png : round_png, px + i*52, 414); Img(ic[i], 0, 0, b, ALIGN_CENTRE, ALIGN_MIDDLE); }
	GuiImage *q = Img(pill_plus_s_png, 530, 414); Txt("Queue", 15, T, 46, 0, q, ALIGN_LEFT, ALIGN_MIDDLE);
	GuiImage *s = Img(pill_one_png, 670, 414); Txt("Screensaver", 15, T, 44, 0, s, ALIGN_LEFT, ALIGN_MIDDLE);
	Txt("Enya - Amid the Falling Snow", 13, T, 92, 420, NULL, ALIGN_LEFT, ALIGN_TOP, 190); Txt("And Winter Came...", 12, T2, 92, 438);
	DrawAll();
}

#ifdef NEW
// the Home screen, laid out as MenuHome does
static void Home()
{
	GuiImage *bg = new GuiImage(new GuiImageData(bg_jpg, bg_jpg_size)); bg->SetParent(root); bg->SetScaleX(1.112f); bg->Draw();
	static const char *names[6] = { "Videos", "Music", "Pandora", "Radio", "DVD", "Settings" };
	static const char *subs[6] = { "Drive and SD card", "Your library", "Your stations", "Internet stations", "Play a disc", "Sound and picture" };
	const u8 *icons[6] = { home_videos_png, home_music_png, home_pandora_png, home_radio_png, home_dvd_png, home_settings_png };
	const int tw = 248, th = 128, gapy = 14, gapx = (854 - 80 - 3*tw)/2;
	Img(logo_png, 40, 22); Txt("Choose where to go", 16, T2, -40, 28, NULL, ALIGN_RIGHT, ALIGN_TOP);
	for (int i = 0; i < 6; i++) {
		GuiImage *t = Img(i == 1 ? tile_over_png : tile_png, 40 + (i%3)*(tw+gapx) - 4, 68 + (i/3)*(th+gapy));
		Img(icons[i], 4+16, 0, t, ALIGN_LEFT, ALIGN_MIDDLE);
		Txt(names[i], 22, i == 1 ? BT : T, 4+96, -12, t, ALIGN_LEFT, ALIGN_MIDDLE);
		Txt(subs[i], 14, T2, 4+96, 14, t, ALIGN_LEFT, ALIGN_MIDDLE, tw - 96 - 12);
	}
	GuiImage *bar = Img(bar_png, 0, 396, NULL, ALIGN_CENTRE, ALIGN_TOP);
	GuiImage *vol = Img(round_png, 36, 414); Img(actionbar_volume_png, 0, 0, vol, ALIGN_CENTRE, ALIGN_MIDDLE);
	GuiImage *ex = Img(pill_home_png, 854 - 40 - 112, 414); Txt("Exit", 16, T, 62, 0, ex, ALIGN_LEFT, ALIGN_MIDDLE);
	DrawAll();
}
#endif

static void Blue(GuiPandoraView &v, const char *title, const char *sub)
{
	while (v.LoadPictures());
	v.DrawBack(); v.Draw();
	GuiImage *back = Img(pv_pill_b_png, 36, 12); Txt("Back", 15, W, 44, 0, back, ALIGN_LEFT, ALIGN_MIDDLE);
	Txt(title, 21, W, 144, 14); Txt(sub, 14, SOFT, 144, 42);
	const u8 *gl[7] = {pv_t_home_png, pv_t_videos_png, pv_t_music_png, pv_t_pandora_on_png, pv_t_radio_png, pv_t_dvd_png, pv_t_settings_png};
	for (int i = 0; i < 7; i++) { GuiImage *t = Img(i == 3 ? pv_tab_on_png : pv_tab_png, 854 - 40 - 44 - 52*(6-i) - 4, 12); Img(gl[i], 0, 0, t, ALIGN_CENTRE, ALIGN_MIDDLE); }
	int row = 414; GuiImage *vol = Img(pv_round_png, 36, row); Img(pv_volume_png, 0, 0, vol, ALIGN_CENTRE, ALIGN_MIDDLE);
	Txt("1:12", 14, W, 40, 389); Txt("4:06", 14, W, 814 - 27, 389); Img(pv_prog_track_png, 87, 390);
	bool st = v.Mode() == PV_STATIONS; int px = st ? 404 : 92;
	GuiImage *p = Img(pv_round_on_png, px - 4, row); Img(pv_pause_png, 0, 0, p, ALIGN_CENTRE, ALIGN_MIDDLE);
	GuiImage *n = Img(pv_round_png, px + 48, row); Img(pv_next_png, 0, 0, n, ALIGN_CENTRE, ALIGN_MIDDLE);
	if (st) { Img(pv_minus_i_png, 504, row); Img(pv_plus_i_png, 588, row); }
	else { GuiImage *d = Img(pv_minus_l_png, 414, row); Txt("Dislike", 15, W, 68, 0, d, ALIGN_LEFT, ALIGN_MIDDLE); GuiImage *l = Img(pv_plus_l_png, 550, row); Txt("Like", 15, W, 68, 0, l, ALIGN_LEFT, ALIGN_MIDDLE); }
	GuiImage *s = Img(pv_pill_one_png, 670, row); Txt("Screensaver", 15, W, 44, 0, s, ALIGN_LEFT, ALIGN_MIDDLE);
	DrawAll();
}

extern "C" void sim_px(int, int, float *);
// The same thing drawn at eight neighbouring places must come out as the same pixels, only moved:
// nothing may look different because of where it happens to sit.
static int Same(const char *what, void (*draw)(int x, int y))
{
	int bad = 0; static float ref[60][120][3];
	for (int k = 0; k < 8; k++) {
		sim_clear(238, 241, 244); draw(200 + k, 100); 
		int px = (int)floorf((200 + k) * simW / simRight + 0.5f);
		for (int j = 0; j < 60; j++) for (int i = 0; i < 120; i++) { float c[3]; sim_px(px - 10 + i, 95 + j, c);
			for (int q = 0; q < 3; q++) { if (k == 0) ref[j][i][q] = c[q]; else if (fabsf(ref[j][i][q] - c[q]) > 0.6f) bad++; } }
	}
	printf("%-34s %s\n", what, bad ? "DIFFERS from place to place" : "the same at every place"); if (bad) printf("   (%d values differ)\n", bad);
	return bad;
}
static void dText(int x, int y) { Txt("Hamburg illII 0123", 13, T, x, y); Txt("Falling Snow", 17, T, x, y + 20); DrawAll(); }
static void dTab(int x, int y) { GuiImage *t = Img(pv_tab_png, x, y); Img(pv_t_home_png, 0, 0, t, ALIGN_CENTRE, ALIGN_MIDDLE); DrawAll(); }
static void dPill(int x, int y) { GuiImage *s = Img(pill_one_png, x, y); Txt("Screensaver", 15, T, 44, 0, s, ALIGN_LEFT, ALIGN_MIDDLE); DrawAll(); }
static void dRow(int x, int y) { GuiImage *l = Img(row_left_png, x, y); GuiImage *m = Img(row_mid_png, x + 20, y); m->SetTile(2); Img(row_right_png, x + 52, y); Txt("Abc", 17, T, 6, 0, l, ALIGN_LEFT, ALIGN_MIDDLE); DrawAll(); }
static void dCentre(int x, int y) { GuiImage *b = Img(round_png, x, y); Img(actionbar_pause_png, 0, 0, b, ALIGN_CENTRE, ALIGN_MIDDLE); Txt("OK", 15, T, 0, 0, b, ALIGN_CENTRE, ALIGN_MIDDLE); DrawAll(); }


#include "utils/jmemsrc.h"
#define private public
#include "artsaver.h"
#undef private
// the sound playing "now": 48 kHz stereo from $PCM at frame simFrame (60 a second), else silence
int simFrame = 0; static std::vector<short> pcm;
extern "C" int wiiVisGetSamples(short *m, int n, int *rate) { *rate = 48000; size_t at = (size_t)simFrame * 800 * 2; if (at + n*2 > pcm.size()) return 0;
	for (int i = 0; i < n; i++) m[i] = (pcm[at + 2*i] + pcm[at + 2*i + 1]) / 2; return n; }
static u8 *Cover(const char *file) {
	u8 *art = (u8 *)memalign(32, 448*448*4); static u8 buf[1<<20]; FILE *f = fopen(file, "rb"); int len = fread(buf, 1, sizeof buf, f); fclose(f);
	if (!DecodeJPEGSquare(buf, len, 448, 448, 448, art)) printf("no art\n"); return art; }
#include "stubs_saver.inc"
int main(int argc, char **argv)
{
	std::string out = argv[1]; simW = 720; simRight = gridFb / gridTex;
	if (getenv("W43")) { gridTex = 1; gridFb = 640; vm.fbWidth = 640; simW = 640; screenwidth = 640; simRight = 640; }
	guMtxIdentity(GXmodelView2D); InitFreeType((u8 *)font_ttf, font_ttf_size); root = new GuiWindow(screenwidth, screenheight);
	if (getenv("PCM")) { FILE *f = fopen(getenv("PCM"), "rb"); fseek(f, 0, SEEK_END); pcm.resize(ftell(f)/2); rewind(f); fread(&pcm[0], 2, pcm.size(), f); fclose(f); }
	int frames = getenv("FRAMES") ? atoi(getenv("FRAMES")) : 200;
	GuiArtSaver s(NULL);
	struct { const char *n, *cover; int mode; bool pandora; const char *t, *a, *l, *y; } P[4] = {
		{"pan", "/tmp/pvart/8.jpg", ART_PAN, true, "Amid the Falling Snow", "Enya", "And Winter Came...", "2008"},
		{"pan2", getenv("PALE") ? getenv("PALE") : "/tmp/pvart/7.jpg", ART_PAN, true, "O Holy Night (Live from the Helix in Dublin, with full orchestra and choir and everybody singing along)", "Celtic Woman", "Home for Christmas", ""},
		{"reflect", "/tmp/pvart/6.jpg", ART_REFLECT, true, "Amid the Falling Snow", "Enya", "And Winter Came...", "2008"},
		{"local", "/tmp/pvart/2.jpg", ART_PAN, false, "Amid the Falling Snow", "Enya", "And Winter Came...", "2008"}};
	for (auto &p : P) {
		simPandora = p.pandora; s.Start(p.mode); s.pendingArt.data = Cover(p.cover); s.pendingArt.w = s.pendingArt.h = 448; if (getenv("NOCOVER")) { static GuiImageData old(tab_home_png); s.pendingArt.data = NULL; s.SetFallback(new GuiImage(&old)); } // (tim73: a picture in the panel must not show)
		strcpy(s.pendingTitle, p.t); strcpy(s.pendingArtist, p.a); strcpy(s.pendingAlbum, p.l); strcpy(s.pendingYear, p.y); s.pendingReady = true;
		int n0 = simFrame; char nm[64];
		for (int i = 0; i < frames; i++, simFrame++) { sim_clear(0, 0, 0); s.Draw();
			if (getenv("ALL") && i % 2 == 0) { sprintf(nm, "/%s_%04d.ppm", p.n, i); sim_save((out + nm).c_str()); } }
		sim_save((out + "/" + p.n + ".ppm").c_str()); simFrame = n0;
		s.Stop();
		if (getenv("ALL")) break;
	}
}
