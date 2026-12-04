/****************************************************************************
 * WiiMC (Tim's build) - Pandora
 * blowfish.c - Blowfish (Bruce Schneier, 1993) in ECB mode, written for this
 * build. Blocks are read big-endian, as in the reference description.
 ***************************************************************************/

#include <string.h>
#include "blowfish.h"
#include "bf_tables.h"

#define F(c, x) ((((c)->S[0][(x) >> 24] + (c)->S[1][((x) >> 16) & 0xFF]) ^ (c)->S[2][((x) >> 8) & 0xFF]) + (c)->S[3][(x) & 0xFF])

static void enc_block(const BlowfishCtx *c, uint32_t *xl, uint32_t *xr)
{
	uint32_t l = *xl, r = *xr, t;
	for(int i = 0; i < 16; i++)
	{
		l ^= c->P[i];
		r ^= F(c, l);
		t = l; l = r; r = t;
	}
	t = l; l = r; r = t;
	r ^= c->P[16];
	l ^= c->P[17];
	*xl = l; *xr = r;
}

static void dec_block(const BlowfishCtx *c, uint32_t *xl, uint32_t *xr)
{
	uint32_t l = *xl, r = *xr, t;
	for(int i = 17; i > 1; i--)
	{
		l ^= c->P[i];
		r ^= F(c, l);
		t = l; l = r; r = t;
	}
	t = l; l = r; r = t;
	r ^= c->P[1];
	l ^= c->P[0];
	*xl = l; *xr = r;
}

void bf_init(BlowfishCtx *c, const unsigned char *key, size_t keylen)
{
	memcpy(c->P, BF_P, sizeof(c->P));
	memcpy(c->S, BF_S, sizeof(c->S));

	size_t k = 0;
	for(int i = 0; i < 18; i++)
	{
		uint32_t d = 0;
		for(int j = 0; j < 4; j++)
		{
			d = (d << 8) | key[k];
			if(++k >= keylen) k = 0;
		}
		c->P[i] ^= d;
	}

	uint32_t l = 0, r = 0;
	for(int i = 0; i < 18; i += 2)
	{
		enc_block(c, &l, &r);
		c->P[i] = l; c->P[i+1] = r;
	}
	for(int s = 0; s < 4; s++)
		for(int i = 0; i < 256; i += 2)
		{
			enc_block(c, &l, &r);
			c->S[s][i] = l; c->S[s][i+1] = r;
		}
}

static uint32_t get32(const unsigned char *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static void put32(unsigned char *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

void bf_encrypt(const BlowfishCtx *c, unsigned char *buf, size_t len)
{
	for(size_t i = 0; i + 8 <= len; i += 8)
	{
		uint32_t l = get32(buf + i), r = get32(buf + i + 4);
		enc_block(c, &l, &r);
		put32(buf + i, l); put32(buf + i + 4, r);
	}
}

void bf_decrypt(const BlowfishCtx *c, unsigned char *buf, size_t len)
{
	for(size_t i = 0; i + 8 <= len; i += 8)
	{
		uint32_t l = get32(buf + i), r = get32(buf + i + 4);
		dec_block(c, &l, &r);
		put32(buf + i, l); put32(buf + i + 4, r);
	}
}
