/****************************************************************************
 * WiiMC (Tim's build)
 * pandoraview.h - what the blue Pandora pages draw (tim46): the stations as
 * thumbnails, the song that is playing, and the opening screen. The buttons
 * around it (tabs, Back, volume, pause...) are the ones of every page, in
 * blue; MenuPandora in menu.cpp puts it all together.
 ***************************************************************************/

#ifndef _PANDORAVIEW_H_
#define _PANDORAVIEW_H_

#include "libwiigui/gui.h"
#include "pandoraui.h"
#include "visualizer.h"

enum { PV_OPENING, PV_STATIONS, PV_PLAYING };

#define PV_COLS 5
#define PV_ROWS 2
#define PV_TILE 108     // a station's thumbnail
#define PV_BIG 232      // the playing song's cover
#define PV_SIDE 164     // the covers left and right of it
#define PV_SMALL 52     // the playing song's cover in the bar
#define PV_SLOTS 16     // thumbnails held in memory: two rows, the next row, and one to load into

class GuiPandoraView : public GuiElement
{
	public:
		GuiPandoraView();
		~GuiPandoraView();

		//!From the menu's thread
		void SetMode(int m);
		int Mode() { return mode; }
		void ReadStations();                 //!< takes the list from pandoraui.cpp; keeps the selection
		void SetPlaying(const char *token);  //!< the station playing ("" = none)
		void SetSong(const PandoraSong *s);  //!< the song playing (NULL = none)
		void SetOpeningText(const char *t);
		int TakeClick();                     //!< a station was picked: its index; -1 = no, -2 = the song in the bar
		bool Station(int i, char *token, char *name); //!< name: 128 bytes
		int Find(const char *token);
		int Count() { return count; }
		void SelectedName(char *name);       //!< 128 bytes
		bool Moved() { return moved; }       //!< the user has moved around in the list

		//!From the picture thread: loads one picture that is wanted. True when it did something.
		bool LoadPictures();

		void DrawBack();                     //!< background and bar: under everything else
		void Draw();
		void Update(GuiTrigger *t);

	private:
		struct Slot { char token[64]; int version; u8 *tex; volatile bool ready; u32 used; };

		void ApplyTexts();
		void DrawStations();
		void DrawPlaying();
		void DrawOpening();
		void DrawScroll();
		void ReadSound();
		void DrawLevels(int x, int y, bool large);
		void Pic(u8 *tex, bool ready, int size, int x, int y, int drawn, int alpha);
		Slot *FindSlot(const char *token);
		bool LoadFile(const char *path, int size, int radius, u8 *tex);
		void KeepVisible();
		int Rows() { return (count + PV_COLS - 1) / PV_COLS; }
		int LastTop() { int r = Rows() - PV_ROWS; return r > 0 ? r : 0; }

		mutex_t lock;            // guards the fields from here to the texts
		PandoraTile *tiles;
		int count;
		int *badVersion;         // a picture that would not load: not tried again until it changes
		char playing[64];
		PandoraSong song, before;
		bool haveSong, haveBefore;
		char beforeCover[1100];
		char openingText[128];
		volatile bool textsDirty;

		volatile int mode, top, sel;
		volatile int click;
		volatile bool moved;
		bool dragging;
		int lastX, lastY;
		u32 tick;

		// the little columns of dots by the title, moving with the music (GUI thread only)
		VisState vis;
		short *visSamples;
		u64 visTime;
		float visLow[4], visHigh[4]; // the quietest and loudest each column has been lately
		float level[4];              // 0..1
		int titleW;                  // the big title's width as shown

		Slot slot[PV_SLOTS];
		u8 *big[2];              // the playing song's cover, and one to load the next into
		volatile int bigShown;   // which of them, -1 = none
		u8 *small[2];
		u8 *side[2];             // 0: the song before, 1: the station
		volatile bool sideReady[2];
		char bigFor[512], sideFor[2][512];

		GuiImageData *ring, *plate, *shuffle, *badge, *track, *thumb, *up, *upOver, *down, *downOver, *cornerL, *cornerR, *antenna, *dot, *dotBig;
		GuiText *name[PV_COLS*PV_ROWS], *when[PV_COLS*PV_ROWS], *initial[PV_COLS*PV_ROWS];
		GuiText *barTitle, *barArtist;
		GuiText *bigTitle, *bigArtist, *sideLabel[2], *sideName[2];
		GuiText *openTitle, *openSub;
		int hoverArrow;          // -1 up, 1 down, 0 neither
};

//!The background goes in the window before the bars, the view after them
class GuiPandoraBack : public GuiElement
{
	public:
		GuiPandoraBack(GuiPandoraView *v) { view = v; }
		void Draw() { view->DrawBack(); }
	private:
		GuiPandoraView *view;
};

#endif
