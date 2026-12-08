/****************************************************************************
 * WiiMC (Tim's build) - Pandora
 * pandora.h
 *
 * Client for Pandora's JSON service (API v5), following pianobar's libpiano
 * (MIT licence, https://github.com/PromyLOPh/pianobar). Signs in as Pandora's
 * Android app, lists the account's stations, fetches songs and sends
 * thumbs up/down. All calls go over certificate-checked https.
 *
 * Not thread-safe: call from one thread at a time.
 ***************************************************************************/

#ifndef _PANDORA_H_
#define _PANDORA_H_

#ifdef __cplusplus
extern "C" {
#endif

typedef struct
{
	char name[128];
	char token[64];
	int isQuickMix;   // "Shuffle" station
	double lastPlayed; // when Pandora says it was last played (ms since 1970); 0 if it doesn't say
	double created;    // when the station was made (ms since 1970); 0 if Pandora doesn't say
} PandoraStation;

typedef struct
{
	char artist[128];
	char album[128];
	char title[128];
	char stationToken[64];
	char trackToken[512];
	char coverArt[512];   // album art address (https), "" if none
	char audioUrl[1024];  // the song itself (time-limited address)
	char format[16];      // "mp3" or "aacplus"
	int bitrate;          // kbps, 0 if unknown
	int length;           // seconds, 0 if unknown
	int rating;           // 1 = thumbs up already
} PandoraSong;

//! Signs in. Returns 0 on success, -1 on failure (see PandoraError()).
int PandoraLogin(const char *email, const char *password);
int PandoraLoggedIn(void);
void PandoraLogout(void);

//! Station list in Pandora's order, Shuffle first if present.
//! *list is malloc'd; free() it. Returns the count, -1 on failure.
int PandoraGetStations(PandoraStation **list);

// If set, the station list as Pandora sent it is also written to this file each time it is
// read (to see what Pandora tells us about each station, e.g. for ordering the list).
void PandoraSetStationDump(const char *path);

//! Puts the list in "most recently played first" order, Shuffle staying on top.
//! Uses Pandora's own last-played times when it sends them. Otherwise uses
//! recent: station tokens played on this console, newest first, separated by
//! commas (may be NULL); stations not in it keep Pandora's order after those.
void PandoraOrderStations(PandoraStation *list, int count, const char *recent);

//! Moves token to the front of the comma-separated recent list (at most max bytes).
void PandoraRememberStation(char *recent, int max, const char *token);

//! Next songs for a station (usually 4; ads are left out). *songs is
//! malloc'd; free() it. Returns the count, -1 on failure.
int PandoraGetPlaylist(const char *stationToken, PandoraSong **songs);

//! Thumbs up (love = 1) or down (love = 0). Returns 0 on success.
int PandoraRate(const PandoraSong *song, int love);

//! Readable reason for the last failure.
const char *PandoraError(void);
int PandoraErrorCode(void); // Pandora's own code for the last error (1039 = too many song requests); -1 = no reply

//! Transport: POST body to url (https), reply NUL-terminated into buf.
//! Returns the reply length, 0 on failure. The Wii build uses http_post();
//! tests can point it somewhere else.
typedef unsigned (*PandoraPostFn)(const char *url, const char *body, char *buf, unsigned max);
void PandoraSetTransport(PandoraPostFn post, const char *baseUrl);
//! Extra text for transport failures (the TLS error), may return "".
void PandoraSetTransportError(const char *(*fn)(void));

#ifdef __cplusplus
}
#endif

#endif
