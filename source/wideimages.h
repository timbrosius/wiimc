// Written by tools/skin/gen.py. Do not edit.
#ifndef _WIDEIMAGES_H_
#define _WIDEIMAGES_H_

#include <gccore.h>

#ifdef __cplusplus
extern "C" {
#endif

// The picture drawn for a wide screen's real pixels (three quarters as wide, see
// tools/skin/gen.py) that goes with an ordinary skin picture, or NULL if it has none.
const u8 *WideImageFor(const u8 *png);

#ifdef __cplusplus
}
#endif

#endif
