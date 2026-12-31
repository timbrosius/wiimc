/****************************************************************************
 * WiiMC (Tim's build) - Pandora
 * pandora.c
 *
 * See pandora.h. The protocol (method names, fields, the Android partner
 * credentials and keys, the encrypted sync time) follows pianobar's
 * libpiano (MIT licence, Lars-Dominik Braun and contributors).
 ***************************************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "pandora.h"
#include "blowfish.h"
#include "cJSON.h"

#define PARTNER_USER     "android"
#define PARTNER_PASSWORD "AC7IBG09A3DTSYM4R41UJWL07VLN8JI7"
#define PARTNER_DEVICE   "android-generic"
#define KEY_OUT          "6#26FRL$ZWD"   // encrypts requests
#define KEY_IN           "R=U!LH$O2B#"   // decrypts the sync time
#define DEFAULT_BASE     "https://tuner.pandora.com/services/json/"
#define REPLY_MAX        (256*1024)
#ifdef GEKKO // yt12: from the Wii's second memory; the main one is down to about 400 kB while a song plays
#include "../utils/mem2_manager.h"
#define REPLY_ALLOC(n) mem2_malloc(n, MEM2_OTHER)
#define REPLY_FREE(p)  mem2_free(p, MEM2_OTHER)
#else
#define REPLY_ALLOC(n) malloc(n)
#define REPLY_FREE(p)  free(p)
#endif

// Pandora error codes (pianobar's piano.h)
#define P_INVALID_AUTH_TOKEN 1001
#define P_INVALID_LOGIN      1002

#ifdef GEKKO
extern unsigned http_post(const char *url, const char *body, char *buffer, unsigned maxsize);
static PandoraPostFn transport = http_post;
extern volatile int http_cancel; // tim57: the user cancelled a station that was starting
#define CANCELLED http_cancel
#else
static PandoraPostFn transport = NULL;
#define CANCELLED 0
#endif
static const char *(*transportError)(void) = NULL;
static char baseUrl[256] = DEFAULT_BASE;

static BlowfishCtx bfOut, bfIn;
static int keysReady = 0;

static long timeOffset;           // our clock minus Pandora's
static char partnerToken[256];
static int partnerId;
static char userToken[256];
static char userId[64];
static int loggedIn = 0;
static char savedEmail[256], savedPassword[256];
static int mp3Refused = 0;        // Pandora rejected the request for MP3 copies

static char errorText[256];
static int lastCode;

void PandoraSetTransport(PandoraPostFn post, const char *base)
{
	transport = post;
	if(base && base[0])
		snprintf(baseUrl, sizeof(baseUrl), "%s", base);
}

void PandoraSetTransportError(const char *(*fn)(void))
{
	transportError = fn;
}

const char *PandoraError(void)
{
	return errorText;
}

int PandoraErrorCode(void) // Tim's build: Pandora's own error code; -1 = no reply from Pandora
{
	return lastCode;
}

static void SetError(const char *fmt, const char *detail)
{
	snprintf(errorText, sizeof(errorText), fmt, detail ? detail : "");
}

static void Keys(void)
{
	if(keysReady)
		return;
	bf_init(&bfOut, (const unsigned char *)KEY_OUT, strlen(KEY_OUT));
	bf_init(&bfIn, (const unsigned char *)KEY_IN, strlen(KEY_IN));
	keysReady = 1;
}

/****************************************************************************
 * Helpers
 ***************************************************************************/

static char *Encrypt(const char *s)
{
	size_t len = strlen(s);
	size_t padded = (len + 7) & ~(size_t)7;
	unsigned char *buf = (unsigned char *)calloc(padded ? padded : 8, 1);
	char *hex = (char *)malloc(padded * 2 + 1);
	if(!buf || !hex) { free(buf); free(hex); return NULL; }
	memcpy(buf, s, len);
	bf_encrypt(&bfOut, buf, padded);
	for(size_t i = 0; i < padded; i++)
		sprintf(hex + i*2, "%02x", buf[i]);
	hex[padded*2] = 0;
	free(buf);
	return hex;
}

static int HexVal(char c)
{
	if(c >= '0' && c <= '9') return c - '0';
	if(c >= 'a' && c <= 'f') return c - 'a' + 10;
	if(c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

// decrypts a hex string; returns malloc'd bytes (NUL-terminated) and length
static unsigned char *Decrypt(const char *hex, size_t *outLen)
{
	size_t n = strlen(hex) / 2;
	if(n == 0 || n % 8)
		return NULL;
	unsigned char *b = (unsigned char *)calloc(n + 1, 1);
	if(!b)
		return NULL;
	for(size_t i = 0; i < n; i++)
	{
		int hi = HexVal(hex[i*2]), lo = HexVal(hex[i*2+1]);
		if(hi < 0 || lo < 0) { free(b); return NULL; }
		b[i] = (unsigned char)(hi << 4 | lo);
	}
	bf_decrypt(&bfIn, b, n);
	*outLen = n;
	return b;
}

static void UrlEncode(const char *in, char *out, size_t max)
{
	static const char hexd[] = "0123456789ABCDEF";
	size_t o = 0;
	for(; *in && o + 4 < max; in++)
	{
		unsigned char c = (unsigned char)*in;
		if((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
			out[o++] = c;
		else
		{
			out[o++] = '%';
			out[o++] = hexd[c >> 4];
			out[o++] = hexd[c & 15];
		}
	}
	out[o] = 0;
}

static void CopyStr(cJSON *obj, const char *key, char *dst, size_t max)
{
	cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
	dst[0] = 0;
	if(cJSON_IsString(v) && v->valuestring)
		snprintf(dst, max, "%s", v->valuestring);
}

static const char *Explain(int code, const char *message, const char *method)
{
	switch(code)
	{
		case 0: return "Pandora reported an internal error. Try again.";
		case 1: return "Pandora is down for maintenance. Try again later.";
		case 12: return "Pandora isn't available in this country.";
		case 13: return "Pandora says the connection is too slow.";
		case P_INVALID_LOGIN:
		case 1011:
		case 1012: return "Wrong Pandora email or password. Check them in Settings > Online.";
		case 1003: return "Pandora didn't allow this account to listen.";
		case 1006: return "That station no longer exists.";
		case 1039: return "Pandora wants a short break before more songs. Try again in a few minutes.";
		case 1000: return "Pandora is read-only right now. Try again later.";
		default: break;
	}
	static char buf[200];
	snprintf(buf, sizeof(buf), "Pandora error %d%s%s%s%s", code,
		method && method[0] ? " in " : "", method ? method : "",
		message && message[0] ? ": " : "", message ? message : "");
	return buf;
}

/****************************************************************************
 * One API call. body is the JSON to send; encrypt for everything but the
 * partner login. On success returns the parsed reply's "result" owner (the
 * whole reply; the caller deletes it) and sets *result.
 ***************************************************************************/
static int maxTries = 3;
void PandoraSetTries(int n)
{
	maxTries = n < 1 ? 1 : n;
}

static cJSON *Call(const char *query, cJSON *body, int encrypt, cJSON **result)
{
	char url[1024];
	char *json = NULL, *post = NULL, *reply = NULL;
	cJSON *root = NULL;

	lastCode = -1;
	*result = NULL;

	if(!transport)
	{
		SetError("No network transport%s", "");
		return NULL;
	}

	snprintf(url, sizeof(url), "%s?%s", baseUrl, query);
	json = cJSON_PrintUnformatted(body);
	if(!json)
	{
		SetError("Out of memory%s", "");
		return NULL;
	}
	post = encrypt ? Encrypt(json) : json;
	if(encrypt)
		free(json);
	if(!post)
	{
		SetError("Out of memory%s", "");
		return NULL;
	}

	reply = (char *)REPLY_ALLOC(REPLY_MAX);
	if(!reply)
	{
		free(post);
		SetError("Out of memory%s", "");
		return NULL;
	}

	// A request that never reached Pandora or got no answer is tried again: on the Wii
	// the first try after start-up often fails (name lookup, a connection that stalls)
	// and the next one works. Up to 3 tries, none started later than 45 s after the first.
	unsigned n = 0;
	time_t began = time(NULL);
	for(int attempt = 0; attempt < maxTries; attempt++)
	{
		n = transport(url, post, reply, REPLY_MAX);
		if(n != 0 || time(NULL) - began >= 45 || CANCELLED)
			break;
		if(attempt < maxTries - 1)
			usleep(1500000);
	}
	free(post);

	if(n == 0)
	{
		const char *why = transportError ? transportError() : "";
		if(why && why[0])
			SetError("Couldn't reach Pandora: %s", why);
		else
			SetError("Couldn't reach Pandora. Check the Wii's internet connection.%s", "");
		REPLY_FREE(reply);
		return NULL;
	}

	root = cJSON_Parse(reply);
	REPLY_FREE(reply);
	if(!root)
	{
		SetError("Pandora sent a reply that couldn't be read.%s", "");
		return NULL;
	}

	cJSON *stat = cJSON_GetObjectItemCaseSensitive(root, "stat");
	if(!cJSON_IsString(stat) || strcmp(stat->valuestring, "ok") != 0)
	{
		cJSON *code = cJSON_GetObjectItemCaseSensitive(root, "code");
		cJSON *msg = cJSON_GetObjectItemCaseSensitive(root, "message");
		lastCode = cJSON_IsNumber(code) ? code->valueint : -1;
		char method[48] = "";
		const char *m = strstr(query, "method=");
		if(m)
			sscanf(m + 7, "%47[^&]", method); // which call failed, for the error message
		SetError("%s", Explain(lastCode, cJSON_IsString(msg) ? msg->valuestring : NULL, method));
		cJSON_Delete(root);
		return NULL;
	}

	*result = cJSON_GetObjectItemCaseSensitive(root, "result");
	return root;
}

/****************************************************************************
 * Sign-in
 ***************************************************************************/

static int DoLogin(void)
{
	cJSON *body, *res, *root;
	char query[512], enc[512];

	Keys();
	loggedIn = 0;

	// 1. partner login (plain JSON over https)
	body = cJSON_CreateObject();
	cJSON_AddStringToObject(body, "username", PARTNER_USER);
	cJSON_AddStringToObject(body, "password", PARTNER_PASSWORD);
	cJSON_AddStringToObject(body, "deviceModel", PARTNER_DEVICE);
	cJSON_AddStringToObject(body, "version", "5");
	cJSON_AddBoolToObject(body, "includeUrls", 1);
	root = Call("method=auth.partnerLogin", body, 0, &res);
	cJSON_Delete(body);
	if(!root)
		return -1;

	char syncHex[256];
	CopyStr(res, "syncTime", syncHex, sizeof(syncHex));
	CopyStr(res, "partnerAuthToken", partnerToken, sizeof(partnerToken));
	cJSON *pid = cJSON_GetObjectItemCaseSensitive(res, "partnerId");
	partnerId = cJSON_IsNumber(pid) ? pid->valueint : (cJSON_IsString(pid) ? atoi(pid->valuestring) : 0);
	cJSON_Delete(root);

	size_t n = 0;
	unsigned char *sync = Decrypt(syncHex, &n);
	if(!sync || n <= 4 || !partnerToken[0])
	{
		free(sync);
		SetError("Pandora's sign-in reply couldn't be read.%s", "");
		return -1;
	}
	// the first four bytes are padding (pianobar)
	timeOffset = (long)time(NULL) - (long)strtoul((char *)sync + 4, NULL, 0);
	free(sync);

	// 2. user login
	UrlEncode(partnerToken, enc, sizeof(enc));
	snprintf(query, sizeof(query), "method=auth.userLogin&auth_token=%s&partner_id=%d", enc, partnerId);
	body = cJSON_CreateObject();
	cJSON_AddStringToObject(body, "loginType", "user");
	cJSON_AddStringToObject(body, "username", savedEmail);
	cJSON_AddStringToObject(body, "password", savedPassword);
	cJSON_AddStringToObject(body, "partnerAuthToken", partnerToken);
	cJSON_AddNumberToObject(body, "syncTime", (double)((long)time(NULL) - timeOffset));
	root = Call(query, body, 1, &res);
	cJSON_Delete(body);
	if(!root)
	{
		if(lastCode == P_INVALID_LOGIN) // ambiguous code: at this step it means the user's login
			SetError("%s", Explain(1012, NULL, NULL));
		return -1;
	}

	CopyStr(res, "userId", userId, sizeof(userId));
	CopyStr(res, "userAuthToken", userToken, sizeof(userToken));
	cJSON_Delete(root);

	if(!userId[0] || !userToken[0])
	{
		SetError("Pandora's sign-in reply couldn't be read.%s", "");
		return -1;
	}
	loggedIn = 1;
	errorText[0] = 0;
	return 0;
}

int PandoraLogin(const char *email, const char *password)
{
	if(!email || !email[0] || !password || !password[0])
	{
		SetError("Enter your Pandora email and password in Settings > Online.%s", "");
		return -1;
	}
	snprintf(savedEmail, sizeof(savedEmail), "%s", email);
	snprintf(savedPassword, sizeof(savedPassword), "%s", password);
	return DoLogin();
}

int PandoraLoggedIn(void)
{
	return loggedIn;
}

void PandoraLogout(void)
{
	loggedIn = 0;
	userToken[0] = userId[0] = partnerToken[0] = 0;
	memset(savedPassword, 0, sizeof(savedPassword));
}

// A signed-in call; signs in again once if Pandora says the session expired.
// body gets the standard fields added. Takes ownership of body.
static cJSON *UserCall(const char *method, cJSON *body, cJSON **result)
{
	for(int attempt = 0; attempt < 2; attempt++)
	{
		if(!loggedIn)
		{
			if(!savedEmail[0] || DoLogin() < 0)
			{
				cJSON_Delete(body);
				return NULL;
			}
		}

		char query[1024], enc[512];
		UrlEncode(userToken, enc, sizeof(enc));
		snprintf(query, sizeof(query), "method=%s&auth_token=%s&partner_id=%d&user_id=%s",
			method, enc, partnerId, userId);

		cJSON_DeleteItemFromObject(body, "userAuthToken");
		cJSON_DeleteItemFromObject(body, "syncTime");
		cJSON_AddStringToObject(body, "userAuthToken", userToken);
		cJSON_AddNumberToObject(body, "syncTime", (double)((long)time(NULL) - timeOffset));

		cJSON *root = Call(query, body, 1, result);
		if(root)
		{
			cJSON_Delete(body);
			return root;
		}
		if(lastCode != P_INVALID_AUTH_TOKEN)
			break;
		loggedIn = 0; // session expired: sign in again and retry
	}
	cJSON_Delete(body);
	return NULL;
}

/****************************************************************************
 * Stations
 ***************************************************************************/

// a time given as a number, a numeric string or {"time": number}
static double TimeField(cJSON *obj, const char *key)
{
	cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
	if(cJSON_IsObject(v))
		v = cJSON_GetObjectItemCaseSensitive(v, "time");
	if(cJSON_IsNumber(v))
		return v->valuedouble;
	if(cJSON_IsString(v) && v->valuestring)
		return atof(v->valuestring);
	return 0;
}

static char stationDump[1100] = "";

void PandoraSetStationDump(const char *path)
{
	snprintf(stationDump, sizeof(stationDump), "%s", path ? path : "");
}

static int InRecent(const char *token, const char *recent)
{
	size_t len = strlen(token);
	const char *p = recent;
	while(p && *p && len > 0)
	{
		const char *end = strchr(p, ',');
		size_t l = end ? (size_t)(end - p) : strlen(p);
		if(l == len && strncmp(p, token, len) == 0)
			return 1;
		p += l;
		if(*p == ',') p++;
	}
	return 0;
}

void PandoraOrderStations(PandoraStation *list, int count, const char *recent)
{
	if(!list || count < 2)
		return;

	PandoraStation *out = (PandoraStation *)malloc(count * sizeof(PandoraStation));
	char *used = (char *)calloc(count, 1);
	if(!out || !used)
	{
		free(out); free(used);
		return;
	}
	int n = 0;

	for(int i = 0; i < count; i++) // Shuffle stays on top
		if(list[i].isQuickMix) { out[n++] = list[i]; used[i] = 1; }

	int serverTimes = 0;
	for(int i = 0; i < count; i++)
		if(list[i].lastPlayed > 0) serverTimes = 1;

	if(serverTimes)
	{
		// Pandora's own times: newest first; never-played stations keep their order at the end
		for(;;)
		{
			int best = -1;
			for(int i = 0; i < count; i++)
				if(!used[i] && list[i].lastPlayed > 0 && (best < 0 || list[i].lastPlayed > list[best].lastPlayed))
					best = i;
			if(best < 0)
				break;
			out[n++] = list[best]; used[best] = 1;
		}
	}
	else if(recent)
	{
		// Stations made in the last two weeks and not yet played on this console come first,
		// newest first: a station just added on the phone is then at the top of the list
		// (Pandora does not tell this interface when a station was last played anywhere).
		double fresh = ((double)time(NULL) - 14*24*3600.0) * 1000.0;
		for(;;)
		{
			int best = -1;
			for(int i = 0; i < count; i++)
				if(!used[i] && list[i].created > fresh && !InRecent(list[i].token, recent) &&
					(best < 0 || list[i].created > list[best].created))
					best = i;
			if(best < 0)
				break;
			out[n++] = list[best]; used[best] = 1;
		}

		// stations played on this console, newest first
		const char *p = recent;
		while(*p)
		{
			const char *end = strchr(p, ',');
			size_t len = end ? (size_t)(end - p) : strlen(p);
			for(int i = 0; i < count && len > 0; i++)
				if(!used[i] && strlen(list[i].token) == len && strncmp(list[i].token, p, len) == 0)
				{
					out[n++] = list[i]; used[i] = 1;
					break;
				}
			p += len;
			if(*p == ',') p++;
		}
	}

	for(int i = 0; i < count; i++) // everything else, in Pandora's order
		if(!used[i]) out[n++] = list[i];

	memcpy(list, out, count * sizeof(PandoraStation));
	free(out); free(used);
}

void PandoraRememberStation(char *recent, int max, const char *token)
{
	if(!recent || max < 2 || !token || !token[0] || strchr(token, ','))
		return;
	size_t tlen = strlen(token);
	if((int)tlen >= max)
		return;

	char *old = strdup(recent);
	if(!old)
		return;
	strcpy(recent, token);
	size_t used = tlen;

	for(const char *p = old; *p; )
	{
		const char *end = strchr(p, ',');
		size_t len = end ? (size_t)(end - p) : strlen(p);
		int same = len == tlen && strncmp(p, token, len) == 0;
		if(len > 0 && !same)
		{
			if(used + 1 + len >= (size_t)max)
				break; // full: the oldest fall off
			recent[used++] = ',';
			memcpy(recent + used, p, len);
			used += len;
			recent[used] = 0;
		}
		p += len;
		if(*p == ',') p++;
	}
	free(old);
}

int PandoraGetStations(PandoraStation **list)
{
	cJSON *res;
	*list = NULL;

	cJSON *body = cJSON_CreateObject();
	cJSON_AddBoolToObject(body, "returnAllStations", 1);
	cJSON_AddBoolToObject(body, "includeStationArtUrl", 1); // tim46
	cJSON_AddStringToObject(body, "stationArtSize", "W130H130");
	cJSON *root = UserCall("user.getStationList", body, &res);
	if(!root && lastCode >= 0 && lastCode != P_INVALID_LOGIN)
	{
		// Pandora answered, but not with a list: ask again without the pictures
		body = cJSON_CreateObject();
		cJSON_AddBoolToObject(body, "returnAllStations", 1);
		root = UserCall("user.getStationList", body, &res);
	}
	if(!root)
		return -1;

	cJSON *stations = cJSON_GetObjectItemCaseSensitive(res, "stations");
	int n = cJSON_GetArraySize(stations);
	PandoraStation *out = (PandoraStation *)calloc(n > 0 ? n : 1, sizeof(PandoraStation));
	if(!out)
	{
		cJSON_Delete(root);
		SetError("Out of memory%s", "");
		return -1;
	}

	int count = 0;
	cJSON *s;
	cJSON_ArrayForEach(s, stations)
	{
		PandoraStation *st = &out[count];
		CopyStr(s, "stationName", st->name, sizeof(st->name));
		CopyStr(s, "stationToken", st->token, sizeof(st->token));
		st->isQuickMix = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(s, "isQuickMix"));
		// The documented API has no last-played time; newer replies might. Take it if present.
		static const char *names[] = { "lastPlayed", "lastPlayedTime", "timeLastPlayed", "lastListened", NULL };
		st->lastPlayed = 0;
		for(int k = 0; names[k] && st->lastPlayed <= 0; k++)
			st->lastPlayed = TimeField(s, names[k]);
		st->created = TimeField(s, "dateCreated");
		CopyStr(s, "artUrl", st->art, sizeof(st->art));
		CopyStr(s, "stationId", st->id, sizeof(st->id));
		if(st->token[0])
			count++;
	}

	if(stationDump[0]) // the list as Pandora sent it, for a look at what it tells us
	{
		char *txt = cJSON_Print(stations);
		if(txt)
		{
			FILE *f = fopen(stationDump, "w");
			if(f)
			{
				fputs(txt, f);
				fclose(f);
			}
			free(txt);
		}
	}
	cJSON_Delete(root);

	// Shuffle first, like the Pandora app
	for(int i = 1; i < count; i++)
		if(out[i].isQuickMix)
		{
			PandoraStation t = out[i];
			memmove(&out[1], &out[0], i * sizeof(PandoraStation));
			out[0] = t;
			break;
		}

	*list = out;
	return count;
}

/****************************************************************************
 * tim46: an album cover for a station, from what the station was made from.
 * station.getStation with includeExtendedAttributes lists the seeds
 * (music.songs, music.artists) and the liked songs (feedback.thumbsUp).
 ***************************************************************************/
int PandoraGetSeedArt(const char *stationToken, char *cover, int coverMax, char *artist, int artistMax)
{
	cJSON *res;
	cover[0] = 0;
	artist[0] = 0;
	cJSON *body = cJSON_CreateObject();
	cJSON_AddStringToObject(body, "stationToken", stationToken);
	cJSON_AddBoolToObject(body, "includeExtendedAttributes", 1);
	cJSON *root = UserCall("station.getStation", body, &res);
	if(!root)
		return -1;

	cJSON *music = cJSON_GetObjectItemCaseSensitive(res, "music");
	cJSON *it;
	cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(music, "artists"))
		if(!artist[0])
			CopyStr(it, "artistName", artist, artistMax);
	cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(music, "songs"))
	{
		if(!artist[0])
			CopyStr(it, "artistName", artist, artistMax);
		if(!cover[0])
			CopyStr(it, "artUrl", cover, coverMax);
	}
	if(!cover[0] && artist[0])
	{
		char name[128];
		cJSON *feedback = cJSON_GetObjectItemCaseSensitive(res, "feedback");
		cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(feedback, "thumbsUp"))
		{
			CopyStr(it, "artistName", name, sizeof(name));
			if(!cover[0] && strcasecmp(name, artist) == 0)
				CopyStr(it, "albumArtUrl", cover, coverMax);
		}
	}
	cJSON_Delete(root);
	return 0;
}

long PandoraClockOffset(void)
{
	return timeOffset;
}

/****************************************************************************
 * Songs
 ***************************************************************************/

static void PickAudio(cJSON *item, PandoraSong *song)
{
	// 1. an extra MP3 copy, if Pandora gave one (we ask for it; MP3 is what
	//    the Wii plays most reliably)
	cJSON *extra = cJSON_GetObjectItemCaseSensitive(item, "additionalAudioUrl");
	if(cJSON_IsArray(extra))
		extra = cJSON_GetArrayItem(extra, 0);
	if(cJSON_IsString(extra) && extra->valuestring[0])
	{
		snprintf(song->audioUrl, sizeof(song->audioUrl), "%s", extra->valuestring);
		strcpy(song->format, "mp3");
		song->bitrate = 128;
		return;
	}

	// 2. otherwise the best of the standard copies, MP3 preferred
	static const char *qualities[] = { "highQuality", "mediumQuality", "lowQuality" };
	cJSON *map = cJSON_GetObjectItemCaseSensitive(item, "audioUrlMap");
	cJSON *best = NULL;
	for(int pass = 0; pass < 2 && !best; pass++)
	{
		for(int q = 0; q < 3; q++)
		{
			cJSON *e = cJSON_GetObjectItemCaseSensitive(map, qualities[q]);
			cJSON *enc = cJSON_GetObjectItemCaseSensitive(e, "encoding");
			cJSON *u = cJSON_GetObjectItemCaseSensitive(e, "audioUrl");
			if(!cJSON_IsString(u) || !u->valuestring[0])
				continue;
			if(pass == 0 && !(cJSON_IsString(enc) && strcmp(enc->valuestring, "mp3") == 0))
				continue;
			best = e;
			break;
		}
	}
	if(!best)
		return;

	CopyStr(best, "audioUrl", song->audioUrl, sizeof(song->audioUrl));
	CopyStr(best, "encoding", song->format, sizeof(song->format));
	cJSON *br = cJSON_GetObjectItemCaseSensitive(best, "bitrate");
	song->bitrate = cJSON_IsString(br) ? atoi(br->valuestring) : (cJSON_IsNumber(br) ? br->valueint : 0);
}

int PandoraGetPlaylist(const char *stationToken, PandoraSong **songs)
{
	cJSON *res = NULL, *root = NULL;
	*songs = NULL;

	for(int tryMp3 = mp3Refused ? 0 : 1; tryMp3 >= 0; tryMp3--)
	{
		cJSON *body = cJSON_CreateObject();
		cJSON_AddStringToObject(body, "stationToken", stationToken);
		cJSON_AddBoolToObject(body, "includeTrackLength", 1);
		if(tryMp3)
			cJSON_AddStringToObject(body, "additionalAudioUrl", "HTTP_128_MP3");
		root = UserCall("station.getPlaylist", body, &res);
		if(root)
			break;
		// "parameter" or "not allowed" errors: this account can't have the MP3 copy
		if(tryMp3 && (lastCode == 8 || lastCode == 9 || lastCode == 10 || lastCode == 1008))
		{
			mp3Refused = 1;
			continue;
		}
		return -1;
	}
	if(!root)
		return -1;

	cJSON *items = cJSON_GetObjectItemCaseSensitive(res, "items");
	int n = cJSON_GetArraySize(items);
	PandoraSong *out = (PandoraSong *)calloc(n > 0 ? n : 1, sizeof(PandoraSong));
	if(!out)
	{
		cJSON_Delete(root);
		SetError("Out of memory%s", "");
		return -1;
	}

	int count = 0;
	cJSON *it;
	cJSON_ArrayForEach(it, items)
	{
		// ads have no artist (pianobar skips them the same way)
		if(!cJSON_GetObjectItemCaseSensitive(it, "artistName"))
			continue;
		PandoraSong *s = &out[count];
		CopyStr(it, "artistName", s->artist, sizeof(s->artist));
		CopyStr(it, "albumName", s->album, sizeof(s->album));
		CopyStr(it, "songName", s->title, sizeof(s->title));
		CopyStr(it, "trackToken", s->trackToken, sizeof(s->trackToken));
		CopyStr(it, "stationId", s->stationToken, sizeof(s->stationToken));
		if(!s->stationToken[0])
			snprintf(s->stationToken, sizeof(s->stationToken), "%s", stationToken);
		CopyStr(it, "albumArtUrl", s->coverArt, sizeof(s->coverArt));
		cJSON *len = cJSON_GetObjectItemCaseSensitive(it, "trackLength");
		s->length = cJSON_IsNumber(len) ? len->valueint : 0;
		cJSON *rating = cJSON_GetObjectItemCaseSensitive(it, "songRating");
		s->rating = cJSON_IsNumber(rating) && rating->valueint == 1;
		PickAudio(it, s);
		if(s->audioUrl[0])
			count++;
	}
	cJSON_Delete(root);

	if(count == 0)
	{
		free(out);
		SetError("Pandora sent no playable songs.%s", "");
		return -1;
	}
	*songs = out;
	return count;
}

int PandoraRate(const PandoraSong *song, int love)
{
	cJSON *res;
	cJSON *body = cJSON_CreateObject();
	cJSON_AddStringToObject(body, "stationToken", song->stationToken);
	cJSON_AddStringToObject(body, "trackToken", song->trackToken);
	cJSON_AddBoolToObject(body, "isPositive", love ? 1 : 0);
	cJSON *root = UserCall("station.addFeedback", body, &res);
	if(!root)
		return -1;
	cJSON_Delete(root);
	return 0;
}
