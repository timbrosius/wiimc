/****************************************************************************
 * WiiMC - Tim's build
 * ytplay.h - YouTube inside WiiMC: the Online > YouTube folder, search, and
 * getting a video ready and handing it to the player ("ytv://<video id>").
 ***************************************************************************/
#ifndef _YTPLAY_H_
#define _YTPLAY_H_

#define YOUTUBE_FOLDER "YouTube"
#define YOUTUBE_PREFIX "ytv://"

// C linkage: menu.cpp includes this inside an extern "C" block, and the player (C) uses the last part
#ifdef __cplusplus
extern "C" {

// Online browser (fileop.cpp, GUI thread)
bool YouTubeIsFolder(const char *dir);        // true for "YouTube/"
bool YouTubeIsVideo(const char *file);        // true for "ytv://..."
bool YouTubeIsSearch(const char *file);       // the "Search YouTube" row
void YouTubeAddRootFolder();
int YouTubeAddEntries();                      // the search row and the last results; never waits
const char *YouTubeFolderTitle();             // "Results for ..."

// Jobs for the YouTube thread. Begin returns at once; then call Look until it is READY or FAILED.
enum { YOUTUBE_WORKING = 0, YOUTUBE_READY, YOUTUBE_FAILED };
bool YouTubeBusy();                           // still busy with the job before (after YouTubeCancel)
void YouTubeBeginSearch(const char *words);
void YouTubeBeginVideo(const char *file);     // "ytv://..."
int YouTubeLook(int *percent);                // percent: how much of the start is on the card, -1 = not there yet
void YouTubeCancel();
const char *YouTubeError();
const char *YouTubeTitle();                   // of the video last begun
bool YouTubePlaying();                        // the player has a YouTube video open
bool YouTubeTakeError(char *out, int size);   // true once after a video that broke off: why
bool YouTubeActive();                         // the network is needed for YouTube now
#endif

// The player's side (stream_youtube.c, cache2.c, mplayer.c)
int YouTubeStreamOpen(const char *url, unsigned int *size); // 0 ok
int YouTubeStreamRead(unsigned int pos, unsigned char *buf, int len); // > 0, or -1
int YouTubeStreamHas(unsigned int pos);       // 0: reading there would wait
int YouTubeStreamPart();                      // percent of the piece being waited for
void YouTubeStreamClose();
void YouTubePlayed(int height, int frames, int late); // a YouTube video has ended: how it went

#ifdef __cplusplus
}
#endif
#endif
