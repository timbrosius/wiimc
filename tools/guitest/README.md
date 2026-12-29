# guitest

`./run.sh [seconds] [switches]` runs `SuspendGui` and `ResumeGui` as they are in `source/menu.cpp` with several threads:
first the moment "Pandora to Radio" over and over (the page and the cover thread stop the screen at the same time),
then three threads at once. It fails when a thread waits for ever or the screen draws while something is being changed.
The code before tim60 gets stuck within a few switches.

`./net.sh` runs the network thread of `source/networkop.cpp` against a stand-in that answers quickly, slowly, with a refusal or
never, and closes WiiMC meanwhile: the closing must not take more than about 3 s, and must know whether the Wii has to restart.
