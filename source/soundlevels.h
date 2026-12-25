/****************************************************************************
 * WiiMC - Tim's build
 * soundlevels.h
 *
 * The little columns of dots by a song's title, moving with the music (tim53).
 * GUI thread only.
 ***************************************************************************/

#ifndef _SOUNDLEVELS_H_
#define _SOUNDLEVELS_H_

#include "libwiigui/gui.h"
#include "visualizer.h"

#define SOUNDLEVELS_W 24     // room to leave for the small one, with the gap after it
#define SOUNDLEVELS_BIG_W 32 // ... and for the large one

class SoundLevels
{
	public:
		SoundLevels();
		~SoundLevels();
		//!Call once in every Draw(): reads the sound that is playing
		void Update();
		//!19 units high (large: 23); x, y = top left
		void Draw(int x, int y, bool large, u8 alpha = 255);

	private:
		VisState vis;
		short samples[VIS_FFT_SIZE];
		u64 last;
		u32 tick;
		float low[4], high[4];   // the quietest and loudest each column has been lately
		float level[4];          // 0..1
		GuiImageData *dot, *dotBig;
};

#endif
