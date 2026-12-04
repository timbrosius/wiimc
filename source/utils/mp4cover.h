/****************************************************************************
 * mp4cover - reads the poster / cover picture stored inside an MP4 file
 * (moov > udta > meta > ilst > covr > data), without loading the movie.
 * Tim's build.
 ***************************************************************************/
#ifndef _MP4COVER_H_
#define _MP4COVER_H_

#ifdef __cplusplus
extern "C" {
#endif

/* Copies the first JPEG cover of the file to buf. Returns its length in bytes,
 * or 0 when the file has none, it is not a JPEG, or it is larger than max. */
int Mp4ReadCover(const char *path, unsigned char *buf, int max);

#ifdef __cplusplus
}
#endif

#endif
