/****************************************************************************
 * WiiMC
 * Tantric 2009-2012
 *
 * jmemsrc.h
 * Memory based JPEG decoding to 4x4RGBA texture
 ***************************************************************************/

#ifndef _JMEMSRC_H_
#define _JMEMSRC_H_

#include <gctypes.h>

u8 * DecodeJPEG(const u8 *src, u32 len, int *width, int *height, u8 *dst);
//! tim46: decodes to exactly size x size (a multiple of 4) into dst (size*size*4 bytes, 32-byte aligned).
//! A picture that isn't square is cropped to its middle. False when it can't be decoded.
bool DecodeJPEGSquare(const u8 *src, u32 len, int size, int outW, int texW, u8 *dst);

#endif
