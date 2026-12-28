# extract.py <menu.cpp> <out.h>: ResumeGui/SuspendGui (and what they keep) as they are in menu.cpp
import sys
s = open(sys.argv[1], encoding='utf-8', errors='surrogateescape').read()
a = s.index(' * ResumeGui\n'); a = s.rindex('/*', 0, a); b = s.index('static void SuspendGui()\n{'); b = s.index('\n}\n', b) + 3
open(sys.argv[2], 'w', encoding='utf-8', errors='surrogateescape').write(s[a:b])
