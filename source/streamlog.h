/****************************************************************************
 * Tim's build: a small log of how internet streams (Pandora, radio) are doing,
 * written to streamlog.txt next to boot.dol. One line a minute while a stream
 * plays: how much data arrived, how long the player waited for data, how often
 * it ran out, and how much memory is free. It is there to find out why
 * playback sometimes turns choppy after a long while.
 ***************************************************************************/
#ifndef _STREAMLOG_H_
#define _STREAMLOG_H_

void StreamLogPoll(); // call often (the GUI thread does); it does its work once a second

// One more line in the log, from any thread (e.g. how a cover download went). printf style.
extern "C" void StreamLogNote(const char *fmt, ...); // (also used by the player: mplayer/stream/cache2.c)

extern "C" void StreamLogMemory(const char *when); // yt12: the free memory of each pool, as in the play lines

#endif
