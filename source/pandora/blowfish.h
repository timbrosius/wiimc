/****************************************************************************
 * WiiMC (Tim's build) - Pandora
 * blowfish.h - Blowfish in ECB mode, as Pandora's API uses it
 ***************************************************************************/

#ifndef _PANDORA_BLOWFISH_H_
#define _PANDORA_BLOWFISH_H_

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct
{
	uint32_t P[18];
	uint32_t S[4][256];
} BlowfishCtx;

void bf_init(BlowfishCtx *c, const unsigned char *key, size_t keylen);
//! Encrypts/decrypts len bytes in place; len must be a multiple of 8.
void bf_encrypt(const BlowfishCtx *c, unsigned char *buf, size_t len);
void bf_decrypt(const BlowfishCtx *c, unsigned char *buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif
