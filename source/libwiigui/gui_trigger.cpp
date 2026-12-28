/****************************************************************************
 * libwiigui
 *
 * Tantric 2009-2012
 *
 * gui_trigger.cpp
 *
 * GUI class definitions
 ***************************************************************************/

#include "gui.h"
#include <ogc/lwp_watchdog.h>
#include <gctypes.h>

static u64 timeprev[4];
static u64 now[4];
static u32 delay[4];

// tim60: the repeat of a held direction belongs to the whole frame. It went to whoever asked first
// (one of the bars, often), and the list that was meant never moved.
u32 padFrame = 1;
static u32 heldFrame[4] = { 0, 0, 0, 0 }; // the frame of the last move by holding
static int heldDir[4];
static bool heldNew[4];                   // ... which was a stick just pushed over: as good as a press
static u32 askFrame[4][4];                // the last frame with this direction down

bool GuiTrigger::Repeating()
{
	return chan >= 0 && chan < 4 && heldFrame[chan] == padFrame && !heldNew[chan];
}

// a new press of the direction dir (0-3)
bool GuiTrigger::NewPress(int dir)
{
	if(chan < 0 || chan > 3)
		return true;
	askFrame[chan][dir] = padFrame;
	timeprev[chan] = gettime();
	delay[chan] = SCROLL_DELAY_INITIAL; // reset scroll delay
	return true;
}

bool GuiTrigger::HeldAgain(int dir)
{
	if(chan < 0 || chan > 3)
		return false;
	bool fresh = padFrame - askFrame[chan][dir] > 1; // a stick has no "pressed just now" of its own
	askFrame[chan][dir] = padFrame;
	if(heldFrame[chan] == padFrame)
		return heldDir[chan] == dir;

	now[chan] = gettime();
	if(fresh)
		delay[chan] = SCROLL_DELAY_INITIAL;
	else if(diff_usec(timeprev[chan], now[chan]) <= delay[chan])
		return false;
	else if(delay[chan] == SCROLL_DELAY_INITIAL)
		delay[chan] = SCROLL_DELAY_LOOP;
	else if(delay[chan] >= SCROLL_DELAY_MIN + SCROLL_DELAY_DECREASE)
		delay[chan] -= SCROLL_DELAY_DECREASE;
	timeprev[chan] = now[chan];
	heldFrame[chan] = padFrame;
	heldDir[chan] = dir;
	heldNew[chan] = fresh;
	return true;
}

/**
 * Constructor for the GuiTrigger class.
 */
GuiTrigger::GuiTrigger()
{
	chan = -1;
	memset(&wpaddata, 0, sizeof(WPADData));
	memset(&pad, 0, sizeof(PADData));
	memset(&cpad, 0, sizeof(ctr_state_t));
	wpad = &wpaddata;
}

/**
 * Destructor for the GuiTrigger class.
 */
GuiTrigger::~GuiTrigger()
{
}

// overloaded new operator
void *GuiTrigger::operator new(size_t size)
{
	void *p = gui_malloc(size);

	if (!p)
	{
		bad_alloc ba;
		throw ba;
	}
	return p;
}

// overloaded delete operator
void GuiTrigger::operator delete(void *p)
{
	gui_free(p);
}

// overloaded new operator for arrays
void *GuiTrigger::operator new[](size_t size)
{
	void *p = gui_malloc(size);

	if (!p)
	{
		bad_alloc ba;
		throw ba;
	}
	return p;
}

// overloaded delete operator for arrays
void GuiTrigger::operator delete[](void *p)
{
	gui_free(p);
}

/**
 * Sets a simple trigger. Requires:
 * - Element is selected
 * - Trigger button is pressed
 */
void GuiTrigger::SetSimpleTrigger(s32 ch, u32 wiibtns, u16 gcbtns, uint32_t ctrbtns)
{
	type = TRIGGER_SIMPLE;
	chan = ch;
	wpaddata.btns_d = wiibtns;
	pad.btns_d = gcbtns;
	cpad.data.down = ctrbtns;
}

/**
 * Sets a held trigger. Requires:
 * - Element is selected
 * - Trigger button is pressed and held
 */
void GuiTrigger::SetHeldTrigger(s32 ch, u32 wiibtns, u16 gcbtns, uint32_t ctrbtns)
{
	type = TRIGGER_HELD;
	chan = ch;
	wpaddata.btns_h = wiibtns;
	pad.btns_h = gcbtns;
	cpad.data.held = ctrbtns;
}

/**
 * Sets a button trigger. Requires:
 * - Trigger button is pressed
 */
void GuiTrigger::SetButtonOnlyTrigger(s32 ch, u32 wiibtns, u16 gcbtns, uint32_t ctrbtns)
{
	type = TRIGGER_BUTTON_ONLY;
	chan = ch;
	wpaddata.btns_d = wiibtns;
	pad.btns_d = gcbtns;
	cpad.data.down = ctrbtns;
}

/**
 * Sets a button trigger. Requires:
 * - Trigger button is pressed
 * - Parent window is in focus
 */
void GuiTrigger::SetButtonOnlyInFocusTrigger(s32 ch, u32 wiibtns, u16 gcbtns, uint32_t ctrbtns)
{
	type = TRIGGER_BUTTON_ONLY_IN_FOCUS;
	chan = ch;
	wpaddata.btns_d = wiibtns;
	pad.btns_d = gcbtns;
	cpad.data.down = ctrbtns;
}

/****************************************************************************
 * WPAD_Stick
 *
 * Get X/Y value from Wii Joystick (classic, nunchuk) input
 ***************************************************************************/

s8 GuiTrigger::WPAD_Stick(u8 stick, int axis)
{
	#ifdef HW_RVL

	float mag = 0.0;
	float ang = 0.0;

	switch (wpad->exp.type)
	{
		case WPAD_EXP_NUNCHUK:
		case WPAD_EXP_GUITARHERO3:
			if (stick == 0)
			{
				mag = wpad->exp.nunchuk.js.mag;
				ang = wpad->exp.nunchuk.js.ang;
			}
			break;

		case WPAD_EXP_CLASSIC:
			if (stick == 0)
			{
				mag = wpad->exp.classic.ljs.mag;
				ang = wpad->exp.classic.ljs.ang;
			}
			else
			{
				mag = wpad->exp.classic.rjs.mag;
				ang = wpad->exp.classic.rjs.ang;
			}
			break;

		default:
			break;
	}

	/* calculate x/y value (angle need to be converted into radian) */
	if (mag > 1.0) mag = 1.0;
	else if (mag < -1.0) mag = -1.0;
	double val;

	if(axis == 0) // x-axis
		val = mag * sin((PI * ang)/180.0f);
	else // y-axis
		val = mag * cos((PI * ang)/180.0f);

	return (s8)(val * 128.0f);

	#else
	return 0;
	#endif
}

s8 GuiTrigger::WPAD_StickX(u8 stick)
{
	return WPAD_Stick(stick, 0);
}

s8 GuiTrigger::WPAD_StickY(u8 stick)
{
	return WPAD_Stick(stick, 1);
}

bool GuiTrigger::Left()
{
	u32 wiibtn = WPAD_BUTTON_LEFT;

	if((wpad->btns_d | wpad->btns_h) & (wiibtn | WPAD_CLASSIC_BUTTON_LEFT)
			|| (pad.btns_d | pad.btns_h) & PAD_BUTTON_LEFT
			|| (cpad.data.down | cpad.data.held) & CTR_BUTTON_LEFT
			|| (cpad.data.down | cpad.data.held) & CTR_STICK_LEFT
			|| pad.stickX < -PADCAL
			|| WPAD_StickX(0) < -PADCAL)
	{
		if(wpad->btns_d & (wiibtn | WPAD_CLASSIC_BUTTON_LEFT)
			|| pad.btns_d & PAD_BUTTON_LEFT || cpad.data.down & CTR_BUTTON_LEFT || cpad.data.down & CTR_STICK_LEFT)
		{
			return this->NewPress(0);
		}

		return this->HeldAgain(0);
	}
	return false;
}

bool GuiTrigger::Right()
{
	u32 wiibtn = WPAD_BUTTON_RIGHT;

	if((wpad->btns_d | wpad->btns_h) & (wiibtn | WPAD_CLASSIC_BUTTON_RIGHT)
			|| (pad.btns_d | pad.btns_h) & PAD_BUTTON_RIGHT
			|| (cpad.data.down | cpad.data.held) & CTR_BUTTON_RIGHT
			|| (cpad.data.down | cpad.data.held) & CTR_STICK_RIGHT
			|| pad.stickX > PADCAL
			|| WPAD_StickX(0) > PADCAL)
	{
		if(wpad->btns_d & (wiibtn | WPAD_CLASSIC_BUTTON_RIGHT)
			|| pad.btns_d & PAD_BUTTON_RIGHT || cpad.data.down & CTR_BUTTON_RIGHT || cpad.data.down & CTR_STICK_RIGHT)
		{
			return this->NewPress(1);
		}

		return this->HeldAgain(1);
	}
	return false;
}

bool GuiTrigger::Up()
{
	u32 wiibtn = WPAD_BUTTON_UP;

	if((wpad->btns_d | wpad->btns_h) & (wiibtn | WPAD_CLASSIC_BUTTON_UP)
			|| (pad.btns_d | pad.btns_h) & PAD_BUTTON_UP
			|| (cpad.data.down | cpad.data.held) & CTR_BUTTON_UP
			|| (cpad.data.down | cpad.data.held) & CTR_STICK_UP
			|| pad.stickY > PADCAL
			|| WPAD_StickY(0) > PADCAL)
	{
		if(wpad->btns_d & (wiibtn | WPAD_CLASSIC_BUTTON_UP)
			|| pad.btns_d & PAD_BUTTON_UP || cpad.data.down & CTR_BUTTON_UP || cpad.data.down & CTR_STICK_UP)
		{
			return this->NewPress(2);
		}

		return this->HeldAgain(2);
	}
	return false;
}

bool GuiTrigger::Down()
{
	u32 wiibtn = WPAD_BUTTON_DOWN;

	if((wpad->btns_d | wpad->btns_h) & (wiibtn | WPAD_CLASSIC_BUTTON_DOWN)
			|| (pad.btns_d | pad.btns_h) & PAD_BUTTON_DOWN
			|| (cpad.data.down | cpad.data.held) & CTR_BUTTON_DOWN
			|| (cpad.data.down | cpad.data.held) & CTR_STICK_DOWN
			|| pad.stickY < -PADCAL
			|| WPAD_StickY(0) < -PADCAL)
	{
		if(wpad->btns_d & (wiibtn | WPAD_CLASSIC_BUTTON_DOWN)
			|| pad.btns_d & PAD_BUTTON_DOWN || cpad.data.down & CTR_BUTTON_DOWN || cpad.data.down & CTR_STICK_DOWN)
		{
			return this->NewPress(3);
		}

		return this->HeldAgain(3);
	}
	return false;
}

