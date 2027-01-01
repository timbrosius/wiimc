/****************************************************************************
 * WiiMC - Tim's build
 * ytclient.c (see ytclient.h)
 ***************************************************************************/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "ytclient.h"
#include "../pandora/cJSON.h"

#define API "https://www.youtube.com/youtubei/v1/"
#define PLAYER_MAX (640*1024) // it was 93 kB for the test film; long films with many languages have more
#define SEARCH_MAX (96*1024)  // it was 6 kB

// What to send of the search's answer (all of it is nearly 1 MB)
#define SEARCH_FIELDS "contents.twoColumnSearchResultsRenderer.primaryContents.sectionListRenderer.contents(" \
	"itemSectionRenderer.contents.videoRenderer(videoId,title.runs.text,lengthText.simpleText,ownerText.runs.text)," \
	"continuationItemRenderer)"

typedef struct { char name[32], version[32], number[8], agent[200], device[300]; } Client;

// As of December 2026: gives plain H.264 and AAC files without an account
static Client main_ = { "VISIONOS", "1.02", "101",
	"Mozilla/5.0 (Macintosh; Intel Mac OS X 15_7_3) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.0 Safari/605.1.15",
	"\"deviceMake\":\"Apple\",\"deviceModel\":\"RealityDevice17,1\",\"osName\":\"visionOS\",\"osVersion\":\"26.5.23O471\"" };
// asked when the first one refuses (it does for videos "made for kids")
static const Client second_ = { "IOS_PRODUCER", "0.147.945", "92",
	"com.google.ios.youtubeproducer/0.147.945 (iPhone16,2; U; CPU iOS 18_3_2 like Mac OS X;)",
	"\"deviceMake\":\"Apple\",\"deviceModel\":\"iPhone16,2\",\"osName\":\"iPhone\",\"osVersion\":\"18.3.2.22D82\"" };
// yt17: for live streams, when neither of the two gives an address. (It may stop after 30 seconds: YouTube
// asks this app for a proof token then, which the Wii can't make.)
static const Client third_ = { "IOS", "21.26.4", "5",
	"com.google.ios.youtube/21.26.4 (iPhone16,2; U; CPU iOS 18_3_2 like Mac OS X;)",
	"\"deviceMake\":\"Apple\",\"deviceModel\":\"iPhone16,2\",\"osName\":\"iPhone\",\"osVersion\":\"18.3.2.22D82\"" };
static char webVersion[32] = "2.20260708.00.00";

static YtPostFn post_ = NULL;
static const char *(*postError_)(void) = NULL;
static void (*note_)(const char *) = NULL;
static char error_[200] = "";
static char visitor_[1200] = "";

void YtClientInit(YtPostFn post, const char *(*postError)(void), void (*note)(const char *text)) { post_ = post; postError_ = postError; note_ = note; }
const char *YtClientError(void) { return error_; }
void YtClientForget(void) { visitor_[0] = 0; }
static int turn_ = 0;
void YtClientTurn(int other) { turn_ = other; }
static char lines_[8] = "";
int YtClientLines(void) { return atoi(lines_); }

void YtClientSettings(const char *t)
{
	static const struct { const char *key; char *to; int size; } keys[] = {
		{ "name", main_.name, sizeof(main_.name) }, { "version", main_.version, sizeof(main_.version) },
		{ "number", main_.number, sizeof(main_.number) }, { "agent", main_.agent, sizeof(main_.agent) },
		{ "device", main_.device, sizeof(main_.device) }, { "webversion", webVersion, sizeof(webVersion) },
		{ "lines", lines_, sizeof(lines_) } };
	while(t && *t)
	{
		const char *end = strpbrk(t, "\r\n"), *eq, *k = t; int i, kl, vl;
		if(!end) end = t + strlen(t);
		eq = memchr(t, '=', end - t);
		if(eq && *t != '#')
		{
			const char *v = eq + 1, *ve = end;
			for(kl = eq - k; kl > 0 && isspace((unsigned char)k[kl-1]); kl--) ;
			while(v < ve && isspace((unsigned char)*v)) v++;
			while(ve > v && isspace((unsigned char)ve[-1])) ve--;
			vl = ve - v;
			for(i = 0; i < (int)(sizeof(keys) / sizeof(keys[0])); i++)
				if((int)strlen(keys[i].key) == kl && strncmp(keys[i].key, k, kl) == 0 && vl > 0 && vl < keys[i].size)
				{
					memcpy(keys[i].to, v, vl); keys[i].to[vl] = 0;
				}
		}
		t = end + strspn(end, "\r\n");
	}
}

// Text for the Wii's font: no emoji and other pictures, no double spaces
static void Plain(char *out, int size, const char *in)
{
	int n = 0;
	while(in && *in)
	{
		unsigned char c = *in; int l = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4, i, skip = l == 4;
		for(i = 1; i < l; i++) if(((unsigned char)in[i] & 0xC0) != 0x80) break;
		if(i < l) { in += i; continue; } // broken letter
		if(l == 3)
		{
			unsigned u = (c & 15) << 12 | (in[1] & 63) << 6 | (in[2] & 63);
			if((u >= 0x2190 && u <= 0x2BFF) || (u >= 0xFE00 && u <= 0xFE0F) || (u >= 0x200B && u <= 0x200F) || (u >= 0xE000 && u <= 0xF8FF)) skip = 1;
		}
		if(l == 1 && c < 32) { c = ' '; }
		if(l == 1 && c == ' ' && (n == 0 || out[n-1] == ' ')) skip = 1;
		if(!skip)
		{
			if(n + l >= size) break;
			if(l == 1) out[n++] = c; else { memcpy(out + n, in, l); n += l; }
		}
		in += l;
	}
	while(n > 0 && out[n-1] == ' ') n--;
	out[n] = 0;
}

static cJSON *Post(const char *what, const char *query, const Client *c, const char *more, int max)
{
	char url[640], headers[1900]; char *body, *reply; cJSON *root = NULL; unsigned n; int size;
	error_[0] = 0;
	if(!post_) { snprintf(error_, sizeof(error_), "no network"); return NULL; }
	snprintf(url, sizeof(url), API "%s?prettyPrint=false%s", what, query);
	n = snprintf(headers, sizeof(headers), "Content-Type: application/json\r\nUser-Agent: %s\r\nX-YouTube-Client-Name: %s\r\n"
		"X-YouTube-Client-Version: %s\r\nOrigin: https://www.youtube.com\r\n", c->agent, c->number, c->version);
	if(visitor_[0]) snprintf(headers + n, sizeof(headers) - n, "X-Goog-Visitor-Id: %s\r\n", visitor_);
	size = 1024 + strlen(c->device) + strlen(c->agent) + strlen(visitor_) + strlen(more);
	body = (char *)malloc(size); reply = (char *)malloc(max);
	if(!body || !reply) snprintf(error_, sizeof(error_), "Not enough memory");
	else
	{
		snprintf(body, size, "{\"context\":{\"client\":{\"clientName\":\"%s\",\"clientVersion\":\"%s\",%s%s\"userAgent\":\"%s\","
			"\"hl\":\"en\",\"gl\":\"US\",\"timeZone\":\"UTC\",\"utcOffsetMinutes\":0%s%s%s}}%s}", c->name, c->version,
			c->device, c->device[0] ? "," : "", c->agent,
			visitor_[0] ? ",\"visitorData\":\"" : "", visitor_, visitor_[0] ? "\"" : "", more);
		n = post_(url, headers, body, reply, max);
		if(n == 0)
		{
			const char *e = postError_ ? postError_() : "";
			snprintf(error_, sizeof(error_), "Couldn't reach YouTube%s%s", e && e[0] ? ": " : "", e ? e : "");
		}
		else
		{
			root = cJSON_Parse(reply);
			if(!root) snprintf(error_, sizeof(error_), "YouTube's answer can't be read (%u bytes)", n);
		}
	}
	free(body); free(reply);
	return root;
}

static cJSON *In(cJSON *o, const char *a) { return o ? cJSON_GetObjectItemCaseSensitive(o, a) : NULL; }
static const char *Str(cJSON *o, const char *a) { cJSON *i = In(o, a); return cJSON_IsString(i) ? i->valuestring : ""; }
static double Num(cJSON *o, const char *a) { cJSON *i = In(o, a); return cJSON_IsNumber(i) ? i->valuedouble : cJSON_IsString(i) ? atof(i->valuestring) : 0; }

// YouTube answers "sign in to confirm you're not a bot" to anyone without a visitor number
static int Visitor(void)
{
	cJSON *r; const char *v;
	if(visitor_[0]) return 0;
	r = Post("visitor_id", "", &main_, "", 32 * 1024);
	if(!r) return -1;
	v = Str(In(r, "responseContext"), "visitorData");
	if(v[0] && strlen(v) < sizeof(visitor_) && !strpbrk(v, "\"\\\r\n")) snprintf(visitor_, sizeof(visitor_), "%s", v);
	else snprintf(error_, sizeof(error_), "YouTube gave no visitor number");
	cJSON_Delete(r);
	return visitor_[0] ? 0 : -1;
}

static int Source(cJSON *f, YtSource *s)
{
	const char *u = Str(f, "url");
	if(!u[0] || strlen(u) >= sizeof(s->url)) return -1;
	snprintf(s->url, sizeof(s->url), "%s", u);
	s->size = (unsigned)Num(f, "contentLength");
	s->indexEnd = (unsigned)Num(In(f, "indexRange"), "end");
	s->bitrate = (unsigned)Num(f, "averageBitrate");
	if(!s->bitrate) s->bitrate = (unsigned)Num(f, "bitrate");
	s->itag = (int)Num(f, "itag");
	return s->size && s->indexEnd ? 0 : -1;
}

static int Read(cJSON *r, const char *id, YtVideo *v) // 0 ok, 1 refused, 2 live but no address, -1 nothing the Wii can play
{
	cJSON *play = In(r, "playabilityStatus"), *info = In(r, "videoDetails"), *all = In(In(r, "streamingData"), "adaptiveFormats"), *f;
	const char *status = Str(play, "status"); int best = -1, i, k, files = 0;
	memset(v, 0, sizeof(*v));
	snprintf(v->id, sizeof(v->id), "%s", id);
	Plain(v->title, sizeof(v->title), Str(info, "title"));
	Plain(v->channel, sizeof(v->channel), Str(info, "author"));
	v->seconds = (int)Num(info, "lengthSeconds");
	if(strcmp(status, "OK") != 0)
	{
		char why[150]; const char *e = Str(play, "reason");
		if(!e[0]) e = Str(In(r, "error"), "message");
		Plain(why, sizeof(why), e[0] ? e : status);
		snprintf(error_, sizeof(error_), "YouTube says: %s", why[0] ? why : "(nothing)");
		return 1;
	}
	if(cJSON_IsTrue(In(info, "isLive")) || (cJSON_IsTrue(In(info, "isLiveContent")) && v->seconds == 0))
	{
		const char *u = Str(In(r, "streamingData"), "hlsManifestUrl");
		if(u[0] && strlen(u) < sizeof(v->hls)) { v->live = 1; snprintf(v->hls, sizeof(v->hls), "%s", u); return 0; }
		snprintf(error_, sizeof(error_), "YouTube gives no address for this live stream");
		return 2;
	}
	cJSON_ArrayForEach(f, all)
	{
		const char *mime = Str(f, "mimeType"); int h = (int)Num(f, "height"), fps = (int)Num(f, "fps");
		files++;
		if(strncmp(mime, "video/mp4", 9) == 0 && strstr(mime, "avc1") && h > 0)
		{
			// upright and wide films have other heights: what counts is that the picture is at most 854 across
			// or, upright, 480 (a "480p" file either way)
			int w = (int)Num(f, "width"), small = w < h ? w : h; YtSource s;
			if(small > 480 || w > 864 || h > 864 || fps > 30 || Source(f, &s)) continue;
			for(i = 0; i < v->qualities; i++) if(v->height[i] == h) break;
			if(i < v->qualities) continue; // the same size again
			for(i = 0; i < v->qualities && v->height[i] > h; i++) ;
			if(i >= YT_QUALITIES) continue;
			if(v->qualities < YT_QUALITIES) v->qualities++;
			for(k = v->qualities - 1; k > i; k--) { v->video[k] = v->video[k-1]; v->height[k] = v->height[k-1]; v->width[k] = v->width[k-1]; v->fps[k] = v->fps[k-1]; }
			v->video[i] = s; v->height[i] = h; v->width[i] = w; v->fps[i] = fps;
		}
		else if(strncmp(mime, "audio/mp4", 9) == 0 && strstr(mime, "mp4a.40.2"))
		{
			// the film's own language before others, the plain sound before the one with levelled loudness
			cJSON *track = In(f, "audioTrack"); YtSource s;
			int score = (!track || cJSON_IsTrue(In(track, "audioIsDefault")) ? 4 : 0) + (cJSON_IsTrue(In(f, "isDrc")) ? 0 : 2) + ((int)Num(f, "itag") == 140 ? 1 : 0);
			if(score <= best || Source(f, &s)) continue;
			best = score; v->audio = s;
		}
	}
	if(v->qualities && best >= 0) return 0;
	snprintf(error_, sizeof(error_), "YouTube has no version of this video that the Wii can play (%d files, %d fit)", files, v->qualities);
	return -1;
}

int YtClientVideo(const char *id, YtVideo *v)
{
	int i, had = visitor_[0] != 0, res = 0, live = 0; char more[200], first[200] = "", note[260]; const char *c;
	for(c = id; *c; c++) if(!isalnum((unsigned char)*c) && *c != '-' && *c != '_') break;
	if(*c || c == id || strlen(id) >= sizeof(v->id)) { snprintf(error_, sizeof(error_), "Not a YouTube video"); return -1; }
	snprintf(more, sizeof(more), ",\"videoId\":\"%s\",\"contentCheckOk\":true,\"racyCheckOk\":true", id);
	for(i = 0; i < 4; i++)
	{
		const Client *who = i == 3 ? &third_ : (i == 1) != (turn_ != 0) ? &second_ : &main_; cJSON *r;
		if(i == 3 && !live) break;
		if(i == 2 && live) continue; // (a new visitor number gives a live stream no address)
		if(i == 2) // perhaps the visitor number is too old
		{
			if(!had) break;
			visitor_[0] = 0;
		}
		if(Visitor()) return -1;
		r = Post("player", "", who, more, PLAYER_MAX);
		if(!r) return -1;
		res = Read(r, id, v);
		if(res == 2)
		{
			cJSON *d = In(r, "streamingData");
			live = 1;
			if(note_) { snprintf(note, sizeof(note), "YouTube: live, as %s: %d separate files, %s DASH list", who->name, cJSON_GetArraySize(In(d, "adaptiveFormats")), Str(d, "dashManifestUrl")[0] ? "a" : "no"); note_(note); }
		}
		cJSON_Delete(r);
		if(res == 0) { error_[0] = 0; return 0; }
		if(note_) { snprintf(note, sizeof(note), "YouTube: %s as %s: %s", id, who->name, error_); note_(note); }
		if(!first[0]) snprintf(first, sizeof(first), "%s", error_);
		if(res < 0) break;
	}
	snprintf(error_, sizeof(error_), "%s", first); // what the usual way said
	return -1;
}

static void JsonText(char *out, int size, const char *in) // for between quotes
{
	int n = 0;
	for(; *in && n < size - 7; in++)
	{
		unsigned char c = *in;
		if(c == '"' || c == '\\') { out[n++] = '\\'; out[n++] = c; }
		else if(c < 32) out[n++] = ' ';
		else out[n++] = c;
	}
	out[n] = 0;
}

static void Runs(cJSON *t, char *out, int size) // the pieces of a text, joined
{
	char all[600]; int n = 0; cJSON *r;
	all[0] = 0;
	cJSON_ArrayForEach(r, In(t, "runs")) { n += snprintf(all + n, sizeof(all) - n, "%s", Str(r, "text")); if(n >= (int)sizeof(all) - 1) break; }
	if(!all[0]) snprintf(all, sizeof(all), "%s", Str(t, "simpleText"));
	Plain(out, size, all);
}

int YtClientSearch(const char *words, YtHit *hits, int max)
{
	Client web; char more[700], text[600]; int n = 0; cJSON *r, *sec, *it;
	memset(&web, 0, sizeof(web));
	strcpy(web.name, "WEB"); strcpy(web.number, "1"); strcpy(web.version, webVersion);
	strcpy(web.agent, "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/140.0.0.0 Safari/537.36");
	JsonText(text, sizeof(text), words);
	snprintf(more, sizeof(more), ",\"query\":\"%s\",\"params\":\"EgIQAQ==\"", text); // videos only
	r = Post("search", "&fields=" SEARCH_FIELDS, &web, more, SEARCH_MAX);
	if(!r) return -1;
	cJSON_ArrayForEach(sec, In(In(In(In(In(r, "contents"), "twoColumnSearchResultsRenderer"), "primaryContents"), "sectionListRenderer"), "contents"))
		cJSON_ArrayForEach(it, In(In(sec, "itemSectionRenderer"), "contents"))
		{
			cJSON *v = In(it, "videoRenderer"); const char *id = Str(v, "videoId");
			if(!id[0] || strlen(id) >= sizeof(hits->id) || n >= max) continue;
			memset(&hits[n], 0, sizeof(hits[n]));
			snprintf(hits[n].id, sizeof(hits[n].id), "%s", id);
			Runs(In(v, "title"), hits[n].title, sizeof(hits[n].title));
			Runs(In(v, "ownerText"), hits[n].channel, sizeof(hits[n].channel));
			snprintf(hits[n].length, sizeof(hits[n].length), "%.15s", Str(In(v, "lengthText"), "simpleText"));
			if(!hits[n].title[0]) snprintf(hits[n].title, sizeof(hits[n].title), "(no title)");
			n++;
		}
	if(n == 0 && In(r, "error")) { snprintf(error_, sizeof(error_), "YouTube says: %.150s", Str(In(r, "error"), "message")); n = -1; }
	cJSON_Delete(r);
	return n;
}
