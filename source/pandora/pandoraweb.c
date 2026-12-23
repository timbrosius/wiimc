/****************************************************************************
 * WiiMC (Tim's build)
 * pandoraweb.c - when each Pandora station was last played (tim46)
 *
 * The interface WiiMC plays Pandora through (pandora.c) does not say when a
 * station was last played. Pandora's website does: its station list is in
 * last-played order, with the time and pictures for each station. This signs
 * in to the website's interface and reads that list, nothing else.
 * Described at https://6xq.net/pandora-apidoc/rest/ (unofficial).
 *
 * The requests carry the account's password, so the transport must be a
 * certificate-checked https connection (http_post_headers is).
 ***************************************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "pandora.h"
#include "cJSON.h"

#define WEB_BASE   "https://www.pandora.com/api/v1/"
#define WEB_REPLY  (192*1024)
#define PAGE       25   // stations a request: each comes with a few kB of details
#define MAX_PAGES  12

#ifdef GEKKO
extern unsigned http_post_headers(const char *url, const char *headers, const char *body, char *buffer, unsigned maxsize);
extern const char *http_last_error(void);
static PandoraWebPostFn webPost = http_post_headers;
#else
static PandoraWebPostFn webPost = NULL;
#endif
static char webBase[256] = WEB_BASE;
static char webError[200] = "";
static char webToken[512] = "";  // from the last sign-in, used again while it works
static char csrf[24] = "";

void PandoraWebSetTransport(PandoraWebPostFn post, const char *base)
{
	webPost = post;
	if(base && base[0])
		snprintf(webBase, sizeof(webBase), "%s", base);
	webToken[0] = 0;
}

void PandoraWebForget(void)
{
	webToken[0] = 0;
}

const char *PandoraWebError(void)
{
	return webError;
}

double PandoraParseTime(const char *iso)
{
	int y, mo, d, h, mi, s, n = 0;
	if(!iso || sscanf(iso, "%4d-%2d-%2dT%2d:%2d:%2d%n", &y, &mo, &d, &h, &mi, &s, &n) != 6 || n == 0)
		return 0;
	if(y < 1990 || mo < 1 || mo > 12 || d < 1 || d > 31)
		return 0;
	const char *p = iso + n;
	if(*p == '.')
		for(p++; *p >= '0' && *p <= '9'; p++);
	int off = 0;
	if(*p == '+' || *p == '-')
	{
		int oh = 0, om = 0;
		if(sscanf(p + 1, "%2d:%2d", &oh, &om) == 2 || sscanf(p + 1, "%2d%2d", &oh, &om) == 2)
			off = (oh * 60 + om) * 60;
		if(*p == '-')
			off = -off;
	}
	// days since 1970 (proleptic Gregorian)
	int yy = mo <= 2 ? y - 1 : y;
	int era = yy / 400, yoe = yy - era * 400;
	int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	double days = (double)era * 146097 + doe - 719468;
	return days * 86400.0 + h * 3600 + mi * 60 + s - off;
}

static cJSON *WebCall(const char *method, cJSON *body)
{
	char url[400], headers[900];
	webError[0] = 0;
	if(!webPost)
	{
		snprintf(webError, sizeof(webError), "no transport");
		return NULL;
	}
	if(!csrf[0])
		snprintf(csrf, sizeof(csrf), "%08x%08x", (unsigned)time(NULL) * 2654435761u, (unsigned)rand());
	snprintf(url, sizeof(url), "%s%s", webBase, method);
	// the site only checks that the header and the cookie agree
	snprintf(headers, sizeof(headers), "Content-Type: application/json;charset=utf-8\r\nAccept: application/json\r\n"
		"Cookie: csrftoken=%s\r\nX-CsrfToken: %s\r\nX-AuthToken: %s\r\n", csrf, csrf, webToken);
	char *json = cJSON_PrintUnformatted(body);
	char *reply = (char *)malloc(WEB_REPLY);
	cJSON *root = NULL;
	if(json && reply)
	{
		unsigned n = webPost(url, headers, json, reply, WEB_REPLY);
		if(n == 0)
		{
#ifdef GEKKO
			snprintf(webError, sizeof(webError), "%s: %s", method, http_last_error());
#else
			snprintf(webError, sizeof(webError), "%s: no answer", method);
#endif
		}
		else
		{
			root = cJSON_Parse(reply);
			if(!root)
				snprintf(webError, sizeof(webError), "%s: %u bytes that could not be read", method, n);
		}
	}
	else
		snprintf(webError, sizeof(webError), "out of memory");
	free(json);
	free(reply);
	return root;
}

static const char *Str(cJSON *o, const char *key)
{
	cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
	return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}

static int WebLogin(const char *email, const char *password)
{
	webToken[0] = 0;
	cJSON *body = cJSON_CreateObject();
	cJSON_AddNullToObject(body, "existingAuthToken");
	cJSON_AddStringToObject(body, "username", email);
	cJSON_AddStringToObject(body, "password", password);
	cJSON_AddBoolToObject(body, "keepLoggedIn", 1);
	cJSON *root = WebCall("auth/login", body);
	cJSON_Delete(body);
	if(!root)
		return -1;
	snprintf(webToken, sizeof(webToken), "%s", Str(root, "authToken"));
	if(!webToken[0])
	{
		const char *msg = Str(root, "message");
		snprintf(webError, sizeof(webError), "sign-in: %.120s", msg[0] ? msg : "no token in the answer");
	}
	cJSON_Delete(root);
	return webToken[0] ? 0 : -1;
}

int PandoraWebStations(const char *email, const char *password, PandoraWebStationFn got, void *ctx)
{
	int seen = 0, fresh = 0;
	if(!webToken[0])
	{
		if(WebLogin(email, password) < 0)
			return -1;
		fresh = 1;
	}
	for(int page = 0; page < MAX_PAGES; page++)
	{
		cJSON *body = cJSON_CreateObject();
		cJSON_AddNumberToObject(body, "pageSize", PAGE);
		cJSON_AddNumberToObject(body, "startIndex", seen);
		cJSON *root = WebCall("station/getStations", body);
		cJSON_Delete(body);
		cJSON *list = cJSON_GetObjectItemCaseSensitive(root, "stations");
		if(!cJSON_IsArray(list))
		{
			cJSON_Delete(root);
			if(!webError[0])
				snprintf(webError, sizeof(webError), "station/getStations: no list in the answer");
			if(seen == 0 && !fresh) // the token from an earlier sign-in has run out
			{
				if(WebLogin(email, password) < 0)
					return -1;
				fresh = 1;
				page--;
				continue;
			}
			return seen > 0 ? seen : -1;
		}
		cJSON *st;
		int here = 0;
		cJSON_ArrayForEach(st, list)
		{
			here++;
			const char *id = Str(st, "stationId");
			if(!id[0])
				continue;
			const char *art = "";
			int bestSize = 0;
			cJSON *a;
			cJSON_ArrayForEach(a, cJSON_GetObjectItemCaseSensitive(st, "art"))
			{
				cJSON *sz = cJSON_GetObjectItemCaseSensitive(a, "size");
				int size = cJSON_IsNumber(sz) ? sz->valueint : 0;
				if(Str(a, "url")[0] && (bestSize == 0 || abs(size - 500) < abs(bestSize - 500)))
				{
					art = Str(a, "url");
					bestSize = size ? size : 1;
				}
			}
			got(id, PandoraParseTime(Str(st, "lastPlayed")), art, ctx);
		}
		seen += here;
		cJSON *tot = cJSON_GetObjectItemCaseSensitive(root, "totalStations");
		int total = cJSON_IsNumber(tot) ? tot->valueint : 0;
		cJSON_Delete(root);
		if(here == 0 || (total > 0 && seen >= total) || (total <= 0 && here < PAGE))
			break;
	}
	return seen;
}
