#!/bin/bash
# run.sh [seconds] [switches]: holds.cpp with menu.cpp's own code
cd $(dirname $0); python3 extract.py ../../source/menu.cpp holds.h && g++ -O1 -w -pthread $EXTRA holds.cpp -o holds && ./holds ${1:-20} ${2:-3000}
