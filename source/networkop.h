/****************************************************************************
 * WiiMC
 * Tantric 2009-2012
 *
 * networkop.h
 * Network and SMB support routines
 ****************************************************************************/

#ifndef _NETWORKOP_H_
#define _NETWORKOP_H_

struct SMBSettings {
	char	ip[81];
	char	share[81];
	char	user[21];
	char	pwd[15];
	char	displayname[41];
};

struct FTPSettings {
	char	ip[81];
	char	folder[81];
	char	user[21];
	char	pwd[21];
	int		port;
	int		passive;
	char	displayname[41];
};

void UpdateCheck();
bool DownloadUpdate();
void StartNetworkThread();
void NetworkRestart(); // Tim's build: shut the network down and start it again
bool NetworkThreadIdle(); // tim43: the network thread has stopped trying (suspended)
bool InitializeNetwork(bool silent);
bool NetworkIsReady(); // Tim's build
int NetworkStarting(); // tim61: seconds it has been starting; -1: it isn't
bool NetworkStopStarting(); // tim61: closing WiiMC; false when the start can't be stopped
bool ConnectShare (int num, bool silent);
void CloseShare(int num);
void ReconnectShare(int num, bool silent);
bool ConnectFTP(int num, bool silent);
void CloseFTP(int num);

extern bool updateFound;
extern char wiiIP[16];
#endif
