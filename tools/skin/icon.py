#!/usr/bin/env python3
# icon.py: draws hbc/icon.png (128 x 48, the Homebrew Channel's picture of WiiMC) from the interface's
# own artwork: a white button, the sound bars in a sunken well, the WiiMC name. Tim chose this one of
# three on Dec 28, 2026. Needs rsvg-convert and the NunitoLogo font, like gen.py.
import os, subprocess, sys
from PIL import Image
here = os.path.dirname(os.path.abspath(__file__)); src = open(os.path.join(here, 'gen.py')).read()
ns = {}; argv, sys.argv = sys.argv, ['gen.py', '/tmp']
exec(compile(src[:src.index('# ---- background and dividers')], 'gen.py', 'exec'), ns); sys.argv = argv
T, BT, BLUE = ns['T'], ns['BT'], ns['BLUE']
body = ('<rect x="1" y="4" width="126" height="43" rx="13" fill="#B4BCC5"/><rect x="2" y="2" width="124" height="42" rx="12" fill="url(#gFace)" stroke="#AEB6BF" stroke-width="2"/>'
  '<rect x="4" y="4" width="120" height="38" rx="10" fill="none" stroke="url(#gRim)" stroke-width="2"/>'
  '<circle cx="23.2" cy="23.6" r="16.3" fill="#fff"/><circle cx="23.2" cy="23" r="15.5" fill="url(#gWell)"/>'
  '<circle cx="23.2" cy="23" r="14.9" fill="none" stroke="#5F6E7D" stroke-opacity="0.35" stroke-width="1.2" clip-path="inset(0 0 55% 0)"/>')
for i, h in enumerate((9, 17, 12.5, 6.5)):
    body += '<rect x="%s" y="%s" width="3.6" height="%s" rx="1.8" fill="%s"/>' % (13.6 + i*5.3, 30.6 - h, h, BLUE)
body += '<text x="44" y="30.6" font-family="NunitoLogo" font-size="23.2"><tspan fill="%s">Wii</tspan><tspan fill="%s">MC</tspan></text>' % (T, BT)
open('/tmp/icon.svg', 'w').write('<svg xmlns="http://www.w3.org/2000/svg" width="1024" height="384" viewBox="0 0 128 48">%s%s</svg>' % (ns['DEFS'], body))
subprocess.check_call(['rsvg-convert', '/tmp/icon.svg', '-o', '/tmp/icon.png'])
out = argv[1] if len(argv) > 1 else os.path.join(here, '..', '..', 'hbc', 'icon.png')
Image.open('/tmp/icon.png').convert('RGBa').resize((128, 48), Image.BOX).convert('RGBA').save(out, optimize=True)
