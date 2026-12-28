# guitest

`./run.sh [seconds] [switches]` runs `SuspendGui` and `ResumeGui` as they are in `source/menu.cpp` with several threads:
first the moment "Pandora to Radio" over and over (the page and the cover thread stop the screen at the same time),
then three threads at once. It fails when a thread waits for ever or the screen draws while something is being changed.
The code before tim60 gets stuck within a few switches.
