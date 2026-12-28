// Tim's build (tim39): keeps an eye on the Wii's link to the home router while Pandora is in use
#ifndef _NETWATCH_H_
#define _NETWATCH_H_

void NetWatchStart(); // starts the watch thread (once); it works only while a Pandora song is loaded

int NetWatchDownSecs(); // tim57: seconds the home router has not answered; 0 = it answers

#endif
