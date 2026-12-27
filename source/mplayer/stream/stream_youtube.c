/****************************************************************************
 * WiiMC - Tim's build
 * stream_youtube.c
 *
 * "ytv://<video id>": a YouTube video that youtube/ytplay.cpp has got ready.
 * It is one Matroska file to the player, with a complete index.
 ***************************************************************************/
#include "config.h"
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include "mp_msg.h"
#include "stream.h"
#include "libmpdemux/demuxer.h"

int YouTubeStreamOpen(const char *url, unsigned int *size);
int YouTubeStreamRead(unsigned int pos, unsigned char *buf, int len);
void YouTubeStreamClose(void);

static int fill_buffer(stream_t *s, char *buffer, int max_len)
{
	int r = YouTubeStreamRead((unsigned int)s->pos, (unsigned char *)buffer, max_len);
	if(r <= 0)
	{
		errno = 0; // (a left-over disk error would be taken for one of this stream)
		return -1;
	}
	return r;
}

static int seek(stream_t *s, off_t newpos)
{
	s->pos = newpos;
	return 1;
}

static int control(stream_t *s, int cmd, void *arg)
{
	if(cmd == STREAM_CTRL_GET_SIZE)
	{
		*(off_t *)arg = s->end_pos;
		return STREAM_OK;
	}
	return STREAM_UNSUPPORTED;
}

static void close_f(stream_t *s)
{
	YouTubeStreamClose();
}

static int open_f(stream_t *s, int mode, void *opts, int *file_format)
{
	unsigned int size = 0;
	if(mode != STREAM_READ || YouTubeStreamOpen(s->url, &size) != 0)
		return STREAM_ERROR;
	s->type = STREAMTYPE_FILE;
	s->end_pos = size;
	s->read_chunk = 32*1024;
	s->fill_buffer = fill_buffer;
	s->seek = seek;
	s->control = control;
	s->close = close_f;
	*file_format = DEMUXER_TYPE_MATROSKA;
	return STREAM_OK;
}

const stream_info_t stream_info_youtube = {
  "YouTube",
  "youtube",
  "WiiMC",
  "",
  open_f,
  { "ytv", NULL },
  NULL,
  0
};
