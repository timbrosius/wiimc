#!/bin/bash
# net.sh: netexit.cpp with networkop.cpp's own code. Arguments of ./netexit: seconds until the system
# software answers (-1 never), its answer (0 = up), when WiiMC is closed (s), 1 = with the waiting box
cd $(dirname $0); python3 extract_net.py ../../source/networkop.cpp netexit.h && g++ -O1 -w -fpermissive -pthread $EXTRA netexit.cpp -o netexit || exit 1
bad=0; for a in "5 0 20 0" "20 0 8 0" "-1 0 8 0" "-1 0 130 0" "3 -110 6 0" "5 0 10 1" "-1 0 50 1" "60 0 50 1"; do echo "answer, verdict, close, box: $a"; timeout 60 ./netexit $a || bad=1; done
[ $bad = 0 ] && echo "ALL OK" || echo FAIL
