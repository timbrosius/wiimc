#!/bin/bash
# build.sh: the player's streaming code from the WiiMC tree, with stand-ins, as ./t
cd $(dirname $0); S=${1:-$PWD/../../source}; M=$S/mplayer; O=${2:-/tmp/streamtest_o}; mkdir -p $O
I="-include stub/wii.h -D_GNU_SOURCE -Istub -I. -I$M -I$M/stream -I$M/libmpdemux -I$M/ffmpeg -I$S -I$S/utils"
for f in stream/cache2 stream/stream stream/http stream/network stream/tcp stream/url libmpdemux/demux_audio libmpdemux/mp3_hdr; do
	gcc -g -O1 -w -std=gnu99 $EXTRA -DGEKKO $I -c $M/$f.c -o $O/$(basename $f).o || exit 1; done
gcc -g -O1 -w $EXTRA $I -I$S/bearssl/inc -I$S/bearssl -c $S/utils/wiitls.c -o $O/wiitls.o || exit 1
gcc -g -O1 -w -std=gnu99 $EXTRA -DGEKKO $I -c test.c -o $O/test.o || exit 1
[ -f $O/bear.a ] || { mkdir -p $O/b; for c in $(find $S/bearssl -name '*.c'); do gcc -O1 -w -I$S/bearssl/inc -I$S/bearssl -I$S/bearssl/src -c $c -o $O/b/$(basename $c .c).o; done; ar rcs $O/bear.a $O/b/*.o; }
gcc -rdynamic $EXTRA -o ${3:-t} $O/*.o $O/bear.a -lpthread -lm
