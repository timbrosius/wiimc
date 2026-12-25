bool simPandora = true;
#include "utils/mp4cover.h"
#include "pandoraui.h"
#include "streamlog.h"
bool PandoraIsSong(const char *) { return simPandora; }
bool PandoraSongInfo(const char *, PandoraSong *) { return false; }
int Mp4ReadCover(const char *, unsigned char *, int) { return 0; }
void StreamLogNote(const char *, ...) {}
char loadedFile[1024] = "/x.mp3", loadedFileDisplay[1024], streamname[128], streamtitle[128];
