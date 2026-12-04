/****************************************************************************
 * WiiMC - Tim's build
 * visualizer.c
 *
 * Spectrum analyser for the music screensaver (see visualizer.h).
 ***************************************************************************/

#include <math.h>
#include <string.h>

#include "visualizer.h"

#define N VIS_FFT_SIZE
#define F_LOW 45.0f       // lowest band edge (Hz)
#define F_HIGH 16000.0f   // highest band edge (Hz)
#define RANGE_DB 46.0f    // dB shown between an empty bar and a full one
#define HEADROOM_DB 1.5f  // loudest band sits this far below the top
#define TILT_DB 3.0f      // per octave above TILT_REF: music has less energy up high
#define TILT_REF 300.0f
#define AGC_FLOOR -42.0f  // never amplify more than this (keeps hiss from filling the screen)
#define AGC_FALL 3.0f     // dB per second the reference relaxes in quiet passages
#define BAR_FALL 1.7f     // bar heights per second when the sound drops
#define PEAK_HOLD 0.35f   // seconds a peak cap waits before falling
#define PEAK_GRAVITY 2.6f

static float window[N];
static float cosT[N/2], sinT[N/2];
static unsigned short bitrev[N];
static int ready = 0;

static void Setup(void)
{
	int bits = 0;
	while((1 << bits) < N) bits++;

	for(int i = 0; i < N; i++)
	{
		window[i] = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * i / (N - 1));
		int r = 0;
		for(int b = 0; b < bits; b++)
			if(i & (1 << b)) r |= 1 << (bits - 1 - b);
		bitrev[i] = (unsigned short)r;
	}
	for(int i = 0; i < N/2; i++)
	{
		cosT[i] = cosf(2.0f * (float)M_PI * i / N);
		sinT[i] = -sinf(2.0f * (float)M_PI * i / N);
	}
	ready = 1;
}

// In-place radix-2 FFT
static void FFT(float *re, float *im)
{
	for(int i = 0; i < N; i++)
	{
		int j = bitrev[i];
		if(j > i)
		{
			float t = re[i]; re[i] = re[j]; re[j] = t;
			t = im[i]; im[i] = im[j]; im[j] = t;
		}
	}
	for(int size = 2; size <= N; size <<= 1)
	{
		int half = size >> 1, step = N / size;
		for(int start = 0; start < N; start += size)
		{
			for(int k = 0; k < half; k++)
			{
				float wr = cosT[k * step], wi = sinT[k * step];
				int a = start + k, b = a + half;
				float tr = re[b] * wr - im[b] * wi;
				float ti = re[b] * wi + im[b] * wr;
				re[b] = re[a] - tr; im[b] = im[a] - ti;
				re[a] += tr; im[a] += ti;
			}
		}
	}
}

void VisInit(VisState *v, int nbars)
{
	if(!ready)
		Setup();
	memset(v, 0, sizeof(*v));
	if(nbars < 1) nbars = 1;
	if(nbars > VIS_MAX_BARS) nbars = VIS_MAX_BARS;
	v->nbars = nbars;
	v->agc = AGC_FLOOR;
}

void VisUpdate(VisState *v, const short *samples, int n, int rate, float dt)
{
	static float re[N], im[N], mag[N/2];
	float target[VIS_MAX_BARS];
	int nb = v->nbars;

	if(!ready)
		Setup();
	if(dt < 0) dt = 0;
	if(dt > 0.1f) dt = 0.1f;
	if(rate <= 0) rate = 48000;
	if(n > N) n = N;
	if(n < 0) n = 0;

	if(n > 0)
	{
		for(int i = 0; i < N; i++)
		{
			re[i] = (i < n ? samples[i] : 0) * window[i];
			im[i] = 0;
		}
		FFT(re, im);
		for(int k = 0; k < N/2; k++)
			mag[k] = sqrtf(re[k]*re[k] + im[k]*im[k]);

		// a full-scale sine through the Hann window peaks at 32768 * N/4
		const float full = 32768.0f * N / 4.0f;
		const float binHz = (float)rate / N;
		float fHigh = F_HIGH;
		if(fHigh > rate * 0.47f) fHigh = rate * 0.47f;
		float ratio = powf(fHigh / F_LOW, 1.0f / nb);
		float lo = F_LOW;
		float loudest = -200;
		float db[VIS_MAX_BARS];

		for(int b = 0; b < nb; b++)
		{
			float hi = lo * ratio;
			float k0 = lo / binHz, k1 = hi / binHz;
			float m;
			if(k1 - k0 < 1.0f)
			{
				// band narrower than one FFT bin: read the spectrum between bins
				float kc = (k0 + k1) * 0.5f;
				int i0 = (int)kc;
				float f = kc - i0;
				if(i0 < 1) { i0 = 1; f = 0; }
				if(i0 >= N/2 - 1) { i0 = N/2 - 2; f = 1; }
				m = mag[i0] * (1 - f) + mag[i0 + 1] * f;
			}
			else
			{
				int i0 = (int)ceilf(k0), i1 = (int)floorf(k1);
				if(i0 < 1) i0 = 1;
				if(i1 > N/2 - 1) i1 = N/2 - 1;
				if(i1 < i0) i1 = i0;
				m = 0;
				for(int i = i0; i <= i1; i++)
					if(mag[i] > m) m = mag[i];
			}
			float fc = sqrtf(lo * hi);
			float d = 20.0f * log10f(m / full + 1e-7f);
			float tilt = TILT_DB * log2f(fc / TILT_REF);
			if(tilt < -4) tilt = -4;
			if(tilt > 14) tilt = 14;
			d += tilt;
			db[b] = d;
			if(d > loudest) loudest = d;
			lo = hi;
		}

		// loudness reference: jumps up with the music, relaxes slowly
		if(loudest > v->agc)
			v->agc += (loudest - v->agc) * (dt * 10 > 1 ? 1 : dt * 10);
		else
			v->agc -= AGC_FALL * dt;
		if(v->agc < AGC_FLOOR) v->agc = AGC_FLOOR;
		if(v->agc > 12) v->agc = 12;

		float top = v->agc + HEADROOM_DB;
		for(int b = 0; b < nb; b++)
		{
			float t = (db[b] - (top - RANGE_DB)) / RANGE_DB;
			if(t < 0) t = 0;
			if(t > 1) t = 1;
			target[b] = t * t * (1.6f - 0.6f * t); // a little more contrast between loud and quiet bands
		}
	}
	else
	{
		for(int b = 0; b < nb; b++)
			target[b] = 0;
	}

	float bass = 0, all = 0;
	int nbass = nb / 8 > 0 ? nb / 8 : 1;
	float rise = dt * 28 > 1 ? 1 : dt * 28;

	for(int b = 0; b < nb; b++)
	{
		float l = v->level[b];
		if(target[b] > l)
			l += (target[b] - l) * rise;
		else
		{
			l -= BAR_FALL * dt;
			if(l < target[b]) l = target[b];
		}
		v->level[b] = l;

		if(l >= v->peak[b])
		{
			v->peak[b] = l;
			v->hold[b] = PEAK_HOLD;
			v->vel[b] = 0;
		}
		else if(v->hold[b] > 0)
			v->hold[b] -= dt;
		else
		{
			v->vel[b] += PEAK_GRAVITY * dt;
			v->peak[b] -= v->vel[b] * dt;
			if(v->peak[b] < l) v->peak[b] = l;
		}

		if(b < nbass) bass += l;
		all += l;
	}
	bass /= nbass;
	all /= nb;
	float k = dt * 6 > 1 ? 1 : dt * 6;
	v->bass += (bass - v->bass) * k;
	v->energy += (all - v->energy) * k;
}
