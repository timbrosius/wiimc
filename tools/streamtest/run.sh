#!/bin/bash
# run.sh <test program> [mp3]: every kind of bad server, side by side
T=${1:-./t}; D=$(mktemp -d); P=$((20000 + RANDOM % 20000)); python3 $(dirname $0)/server.py $P ${2:-/tmp/st.mp3} > $D/server.log 2>&1 & SV=$!; sleep 0.5; U=http://127.0.0.1:$P
run() { local n=$1 stop=$2; shift 2; local u=(); for k in "$@"; do u+=("$U/$k/x.mp3"); done; $T $stop "${u[@]}" > $D/$n.log 2>&1; echo $? > $D/$n.rc; }
for k in ok silent silent2 refuse2 headslow headonly stall stall8k stall64k cut64k trickle; do run $k 100 $k & w="$w $!"; done
run then_ok_silent2 150 silent2 ok & w="$w $!"; run then_ok_stall64k 150 stall64k ok & w="$w $!"; run then_ok_refuse2 150 refuse2 ok & w="$w $!"
wait $w; kill $SV; for f in $D/*.rc; do n=$(basename $f .rc); echo "$(cat $f)  $n: $(tail -1 $D/$n.log | cut -c1-110)"; done; echo $D
