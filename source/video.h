/****************************************************************************
 * WiiMC
 * Tantric 2009-2012
 *
 * video.h
 * Video routines
 ***************************************************************************/

#ifndef _VIDEO_H_
#define _VIDEO_H_

#include <ogcsys.h>
#include <math.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_TEX_WIDTH 854
#define MAX_TEX_HEIGHT 480

#define MAX_WIDTH 1280
#define MAX_HEIGHT 1024

void InitVideo();
void InitVideo2();
void StopGX();
void ResetVideo_Menu();
void BlankGuardReport(); // yt11: says in the log when a blanked screen had to be shown again
void ResetVideo_Player(); // tim52: the screen as the video player expects it
void Menu_Render();
void Menu_DrawImg(f32 xpos, f32 ypos, u16 width, u16 height, u8 data[], f32 degrees, f32 scaleX, f32 scaleY, u8 alphaF, u8 format);
void Menu_DrawImgT(f32 xpos, f32 ypos, u16 width, u16 height, u16 texWidth, u8 data[], f32 degrees, f32 scaleX, f32 scaleY, u8 alphaF, u8 format);
void Menu_DrawRectangle(f32 x, f32 y, f32 width, f32 height, GXColor color, u8 filled);
void Menu_DrawTexRegion(f32 x, f32 y, f32 w, f32 h, u8 data[], u16 texW, u16 texH, u8 format, f32 u0, f32 v0, f32 u1, f32 v1, GXColor top, GXColor bottom);
void Menu_DrawGradient(f32 x, f32 y, f32 w, f32 h, GXColor top, GXColor bottom);
int DrawMPlayerGui();
void SetMplTiled();
void SetMplTiledOff();
void SetInterlaceOff();
void SetInterlace();

extern GXRModeObj *vmode;
extern int screenheight;
extern int screenwidth;

// The pixel grid (tim47, tim49). The interface is laid out in units, 853.33 across
// on a wide screen. Since tim49 a wide screen's interface is drawn 720 real pixels
// across (in two halves, as the screensaver always was) and sent to the TV as it is,
// so a unit is 27/32 of a pixel (32 units are 27 pixels). On a 4:3 screen it is 640
// across and a unit is a pixel. The skin's pictures and the letters are made for that
// grid and drawn one texel to one pixel, on pixel edges.
//
// gridTex and gridFb are the grid they are made for; they never change after
// start-up. GridX() is the grid being drawn on right now: the same, except when the
// screen is another width (the bar over a video that plays 640 across), where the
// pictures are stretched a little and the letters come from a second set of fonts.
extern f32 gridTex;                                                  // texels per unit, across: 27/32 or 1
extern int gridFb;                                                   // the screen width that goes with it: 720 or 640
extern int drawPass;                                                 // 0, or 1 while the second half of a frame is drawn
static inline f32 GridX(void) { return gridTex * vmode->fbWidth / gridFb; } // real pixels per unit, now
static inline bool GridExact(void) { return vmode->fbWidth == gridFb; } // texels land on pixels
static inline f32 GridLayoutW(void) { return gridFb / gridTex; }     // the whole screen in units
static inline int TexPx(f32 units) { return (int)floorf(units * gridTex + 0.5f); } // texels a width takes
static inline f32 TexUnits(f32 texels) { return texels / gridTex; }  // units a run of texels takes
static inline f32 GridPxF(f32 units) { return units * GridX(); }     // units to pixels
static inline int GridPx(f32 units) { return (int)floorf(units * GridX() + 0.5f); } // ... to whole pixels
static inline f32 GridUnits(f32 px) { return px / GridX(); }         // pixels to units
static inline f32 GridSnapX(f32 units) { return floorf(units * GridX() + 0.5f) / GridX(); } // onto a pixel edge
void Menu_FrameStart(void);
void Menu_FrameDone(void);
void Menu_DrawStrip(f32 x, f32 y, f32 w, u16 height, u16 texWidth, u8 data[], u8 alpha, u8 format);
extern u8 * videoScreenshot;
extern u32 FrameTimer;
extern bool drawGui;

#ifdef __cplusplus
}
#endif

#endif
