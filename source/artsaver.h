/****************************************************************************
 * WiiMC - Tim's build
 * artsaver.h
 *
 * Music screensaver modes that draw the playing song's embedded cover art
 * full screen, with the song text in the bottom-left corner:
 *   ART_REFLECT - cover with a fading mirror reflection over a blurred,
 *                 darkened copy of the cover that fills the screen
 *   ART_PAN     - cover scaled to the full screen width, panning slowly
 *                 top to bottom and back (30 s each way, eased)
 *   ART_VIS     - spectrum visualizer (bars with falling peaks and a
 *                 reflection). Internet radio always uses it, whichever
 *                 art mode is chosen, with the station and song as text.
 ***************************************************************************/

#ifndef _ARTSAVER_H_
#define _ARTSAVER_H_

#include "libwiigui/gui.h"
#include "visualizer.h"
#include "soundlevels.h"

#define ARTSAVER_MAX_LINES 8
#define ARTSAVER_MAX_SIZE 448   // covers are decoded at up to 448x448

//! Copies the JPEG cover embedded in an MP3 into buf; returns its length, or 0 if there is none
int ArtSaverReadCover(const char *path, u8 *buf, int max);

class GuiArtSaver : public GuiElement
{
	public:
		GuiArtSaver(GuiImage *fallbackArt);
		~GuiArtSaver();
		//! The picture to use for a song without a cover (tim46: each page has its own)
		void SetFallback(GuiImage *fallbackArt) { fallback = fallbackArt; }
		//! Call when the screensaver starts (mode = ART_REFLECT, ART_PAN or ART_VIS)
		void Start(int mode);
		//! Call when the screensaver ends; frees the art
		void Stop();
		//! Call regularly from the screensaver thread: picks up song changes
		//! and loads the new cover and tags (does file I/O, never call it
		//! from the GUI thread)
		void Poll();
		void Draw();

	private:
		struct Line { GuiText *text; int x, y; bool bold; GXColor color; };

		void TakePending();
		void LayoutText();
		void ClearText();
		void DrawArt(u8 *data, int w, int h, u8 *bl, u8 alpha, float panMs);
		int ArtLeft();
		int ArtSize();
		int Margin();
		void DrawText(u8 alpha);
		void DrawSource();
		bool UseVis();
		void DrawVis();
		void PollStream(const char *file);

		GuiImage *fallback;      // the browser's thumbnail image (used when a song has no embedded art)
		int mode;
		u64 startTime;
		u64 changeTime;          // when the current cover arrived (for the crossfade)
		u64 frameTime;           // animation values are computed once per frame
		float frameSince, frameFade, frameTextFade;

		// Covers live in two fixed buffers in their own memory area (MEM2_PICTURE), so loading
		// a cover never competes with MPlayer or the GUI for memory
		struct Cover { u8 *data; int w, h; };
		u8 *slot[2];
		Cover art;               // current cover (embedded art); data NULL = use the fallback
		Cover prevArt;           // previous cover while crossfading
		u8 *blur;                // tiny blurred copy of the cover for the backdrop
		u8 *prevBlur;
		u8 *blurKey;             // image the current blur was made from

		// handoff from the screensaver thread to the GUI thread
		volatile bool pendingReady;
		Cover pendingArt;
		u64 fileSeen;            // when the playing file changed (loading waits for MPlayer to settle)
		char pendingTitle[256], pendingArtist[256], pendingAlbum[256], pendingYear[16];

		char title[256], artist[256], album[256], year[16];
		char lastFile[1024];
		char waitFile[1024];
		int retries;             // cover decode retries for the current song
		u64 retryTime;
		bool coverWanted;        // Pandora: the song's text is up, its cover is still to be fetched
		int coverTries;
		u64 coverTime;
		bool textDirty;
		u64 textTime;

		// visualizer
		VisState vis;
		u64 visTime;             // when the bars were last updated
		short visSamples[VIS_FFT_SIZE];
		char lastIcy[512];       // radio: station and song last shown

		Line lines[ARTSAVER_MAX_LINES];
		int numLines;
		int dividerX, dividerY;
		GuiText *measure;

		// tim53
		SoundLevels levels;      // the columns of dots left of the title
		int levelsX, levelsY;    // -1 = none (the visualizer shows the sound already)
		bool fromPandora;        // the song on screen comes from Pandora: said at the top left
		GuiImageData *sourceIcon;
		GuiText *sourceName;
};

#endif
