#!/usr/bin/env python3
# kern.py <font.ttf>: copies the font's pair spacing from its GPOS table (which FreeType does not
# read) into an old-style "kern" table (which it does). Pairs of the letters WiiMC can show, in the
# font's own units. Run once after replacing source/fonts/font.ttf.
import sys
from fontTools.ttLib import TTFont, newTable
from fontTools.ttLib.tables._k_e_r_n import KernTable_format_0
p = sys.argv[1]; f = TTFont(p); g = f['GPOS'].table
keep = {n for c, n in f.getBestCmap().items() if 0x21 <= c <= 0xFF or c in (0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2026)}
look = sorted({i for r in g.FeatureList.FeatureRecord if r.FeatureTag == 'kern' for i in r.Feature.LookupListIndex})
pairs = {}
for li in look:
    done = {}
    for st in g.LookupList.Lookup[li].SubTable:
        if st.LookupType == 9: st = st.ExtSubTable
        if st.LookupType != 2: continue
        cov = [n for n in st.Coverage.glyphs]
        if st.Format == 1:
            for l, ps in zip(cov, st.PairSet):
                if l in keep:
                    for r in ps.PairValueRecord:
                        if r.SecondGlyph in keep: done.setdefault((l, r.SecondGlyph), (r.Value1.XAdvance if r.Value1 and hasattr(r.Value1, 'XAdvance') else 0))
        else:
            c1, c2 = st.ClassDef1.classDefs, st.ClassDef2.classDefs
            for l in cov:
                if l not in keep: continue
                row = st.Class1Record[c1.get(l, 0)].Class2Record
                for r in keep:
                    v = row[c2.get(r, 0)].Value1
                    done.setdefault((l, r), v.XAdvance if v and hasattr(v, 'XAdvance') else 0) # the first subtable that covers the letter decides
    for k, v in done.items(): pairs[k] = pairs.get(k, 0) + v
upm = f['head'].unitsPerEm
# Between two letters only closer spacing is kept: the font also moves pairs like "Wi" and "Ti" apart
# (room for accents), which reads as a gap at these sizes. Brackets and slashes keep theirs.
alpha = {n for c, n in f.getBestCmap().items() if chr(c).isalpha()}
pairs = {k: v for k, v in pairs.items() if v < 0 or not (k[0] in alpha and k[1] in alpha)}
pairs = {k: v for k, v in pairs.items() if abs(v) * 1000 >= upm * 14}   # smaller ones never reach a quarter pixel at the sizes used
pairs = dict(sorted(pairs.items(), key=lambda kv: -abs(kv[1]))[:4000])
t = KernTable_format_0(); t.coverage = 1; t.apple = False; t.version = 0; t.format = 0; t.tupleIndex = None; t.kernTable = pairs
k = newTable('kern'); k.version = 0; k.kernTables = [t]; f['kern'] = k
f.save(p); print(len(pairs), 'pairs')
