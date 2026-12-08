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

#ifdef __cplusplus
}
#endif

#endif
