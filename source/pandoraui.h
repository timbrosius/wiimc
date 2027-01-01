/****************************************************************************
 * WiiMC (Tim's build)
 * pandoraui.h - Pandora inside WiiMC: the Online > Pandora folder, playing
 * a station song after song, thumbs up/down, now-playing details.
 ***************************************************************************/

#ifndef _PANDORAUI_H_
#define _PANDORAUI_H_

#include "pandora/pandora.h"

#define PANDORA_FOLDER "Pandora"
#define PANDORA_PREFIX "pandora:"   // browser entries for stations: "pandora:<station token>"

// C linkage: menu.cpp includes this inside an extern "C" block
#ifdef __cplusplus
extern "C" {
#endif

// Online browser (fileop.cpp, GUI thread)
bool PandoraIsFolder(const char *dir);          // true for "Pandora/"
void PandoraAddRootFolder();                    // adds the Pandora folder at the top level
int PandoraAddStations();                       // signs in and lists stations; -1 on failure (shown)
void PandoraWarmUp();                           // at launch: sign in and read the station list in the background
bool PandoraNetWanted();                        // Pandora needs the network now (warm-up, station start)

// Playback
bool PandoraStartStation(const char *token, const char *name); // sets loadedFile to the first song; false on failure (PandoraError())
bool PandoraAdvance();                          // next song into loadedFile (MPlayer thread, from FindNextFile)
bool PandoraIsSong(const char *file);           // file is the current Pandora song
bool PandoraSongInfo(const char *file, PandoraSong *out); // copy of the current song if file is it
int PandoraRateCurrent(bool love);              // 0 ok, -1 failed (PandoraError())
void PandoraSignOut();                          // after the email or password changes
int PandoraCoverFile(const PandoraSong *s, char *out, int size); // the song's cover on the card: 1 ready, 0 not yet, -1 none

// tim46: the blue Pandora pages (pandoraview.cpp, MenuPandora in menu.cpp). None of these waits
// for the network.
#define PANDORA_MAX_STATIONS 160
typedef struct
{
	char token[64];
	char name[96];
	double last;    // last played on any device, seconds since 1970 UTC; 0 = not known
	bool shuffle;
	int ready;      // tim57: songs on the card for it: more than 0 and it starts at once
} PandoraTile;
enum { PANDORA_LIST_NONE, PANDORA_LIST_WORKING, PANDORA_LIST_READY, PANDORA_LIST_FAILED };
void PandoraListStart(bool again);              // sign in and read the stations in the background; again: also when there is a list
int PandoraListTry();                           // tim66: which round of signing in this is (0: none going on)
int PandoraListState(char *err, int size);      // one of the above; the reason in err when it failed
int PandoraListVersion();                       // changes when the list, its order or its dates change
int PandoraTiles(PandoraTile *out, int max);    // the stations, most recently played first
void PandoraWhen(double last, char *out, int size); // "Today", "3 days ago"...
int PandoraArtFile(const char *token, char *out, int size); // a station's picture on the card: its version, 0 = none yet
void PandoraArtShow(int first, bool open);      // the page shows stations from first on: get their pictures first
bool PandoraPlaying(char *token, int size);     // the station whose song is loaded
// tim57: a station that is starting, for the box that shows its progress
enum { PANDORA_START_NONE, PANDORA_START_STOPPING, PANDORA_START_SONGS, PANDORA_START_DOWNLOAD, PANDORA_START_PLAY };
typedef struct
{
	int phase;            // one of the above
	char name[96];        // the station
	int kept;             // songs on the card for it: it starts at once
	int listSecs;         // how long Pandora took to send its songs; -1 = not yet
	int secs;             // seconds in this phase
	unsigned have, total; // the first song's download, in bytes (total 0 = not known yet)
	float rate;           // bytes a second lately; 0 = not known
	int quiet;            // seconds since the download last brought anything
	int tries;            // tries at the download so far
	int linkDown;         // seconds the home router has not answered; 0 = it answers
	int cancelling;       // the user pressed Cancel
} PandoraStartInfo;
void PandoraStartBegin(const char *token, const char *name); // before the song that is playing is stopped
bool PandoraFetchFirst(const char *token, const char *name); // tim66: gets its first song while the music plays on
void PandoraStartEnd();                         // when PandoraStartStation has returned
void PandoraStartStatus(PandoraStartInfo *out); // GUI thread
void PandoraStartCancel();                      // give up on the station that is starting
const char *PandoraStartProblem();              // tim59: why a station did not start, for the user
bool PandoraStartCancelled();
int PandoraStationReady(const char *token);     // songs on the card for a station
bool PandoraStationName(const char *token, char *out, int size);
void PandoraShuffleSwitched();                  // tim63: after WiiSettings.pandoraShuffle was changed
// tim72: the channels chosen for channel shuffle
typedef struct { char token[64]; char name[96]; bool on; } PandoraPick;
int PandoraPicks(PandoraPick *out, int max);     // by name; 0: no station list yet
void PandoraPickSet(const char *token, bool on); // token NULL: all of them
int PandoraPickCount(int *total);
void PandoraPicksChanged();                     // after changes to them or to Shuffle From: saves them
void PandoraShuffleText(char *out, int size);   // tim63: channel shuffle: "Song 2 of 5, then ..."; "" when it is off
bool PandoraPrevious(PandoraSong *out, char *cover, int size); // the song before the current one, and its cover on the card

#ifdef __cplusplus
}
#endif

#endif
