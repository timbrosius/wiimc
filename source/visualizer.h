/****************************************************************************
 * WiiMC - Tim's build
 * visualizer.h
 *
 * Spectrum analyser for the music screensaver: turns the audio that is
 * playing into bar heights (log-spaced frequency bands, 0..1) with falling
 * peak caps. Pure C with no Wii calls, so it can be tested on a PC.
 ***************************************************************************/

#ifndef _VISUALIZER_H_
#define _VISUALIZER_H_

#ifdef __cplusplus
extern "C" {
#endif

#define VIS_FFT_SIZE 1024
#define VIS_MAX_BARS 64

typedef struct
{
	int nbars;
	float level[VIS_MAX_BARS];    // smoothed bar heights, 0..1
	float peak[VIS_MAX_BARS];     // peak caps, 0..1
	float hold[VIS_MAX_BARS];     // seconds before a peak starts to fall
	float vel[VIS_MAX_BARS];      // peak fall speed
	float agc;                    // loudness reference in dB (follows the music, so quiet
	                              // stations and low volume still fill the screen)
	float bass;                   // smoothed low-end level, 0..1 (drives the background glow)
	float energy;                 // smoothed overall level, 0..1
} VisState;

//! Resets the state for nbars bars (at most VIS_MAX_BARS)
void VisInit(VisState *v, int nbars);

//! Analyses n mono samples (up to VIS_FFT_SIZE; fewer are padded with silence) at the
//! given sample rate, dt seconds after the previous update. n = 0 lets the bars fall.
void VisUpdate(VisState *v, const short *samples, int n, int rate, float dt);

#ifdef __cplusplus
}
#endif

#endif
