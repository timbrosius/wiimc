# puitest: Pandora station starts on a PC

`./build.sh && ./t` compiles `source/pandoraui.cpp` as it is, with stand-ins for the Wii's threads and clock
(`wii.h`), for Pandora (`PandoraGetPlaylist` and friends) and for the song download, and runs station starts
with the clock 20 times fast. It checks: a start from nothing with its progress, the tick for stations with
songs on the card, Cancel during the download and while Pandora is asked, a slow first song that is waited
for, a stalled one that is given up after 4 minutes (never streamed, since tim59), thirty switches between two stations (the Dec 27 fault), and a link that goes dead for good: songs on the card are played again until it is back.
It writes its files under `/tmp/puih_app`. Added for tim57.
Case 10 (tim63): channel shuffle for 89 songs, then 40 without a connection, all channels, and off again. All cases take about 35 minutes.
Cases 11 and 12 (tim66): another station picked while a song plays; signing in over a breaking connection.
Case 13 (tim71): shuffle changes channel while a song is coming in. `./t 13` runs it alone (about 2 minutes).
