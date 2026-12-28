#!/bin/bash
# build.sh: pandoraui.cpp from the WiiMC tree, with stand-ins, as ./t
cd $(dirname $0); S=${1:-$PWD/../../source}
I="-include wii.h -I. -Istub -I$S -I$S/utils -I$S/libwiigui -I/usr/include/freetype2"
g++ -g -O1 -w -fpermissive $EXTRA $I -c $S/pandoraui.cpp -o pui.o && g++ -g -O1 -w -fpermissive $EXTRA $I test.cpp pui.o -o t -lpthread
