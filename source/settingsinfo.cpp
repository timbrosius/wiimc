/****************************************************************************
 * tim58: what each setting does, in plain words, and its choices, for the
 * panel at the right of the Settings pages (settingsview.cpp).
 * Every line was written from what the code does with the setting. The values
 * must be spelled as the page in menu.cpp prints them; the test in
 * tools/gxsim (settings.cpp) checks that each text fits the panel.
 ***************************************************************************/
#include <string.h>
#include "settingsview.h"
#include "menu.h"

#define G MENU_SETTINGS_GLOBAL
#define V MENU_SETTINGS_VIDEOS
#define M MENU_SETTINGS_MUSIC
#define D MENU_SETTINGS_DVD
#define O MENU_SETTINGS_ONLINEMEDIA
#define N MENU_SETTINGS_NETWORK
#define SMB MENU_SETTINGS_NETWORK_SMB
#define FTP MENU_SETTINGS_NETWORK_FTP
#define S MENU_SETTINGS_SUBTITLES
#define C MENU_SETTINGS_SHUFFLE
#define A MENU_SETTINGS_ABOUT
#define TENS "10%|20%|30%|40%|50%|60%|70%|80%|90%|100%"
#define SKIPS "5 sec|10 sec|15 sec|30 sec|60 sec|120 sec|300 sec|600 sec|1200 sec"

const SettingInfo settingInfos[] = {
{G, "Language", SI_CHOICE, "English|Espa\xF1ol=Espa\xC3\xB1ol|Korean", "The language of WiiMC's menus. Korean needs the file ko.ttf in WiiMC's folder."},
{G, "Volume", SI_CHOICE, "0%|" TENS, "How loud WiiMC plays. The speaker button in the grey bar changes it too."},
{G, "File Extensions", SI_CHOICE, "Show|Hide", "Whether the lists show the end of a file's name, such as .mp4 or .mp3."},
{G, "Exit Action", SI_CHOICE, "Auto|Return to Wii Menu=Wii Menu|Power Off Wii=Turn the Wii off|Return to Loader=Homebrew Channel", "Where you go when you leave WiiMC. Auto goes back to whatever started it."},
{G, "Wii Remote Rumble", SI_CHOICE, "On|Off", "The remote buzzes when the pointer comes onto a button."},
{G, "Sleep Timer", SI_CHOICE, "Off|30 min|60 min|90 min|120 min|150 min|180 min", "Turns the Wii off after this time, even while playing. It starts when you leave this page."},
{G, "Screensaver Delay", SI_CHOICE, "2 min|5 min|10 min|15 min|30 min|60 min", "How long nothing is pressed before the screensaver starts."},
{G, "Inactivity Shutdown", SI_CHOICE, "Off|1 hours=1 hour|2 hours|3 hours|4 hours|5 hours|6 hours|7 hours|8 hours", "Turns the Wii off when it has not been used for this long. Never while music plays."},
{G, "Browser Folders", SI_CHOICE, "Static=Always the same|Use Last Browsed=The last one used", "Where Videos, Music and Online open: in the folder set on their page, or in the one you were in last."},
{G, "Starting Area", SI_CHOICE, "Home|Videos|Music|DVD|Online Media", "The screen WiiMC opens on."},
{G, "Artwork Viewer", SI_CHOICE, "On|Off", "Shows covers and posters beside the lists in Videos and Music."},
{G, "Art Folder", SI_TEXT, "Change folder", "One folder with covers and posters. WiiMC looks here before it looks beside the file."},
{G, "Screensaver Banners", SI_CHOICE, "On*=On|Off*=Off", "In Videos, the screensaver shows wide pictures instead of the logo."},
{G, "Banner Folder", SI_TEXT, "Change folder", "The pictures for Screensaver Banners, when Banner Screensaver (Online Media) is off."},
{G, "JPEG Resample", SI_CHOICE, "On|Off", "Makes large covers smaller with care. They look smoother and take a little longer to show."},
{G, "Night Filter", SI_CHOICE, "On|Off", "Darkens the picture for watching at night. Switches Deflicker off."},
{G, "Screen Burn-in Reduction", SI_CHOICE, "On|Off", "Dims the screen a few seconds after the screensaver starts. Not while a cover shows."},
{G, "Double Strike", SI_CHOICE, "On|Off", "240 lines, as old game consoles draw. For tube TVs; many flat TVs can't show it."},
{G, "Force 576p", SI_CHOICE, "On|Off", "576 lines instead of 480, for European TVs on component cables."},
{G, "Enhanced Resolution", SI_CHOICE, "Off|On|Auto", "Plays videos 720 pixels across instead of 640. Auto does it for videos wider than 670."},

{V, "Screen Zoom", SI_OPEN, "Adjust", "Makes the picture of a video larger or smaller, across and up and down."},
{V, "Screen Position", SI_OPEN, "Adjust", "Moves the picture of a video left, right, up or down on the screen."},
{V, "Frame Dropping", SI_CHOICE, "Auto|Always|Disabled=Off", "Skips pictures when the Wii can't keep up, so sound and picture stay together. Always skips harder."},
{V, "Aspect Ratio", SI_CHOICE, "Auto|4:3=4:3|16:9=16:9|1.85:1=1.85:1|2.35:1=2.35:1", "The shape of the picture. Auto uses the shape the video itself gives."},
{V, "Cache Fill", SI_CHOICE, TENS, "How much of the buffer is filled before a video starts. More takes longer to start."},
{V, "Audio Language", SI_OPEN, "Choose a language", "The sound track to play when a video has several."},
{V, "Audio Delay", SI_OPEN, "Type a number", "Moves the sound against the picture, in seconds, when the two are not together."},
{V, "Auto-Resume", SI_CHOICE, "On|Off", "A video goes on from where you stopped it last time."},
{V, "Auto-Play Next Video", SI_CHOICE, "Off|Through=All, then stop|Shuffle|Loop=Repeat this one|Continuous=All, then again", "What plays when a video ends: the others in its folder, or nothing."},
{V, "Skip Backward", SI_CHOICE, SKIPS, "How far Left on the remote goes back in a video."},
{V, "Skip Forward", SI_CHOICE, SKIPS, "How far Right on the remote goes ahead in a video."},
{V, "Videos Folder", SI_TEXT, "Change folder", "Where Videos opens. It follows you around unless Browser Folders (Global) is Always the same."},
{V, "Force Fullscreen in 4:3", SI_CHOICE, "On|Off", "Fills a 4:3 screen with a wide video; its sides are cut off."},
{V, "Volume Normalizer", SI_CHOICE, "0=Off|1=Method 1|2=Method 2", "Makes quiet parts louder and loud parts quieter. Try both methods and keep the better one."},
{V, "Deflicker", SI_CHOICE, "On|Off", "Softens the picture so that thin lines don't flicker on a tube TV. Best off on a flat TV."},
{V, "Set VI Width to 720", SI_CHOICE, "On|Off", "Sends videos to the TV 720 wide instead of 711: a hair wider. The menus always do."},
{V, "Skip Deblocking Filter", SI_CHOICE, "On|Off", "Leaves out a smoothing step. Less work for the Wii, so fewer stutters, but blocks may show."},

{M, "Play Order", SI_CHOICE, "Single=One song|Continuous=All, then again|Shuffle|Loop=Repeat this one|Through=All, then stop", "What plays when a song ends."},
{M, "Screensaver Art", SI_CHOICE, "Off|Top|Side|Full|Full Alt|Cover + Reflection|Full Screen Pan|Visualizer", "How the screensaver shows a song's cover."},
{M, "Internal Loops", SI_OPEN, "Type a number", "How many times game music with a loop inside it (such as BRSTM) goes round again. 0 plays it once."},
{M, "Music Folder", SI_TEXT, "Change folder", "Where Music opens. It follows you around unless Browser Folders (Global) is Always the same."},

{D, "DVD Menu", SI_OPEN, "Type a number", "What a disc starts with. 0: its menu. 1: the main film. 2 to 12: the title with that number."},
{D, "DVD Support", SI_CHOICE, "Enabled=On|Disabled=Off", "Off takes DVD out of the tabs and the Home screen."},
{D, "Interlacing", SI_CHOICE, "Original|TV|Blur", "For discs made of half pictures. TV leaves joining them to the TV; Blur blends them."},

{O, "Cache Fill", SI_CHOICE, "5%|10%|15%|20%|25%|30%|35%|40%|45%|50%|55%|60%|65%|70%|75%|80%|85%|90%|95%|100%", "How much of the buffer is filled before a stream starts. More takes longer to start."},
{O, "Online Media Folder", SI_TEXT, "Change folder", "Where Online opens. It follows you around unless Browser Folders (Global) is Always the same."},
{O, "Yggdrasil Radio", SI_CHOICE, "Tunein|Tunein+Yggdrasil|LQ|HQ|Highest Resolution", "Where the pictures for this station come from."},
{O, "ANISON.FM", SI_CHOICE, "Tunein|Tunein+ANISON.FM|Cover 200px|Poster 150px|Poster 300px", "Where the pictures for this station come from."},
{O, "Banner Screensaver", SI_CHOICE, "On=From the internet|Off=From the Banner Folder", "Where Screensaver Banners (Global) takes its pictures."},
{O, "Pandora Email", SI_TEXT, "Change email", "The email address of your Pandora account."},
{O, "Pandora Password", SI_OPEN, "Type a new password", "The password of your Pandora account. It is saved on the SD card as plain text."},
{O, "Pandora Channel Shuffle", SI_CHOICE, "On|Off", "Pandora goes on to another channel after a few songs. Button 2 on the Pandora pages does the same."},
{O, "Songs per Channel", SI_CHOICE, "3|5|8|10", "How many songs Channel Shuffle plays before it moves on."},
{O, "Shuffle From", SI_CHOICE, "Played before|All channels|Channels I choose", "Which channels take part. Christmas ones only from November 20 to January 1, unless you choose them."},
{O, "Shuffle Channels", SI_OPEN, "Choose channels", "Pick the channels for Channel Shuffle one by one. This sets Shuffle From to Channels I choose."},

{N, "Add SMB Share", SI_OPEN, "Add", "A folder shared by a computer or a network drive. It then shows among the drives."},
{N, "Add FTP Site", SI_OPEN, "Add", "Files on an FTP server. It then shows among the drives."},
{SMB, "Display Name", SI_TEXT, "Change", "The name WiiMC shows for this share. A computer's name here can find its address."},
{SMB, "Share IP", SI_TEXT, "Change", "The computer's address on your network, such as 192.168.1.20."},
{SMB, "Share Name", SI_TEXT, "Change", "The name the computer shares the folder under."},
{SMB, "Username", SI_TEXT, "Change", "The account on that computer, if it asks for one."},
{SMB, "Password", SI_OPEN, "Type a new password", "The password of that account. It is not shown here."},
{SMB, "Delete this share", SI_OPEN, "Delete", "Removes it from WiiMC. The files on the computer stay as they are."},
{FTP, "Display Name", SI_TEXT, "Change", "The name WiiMC shows for this site."},
{FTP, "IP", SI_TEXT, "Change", "The server's address."},
{FTP, "Folder", SI_TEXT, "Change", "The folder on the server to open."},
{FTP, "Username", SI_TEXT, "Change", "The account on that server."},
{FTP, "Password", SI_OPEN, "Type a new password", "The password of that account. It is not shown here."},
{FTP, "Port", SI_OPEN, "Type a number", "The server's port. Nearly always 21."},
{FTP, "Mode", SI_INFO, "", "How the connection is made. It can't be changed here."},
{FTP, "Delete this site", SI_OPEN, "Delete", "Removes it from WiiMC. The files on the server stay as they are."},

{C, "Turn all on", SI_OPEN, "Turn all on", "Every channel takes part."},
{C, "Turn all off", SI_OPEN, "Turn all off", "Then turn on the few you want. With none on, the channels you have played before are used."},
{C, "", SI_CHOICE, "On|Off", "On: Channel Shuffle plays this channel, at any time of the year. Off: it leaves it out."},

{S, "Visibility", SI_CHOICE, "On|Off", "Shows subtitles when a video has them."},
{S, "Monospaced", SI_CHOICE, "On|Off", "Subtitles in letters that are all equally wide."},
{S, "Delay", SI_OPEN, "Type a number", "Moves the subtitles against the picture, in seconds, up to 60 either way."},
{S, "Language", SI_OPEN, "Choose a language", "The subtitles to show when a video has several."},
{S, "Codepage", SI_OPEN, "Choose", "The alphabet of subtitle files. Try another when accented letters look wrong."},
{S, "Color", SI_CHOICE, "White|Black|Yellow|Red", "The color of the subtitles."},
{S, "Size", SI_CHOICE, "1.0|1.5|2.0|2.5|3.0|3.5|4.0|4.5|5.0", "How large the subtitles are."},

{A, "Version", SI_INFO, "", "This build of WiiMC. The last part is Tim's build label."},
{A, "System", SI_INFO, "", "The part of the Wii's system software that WiiMC runs on."},
{A, "Credits", SI_OPEN, "Show", "The people who made WiiMC."},
};
const int settingInfoCount = sizeof(settingInfos) / sizeof(settingInfos[0]);

const SettingInfo *FindSetting(int menu, const char *name)
{
	for(int i = 0; i < settingInfoCount; i++)
		if(settingInfos[i].menu == menu && strcmp(settingInfos[i].name, name) == 0)
			return &settingInfos[i];
	if(menu == C && name[0]) // (tim72: the channels' names are not in the table)
		return FindSetting(C, "");
	return NULL;
}
