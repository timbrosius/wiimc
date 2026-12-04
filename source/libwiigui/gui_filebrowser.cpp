/****************************************************************************
 * libwiigui
 *
 * Tantric 2009-2012
 *
 * gui_filebrowser.cpp
 *
 * GUI class definitions
 ***************************************************************************/

#include "gui.h"
#include "filebrowser.h"

// The ".." row can be pinned: while the list is scrolled (pageIndex > 0) row 0
// keeps showing the first entry and rows 1..size-1 show entries pageIndex+1 onward.
static inline bool CanPinTop(bool pinFirst, int size)
{
	return pinFirst && size > 2 && browser.first && browser.first->file &&
		strcmp(browser.first->file, "..") == 0;
}

GuiFileBrowser::GuiFileBrowser(int w, int s)
{
	pinFirst = false;
	rowW = w;                       // w is the width of the rows
	width = w + UI_SCROLL_W;        // the scroll column sits to their right
	height = s*UI_ROW_PITCH - 4;
	size = s;
	selectedItem = 0;
	selectable = true;
	listChanged = false;
	focus = 0; // allow focus

	trigA = new GuiTrigger;
	trigA->SetSimpleTrigger(-1, WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A, PAD_BUTTON_A, CTR_BUTTON_A);

	trigHeldA = new GuiTrigger;
	trigHeldA->SetHeldTrigger(-1, WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A, PAD_BUTTON_A, CTR_BUTTON_A);

	bgBrowseEntry = new GuiImageData(row_mid_png);
	bgBrowseEntryOver = new GuiImageData(row_over_mid_png);
	rowLeft = new GuiImageData(row_left_png);
	rowRight = new GuiImageData(row_right_png);
	rowLeftOver = new GuiImageData(row_over_left_png);
	rowRightOver = new GuiImageData(row_over_right_png);
	iconFolder = new GuiImageData(icon_folder_png);
	iconFolderChecked = new GuiImageData(icon_folder_checked_png);
	iconFile = new GuiImageData(icon_file_png);
	iconFileChecked = new GuiImageData(icon_file_checked_png);
	iconCheck = new GuiImageData(icon_check_png);
	iconPlay = new GuiImageData(icon_play_png);
	iconSD = new GuiImageData(icon_sd_png);
	iconUSB = new GuiImageData(icon_usb_png);
	iconDVD = new GuiImageData(icon_dvd_png);
	iconSMB = new GuiImageData(icon_smb_png);
	iconFTP = new GuiImageData(icon_ftp_png);

	// the scroll column: up button, track with a thumb, down button
	scrollbarTop = new GuiImageData(scroll_track_png);
	scrollbarMid = NULL;
	scrollbarBottom = NULL;
	scrollbarTopImg = new GuiImage(scrollbarTop);
	scrollbarTopImg->SetParent(this);
	scrollbarTopImg->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	scrollbarMidImg = new GuiImage;
	scrollbarBottomImg = new GuiImage;

	arrowDown = new GuiImageData(scroll_down_png);
	arrowDownImg = new GuiImage(arrowDown);
	arrowDownOver = new GuiImageData(scroll_down_over_png);
	arrowDownOverImg = new GuiImage(arrowDownOver);
	arrowUp = new GuiImageData(scroll_up_png);
	arrowUpImg = new GuiImage(arrowUp);
	arrowUpOver = new GuiImageData(scroll_up_over_png);
	arrowUpOverImg = new GuiImage(arrowUpOver);
	scrollbarBox = new GuiImageData(scroll_thumb_png);
	scrollbarBoxImg = new GuiImage(scrollbarBox);
	scrollbarBoxOver = new GuiImageData(scroll_thumb_over_png);
	scrollbarBoxOverImg = new GuiImage(scrollbarBoxOver);

	arrowUpBtn = new GuiButton(arrowUpImg->GetWidth(), arrowUpImg->GetHeight());
	arrowUpBtn->SetParent(this);
	arrowUpBtn->SetImage(arrowUpImg);
	arrowUpBtn->SetImageOver(arrowUpOverImg);
	arrowUpBtn->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	arrowUpBtn->SetSelectable(false);
	arrowUpBtn->SetClickable(false);
	arrowUpBtn->SetHoldable(true);
	arrowUpBtn->SetTrigger(trigHeldA);

	arrowDownBtn = new GuiButton(arrowDownImg->GetWidth(), arrowDownImg->GetHeight());
	arrowDownBtn->SetParent(this);
	arrowDownBtn->SetImage(arrowDownImg);
	arrowDownBtn->SetImageOver(arrowDownOverImg);
	arrowDownBtn->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	arrowDownBtn->SetSelectable(false);
	arrowDownBtn->SetClickable(false);
	arrowDownBtn->SetHoldable(true);
	arrowDownBtn->SetTrigger(trigHeldA);

	scrollbarBoxBtn = new GuiButton(scrollbarBoxImg->GetWidth(), scrollbarBoxImg->GetHeight());
	scrollbarBoxBtn->SetParent(this);
	scrollbarBoxBtn->SetImage(scrollbarBoxImg);
	scrollbarBoxBtn->SetImageOver(scrollbarBoxOverImg);
	scrollbarBoxBtn->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	scrollbarBoxBtn->SetSelectable(false);
	scrollbarBoxBtn->SetClickable(false);
	scrollbarBoxBtn->SetHoldable(true);
	scrollbarBoxBtn->SetTrigger(trigHeldA);
	PlaceScrollbar();
	
	// hide scrollbar until we have sufficient entries
	scrollbarTopImg->SetVisible(false);
	scrollbarMidImg->SetVisible(false);
	scrollbarBottomImg->SetVisible(false);
	arrowUpBtn->SetVisible(false);
	arrowDownBtn->SetVisible(false);
	scrollbarBoxBtn->SetVisible(false);
	arrowUpBtn->SetState(STATE_DISABLED);
	arrowDownBtn->SetState(STATE_DISABLED);
	scrollbarBoxBtn->SetState(STATE_DISABLED);

	for(int i=0; i<size; i++)
		MakeEntry(i);
}

GuiFileBrowser::~GuiFileBrowser()
{
	delete arrowUpBtn;
	delete arrowDownBtn;
	delete scrollbarBoxBtn;

	delete scrollbarTopImg;
	delete scrollbarMidImg;
	delete scrollbarBottomImg;
	delete arrowDownImg;
	delete arrowDownOverImg;
	delete arrowUpImg;
	delete arrowUpOverImg;
	delete scrollbarBoxImg;
	delete scrollbarBoxOverImg;

	delete bgBrowseEntry;
	delete bgBrowseEntryOver;
	delete rowLeft;
	delete rowRight;
	delete rowLeftOver;
	delete rowRightOver;
	delete iconFolder;
	delete iconFolderChecked;
	delete iconFile;
	delete iconFileChecked;
	delete iconCheck;
	delete iconPlay;
	delete iconSD;
	delete iconUSB;
	delete iconDVD;
	delete iconSMB;
	delete iconFTP;
	delete scrollbarTop;
	delete arrowDown;
	delete arrowDownOver;
	delete arrowUp;
	delete arrowUpOver;
	delete scrollbarBox;
	delete scrollbarBoxOver;

	delete trigA;
	delete trigHeldA;

	for(int i=0; i<size; i++)
	{
		delete fileListText[i];
		delete fileList[i];
		delete fileListBg[i];
		delete fileListBgOver[i];
		delete fileListIcon[i];
		delete rowL[i];
		delete rowR[i];
		delete rowLOver[i];
		delete rowROver[i];
	}
}

// overloaded new operator
void *GuiFileBrowser::operator new(size_t size)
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
void GuiFileBrowser::operator delete(void *p)
{
	gui_free(p);
}

// overloaded new operator for arrays
void *GuiFileBrowser::operator new[](size_t size)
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
void GuiFileBrowser::operator delete[](void *p)
{
	gui_free(p);
}

// The scroll column is 32 wide, 6 px to the right of the rows: a 32 px button at the top
// and bottom, and between them (4 px gaps) the track the thumb moves in.
void GuiFileBrowser::PlaceScrollbar()
{
	int x = rowW + 6;
	arrowUpBtn->SetPosition(x, 0);
	scrollbarTopImg->SetPosition(x, 36);
	arrowDownBtn->SetPosition(x, height-32);
	scrollbarBoxBtn->SetPosition(x+4, 39);
	scrollbarBoxBtn->SetMinY(39);                  // 3 px inside the top of the track
	scrollbarBoxBtn->SetMaxY(height-36-3-scrollbarBoxImg->GetHeight());
}

// A row is a 32 px high button. Its picture is in three parts so that any width works:
// a left end and a right end (drawn by this class) and a 16 px middle that repeats.
// The pictures are 40 px high: 4 px above and below are room for the focus ring.
void GuiFileBrowser::MakeEntry(int i)
{
	fileListText[i] = new GuiText(NULL, 17, UI_TEXT);
	fileListText[i]->SetAlignment(ALIGN_LEFT, ALIGN_MIDDLE);
	fileListText[i]->SetPosition(44, 0);
	fileListText[i]->SetMaxWidth(rowW-44-12);

	fileListBg[i] = new GuiImage(bgBrowseEntry);
	fileListBg[i]->SetTile((rowW-32)/16);
	fileListBg[i]->SetPosition(16, -4);

	fileListBgOver[i] = new GuiImage(bgBrowseEntryOver);
	fileListBgOver[i]->SetTile((rowW-32)/16);
	fileListBgOver[i]->SetPosition(16, -4);

	fileListIcon[i] = new GuiImage;
	fileListIcon[i]->SetPosition(12, 4);

	fileList[i] = new GuiButton(rowW, UI_ROW_H);
	fileList[i]->SetParent(this);
	fileList[i]->SetLabel(fileListText[i]);
	fileList[i]->SetImage(fileListBg[i]);
	fileList[i]->SetImageOver(fileListBgOver[i]);
	fileList[i]->SetIcon(fileListIcon[i]);
	fileList[i]->SetPosition(0, UI_ROW_PITCH*i);
	fileList[i]->SetTrigger(trigA);
	fileList[i]->SetVisible(false);
	fileList[i]->SetState(STATE_DISABLED);

	rowL[i] = new GuiImage(rowLeft);
	rowLOver[i] = new GuiImage(rowLeftOver);
	rowR[i] = new GuiImage(rowRight);
	rowROver[i] = new GuiImage(rowRightOver);
	rowL[i]->SetParent(fileList[i]);
	rowLOver[i]->SetParent(fileList[i]);
	rowR[i]->SetParent(fileList[i]);
	rowROver[i]->SetParent(fileList[i]);
	rowL[i]->SetPosition(-4, -4);
	rowLOver[i]->SetPosition(-4, -4);
	rowR[i]->SetPosition(rowW-16, -4);
	rowROver[i]->SetPosition(rowW-16, -4);
}

void GuiFileBrowser::ResetState()
{
	for(int i=0; i<size; i++)
		fileList[i]->ResetState();

	fileList[0]->SetState(STATE_SELECTED);
	selectedItem = 0;
	stateChan = -1;
	state = STATE_DEFAULT;
	listChanged = true;
}

void GuiFileBrowser::TriggerUpdate()
{
	if(browser.selIndex)
	{
		int pos = browser.selIndex->pos - browser.pageIndex;

		if(CanPinTop(pinFirst, size) && browser.pageIndex > 0)
		{
			if(browser.selIndex == browser.first)
			{
				pos = 0;
			}
			else if(pos == 0)
			{
				// this entry sits behind the pinned row: scroll up one so it shows
				--browser.pageIndex;
				pos = 1;
			}
		}

		if(pos >= 0 && pos < size)
			selectedItem = pos;
	}

	listChanged = true;
}

void GuiFileBrowser::SetRightCutoff()
{
	// nothing to do: the rows are made to the width given to the constructor
}

void GuiFileBrowser::ChangeSize(int newsize)
{
	if(newsize == size || newsize < 1 || newsize > FILE_PAGESIZE)
		return;
	
	if(newsize < size)
	{
		for(int i=newsize; i<size; i++)
		{
			delete fileListText[i];
			delete fileList[i];
			delete fileListBg[i];
			delete fileListBgOver[i];
			delete fileListIcon[i];
			delete rowL[i];
			delete rowR[i];
			delete rowLOver[i];
			delete rowROver[i];
		}
	}
	else
	{
		for(int i=size; i<newsize; i++)
			MakeEntry(i);
	}
	size = newsize;
	height = size*UI_ROW_PITCH - 4;
	PlaceScrollbar();
	listChanged = true;
}

void GuiFileBrowser::Draw()
{
	if(!this->IsVisible())
		return;

	for(int i=0; i<size; ++i)
	{
		if(fileList[i]->IsVisible())
		{
			int st = fileList[i]->GetState();
			if(st == STATE_SELECTED || st == STATE_HELD)
			{
				rowLOver[i]->Draw();
				rowROver[i]->Draw();
			}
			else
			{
				rowL[i]->Draw();
				rowR[i]->Draw();
			}
		}
		fileList[i]->Draw();
	}

	scrollbarTopImg->Draw();
	arrowUpBtn->Draw();
	arrowDownBtn->Draw();
	scrollbarBoxBtn->Draw();
	this->UpdateEffects();
}

void GuiFileBrowser::Update(GuiTrigger * t)
{
	if(state == STATE_DISABLED || !t)
		return;

	int position = 0;
	int positionWiimote = 0;
	int newIndex;
	const bool canPin = CanPinTop(pinFirst, size);
	const bool wasPinned = canPin && browser.pageIndex > 0;
	const int pageStep = canPin ? size-1 : size; // a pinned top row leaves one row fewer for songs

	arrowUpBtn->Update(t);
	arrowDownBtn->Update(t);
	scrollbarBoxBtn->Update(t);

	// move the file listing to respond to wiimote cursor movement
	if(scrollbarBoxBtn->GetState() == STATE_HELD &&
		scrollbarBoxBtn->GetStateChan() == t->chan &&
		t->wpad->ir.valid &&
		browser.numEntries > size
		)
	{
		scrollbarBoxBtn->SetPosition(0,0);
		// the middle of the thumb follows the pointer
		positionWiimote = t->wpad->ir.y - scrollbarBoxImg->GetHeight()/2 - scrollbarBoxBtn->GetTop();
		if(positionWiimote < scrollbarBoxBtn->GetMinY())
			positionWiimote = scrollbarBoxBtn->GetMinY();
		else if(positionWiimote > scrollbarBoxBtn->GetMaxY())
			positionWiimote = scrollbarBoxBtn->GetMaxY();

		if(size >= browser.numEntries)
		{
			newIndex = 0;
		}
		else
		{
			int top = scrollbarBoxBtn->GetMinY();
			int range = scrollbarBoxBtn->GetMaxY() - top;
			int at = positionWiimote - top;

			if(at < 0)
				at = 0;

			if(at > range)
				at = range;

			int maxIndex = browser.numEntries - size;
			newIndex = (maxIndex + 1) * at / range;

			if(newIndex > maxIndex)
				newIndex = maxIndex;
		}

		browser.pageIndex = newIndex;
		listChanged = true;
		focus = false;
	}

	if(arrowDownBtn->GetState() == STATE_HELD && arrowDownBtn->GetStateChan() == t->chan)
	{
		t->wpad->btns_d |= WPAD_BUTTON_DOWN;
		if(!this->IsFocused())
			((GuiWindow *)this->GetParent())->ChangeFocus(this);
	}
	else if(arrowUpBtn->GetState() == STATE_HELD && arrowUpBtn->GetStateChan() == t->chan)
	{
		t->wpad->btns_d |= WPAD_BUTTON_UP;
		if(!this->IsFocused())
			((GuiWindow *)this->GetParent())->ChangeFocus(this);
	}

	if(t->Right())
	{
		if(browser.pageIndex < browser.numEntries && browser.numEntries > size)
		{
			newIndex = browser.pageIndex + pageStep;
			if(newIndex+size >= browser.numEntries)
				newIndex = browser.numEntries-size;

			if(newIndex < 0)
				newIndex = 0;

			browser.pageIndex = newIndex;
			listChanged = true;
		}
	}
	else if(t->Left())
	{
		if(browser.pageIndex > 0)
		{
			newIndex = browser.pageIndex - pageStep;

			if(newIndex < 0)
				newIndex = 0;

			browser.pageIndex = newIndex;
			listChanged = true;
		}
	}
	else if(t->Down())
	{
		if(browser.pageIndex + selectedItem + 1 < browser.numEntries)
		{
			if(selectedItem == size-1)
			{
				// move list down by 1
				++browser.pageIndex;
				listChanged = true;
			}
			else if(fileList[selectedItem+1]->IsVisible())
			{
				fileList[selectedItem]->ResetState();
				fileList[++selectedItem]->SetState(STATE_SELECTED, -1);
			}
		}
	}
	else if(t->Up())
	{
		if(canPin && browser.pageIndex > 0 && selectedItem <= 1)
		{
			// row 0 is the pinned ".." row: from the first song row, scroll the list up
			if(selectedItem == 1)
			{
				--browser.pageIndex;
				listChanged = true;
			}
		}
		else if(selectedItem == 0 &&	browser.pageIndex + selectedItem > 0)
		{
			// move list up by 1
			--browser.pageIndex;
			listChanged = true;
		}
		else if(selectedItem > 0)
		{
			fileList[selectedItem]->ResetState();
			fileList[--selectedItem]->SetState(STATE_SELECTED, -1);
		}
	}

	// the top row has just become the pinned ".." row: keep the selection on a song
	if(canPin && !wasPinned && browser.pageIndex > 0 && selectedItem == 0)
	{
		fileList[0]->ResetState();
		selectedItem = 1;
		fileList[1]->SetState(STATE_SELECTED, -1);
	}

	if(listChanged)
	{
		if(browser.numEntries > size)
		{
			scrollbarTopImg->SetVisible(true);
			scrollbarMidImg->SetVisible(true);
			scrollbarBottomImg->SetVisible(true);
			arrowUpBtn->SetVisible(true);
			arrowDownBtn->SetVisible(true);
			scrollbarBoxBtn->SetVisible(true);

			if(arrowUpBtn->GetState() == STATE_DISABLED)
			{
				arrowUpBtn->SetState(STATE_DEFAULT);
				arrowDownBtn->SetState(STATE_DEFAULT);
				scrollbarBoxBtn->SetState(STATE_DEFAULT);
			}
		}
		else
		{
			scrollbarTopImg->SetVisible(false);
			scrollbarMidImg->SetVisible(false);
			scrollbarBottomImg->SetVisible(false);
			arrowUpBtn->SetVisible(false);
			arrowDownBtn->SetVisible(false);
			scrollbarBoxBtn->SetVisible(false);
			arrowUpBtn->SetState(STATE_DISABLED);
			arrowDownBtn->SetState(STATE_DISABLED);
			scrollbarBoxBtn->SetState(STATE_DISABLED);
		}
	}

	const bool pinned = canPin && browser.pageIndex > 0;
	BROWSERENTRY *entry = pinned ? browser.first : PositionToEntry(&browser, browser.pageIndex);
	char disp[255];

	for(int i=0; i<size ; ++i)
	{
		if(listChanged)
		{
			if(entry)
			{
				if(fileList[i]->GetState() == STATE_DISABLED)
					fileList[i]->SetState(STATE_DEFAULT);

				fileList[i]->SetVisible(true);

				GetDisplay(entry, disp, 255);
				fileListText[i]->SetText(disp);

				switch(entry->icon)
				{
					case ICON_FOLDER:
						fileListIcon[i]->SetImage(iconFolder);
						break;
					case ICON_FOLDER_CHECKED:
						fileListIcon[i]->SetImage(iconFolderChecked);
						break;
					case ICON_FILE:
						fileListIcon[i]->SetImage(iconFile);
						break;
					case ICON_FILE_CHECKED:
						fileListIcon[i]->SetImage(iconFileChecked);
						break;
					case ICON_CHECK:
						fileListIcon[i]->SetImage(iconCheck);
						break;
					case ICON_PLAY:
						fileListIcon[i]->SetImage(iconPlay);
						break;
					case ICON_SD:
						fileListIcon[i]->SetImage(iconSD);
						break;
					case ICON_USB:
						fileListIcon[i]->SetImage(iconUSB);
						break;
					case ICON_DVD:
						fileListIcon[i]->SetImage(iconDVD);
						break;
					case ICON_SMB:
						fileListIcon[i]->SetImage(iconSMB);
						break;
					case ICON_FTP:
						fileListIcon[i]->SetImage(iconFTP);
						break;
					default:
						fileListIcon[i]->SetImage(NULL);
						break;
				}
			}
			else
			{
				fileList[i]->SetVisible(false);
				fileList[i]->SetState(STATE_DISABLED);
			}
		}

		if(i != selectedItem && fileList[i]->GetState() == STATE_SELECTED)
			fileList[i]->ResetState();
		else if(i == selectedItem && fileList[i]->GetState() == STATE_DEFAULT)
			fileList[selectedItem]->SetState(STATE_SELECTED, -1);
		
		if(!(t->wpad->btns_h & WPAD_BUTTON_DOWN) && !(t->wpad->btns_h & WPAD_BUTTON_UP))
		{
			int currChan = t->chan;
			if(t->wpad->ir.valid && !fileList[i]->IsInside(t->wpad->ir.x, t->wpad->ir.y))
				t->chan = -1;
			fileList[i]->Update(t);
			t->chan = currChan;

			// override state chan
			if(fileList[i]->GetStateChan() != -1)
				fileList[i]->SetStateChan(-1);
		}

		if(fileList[i]->GetState() == STATE_SELECTED)
		{
			selectedItem = i;
			if(entry) browser.selIndex = entry;
		}

		if(selectedItem == i)
			fileListText[i]->SetScroll(SCROLL_HORIZONTAL);
		else
			fileListText[i]->SetScroll(SCROLL_NONE);
		if(entry)
		{
			if(pinned && i == 0)
				entry = PositionToEntry(&browser, browser.pageIndex + 1);
			else
				entry = entry->next;
		}
	}

	// update the location of the scroll box based on the position in the file list
	if(positionWiimote > 0)
	{
		position = positionWiimote; // follow wiimote cursor
		scrollbarBoxBtn->SetPosition(rowW+10, position);
	}
	else if(listChanged)
	{
		int top = scrollbarBoxBtn->GetMinY();

		if(browser.numEntries <= size)
		{
			position = top;
		}
		else
		{
			int range = scrollbarBoxBtn->GetMaxY() - top;
			position = top + range * browser.pageIndex / (browser.numEntries - size);
		}

		scrollbarBoxBtn->SetPosition(rowW+10, position);
	}

	listChanged = false;

	if(updateCB)
		updateCB(this);
}
