# streamtest: songs over http from a server that misbehaves, on a PC

`./build.sh && ./run.sh ./t some.mp3` compiles the player's own streaming code (`mplayer/stream`: stream, cache2,
http, network, tcp; `demux_audio`; `utils/wiitls.c`) with stand-ins, and opens songs from `server.py`, which stalls,
trickles, stays silent, cuts off or refuses, by the address asked for. `./t <n> <url>...` tells the player to stop
after n seconds: it must let go within a fraction of a second. `OTHERS=1` opens and closes other connections
meanwhile, as WiiMC's downloads do. Exit 3 = stuck, with the place. Added for tim59 (the freezes of Dec 23 and 28;
the freeze itself did not happen on a PC).
