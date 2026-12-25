/****************************************************************************
 * WiiMC - Tim's build
 * soundlevels.cpp (see soundlevels.h)
 ***************************************************************************/

#include <gccore.h>
#include <ogc/lwp_watchdog.h>

#include "soundlevels.h"
#include "video.h"
#include "wiimc.h"
#include "filelist.h"

SoundLevels::SoundLevels()
{
	VisInit(&vis, 4);
	last = 0;
	tick = 0;
	for(int i = 0; i < 4; i++)
	{
		low[i] = 0.4f;
		high[i] = 0.8f;
		level[i] = 0;
	}
	dot = new GuiImageData(pv_dot_png);
	dotBig = new GuiImageData(pv_dot_big_png);
}

SoundLevels::~SoundLevels()
{
	delete dot;
	delete dotBig;
}

// How high the four columns stand, from the sound playing right now (low notes at the left, high
// ones at the right). Each column moves between the quietest and the loudest it has been lately,
// so it keeps moving whatever the music. Paused or silent: they sink.
void SoundLevels::Update()
{
	if(drawPass || (++tick & 1)) // once a frame, and 30 times a second is plenty
		return;
	u64 now = gettime();
	float dt = last ? diff_usec(last, now) / 1000000.0f : 1.0f / 30;
	if(dt > 0.1f) dt = 0.1f;
	last = now;
	int rate = 48000;
	int n = wiiVisGetSamples(samples, VIS_FFT_SIZE, &rate);
	bool sound = false;
	for(int i = 0; i < n && !sound; i++)
		sound = samples[i] != 0;
	VisUpdate(&vis, samples, sound ? n : 0, rate, dt);
	for(int i = 0; i < 4; i++)
	{
		float v = vis.level[i], want = 0;
		if(sound)
		{
			// the range follows a new high or low quickly and closes in again slowly
			float mid = (low[i] + high[i]) / 2;
			high[i] += v > high[i] ? (v - high[i]) * 8 * dt : (mid - high[i]) * 0.35f * dt;
			low[i] += v < low[i] ? (v - low[i]) * 8 * dt : (mid - low[i]) * 0.35f * dt;
			float range = high[i] - low[i];
			if(range < 0.12f) range = 0.12f;
			want = (v - low[i]) / range;
			if(want < 0) want = 0;
			if(want > 1) want = 1;
			want *= 0.55f + 0.45f * want; // the full height is for the loud moments
		}
		float k = dt * (want > level[i] ? 14 : 6);
		level[i] += (want - level[i]) * (k > 1 ? 1 : k);
	}
}

// four columns of four dots: lit up to the column's height, faint above it
void SoundLevels::Draw(int x, int y, bool large, u8 alpha)
{
	GuiImageData *d = large ? dotBig : dot;
	const int down = large ? 6 : 5;
	const f32 left = GridSnapX(x), across = GridUnits(GridPx(down)); // steps of whole pixels
	for(int i = 0; i < 4; i++)
		for(int j = 0; j < 4; j++) // from the bottom, which is always lit
		{
			float lit = j == 0 ? 1 : (level[i] * 4 - j) * 2 + 0.5f;
			if(lit < 0) lit = 0;
			if(lit > 1) lit = 1;
			d->Draw(left + i * across, y + (3 - j) * down, (64 + (int)(191 * lit)) * alpha / 255);
		}
}
