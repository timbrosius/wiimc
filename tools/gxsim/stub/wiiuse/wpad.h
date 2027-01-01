#pragma once
#include <gccore.h>
typedef struct { u8 valid; f32 x, y, angle; } ir_t;
typedef struct { struct { f32 x, y; } pos; f32 mag, ang; } joystick_t;
typedef struct { int type; struct { joystick_t js; } nunchuk; struct { joystick_t ljs, rjs; } classic; struct { joystick_t js; } gh3; } expansion_t;
typedef struct { s16 err; u32 data_present; u8 battery_level; u32 btns_h, btns_l, btns_d, btns_u; ir_t ir; expansion_t exp; } WPADData;
enum { WPAD_EXP_NONE, WPAD_EXP_NUNCHUK, WPAD_EXP_CLASSIC, WPAD_EXP_GUITARHERO3 };
enum { EXP_NONE, EXP_NUNCHUK, EXP_CLASSIC, EXP_GUITAR_HERO_3 };
#define WPAD_BUTTON_LEFT 0x100
#define WPAD_BUTTON_RIGHT 0x200
#define WPAD_BUTTON_DOWN 0x400
#define WPAD_BUTTON_UP 0x800
#define WPAD_BUTTON_A 0x8
#define WPAD_BUTTON_B 0x4
#define WPAD_CLASSIC_BUTTON_LEFT (0x2 << 16)
#define WPAD_CLASSIC_BUTTON_RIGHT (0x8000 << 16)
#define WPAD_CLASSIC_BUTTON_DOWN (0x4000 << 16)
#define WPAD_CLASSIC_BUTTON_UP (0x1 << 16)
#define WPAD_CLASSIC_BUTTON_A (0x10 << 16)
