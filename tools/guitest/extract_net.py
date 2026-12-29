# extract_net.py <networkop.cpp> <out.h>: the network thread and what starts and stops it
import sys
s = open(sys.argv[1], encoding='utf-8', errors='surrogateescape').read()
a = s.index('static volatile int netHalt'); b = s.index('void CloseShare(int num)')
open(sys.argv[2], 'w', encoding='utf-8', errors='surrogateescape').write(s[a:b].replace('if(ExitRequested) // tim61', 'if(ExitRequested) // tim61'))
