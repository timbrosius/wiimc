// test.c: a song opened and played over http by the player's own code (stream, cache2, http, demux_audio), as mplayer.c does it
#include <gccore.h>
#include <pthread.h>
#include <stdarg.h>
#include <signal.h>
#include <execinfo.h>
#include "config.h"
#include "mp_msg.h"
#include "stream/stream.h"
#include "stream/cache2.h"
#include "libmpdemux/demuxer.h"
#include "libmpdemux/stheader.h"
#undef usleep
#undef connect
double puih_speed = 1; int controlledbygui = 0, getMESS = 0, getWeird = 0, waitReload = 0, cntReconnect = 0, embedded_pic = 0, stream_cache_size = 8192; char fileplaying[4096]; unsigned char *global_buffer;
char *mplayer_version = "test"; const unsigned char ff_log2_tab[256]; const void *wiitls_roots; int wiitls_roots_num; 
static struct timespec t0; static double Now() { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec - t0.tv_sec + (t.tv_nsec - t0.tv_nsec) / 1e9; }
#define Say(...) (printf("%6.1f  ", Now()), printf(__VA_ARGS__), puts(""), fflush(stdout))
int verbose = 0; void mp_msg(int m, int l, const char *f, ...) { if (l > MSGL_WARN && !verbose) return; va_list a; va_start(a, f); printf("        "); vprintf(f, a); va_end(a); } int mp_msg_test(int a, int b) { return 0; }
int demux_info_add(demuxer_t *d, const char *o, const char *p) { return 0; } char *mp_asprintf(const char *f, ...) { return strdup(""); } size_t av_strlcpy(char *d, const char *s, size_t n) { return snprintf(d, n, "%s", s); }
void StreamLogNote(const char *f, ...) { va_list a; va_start(a, f); printf("        log: "); vprintf(f, a); puts(""); va_end(a); } void ShowProgress(const char *m, int d, int t) {} void CheckMplayerNetwork() {} void print_wave_header(void *w, int v) {} int demux_read_data(demux_stream_t *d, unsigned char *m, int l) { return 0; }
void *_mem2_memalign(u8 al, u32 n, const int a, const char *b, int c) { return memalign(al < 8 ? 32 : al, n); } char *av_base64_encode(char *o, int n, const uint8_t *i, int m) { return NULL; }
int net_connect(int fd, void *a, unsigned l) { return connect(fd, a, l) < 0 ? -errno : 0; }
int m_struct_set() { return 0; } void m_struct_free() {} void *m_struct_alloc() { return NULL; } const m_option_type_t m_option_type_custom_url;
#define INFO(n) const stream_info_t stream_info_##n = { #n, #n, "", "", NULL, { NULL } };
INFO(bd) INFO(udp) INFO(rtp) INFO(pnm) INFO(null) INFO(mf) INFO(ifo) INFO(ftp) INFO(file) INFO(ffmpeg) INFO(dvdnav) INFO(dvd) INFO(cue) INFO(asf)
static demux_stream_t dsa; static long packets = 0; void ds_add_packet(demux_stream_t *ds, demux_packet_t *dp) { packets++; free(dp->buffer); free(dp); }
sh_audio_t *new_sh_audio_aid(demuxer_t *d, int id, int aid, const char *lang) { sh_audio_t *s = calloc(1, sizeof *s); s->ds = &dsa; dsa.sh = s; return s; }
// the buffer thread, suspended and resumed as on the Wii
extern void *mplayercachethread(void *); static pthread_t ct, pt; static pthread_mutex_t cm = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cc = PTHREAD_COND_INITIALIZER; static int susp = 0;
void SuspendCacheThread() { pthread_mutex_lock(&cm); susp = 1; pthread_cond_broadcast(&cc); while (susp) pthread_cond_wait(&cc, &cm); pthread_mutex_unlock(&cm); }
void ResumeCacheThread() { pthread_mutex_lock(&cm); susp = 0; pthread_cond_broadcast(&cc); pthread_mutex_unlock(&cm); } bool CacheThreadSuspended() { return susp; }
static volatile const char *step = "start"; static volatile int done = 0;
static void Trace(int s) { void *b[30]; int n = backtrace(b, 30); backtrace_symbols_fd(b, n, 1); write(1, "\n", 1); }
extern const demuxer_desc_t demuxer_desc_audio;
static void PlayOne(const char *url, double playFor)
{
	int ff = 0; packets = 0; step = "open_stream"; stream_t *s = open_stream_full(url, STREAM_READ, NULL, &ff); Say("open_stream: %s", s ? "ok" : "FAILED"); if (!s) return; strcpy(fileplaying, url);
	step = "enable_cache"; int r = stream_enable_cache(s, stream_cache_size * 1024, stream_cache_size * 1024 * (0.2 / 100), stream_cache_size * 1024 * 0.5); Say("enable_cache: %d, eof %d", r, s->eof);
	if (r != 0) { step = "demux_open"; demuxer_t d; memset(&d, 0, sizeof d); memset(&dsa, 0, sizeof dsa); d.stream = s; d.audio = &dsa; d.video = d.sub = &dsa; int ok = demuxer_desc_audio.check_file(&d); Say("demux_open: %s", ok ? "ok" : "FAILED");
		if (ok) { step = "play"; double t = Now(); int gave = 0; while (Now() - t < playFor && controlledbygui != 2) { if (!demuxer_desc_audio.fill_buffer(&d, &dsa)) { gave = 1; break; } usleep(20000); } Say("play: %ld packets, %s", packets, gave ? "ended" : "stopped"); } }
	step = "free_stream"; free_stream(s); Say("free_stream done");
}
// the rest of WiiMC: its downloads and link checks open and close connections all the time, and the system
// gives them the lowest free number, so one just closed by the player is soon somebody else's
static int others = 0, port; static volatile long stolen = 0;
static void *Others(void *a) { struct sockaddr_in sa = { AF_INET, htons(port), { htonl(INADDR_LOOPBACK) } }; int block = (long)a;
	while (!done) { int fd = socket(AF_INET, SOCK_STREAM, 0); if (connect(fd, (void *)&sa, sizeof sa) == 0) { const char *q = "GET /quiet/x HTTP/1.0\r\n\r\n"; write(fd, q, strlen(q)); if (!block) fcntl(fd, F_SETFL, O_NONBLOCK);
		for (int i = 0; i < 100 && !done; i++) usleep(20000); } close(fd); }
	return NULL; }
static const char *urls[8]; static int nurl; static double playFor = 5;
static void *Player(void *a) { for (int i = 0; i < nurl; i++) { Say("--- %s", urls[i]); PlayOne(urls[i], playFor); if (controlledbygui == 2) { Say("told to stop: stopped"); break; } } step = "idle"; done = 1; return NULL; }
int main(int argc, char **argv) // t <stop after s> <url>...: exit 0 = came to an end by itself or when told to; 3 = stuck
{
	clock_gettime(CLOCK_MONOTONIC, &t0); signal(SIGUSR1, Trace); signal(SIGPIPE, SIG_IGN); global_buffer = memalign(32, 9 << 20); double stopAt = atof(argv[1]); for (int i = 2; i < argc; i++) urls[nurl++] = argv[i];
	pthread_create(&ct, NULL, mplayercachethread, NULL); usleep(50000); port = atoi(strstr(urls[0], "127.0.0.1:") + 10); if (getenv("OTHERS")) { pthread_t o; pthread_create(&o, NULL, Others, (void *)1L); usleep(100000); pthread_create(&o, NULL, Others, (void *)1L); } pthread_create(&pt, NULL, Player, NULL);
	while (!done && Now() < stopAt) usleep(20000); if (done) { Say("END by itself"); return 0; }
	Say("not finished after %.0f s: at \"%s\"; telling it to stop", stopAt, step); controlledbygui = 2; double t = Now(); while (!done && Now() - t < 60) usleep(20000);
	if (done) { Say("END %.1f s after being told", Now() - t); return 0; }
	Say("STUCK at \"%s\"; the player, then the buffer thread:", step); pthread_kill(pt, SIGUSR1); usleep(300000); pthread_kill(ct, SIGUSR1); usleep(300000); _exit(3);
}
