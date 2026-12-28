// tim57: the box that shows a Pandora station starting. Tim (Dec 28): "Rather than just
// saying loading if it could show real progress and progression, or at least indicate how
// long one should expect".
#ifndef _STARTBOX_H_
#define _STARTBOX_H_

#include "libwiigui/gui.h"
#include "pandoraui.h"

#define STARTBOX_W 556
#define STARTBOX_H 300
#define STARTBOX_BUTTON_Y 224 // where the Cancel button goes (the caller owns it)

class GuiStartBox : public GuiElement
{
	public:
		GuiStartBox();
		~GuiStartBox();
		//!Reads the state of the start (PandoraStartStatus) and draws the box
		void Draw();
		//!What the box says for a state. Draw() calls it; the simulator too.
		void Show(const PandoraStartInfo &s);
		//!Whether giving up makes sense in the state last shown (a station with songs on the card starts at once)
		bool CanCancel() { return canCancel; }
	private:
		void Line(GuiText *t, char *was, int size, const char *now);
		GuiImageData *card, *done, *now, *wait, *track, *fillL, *fillM, *fillR;
		GuiImage *fill;
		GuiText *title, *step[2], *side[2], *note;
		char titleS[160], stepS[2][72], sideS[2][48], noteS[128];
		int icon[2];    // 0 done, 1 in hand, 2 to come
		float frac;     // how full the bar is; below 0: no bar
		bool canCancel;
};

#endif
