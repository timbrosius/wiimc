#!/usr/bin/env python3
"""Write the bytes of given address ranges of a Wii .dol as hex (for reading a crash screen)."""
import struct, sys
dol = open(sys.argv[1], 'rb').read()
offs = struct.unpack('>18I', dol[0x00:0x48])
addrs = struct.unpack('>18I', dol[0x48:0x90])
sizes = struct.unpack('>18I', dol[0x90:0xD8])
out = []
for line in open(sys.argv[2]).read().split('\n')[1:]:
    p = line.split()
    if len(p) != 2:
        continue
    start, length = int(p[0], 16), int(p[1], 16)
    for o, a, s in zip(offs, addrs, sizes):
        if s and a <= start < a + s:
            out.append('%08x %s' % (start, dol[o + start - a:o + start - a + length].hex()))
            break
    else:
        out.append('%08x not in the file' % start)
open(sys.argv[3], 'w').write('\n'.join(out) + '\n')
