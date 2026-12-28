/****************************************************************************
 * tim57: the box that shows a Pandora station starting (see startbox.h).
 * It draws itself from PandoraStartStatus() each frame, in the GUI thread, so
 * nothing else has to touch its texts.
 *
 *   Starting Blackmore's Night Radio
 *   (done) Songs chosen by Pandora                 3 s
 *   (now)  Downloading the first song    1.4 of 2.3 MB
 *   [=============================             ]
 *              About 6 seconds left
 *                   [ Cancel ]
 ***************************************************************************/
#include <gccore.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "startbox.h"
#include "filelist.h"
#include "video.h"

#define FILL_TILES 120 // the bar's middle: 4 units a piece, between its two 8-unit ends in a 500-unit track

GuiStartBox::GuiStartBox()
{
	width = STARTBOX_W;
	height = STARTBOX_H;
	card = new GuiImageData(dialog_tall_png);
	done = new GuiImageData(step_done_png);
	now = new GuiImageData(step_now_png);
	wait = new GuiImageData(step_wait_png);
	track = new GuiImageData(progress_track_std_png);
	fillL = new GuiImageData(progressbar_left_png);
	fillM = new GuiImageData(progressbar_mid_png);
	fillR = new GuiImageData(progressbar_right_png);
	fill = new GuiImage(fillM);
	fill->SetParent(this);
	fill->SetPosition(40, 152);

	title = new GuiText(NULL, 21, UI_TEXT);
	title->SetParent(this);
	title->SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	title->SetPosition(0, 28);
	title->SetMaxWidth(492);
	for(int i = 0; i < 2; i++)
	{
		step[i] = new GuiText(NULL, 16, UI_TEXT);
		step[i]->SetParent(this);
		step[i]->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
		step[i]->SetPosition(80, 78 + i*36);
		side[i] = new GuiText(NULL, 15, UI_TEXT);
		side[i]->SetParent(this);
		side[i]->SetAlignment(ALIGN_RIGHT, ALIGN_TOP);
		side[i]->SetPosition(-48, 79 + i*36);
		stepS[i][0] = sideS[i][0] = 0;
		icon[i] = 2;
	}
	note = new GuiText(NULL, 17, UI_TEXT_BLUE);
	note->SetParent(this);
	note->SetAlignment(ALIGN_CENTRE, ALIGN_TOP);
	note->SetPosition(0, 180);
	note->SetMaxWidth(500);
	titleS[0] = noteS[0] = 0;
	frac = -1;
	canCancel = false;
}

GuiStartBox::~GuiStartBox()
{
	delete title; delete note; delete fill;
	for(int i = 0; i < 2; i++) { delete step[i]; delete side[i]; }
	delete card; delete done; delete now; delete wait; delete track; delete fillL; delete fillM; delete fillR;
}

// (a text is only set again when it has changed)
void GuiStartBox::Line(GuiText *t, char *was, int size, const char *text)
{
	if(strcmp(was, text) == 0)
		return;
	snprintf(was, size, "%s", text);
	t->SetText(text[0] ? text : NULL);
}

void GuiStartBox::Show(const PandoraStartInfo &s)
{
	char t[160], st[2][72] = {"", ""}, sd[2][48] = {"", ""}, n[128] = "";
	snprintf(t, sizeof(t), "Starting %.100s", s.name[0] ? s.name : "the station");
	frac = -1;
	canCancel = s.kept <= 0 && !s.cancelling && s.phase != PANDORA_START_PLAY && s.phase != PANDORA_START_NONE;

	if(s.kept > 0)
	{
		// songs of it are on the card: it plays at once
		icon[0] = 0;
		snprintf(st[0], sizeof(st[0]), "%d song%s ready on the card", s.kept, s.kept == 1 ? "" : "s");
		icon[1] = 1;
		snprintf(st[1], sizeof(st[1]), "Starting the first song");
		snprintf(n, sizeof(n), "It will play in a moment");
	}
	else if(s.phase == PANDORA_START_DOWNLOAD || s.phase == PANDORA_START_PLAY)
	{
		bool play = s.phase == PANDORA_START_PLAY;
		icon[0] = 0;
		snprintf(st[0], sizeof(st[0]), "Songs chosen by Pandora");
		if(s.listSecs >= 0)
			snprintf(sd[0], sizeof(sd[0]), "%d s", s.listSecs < 1 ? 1 : s.listSecs);
		icon[1] = play ? 0 : 1;
		snprintf(st[1], sizeof(st[1]), play ? "First song downloaded" : "Downloading the first song");
		frac = play ? 1 : s.total ? (float)s.have / s.total : 0;
		if(s.total)
			snprintf(sd[1], sizeof(sd[1]), "%.1f of %.1f MB", (play ? s.total : s.have) / 1048576.0f, s.total / 1048576.0f);
		if(play)
			snprintf(n, sizeof(n), "Starting the song");
		else if(s.linkDown >= 3 && s.quiet >= 3)
			snprintf(n, sizeof(n), "The Wi-Fi has dropped. Waiting for it: %d s", s.linkDown);
		else if(!s.total)
			snprintf(n, sizeof(n), s.tries > 1 ? "Connecting to the music server again" : "Connecting to the music server");
		else if(s.quiet >= 4)
			snprintf(n, sizeof(n), "Nothing has arrived for %d s. Waiting", s.quiet);
		else if(s.rate >= 2000 && s.have < s.total)
		{
			float left = (s.total - s.have) / s.rate;
			int secs = (int)ceilf(left);
			if(secs > 20) secs = (secs + 4) / 5 * 5; // (steadier numbers when it is far off)
			if(left < 1.5f)
				snprintf(n, sizeof(n), "Almost there");
			else if(secs >= 90)
				snprintf(n, sizeof(n), "About %d minutes left", (secs + 30) / 60);
			else
				snprintf(n, sizeof(n), "About %d seconds left", secs);
		}
		else
			snprintf(n, sizeof(n), "Working out how long it will take");
	}
	else
	{
		// the song before is being stopped, or Pandora is being asked for songs
		icon[0] = 1;
		snprintf(st[0], sizeof(st[0]), "Asking Pandora for songs");
		if(s.phase == PANDORA_START_SONGS && s.secs >= 1)
			snprintf(sd[0], sizeof(sd[0]), "%d s", s.secs);
		icon[1] = 2;
		snprintf(st[1], sizeof(st[1]), "Download the first song");
		frac = 0;
		if(s.linkDown >= 3)
			snprintf(n, sizeof(n), "The Wi-Fi has dropped. Waiting for it: %d s", s.linkDown);
		else if(s.phase == PANDORA_START_SONGS && s.secs >= 8)
			snprintf(n, sizeof(n), "Pandora is slow to answer");
		else
			snprintf(n, sizeof(n), "This usually takes a few seconds");
	}
	if(s.cancelling)
		snprintf(n, sizeof(n), "Cancelling...");

	Line(title, titleS, sizeof(titleS), t);
	for(int i = 0; i < 2; i++)
	{
		Line(step[i], stepS[i], sizeof(stepS[i]), st[i]);
		Line(side[i], sideS[i], sizeof(sideS[i]), sd[i]);
		step[i]->SetColor(icon[i] == 1 ? UI_TEXT : UI_TEXT_SOFT);
		side[i]->SetColor(icon[i] == 1 ? UI_TEXT : UI_TEXT_SOFT);
	}
	Line(note, noteS, sizeof(noteS), n);
}

void GuiStartBox::Draw()
{
	if(!this->IsVisible())
		return;
	if(drawPass == 0) // (a wide screen is drawn in two halves: once a frame is enough)
	{
		PandoraStartInfo s;
		PandoraStartStatus(&s);
		Show(s);
	}
	int x = this->GetLeft(), y = this->GetTop();
	card->Draw(x, y);
	title->Draw();
	GuiImageData *mark[3] = {done, now, wait};
	for(int i = 0; i < 2; i++)
	{
		mark[icon[i]]->Draw(x + 44, y + 76 + i*36);
		step[i]->Draw();
		side[i]->Draw();
	}
	if(frac >= 0)
	{
		track->Draw(x + 28, y + 152);
		if(frac > 0.01f)
		{
			int tiles = (int)(FILL_TILES * (frac > 1 ? 1 : frac) + 0.5f);
			fillL->Draw(x + 32, y + 152);
			fill->SetTile(tiles);
			if(tiles > 0)
				fill->Draw();
			fillR->Draw(x + 40 + tiles*4, y + 152);
		}
	}
	note->Draw();
	this->UpdateEffects();
}
