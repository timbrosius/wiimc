// pandoraui.cpp on a PC: station starts against a stand-in Pandora and a stand-in download, with the clock run fast
#include <gccore.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <string>
#include <vector>
#include <set>
#include <algorithm>
#include "pandora/pandora.h"
#include "pandoraui.h"
#include "settings.h"
#include "wiimc.h"
#include "menu.h"
#include "networkop.h"
#include "streamlog.h"
#include "netwatch.h"
#include "utils/http.h"
#include "filebrowser.h"
double puih_speed = 20;
bool ExitRequested = false; SWiiSettings WiiSettings; char appPath[1024], loadedFile[1024], loadedFileDisplay[1024]; int controlledbygui = 0;
static u64 T0; static double Now() { return (gettime() - T0) / 1e9; }
static std::vector<std::string> notes; static pthread_mutex_t nm = PTHREAD_MUTEX_INITIALIZER; static bool quietLog = false;
void StreamLogNote(const char *f, ...) { char b[600]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); pthread_mutex_lock(&nm); notes.push_back(b); if (!quietLog) printf("    %7.1f  log: %s\n", Now(), b); pthread_mutex_unlock(&nm); }
static bool Noted(const char *part) { bool y = false; pthread_mutex_lock(&nm); for (auto &n : notes) y |= n.find(part) != std::string::npos; pthread_mutex_unlock(&nm); return y; }
// ---- knobs
static void Wait0(double secs) { for (double t = 0; t < secs; t += 0.1) usleep(100000); }
static double listDelay = 0.5, rate = 1e6, stallFrom = -1; static int listCalls = 0, linkDown = 0; static volatile bool dead = false; static volatile double deadList = 25; static const unsigned SIZE = 2300000;
static volatile int coverMode = -1; static std::set<std::string> coverAsked; // case 15: -1 no covers, 0 they come, 1 the first round (two tries) of each fails, 2 none comes
extern "C" {
volatile int http_cancel = 0;
int PandoraLogin(const char *, const char *) { return 0; } int PandoraLoggedIn(void) { return 1; } void PandoraLogout(void) {}
static int nStations = 3;
static int failLists = 0, listAsks = 0;
int PandoraGetStations(PandoraStation **list) { listAsks++; if (failLists > 0) { failLists--; Wait0(20); return -1; } if (nStations > 3) { PandoraStation *l = (PandoraStation *)calloc(nStations, sizeof *l); // SA..: 0-11 played before, 12.. never; 10 = Christmas, 11 = Pandora's own Shuffle
		for (int i = 0; i < nStations; i++) { snprintf(l[i].token, 64, "S%c", 'A' + i); strcpy(l[i].id, l[i].token); snprintf(l[i].name, 128, i == 10 ? "Classical Christmas Radio" : i == 11 ? "Shuffle" : "%c Radio", 'A' + i); l[i].isQuickMix = i == 11; if (i < 12) l[i].lastPlayed = (time(NULL) - 86400.0 * (i + 1)) * 1000; } *list = l; return nStations; }
	PandoraStation *l = (PandoraStation *)calloc(3, sizeof *l); const char *n[3] = {"Alpha Radio", "Beta Radio", "Gamma Radio"}, *t[3] = {"SA", "SB", "SC"};
	for (int i = 0; i < 3; i++) { strcpy(l[i].name, n[i]); strcpy(l[i].token, t[i]); strcpy(l[i].id, t[i]); } *list = l; return 3; }
void PandoraSetStationDump(const char *) {} void PandoraOrderStations(PandoraStation *, int, const char *) {}
void PandoraRememberStation(char *recent, int max, const char *token) { char o[1024]; snprintf(o, sizeof o, "%s", recent); int n = snprintf(recent, max, "%s", token);
	char *save = NULL; for (char *k = strtok_r(o, ",", &save); k; k = strtok_r(NULL, ",", &save)) if (strcmp(k, token)) n += snprintf(recent + n, max - n, ",%s", k); }
int PandoraGetPlaylist(const char *st, PandoraSong **songs) { static int serial = 0; listCalls++; if (dead) { for (double t = 0; t < deadList; t += 0.1) usleep(100000); return -1; } for (double t = 0; t < listDelay; t += 0.05) usleep(50000);
	PandoraSong *s = (PandoraSong *)calloc(4, sizeof *s); for (int i = 0; i < 4; i++) { int k = __sync_add_and_fetch(&serial, 1); snprintf(s[i].trackToken, sizeof s[i].trackToken, "%s-%d", st, k);
		snprintf(s[i].audioUrl, sizeof s[i].audioUrl, "http://x/%d", k); strcpy(s[i].format, "mp3"); s[i].length = 180; s[i].bitrate = 128; strcpy(s[i].stationToken, st); snprintf(s[i].title, sizeof s[i].title, "Song %d", k); strcpy(s[i].artist, "Artist"); if (coverMode >= 0) snprintf(s[i].coverArt, sizeof s[i].coverArt, "http://c/%d", k); }
	*songs = s; return 4; }
int PandoraRate(const PandoraSong *, int) { return 0; } int PandoraGetSeedArt(const char *, char *c, int, char *a, int) { c[0] = a[0] = 0; return -1; }
long PandoraClockOffset(void) { return 0; } void PandoraSetTries(int) {} const char *PandoraError(void) { return "stand-in error"; } int PandoraErrorCode(void) { return -1; }
void PandoraSetTransportError(const char *(*)(void)) {} void PandoraWebForget(void) {} int PandoraWebStations(const char *, const char *, PandoraWebStationFn, void *) { return 0; } const char *PandoraWebError(void) { return ""; }
const char *http_last_error() { return "stand-in: no data"; } void http_net_check(char *o, int n) { snprintf(o, n, "router: connected; internet: connected"); }
static volatile double inFlight = -1; // how much of the file now coming in is there (0..1), -1 = nothing
struct Flight { ~Flight() { inFlight = -1; } };
int http_download_part_live(const char *url, FILE *f, u32 from, u32 *total, volatile int *abort, volatile u32 *lh, volatile u32 *lt)
{
	Flight flight;
	if (!strncmp(url, "http://c/", 9)) { *total = 0; usleep(300000); bool a = coverAsked.count(url), b = coverAsked.count(std::string(url) + "b"); coverAsked.insert(a ? std::string(url) + "b" : url); if (coverMode == 2 || (coverMode == 1 && !b)) return -1; fputs(url, f); *total = strlen(url); return *total; }
	if (strncmp(url, "http://x/", 9)) { *total = 0; return -1; }
	if (dead) { *total = 0; for (int i = 0; i < 80 && !(abort && *abort); i++) usleep(100000); return -1; }
	*total = SIZE; if (lt) *lt = SIZE; if (lh) *lh = from; fseek(f, from, SEEK_SET); static char z[32768]; u32 got = from;
	while (got < SIZE) { if (abort && *abort) break; if (dead) { for (int i = 0; i < 150 && !(abort && *abort); i++) usleep(100000); return got; } u32 want = SIZE - got; if (want > sizeof z) want = sizeof z;
		if (stallFrom >= 0 && got >= stallFrom * SIZE) { for (int i = 0; i < 150 && !(abort && *abort); i++) usleep(100000); return got; } // "no data for 15 s"
		usleep((unsigned)(want / rate * 1e6)); fwrite(z, 1, want, f); got += want; inFlight = (double)got / SIZE; if (lh) *lh = got; }
	return got;
}
int http_download_part(const char *url, FILE *f, u32 from, u32 *total, volatile int *abort) { return http_download_part_live(url, f, from, total, abort, NULL, NULL); }
void wiitls_clear_error(void) {} void CheckMplayerNetwork() {}
void *_mem2_calloc(u32 a, u32 b, const int, const char *, int) { return calloc(a, b); } void _mem2_free(void *p, const int, const char *, int) { free(p); } char *_mem2_strdup(const char *s, const int, const char *, int) { return strdup(s); }
}
void ShowAction(const char *) {} void ErrorPrompt(const char *) {} void CancelAction() {} bool SaveSettings(bool) { return true; } BROWSERENTRY *AddEntryFiles() { return NULL; } bool DeleteEntryFiles(BROWSERENTRY *) { return true; }
void NetWatchStart() {} int NetWatchDownSecs() { return linkDown; } bool NetworkIsReady() { return true; } bool InitializeNetwork(bool) { return true; }

static int fails = 0;
static void Check(bool ok, const char *what) { printf("  %s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) fails++; }
static bool FileOk(const char *p) { struct stat sb; return p[0] == '/' && stat(p, &sb) == 0 && sb.st_size == SIZE; }
// what the box would say, sampled as the GUI would
struct Seen { int phases[6]; unsigned maxHave; bool backwards; float lastRate; int samples; double cancelAt; bool cancelled; double cancelSent; };
static volatile int polling = 0; static Seen seen;
static void *Poll(void *) { unsigned was = 0; int last = -1; double t0 = Now();
	while (polling) { PandoraStartInfo s; PandoraStartStatus(&s); seen.samples++; if (s.phase >= 0 && s.phase < 6) seen.phases[s.phase]++;
		if (s.phase == PANDORA_START_DOWNLOAD) { if (s.have < was) seen.backwards = true; was = s.have; if (s.have > seen.maxHave) seen.maxHave = s.have; if (s.rate > 0) seen.lastRate = s.rate; }
		if (s.phase != last || (s.phase == PANDORA_START_DOWNLOAD && seen.samples % 60 == 0)) { last = s.phase;
			printf("    %7.1f  box: phase %d kept %d list %d s, %u of %u kB, %.0f kB/s, quiet %d s%s\n", Now(), s.phase, s.kept, s.listSecs, s.have/1024, s.total/1024, s.rate/1024, s.quiet, s.cancelling ? ", cancelling" : ""); }
		if (seen.cancelAt >= 0 && !seen.cancelled && Now() - t0 >= seen.cancelAt) { seen.cancelled = true; seen.cancelSent = Now(); PandoraStartCancel(); }
		usleep(100000); }
	return NULL; }
// as StartPandoraStation in menu.cpp does it
static bool Start(const char *token, const char *name, double cancelAt, double *took, bool *wasCancelled)
{
	memset(&seen, 0, sizeof seen); seen.cancelAt = cancelAt; double t0 = Now();
	PandoraStartBegin(token, name); polling = 1; pthread_t th; pthread_create(&th, NULL, Poll, NULL);
	loadedFile[0] = 0; controlledbygui = 0; // the song before has been stopped
	bool ok = PandoraStartStation(token, name); bool c = !ok && PandoraStartCancelled();
	polling = 0; pthread_join(th, NULL); PandoraStartEnd(); *took = Now() - t0; if (wasCancelled) *wasCancelled = c; return ok;
}
// as StartPandoraStation does it since tim66, with something playing: false when the music was not touched
static bool Fetch(const char *token, const char *name, double cancelAt, double *took)
{
	memset(&seen, 0, sizeof seen); seen.cancelAt = cancelAt; double t0 = Now(); PandoraStartBegin(token, name); polling = 1; pthread_t th; pthread_create(&th, NULL, Poll, NULL);
	bool ok = PandoraFetchFirst(token, name); if (ok) { usleep(700000); loadedFile[0] = 0; controlledbygui = 0; ok = PandoraStartStation(token, name); }
	polling = 0; pthread_join(th, NULL); PandoraStartEnd(); *took = Now() - t0; return ok;
}
static volatile int watching = 0; static double silent = 0; static void *Watch(void *) { silent = 0; while (watching) { if (!FileOk(loadedFile)) silent += 0.05; usleep(50000); } return NULL; }
static void Wait(double secs) { for (double t = 0; t < secs; t += 0.1) usleep(100000); }

void PandoraFinishCheck(); // (the link watch calls it every few seconds)
static volatile bool tick13 = true; static void *Ticks(void *) { while (tick13) { PandoraFinishCheck(); usleep(5000000); } return NULL; }
static int Count(size_t from, const char *what) { int n = 0; for (size_t i = from; i < notes.size(); i++) n += notes[i].find(what) != std::string::npos; return n; }
static void Case13()
{
	printf("\n13. Shuffle goes on while a song is coming in: it is finished and kept for its channel, or thrown away\n");
	double took; bool canc; nStations = 24; dead = false; rate = 1e6; PandoraListStart(true); Wait(6); WiiSettings.pandoraShuffleSongs = 3; WiiSettings.pandoraShuffle = 1; WiiSettings.pandoraShuffleAll = 0; PandoraShuffleSwitched();
	pthread_t t; pthread_create(&t, NULL, Ticks, NULL); quietLog = true; Start("SA", "A Radio", -1, &took, &canc); Wait(60);
	int hops = 0, kept = 0, more = 0, bad = 0, broken = 0;
	rate = 6e4; // 38 s a song
	for (int i = 0; i < 90 && hops < 6; i++)
	{
		Wait(20); char a[64] = "", b[64] = ""; PandoraPlaying(a, sizeof a);
		for (int k = 0; k < 900 && !(inFlight > 0.3 && inFlight < 0.6); k++) usleep(100000);
		bool flying = inFlight > 0.3; size_t n0 = notes.size();
		if (!PandoraAdvance() || !FileOk(loadedFile)) bad++;
		PandoraPlaying(b, sizeof b); if (!flying || !strcmp(a, b)) continue;
		hops++; int before = PandoraStationReady(a); Wait(45); int k = Count(n0, "went on: kept for"); kept += k; (void)before; more += Count(n0, "(no longer needed)");
	}
	// every song named in a list is a whole file
	char line[3300]; FILE *p = popen("cat /tmp/puih_app/pandora_cache/st_*.txt | grep ^song | cut -f2 | sort", "r"); std::string last; int listed = 0, twice = 0; while (p && fgets(line, sizeof line, p)) { line[strcspn(line, "\n")] = 0; listed++; if (!FileOk(line)) broken++; twice += last == line; last = line; } if (p) pclose(p);
	printf("    %d changes of channel with a song coming in: %d finished and kept, %d thrown away; %d songs in the lists\n", hops, kept, more, listed);
	Check(hops >= 4 && kept >= hops - 1, "the song was finished and kept for its channel"); Check(!bad, "the music went on each time, from whole files"); Check(listed > 0 && !broken && !twice, "every song in the lists is a whole file, none is there twice");
	int thrown = 0, late = 0; hops = 0; rate = 8e3; // 290 s a song: too slow to be worth it
	for (int i = 0; i < 60 && hops < 2; i++)
	{
		Wait(20); char a[64] = "", b[64] = ""; PandoraPlaying(a, sizeof a); for (int k = 0; k < 1500 && !(inFlight > 0.05 && inFlight < 0.5); k++) usleep(100000);
		bool flying = inFlight > 0.05; size_t n0 = notes.size(); PandoraAdvance(); PandoraPlaying(b, sizeof b); if (!flying || !strcmp(a, b)) continue;
		hops++; double t0 = Now(); while (Now() - t0 < 130 && !Count(n0, "(no longer needed)")) usleep(200000); thrown += Count(n0, "(no longer needed)") > 0; if (Now() - t0 > 105) late++; if (Count(n0, "went on: kept for")) late++;
	}
	printf("    %d changes with a very slow connection: %d thrown away\n", hops, thrown); Check(hops >= 1 && thrown == hops && !late, "one that can't be finished in a minute and a half is thrown away");
	quietLog = false; rate = 1e6; tick13 = false; pthread_join(t, NULL); WiiSettings.pandoraShuffle = 0; PandoraShuffleSwitched();
}
static const char *F(const char *f, ...) { static char b[400]; va_list a; va_start(a, f); vsnprintf(b, 400, f, a); va_end(a); return b; }
static void Case14()
{
	printf("\n14. Channel shuffle from channels chosen one by one\n");
	double took; bool canc; nStations = 24; dead = false; rate = 1e6; unlink("/tmp/puih_app/pandora_shuffle.txt"); PandoraListStart(true); Wait(6);
	WiiSettings.pandoraShuffleSongs = 3; WiiSettings.pandoraShuffle = 1; WiiSettings.pandoraShuffleAll = 2; quietLog = true; PandoraPicksChanged(); PandoraShuffleSwitched();
	static PandoraPick p[200]; static PandoraTile tl[200]; int total, n = PandoraPicks(p, 200), m = PandoraTiles(tl, 200), on = PandoraPickCount(&total), wrong = 0, order = 0, expect = 0;
	for (int i = 0; i < m; i++) { bool xmas = strcasestr(tl[i].name, "christmas") != NULL; if (!tl[i].shuffle && tl[i].last > 0 && !xmas) expect++; for (int k = 0; k < n; k++) if (!strcmp(p[k].token, tl[i].token)) wrong += p[k].on != (tl[i].last > 0 && !xmas) || tl[i].shuffle; }
	for (int i = 1; i < n; i++) order += strcasecmp(p[i-1].name, p[i].name) > 0;
	printf("    %d stations, %d to choose from, %d chosen to begin with\n", m, n, on); Check(n == total && on == expect && !wrong && !order, "at first: those played before, in the order of their names"); Check(access("/tmp/puih_app/pandora_shuffle.txt", 0) == 0, "they are saved");
	auto visit = [&](int songs, std::set<std::string> &to) { int fails2 = 0; for (int i = 0; i < songs; i++) { Wait(40); if (!PandoraAdvance() || !FileOk(loadedFile)) fails2++; char a[64] = ""; PandoraPlaying(a, sizeof a); if (i >= 3) to.insert(a); } return fails2; };
	std::set<std::string> to; PandoraPickSet(NULL, false); std::string x = p[n/3].token, y = p[n/2].token, z = p[n-2].token; for (auto &k : {x, y, z}) PandoraPickSet(k.c_str(), true); PandoraPicksChanged();
	Start("SA", "A Radio", -1, &took, &canc); int f = visit(20, to); printf("    three chosen: went to %d channels\n", (int)to.size()); Check(!f && to == std::set<std::string>({x, y, z}), "only the three that were chosen");
	PandoraPickSet(z.c_str(), false); PandoraPicksChanged(); to.clear(); f = visit(14, to); Check(!f && !to.count(z) && to.size() == 2, F("one taken out: it is not gone to any more (%d others)", (int)to.size()));
	PandoraPickSet(y.c_str(), false); PandoraPicksChanged(); to.clear(); f = visit(10, to); char txt[200]; PandoraShuffleText(txt, sizeof txt); Check(!f && to.size() == 1 && to.count(x) && !strcmp(txt, "Only this channel is chosen"), F("a single one: it plays on, and the page says so (\"%s\")", txt));
	PandoraPickSet(NULL, false); PandoraPicksChanged(); to.clear(); f = visit(14, to); Check(!f && to.size() >= 3, F("none: those played before (%d channels)", (int)to.size()));
	char b[400]; int lines = 0; PandoraPickSet(x.c_str(), true); PandoraPickSet(z.c_str(), true); PandoraPicksChanged(); FILE *g = fopen("/tmp/puih_app/pandora_shuffle.txt", "r"); std::string all; while (g && fgets(b, sizeof b, g)) { lines++; all += b; } if (g) fclose(g); Check(lines == 2 && all.find(x + "\t") != std::string::npos && all.find(z + "\t") != std::string::npos, "the file has the two that are chosen");
	PandoraListStart(true); Wait(6); Check(PandoraPickCount(&total) == 2, "a list read again keeps them");
	quietLog = false; WiiSettings.pandoraShuffle = 0; WiiSettings.pandoraShuffleAll = 0; PandoraShuffleSwitched();
}
// after a restart of WiiMC: a run of its own, after one of case 14
static void Case14b() { int total; nStations = 24; dead = false; rate = 1e6; WiiSettings.pandoraShuffleAll = 2; PandoraListStart(true); Wait(8); int on = PandoraPickCount(&total); Check(on == 2 && total > 2, F("after a restart %d of %d are chosen", on, total)); }
// tim73: the cover that is shown belongs to the song
static void Case15()
{
	printf("\n15. Covers: each song's own, or none\n");
	double took; bool canc; nStations = 24; dead = false; rate = 1e6; coverMode = 0; PandoraListStart(true); Wait(6); quietLog = true; WiiSettings.pandoraShuffleSongs = 3; WiiSettings.pandoraShuffle = 1; WiiSettings.pandoraShuffleAll = 0; PandoraShuffleSwitched();
	system("mkdir -p /tmp/puih_app/pandora_art"); Start("SA", "A Radio", -1, &took, &canc);
	const char *say[3] = {"all come", "the first round of each fails", "none comes"};
	for (int mode = 0; mode < 3; mode++)
	{
		coverMode = mode; int own = 0, other = 0, none = 0, songs = 24;
		if (mode == 2) { system("rm -rf /tmp/puih_app/pandora_cache/st_*"); }
		for (int i = 0; i < songs + (mode == 2 ? 16 : 0); i++)
		{
			PandoraAdvance(); Wait(100); PandoraSong s; if (!PandoraSongInfo(loadedFile, &s)) { other++; continue; } if (i >= songs) continue;
			char f[1100], b[100] = ""; int st = PandoraCoverFile(&s, f, sizeof f); if (st != 1) { none++; continue; } FILE *g = fopen(f, "r"); if (g) { fgets(b, sizeof b, g); fclose(g); } char want[100]; snprintf(want, sizeof want, "http://c/%s", s.title + 5); if (!strcmp(b, want)) own++; else { other++; printf("      %s shows %s (%s)\n", s.title, b, f); }
		}
		printf("    %s: %d songs, %d with their own cover, %d without, %d wrong\n", say[mode], songs, own, none, other); Check(!other && (mode == 2 || none <= 1), mode == 2 ? "never another one's" : "every song has its own");
	}
	// a list on the card from an older build, with the station's picture as a song's cover
	coverMode = 0; WiiSettings.pandoraShuffle = 0; PandoraShuffleSwitched(); system("echo station > /tmp/puih_app/pandora_art/SH_1.jpg; head -c 2300000 /dev/zero > /tmp/puih_app/pandora_cache/p99001.mp3; cp /tmp/puih_app/pandora_cache/p99001.mp3 /tmp/puih_app/pandora_cache/p99002.mp3");
	FILE *g = fopen("/tmp/puih_app/pandora_cache/st_SH.txt", "w"); fprintf(g, "station\tSH\n"); for (int i = 1; i < 3; i++) fprintf(g, "song\t/tmp/puih_app/pandora_cache/p9900%d.mp3\t/tmp/puih_app/pandora_art/SH_1.jpg\tSH-9%d\tmp3\t128\t180\thttp://c/9%d\tArtist\tAlbum\tSong 9%d\tSH\n", i, i, i, i); fclose(g);
	Start("SH", "H Radio", -1, &took, &canc); Wait(60); PandoraSong s; char f[1100] = "", b[100] = ""; bool is = PandoraSongInfo(loadedFile, &s); int st = PandoraCoverFile(&s, f, sizeof f); g = fopen(f, "r"); if (g) { fgets(b, sizeof b, g); fclose(g); }
	printf("    from the old list: %s, cover %s\n", s.title, b); Check(is && st == 1 && !strncmp(s.title, "Song 9", 6) && !strcmp(b, (std::string("http://c/") + (s.title + 5)).c_str()), "a station's picture saved by an older build is replaced by the cover");
	quietLog = false; coverMode = -1;
}
int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0); T0 = gettime();
	if (!(argc > 1 && !strcmp(argv[1], "14b"))) system("rm -rf /tmp/puih_app && mkdir -p /tmp/puih_app"); strcpy(appPath, "/tmp/puih_app");
	strcpy(WiiSettings.pandoraEmail, "a@b.c"); strcpy(WiiSettings.pandoraPassword, "x");
	PandoraListStart(false); char err[200]; for (int i = 0; i < 100 && PandoraListState(err, sizeof err) != PANDORA_LIST_READY; i++) usleep(100000);
	Check(PandoraListState(err, sizeof err) == PANDORA_LIST_READY, "station list read"); Wait(4);
	double took; bool canc;
	if (argc > 1 && !strcmp(argv[1], "15")) { Case15(); printf("\n%s\n", fails ? "FAILED" : "ALL OK"); ExitRequested = true; return fails != 0; }
	if (argc > 1 && !strncmp(argv[1], "14", 2)) { if (argv[1][2]) Case14b(); else Case14(); printf("\n%s\n", fails ? "FAILED" : "ALL OK"); ExitRequested = true; return fails != 0; }
	if (argc > 1 && !strcmp(argv[1], "13")) { Case13(); printf("\n%s\n", fails ? "FAILED" : "ALL OK"); ExitRequested = true; return fails != 0; }

	printf("\n1. A station with nothing on the card (songs in 0.5 s, 1 MB/s)\n");
	bool ok = Start("SA", "Alpha Radio", -1, &took, &canc);
	Check(ok && FileOk(loadedFile), "it starts, and the first song is a whole file on the card");
	Check(seen.phases[PANDORA_START_SONGS] > 0 && seen.phases[PANDORA_START_DOWNLOAD] > 0, "the box saw both steps");
	Check(!seen.backwards && seen.maxHave > SIZE/2, "the download's progress only went up");
	Check(seen.lastRate > 0.7e6 && seen.lastRate < 1.3e6, "the speed it worked out is the real one (1 MB/s)");
	Check(took > 2 && took < 5, "about 3 s in all"); printf("    took %.1f s; speed seen %.0f kB/s\n", took, seen.lastRate/1024);
	controlledbygui = 0; quietLog = true; Wait(40); quietLog = false;
	PandoraTile tiles[8]; int nt = PandoraTiles(tiles, 8); int ra = PandoraStationReady("SA");
	bool tick = false; for (int i = 0; i < nt; i++) if (!strcmp(tiles[i].token, "SA")) tick = tiles[i].ready > 0;
	Check(ra > 0 && tick && PandoraStationReady("SB") == 0, "after a while: Alpha is marked ready, Beta is not"); printf("    songs on the card for Alpha: %d\n", ra);

	printf("\n2. Cancel while the first song downloads (100 kB/s), then back to the station before\n");
	rate = 1e5; ok = Start("SB", "Beta Radio", 4, &took, &canc);
	Check(!ok && canc, "the start is given up"); Check(took - 4 < 1.0, "within a second of pressing Cancel"); printf("    returned %.1f s after Cancel\n", took - 4);
	Check(Noted("cancelled after"), "the log says so");
	char name[96]; Check(PandoraStationReady("SA") > 0 && PandoraStationName("SA", name, sizeof name) && !strcmp(name, "Alpha Radio"), "the station before still has songs on the card, and its name is found");
	rate = 1e6; ok = Start("SA", "Alpha Radio", -1, &took, &canc);
	Check(ok && FileOk(loadedFile) && took < 0.5, "going back to it starts at once from the card"); printf("    took %.2f s; box: kept phase samples %d\n", took, seen.samples);
	quietLog = true; Wait(20); quietLog = false;

	printf("\n3. Cancel while Pandora is being asked for songs (it takes 6 s to answer)\n");
	listDelay = 6; ok = Start("SB", "Beta Radio", 1, &took, &canc); listDelay = 0.5;
	Check(!ok && canc && took < 7.5, "given up as soon as Pandora's answer is in"); printf("    took %.1f s\n", took);
	ok = Start("SA", "Alpha Radio", -1, &took, &canc); Check(ok && FileOk(loadedFile) && took < 0.5, "the station before starts at once again");
	quietLog = true; Wait(20); quietLog = false;

	printf("\n4. A slow first song (22 kB/s: 104 s) is waited for, not streamed\n");
	rate = 22000; ok = Start("SB", "Beta Radio", -1, &took, &canc); rate = 1e6;
	Check(ok && FileOk(loadedFile), "it plays from the card"); Check(took > 95 && took < 120 && Noted("still waiting for it"), "after about 105 s, with a note in the log"); printf("    took %.0f s\n", took);
	quietLog = true; Wait(40); quietLog = false;

	printf("\n5. A first song that stops coming in at 30%% is not streamed: the start is given up after 4 minutes\n");
	stallFrom = 0.3; ok = Start("SC", "Gamma Radio", -1, &took, &canc); stallFrom = -1;
	Check(!ok && !canc && strstr(PandoraStartProblem(), "too slow"), "it is given up, and says why"); Check(took > 235 && took < 265, "after 4 minutes"); printf("    took %.0f s\n", took);
	stallFrom = 0.3; ok = Start("SC", "Gamma Radio", 100, &took, &canc); stallFrom = -1; Check(!ok && canc && took < 101, "Cancel works in the middle of it");
	quietLog = true; Wait(40);

	printf("\n6. Thirty switches between two stations with songs on the card (the Dec 27 fault)\n");
	int bad = 0; double worst = 0;
	for (int i = 0; i < 30; i++) { ok = Start(i % 2 ? "SA" : "SB", i % 2 ? "Alpha Radio" : "Beta Radio", -1, &took, &canc); if (!ok || !FileOk(loadedFile)) bad++; if (took > worst) worst = took; Wait(i % 3 ? 0.3 : 3); }
	quietLog = false; Check(bad == 0, "every one started from the card"); Check(!Noted("missing from the table"), "no first song was lost"); printf("    slowest %.2f s\n", worst);
	extern bool PandoraAdvance(); // as the player calls it, when a song has ended
	printf("\n7. The link goes dead for good with a few songs on the card (Dec 23 and Dec 28: silence)\n");
	rate = 3e5; ok = Start("SC", "Gamma Radio", -1, &took, &canc); quietLog = true; std::vector<std::string> order, titles; double longest = 0; bool streamed = false, missing = false;
	for (int i = 0; i < 3; i++) { Wait(100); double t = Now(); if (!PandoraAdvance()) missing = true; longest = std::max(longest, Now() - t); if (!FileOk(loadedFile)) missing = true; order.push_back(loadedFile); }
	dead = true; quietLog = false; int fresh = PandoraStationReady("SC"); printf("    dead now; %d songs ahead on the card\n", fresh); int again = 0; std::string last = loadedFile; bool twice = false;
	for (int i = 0; i < 40; i++) { Wait(100); double t = Now(); quietLog = i > 18; bool y = PandoraAdvance(); double d = Now() - t; longest = std::max(longest, d); if (!y || !FileOk(loadedFile)) { missing = true; printf("    song %d: %s\n", i, y ? loadedFile : "NONE"); } if (!strncmp(loadedFile, "http", 4)) streamed = true;
		for (auto &o : order) if (o == loadedFile) { again++; break; } if (last == loadedFile) twice = true; last = loadedFile; order.push_back(loadedFile); }
	quietLog = false; Check(!missing, "40 songs on, each one was a whole file on the card"); Check(!streamed, "none was streamed"); Check(again > 20, "old songs were played again"); Check(!twice, "never the same one twice in a row"); Check(longest < 14, "no gap was longer than 14 s"); printf("    longest gap %.1f s; %d of 40 played again\n", longest, again);
	PandoraSong ps; PandoraSongInfo(loadedFile, &ps); std::string bad1 = loadedFile; PandoraRateCurrent(false); bool back = false; quietLog = true; for (int i = 0; i < 25; i++) { Wait(70); PandoraAdvance(); if (bad1 == loadedFile) back = true; } quietLog = false; Check(!back, "a song that got a thumbs down is not played again");
	dead = false; rate = 1e6; Wait(120); int newOnes = 0; quietLog = true; for (int i = 0; i < 6; i++) { PandoraAdvance(); bool old = false; for (auto &o : order) old |= o == loadedFile; if (!old) newOnes++; order.push_back(loadedFile); Wait(70); } quietLog = false; Check(newOnes >= 5, "the link is back: new songs play again"); printf("    %d of 6 were new\n", newOnes);
	printf("\n8. A song given up half way goes on from there\n"); stallFrom = 0.3; ok = Start("SA", "Alpha Radio", -1, &took, &canc); quietLog = true; for (int i = 0; i < 6; i++) { Wait(100); PandoraAdvance(); } stallFrom = -1; Wait(60); quietLog = false; Check(Noted("going on from"), "the log shows it");
	printf("\n9. A skip just after a station started, while Pandora is asked for songs and does not answer (Dec 29)\n");
	rate = 1e6; ok = Start("SB", "Beta Radio", -1, &took, &canc); quietLog = true; for (int i = 0; i < 3; i++) { Wait(30); PandoraAdvance(); } Wait(60); ok = Start("SA", "Alpha Radio", -1, &took, &canc); Wait(60); quietLog = false;
	{ int left = PandoraStationReady("SB"); deadList = 200; dead = true; ok = Start("SB", "Beta Radio", -1, &took, &canc); Wait(13); int same = 0; double slow = 0; std::vector<std::string> had; had.push_back(loadedFile); int turns = std::min(left - 1, 4);
	for (int i = 0; i < turns; i++) { double t = Now(); PandoraAdvance(); slow = std::max(slow, Now() - t); for (auto &o : had) if (o == loadedFile) same++; had.push_back(loadedFile); Wait(6); }
	printf("    %d songs were on the card; %d skips, slowest %.1f s, %d played before\n", left, turns, slow, same); Check(turns >= 3 && !same && slow < 1.5, "each skip goes at once to a new song from the card"); dead = false; deadList = 25; }
	printf("\n10. Channel shuffle: 3 songs, then another channel; 24 channels, 12 of them played before\n");
	{ nStations = 24; dead = false; rate = 1e6; PandoraListStart(true); Wait(6); WiiSettings.pandoraShuffleSongs = 3; WiiSettings.pandoraShuffle = 1; WiiSettings.pandoraShuffleAll = 0; PandoraShuffleSwitched();
	ok = Start("SA", "A Radio", -1, &took, &canc); time_t tt = time(NULL); struct tm *tm = localtime(&tt); int md = (tm->tm_mon + 1) * 100 + tm->tm_mday; bool xmas = md <= 101 || md >= 1120; int reqs = listCalls;
	auto play = [&](int songs, double each, std::vector<std::string> &chan, std::vector<std::string> &files, double &slow, bool &gone) { for (int i = 0; i < songs; i++) { Wait(each); double t = Now(); if (!PandoraAdvance() || !FileOk(loadedFile)) gone = true; slow = std::max(slow, Now() - t); char st[64] = ""; PandoraPlaying(st, sizeof st); chan.push_back(st); files.push_back(loadedFile); } };
	std::vector<std::string> ch, fl; double slow = 0; bool gone = false; play(89, 120, ch, fl, slow, gone); int hops = 0, never = 0, own = 0, christ = 0, run = 1, longest = 1, shortest = 99, soon = 0, dup = 0; std::vector<std::string> legs; legs.push_back("SA");
	run = 1; std::string cur = "SA"; for (auto &x : ch) { if (x == cur) run++; else { hops++; longest = std::max(longest, run); shortest = std::min(shortest, run); run = 1; cur = x; legs.push_back(x); } if (x[1] >= 'M') never++; if (x == "SL") own++; if (x == "SK") christ++; }
	for (size_t i = 1; i < legs.size(); i++) for (size_t k = i > 4 ? i - 4 : 0; k < i; k++) soon += legs[i] == legs[k]; std::vector<std::string> u = fl; std::sort(u.begin(), u.end()); dup = u.size() - (std::unique(u.begin(), u.end()) - u.begin()); std::vector<std::string> d = legs; std::sort(d.begin(), d.end()); int kinds = std::unique(d.begin(), d.end()) - d.begin();
	printf("    channels: "); for (auto &l : legs) printf("%s ", l.c_str()); printf("\n    %d changes in 89 songs, %d to %d songs each, %d different channels; slowest change of song %.2f s; %d requests to Pandora\n", hops, shortest, longest, kinds, slow, listCalls - reqs);
	Check(!gone, "each song was a whole file on the card"); Check(hops >= 27 && longest <= 5 && shortest >= 3, "a new channel every 3 songs"); Check(soon == 0, "no channel comes back within the next four"); Check(!never && !own, "only channels played before, and not Pandora's own Shuffle"); Check(xmas || !christ, "no Christmas channel out of season"); Check(dup == 0, "no song twice"); Check(slow < 1.0, "no wait at a change"); Check(kinds >= 9, "all of them have their turn");
	char line[128]; Wait(60); PandoraShuffleText(line, sizeof line); printf("    the page says: %s\n", line); Check(strstr(line, ", then ") != NULL || strstr(line, "Next: "), "the page names the next channel");
	printf("    the link goes dead\n"); dead = true; ch.clear(); fl.clear(); slow = 0; gone = false; play(40, 120, ch, fl, slow, gone); std::vector<std::string> v = fl; std::sort(v.begin(), v.end()); int uniq = std::unique(v.begin(), v.end()) - v.begin(); printf("    40 songs, %d different; longest gap %.1f s\n", uniq, slow); std::sort(ch.begin(), ch.end()); int round = std::unique(ch.begin(), ch.end()) - ch.begin(); printf("    %d channels\n", round); Check(!gone && uniq >= 36 && slow < 14 && round >= 7, "without a connection it goes round the channels on the card");
	dead = false; Wait(700); WiiSettings.pandoraShuffleAll = 1; ch.clear(); play(60, 120, ch, fl, slow, gone); never = 0; for (auto &x : ch) if (x[1] >= 'M') never++; Check(!gone && never > 5, "with all channels, those never played come too");
	WiiSettings.pandoraShuffle = 0; PandoraShuffleSwitched(); ch.clear(); play(9, 60, ch, fl, slow, gone); bool stay = true; for (auto &x : ch) stay &= x == ch[0]; Check(stay && !gone, "switched off: it stays on its channel"); PandoraShuffleText(line, sizeof line); Check(!line[0], "and the page says nothing of it"); }
	printf("\n11. Another station is picked while a song plays: the music goes on until its first song is on the card\n");
	{ nStations = 24; dead = false; rate = 3e5; listDelay = 2; WiiSettings.pandoraShuffle = 0; PandoraListStart(true); Wait(6); ok = Start("SA", "A Radio", -1, &took, &canc); quietLog = true; Wait(150); quietLog = false; std::string was = loadedFile;
	pthread_t w; watching = 1; pthread_create(&w, NULL, Watch, NULL); int calls = listCalls; ok = Fetch("SP", "P Radio", -1, &took); watching = 0; pthread_join(w, NULL); char st[64] = ""; PandoraPlaying(st, sizeof st);
	printf("    took %.1f s; silent for %.1f s of it; %d request(s) to Pandora\n", took, silent, listCalls - calls); Check(ok && FileOk(loadedFile) && !strcmp(st, "SP"), "the new station plays, from the card"); Check(took > 8 && silent < 1.5, "the old song played until then"); Check(listCalls - calls == 1, "one request");
	Check(seen.phases[PANDORA_START_SONGS] > 0 && seen.phases[PANDORA_START_DOWNLOAD] > 0 && !seen.backwards && seen.maxHave > SIZE/2, "the box saw both steps and the progress");
	std::vector<std::string> f; f.push_back(loadedFile); bool bad = false; quietLog = true; for (int i = 0; i < 8; i++) { Wait(60); if (!PandoraAdvance() || !FileOk(loadedFile)) bad = true; PandoraPlaying(st, sizeof st); bad |= strcmp(st, "SP") != 0; f.push_back(loadedFile); } quietLog = false; std::sort(f.begin(), f.end()); Check(!bad && std::unique(f.begin(), f.end()) == f.end(), "and goes on with 8 more songs of its own, none twice");
	was = loadedFile; rate = 5e4; ok = Fetch("SQ", "Q Radio", 10, &took); PandoraPlaying(st, sizeof st); Check(!ok && took < 11 && was == loadedFile && FileOk(loadedFile) && !strcmp(st, "SP"), "Cancel: the old station just plays on");
	double t0 = Now(); ok = PandoraAdvance(); Check(ok && Now() - t0 < 1 && FileOk(loadedFile), "and its next song is there"); rate = 1e6;
	Fetch("SR", "R Radio", 0.5, &took); ok = Fetch("SS", "S Radio", -1, &took); PandoraPlaying(st, sizeof st); Check(ok && !strcmp(st, "SS") && FileOk(loadedFile), "one cancelled while Pandora is asked, another picked at once: that one plays");
	quietLog = true; Wait(150); quietLog = false; was = loadedFile; dead = true; pthread_t w2; watching = 1; pthread_create(&w2, NULL, Watch, NULL); ok = Fetch("ST", "T Radio", -1, &took); watching = 0; pthread_join(w2, NULL); Check(!ok && !strcmp(PandoraStartProblem(), "stand-in error") && silent < 0.1 && was == loadedFile, "no connection: it says so, and the music goes on"); printf("    after %.0f s\n", took); dead = false;
	WiiSettings.pandoraShuffle = 1; WiiSettings.pandoraShuffleSongs = 3; PandoraShuffleSwitched(); quietLog = true; Wait(100); for (int i = 0; i < 2; i++) { PandoraAdvance(); Wait(60); } quietLog = false; PandoraPlaying(st, sizeof st); std::string on = st; rate = 5e4; polling = 0;
	struct A { static void *Go(void *) { Wait(8); PandoraAdvance(); return NULL; } }; pthread_t a; pthread_create(&a, NULL, A::Go, NULL); ok = Fetch("SU", "U Radio", -1, &took); pthread_join(a, NULL); PandoraPlaying(st, sizeof st); Check(ok && !strcmp(st, "SU") && FileOk(loadedFile), "a song that ends meanwhile, with shuffle on: the picked station still comes"); rate = 1e6; WiiSettings.pandoraShuffle = 0; listDelay = 0.5; }

	printf("\n12. Signing in: the connection breaks twice\n");
	{ PandoraSignOut(); Wait(1); failLists = 2; int a0 = listAsks; double t0 = Now(); PandoraListStart(false); int tries = 0; while (PandoraListState(err, sizeof err) == PANDORA_LIST_WORKING) { tries = std::max(tries, PandoraListTry()); usleep(100000); }
	Check(PandoraListState(err, sizeof err) == PANDORA_LIST_READY && listAsks - a0 == 3 && tries >= 2, "the third round gets the stations, by itself"); printf("    after %.0f s\n", Now() - t0); }
	Case13();
	Case14();
	Case15();
	printf("\n%s\n", fails ? "FAILED" : "ALL OK"); ExitRequested = true; return fails != 0;
}
