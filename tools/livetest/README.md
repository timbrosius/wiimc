Live streams (source/youtube/ytlive.c) against a stand-in for YouTube's lists and pieces.

Make two versions of a test film with ffmpeg as HLS (h.m3u8 with h0.ts ..., l.m3u8 with l0.ts ...), 2 s a piece,
starting just before the clock turns over (-output_ts_offset 95400). Then
`gcc -fsanitize=address,undefined -I../../source/youtube live.c ../../source/youtube/ytlive.c ../../source/youtube/ytnet.c -lpthread`,
`MODE= SPEED= python3 srv.py &` and `./a.out https://x/master <seconds> > film.mkv`.
MODE=refuse: every address is refused (403) after 15 s. MODE=hole: three pieces are missing. SPEED: bytes a second.
