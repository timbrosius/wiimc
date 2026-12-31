import os, subprocess, sys
from PIL import Image
OUT = sys.argv[1]
G='#EEF1F4'; LINE='#E7EBEF'; OL='#C4CAD1'; OL2='#DCE0E5'; BLUE='#2FB5E8'; BT='#0B6FA4'; T='#3F454C'; T2='#5A6068'; BAR='#D8DDE3'; TINT='#E3F4FC'
A = {}   # name -> (w, h, svg body, keep_alpha)
def add(name, w, h, body, alpha=True): A[name] = (w, h, body, alpha)
def glow(shape): return '<g opacity="0.28" filter="url(#b)">%s</g>' % shape
DEFS = '<defs><filter id="b" x="-30%" y="-30%" width="160%" height="160%"><feGaussianBlur stdDeviation="2"/></filter><filter id="s" x="-10%" y="-10%" width="120%" height="130%"><feGaussianBlur stdDeviation="4"/></filter></defs>'

# Second pass (tim48): depth. Raised pieces are shaded from top to bottom with a bright rim along
# the top edge and sit on a lip; sunken ones (tracks, the icon wells) are shaded the other way.
def ring(w, h, r): return '<rect width="%d" height="%d" rx="%s" fill="%s" opacity="0.28"/>' % (w, h, r, BLUE)
def _lg(i, stops, x2=0, y2=1):
    return '<linearGradient id="%s" x1="0" y1="0" x2="%s" y2="%s">%s</linearGradient>' % (i, x2, y2, ''.join('<stop offset="%s" stop-color="%s" stop-opacity="%s"/>' % (o, c, a) for o, c, a in stops))
DEFS = DEFS.replace('</defs>', _lg('gFace', [(0, '#FFFFFF', 1), (0.5, '#F6F8FA', 1), (1, '#E4E9EE', 1)]) + _lg('gFocus', [(0, '#FFFFFF', 1), (0.5, '#F0FAFE', 1), (1, '#D6EFFB', 1)])
    + _lg('gOn', [(0, '#7FD6F6', 1), (0.52, '#2FB5E8', 1), (1, '#1C9BD1', 1)]) + _lg('gRim', [(0, '#FFFFFF', 1), (0.45, '#FFFFFF', 0)]) + _lg('gRimOn', [(0, '#FFFFFF', 0.7), (0.45, '#FFFFFF', 0)])
    + _lg('gSunk', [(0, '#BFC7CF', 1), (1, '#DDE2E8', 1)]) + _lg('gWell', [(0, '#D3D9E0', 1), (1, '#F3F5F8', 1)]) + _lg('gBar', [(0, '#E6EAEF', 1), (1, '#CCD3DB', 1)])
    + _lg('gRow', [(0, '#FFFFFF', 1), (1, '#F1F4F7', 1)]) + _lg('gRowF', [(0, '#FFFFFF', 1), (1, '#E3F4FC', 1)]) + _lg('gThumb', [(0, '#6CCFF3', 1), (0.6, '#2FB5E8', 1), (1, '#1C9BD1', 1)], 1, 0) + '</defs>')

# ---- background and dividers
add('bg.jpg', 768, 480, _lg('gBg', [(0, '#F4F6F9', 1), (0.55, '#E9EDF1', 1), (1, '#DEE3E9', 1)]) + '<rect width="768" height="480" fill="url(#gBg)"/>' + ''.join('<rect y="%d" width="768" height="1" fill="#28323C" fill-opacity="0.045"/>' % y for y in range(5, 480, 6)), False)
add('nav_divider', 768, 4, '<rect width="768" height="2" fill="%s"/>' % OL)
add('nav_highlight', 84, 28, '<rect x="22" y="21" width="44" height="4" rx="2" fill="%s"/>' % BLUE)

# ---- section buttons
GLYPH = {
 'videos': '<rect x="3" y="5" width="18" height="14" rx="2"/><path d="M7.5 5v14M16.5 5v14M3 9.7h4.5M3 14.3h4.5M16.5 9.7H21M16.5 14.3H21"/>',
 'music': '<path d="M4.5 15v-3a7.5 7.5 0 0 1 15 0v3"/><rect x="3" y="14" width="4.4" height="6.5" rx="1.6"/><rect x="16.6" y="14" width="4.4" height="6.5" rx="1.6"/>',
 'dvd': '<circle cx="12" cy="12" r="9"/><circle cx="12" cy="12" r="2.6"/>',
 'onlinemedia': '<circle cx="12" cy="12" r="9"/><ellipse cx="12" cy="12" rx="4" ry="9"/><path d="M3 12h18"/>',
 'settings': '<circle cx="12" cy="12" r="6.2"/><circle cx="12" cy="12" r="2.3"/><path d="M12 2.6v3.2M12 18.2v3.2M2.6 12h3.2M18.2 12h3.2M5.35 5.35l2.27 2.27M16.38 16.38l2.27 2.27M5.35 18.65l2.27-2.27M16.38 7.62l2.27-2.27"/>',
}
GLYPH['pictures'] = GLYPH['videos']
for k, g in GLYPH.items():
    gl = lambda col, sw: '<g transform="translate(12,12)" fill="none" stroke="%s" stroke-width="%s" stroke-linecap="round" stroke-linejoin="round">%s</g>' % (col, sw, g)
    add('nav_'+k, 48, 48, '<circle cx="24" cy="24" r="21" fill="#fff" stroke="%s" stroke-width="1.5"/>' % OL + gl(T2, 2))
    add('nav_'+k+'_over', 48, 48, glow('<circle cx="24" cy="24" r="22" fill="%s"/>' % BLUE) + '<circle cx="24" cy="24" r="20.5" fill="#fff" stroke="%s" stroke-width="3"/>' % BLUE + gl(BT, 2))
    add('nav_'+k+'_on', 48, 48, '<circle cx="24" cy="24" r="21" fill="%s" stroke="%s" stroke-width="2"/>' % (TINT, BLUE) + gl(BT, 2.2))

# ---- list rows
add('bg_entry', 16, 32, '<rect y="2" width="16" height="28" fill="#fff"/><rect y="1" width="16" height="1" fill="%s"/><rect y="30" width="16" height="1" fill="%s"/>' % (OL2, OL2))
add('bg_entry_over', 16, 32, '<rect width="16" height="32" fill="%s"/><rect width="16" height="3" fill="%s"/><rect y="29" width="16" height="3" fill="%s"/>' % (TINT, BLUE, BLUE))

# ---- list icons
ST = 'fill="#fff" stroke="%s" stroke-width="1.6" stroke-linejoin="round" stroke-linecap="round"' % T2
FOLDER = '<path d="M4 9.5a2 2 0 0 1 2-2h6.2l2.6 3H26a2 2 0 0 1 2 2V24a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2z" fill="#CDE9F7" stroke="#2E9CCB" stroke-width="1.6" stroke-linejoin="round"/>'
FILE = '<path d="M9.5 4.5h9.5l5.5 5.5v15.5a2 2 0 0 1-2 2h-13a2 2 0 0 1-2-2v-19a2 2 0 0 1 2-2z" %s/><path d="M19 4.5V10h5.5" fill="none" stroke="%s" stroke-width="1.6" stroke-linejoin="round"/>' % (ST, T2)
BADGE = '<circle cx="23" cy="23" r="7.5" fill="%s" stroke="#fff" stroke-width="1.5"/><path d="M19.6 23.2l2.4 2.4 4.4-4.8" fill="none" stroke="#fff" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/>' % BLUE
add('icon_folder', 32, 32, FOLDER); add('icon_folder_checked', 32, 32, FOLDER + BADGE)
add('icon_file', 32, 32, FILE); add('icon_file_checked', 32, 32, FILE + BADGE)
add('icon_check', 32, 32, '<path d="M7 16.5l6 6L25.5 9.5" fill="none" stroke="%s" stroke-width="4" stroke-linecap="round" stroke-linejoin="round"/>' % BLUE)
add('icon_play', 32, 32, '<path d="M11 7.5l13.5 8.5L11 24.5z" fill="%s" stroke="%s" stroke-width="2" stroke-linejoin="round"/>' % (BLUE, BLUE))
add('icon_sd', 32, 32, '<path d="M9.5 4.5H19l5.5 5.5v15.5a2 2 0 0 1-2 2h-13a2 2 0 0 1-2-2v-19a2 2 0 0 1 2-2z" %s/><path d="M11.5 8v4.5M15 8v4.5M18.5 9v3.5" fill="none" stroke="%s" stroke-width="1.8" stroke-linecap="round"/>' % (ST, T2))
add('icon_usb', 32, 32, '<rect x="4.5" y="9.5" width="23" height="13" rx="3" %s/><circle cx="22.5" cy="16" r="1.8" fill="%s"/><path d="M9 16h8" stroke="%s" stroke-width="1.8" stroke-linecap="round"/>' % (ST, BLUE, T2))
add('icon_dvd', 32, 32, '<circle cx="16" cy="16" r="11.2" %s/><circle cx="16" cy="16" r="3.2" fill="none" stroke="%s" stroke-width="1.6"/>' % (ST, T2))
add('icon_smb', 32, 32, '<rect x="5" y="6.5" width="22" height="14.5" rx="2" %s/><path d="M16 21v4M11 25.5h10" fill="none" stroke="%s" stroke-width="1.8" stroke-linecap="round"/>' % (ST, T2))
add('icon_ftp', 32, 32, '<circle cx="16" cy="16" r="11" %s/><ellipse cx="16" cy="16" rx="4.8" ry="11" fill="none" stroke="%s" stroke-width="1.6"/><path d="M5 16h22" stroke="%s" stroke-width="1.6"/>' % (ST, T2, T2))

# ---- arrows and scroll bar
CH = 'fill="none" stroke-linecap="round" stroke-linejoin="round"'
for suf, col in (('', T2), ('_over', BLUE)):
    add('arrow_up'+suf, 32, 20, '<path d="M8 14.5l8-8.5 8 8.5" %s stroke="%s" stroke-width="3.2"/>' % (CH, col))
    add('arrow_down'+suf, 32, 20, '<path d="M8 5.5l8 8.5 8-8.5" %s stroke="%s" stroke-width="3.2"/>' % (CH, col))
    add('arrow_left'+suf, 20, 32, '<path d="M13.5 8l-8 8 8 8" %s stroke="%s" stroke-width="3.2"/>' % (CH, col))
    add('arrow_right'+suf, 20, 32, '<path d="M6.5 8l8 8-8 8" %s stroke="%s" stroke-width="3.2"/>' % (CH, col))
add('arrow_right_small', 16, 20, '<path d="M5 4l6.5 6L5 16" %s stroke="%s" stroke-width="2.6"/>' % (CH, T2))
add('scrollbar_top', 32, 20, '<path d="M10 20v-4a6 6 0 0 1 12 0v4z" fill="%s"/>' % OL2)
add('scrollbar_mid', 32, 16, '<rect x="10" width="12" height="16" fill="%s"/>' % OL2)
add('scrollbar_bottom', 32, 20, '<path d="M10 0v4a6 6 0 0 0 12 0V0z" fill="%s"/>' % OL2)
add('scrollbar_box', 32, 60, '<rect x="8" y="2" width="16" height="56" rx="8" fill="#fff" stroke="#9AA3AD" stroke-width="1.6"/>')
add('scrollbar_box_over', 32, 60, '<rect x="8" y="2" width="16" height="56" rx="8" fill="%s" stroke="%s" stroke-width="2.6"/>' % (TINT, BLUE))

# ---- buttons, bottom bar, pop-ups
def btn(w, h, r, over):
    if over:
        return ring(w, h, r + 5) + '<rect x="4" y="7" width="%d" height="%d" rx="%d" fill="#1E93C4" fill-opacity="0.75"/><rect x="5.500" y="5.500" width="%d" height="%d" rx="%s" fill="url(#gFocus)" stroke="%s" stroke-width="3"/>' % (w-8, h-8, r+1, w-11, h-11, r-0.5, BLUE)
    return '<rect x="4" y="7" width="%d" height="%d" rx="%d" fill="#B4BCC5"/><rect x="5" y="5" width="%d" height="%d" rx="%d" fill="url(#gFace)" stroke="#AEB6BF" stroke-width="2"/><rect x="7" y="7" width="%d" height="%d" rx="%d" fill="none" stroke="url(#gRim)" stroke-width="2"/>' % (w-8, h-8, r+1, w-10, h-10, r, w-14, h-14, r-2)
add('button', 232, 44, btn(232, 44, 12, False)); add('button_over', 232, 44, btn(232, 44, 12, True))
add('button_bottom', 768, 72, '<rect width="768" height="72" fill="%s"/><rect width="768" height="2" fill="%s"/>' % (BAR, OL), False)
add('button_bottom_over', 768, 72, '<rect width="768" height="72" fill="#CFEAF8"/><rect width="768" height="3" fill="%s"/>' % BLUE, False)
for name, h in (('dialogue_box', 244), ('dialogue_box_large', 352)):
    add(name, 556, h, '<rect x="10" y="12" width="536" height="%d" rx="18" fill="#000" opacity="0.22" filter="url(#s)"/><rect x="8" y="6" width="540" height="%d" rx="16" fill="#fff" stroke="%s" stroke-width="1.5"/>' % (h-22, h-18, OL))
for name, w in (('keyboard_key', 40), ('keyboard_mediumkey', 80), ('keyboard_largekey', 200)):
    add(name, w, 40, '<rect x="2" y="6" width="%d" height="33" rx="9" fill="#B4BCC5"/><rect x="3" y="4" width="%d" height="32" rx="8" fill="url(#gFace)" stroke="#AEB6BF" stroke-width="2"/><rect x="5" y="6" width="%d" height="28" rx="6" fill="none" stroke="url(#gRim)" stroke-width="2"/>' % (w-4, w-6, w-10))
    add(name+'_over', w, 40, '<rect x="2" y="6" width="%d" height="33" rx="9" fill="#1E93C4" fill-opacity="0.75"/><rect x="3.500" y="4.500" width="%d" height="31" rx="7.500" fill="url(#gFocus)" stroke="%s" stroke-width="3"/>' % (w-4, w-7, BLUE))
add('keyboard_textbox', 400, 40, '<rect x="1.5" y="1.5" width="397" height="37" rx="8" fill="#fff" stroke="#9AA3AD" stroke-width="1.6"/>')

# ---- progress and volume
for name, w in (('progressbar_empty', 360), ('progressbar_long_empty', 560), ('progressbar_short_empty', 240)):
    add(name, w, 16, '<rect x="0.5" y="4.5" width="%d" height="7" rx="3.5" fill="%s" stroke="#8D96A0" stroke-width="1"/>' % (w-1, OL))
add('progressbar_left', 8, 16, '<path d="M8 4v8H4a4 4 0 0 1 0-8z" fill="url(#gOn)"/>')
add('progressbar_mid', 4, 16, '<rect y="4" width="4" height="8" fill="url(#gOn)"/>')
add('progressbar_right', 8, 16, '<path d="M0 4v8h4a4 4 0 0 0 0-8z" fill="url(#gOn)"/>')
add('progressbar_line', 4, 16, '<rect y="1" width="4" height="14" rx="2" fill="%s"/>' % BT)
add('volume_empty', 16, 140, '<rect x="4.5" y="0.5" width="7" height="139" rx="3.5" fill="%s" stroke="#8D96A0" stroke-width="1"/>' % OL)
add('volume_top', 16, 8, '<path d="M4 8V4a4 4 0 0 1 8 0v4z" fill="%s"/>' % BLUE)
add('volume_mid', 16, 4, '<rect x="4" width="8" height="4" fill="%s"/>' % BLUE)
add('volume_bottom', 16, 8, '<path d="M4 0v4a4 4 0 0 0 8 0V0z" fill="%s"/>' % BLUE)
add('volume_line', 16, 4, '<rect x="1" width="14" height="4" rx="2" fill="%s"/>' % BT)

# ---- player bar and its buttons
add('actionbar_left', 40, 48, '<path d="M40 1H24a23 23 0 0 0 0 46h16z" fill="%s"/><path d="M40 1H24a23 23 0 0 0 0 46h16" fill="none" stroke="%s" stroke-width="1.5"/>' % (BAR, OL))
add('actionbar_mid', 20, 48, '<rect y="1" width="20" height="46" fill="%s"/><rect y="0.25" width="20" height="1.5" fill="%s"/><rect y="46.25" width="20" height="1.5" fill="%s"/>' % (BAR, OL, OL))
add('actionbar_right', 40, 48, '<path d="M0 1h16a23 23 0 0 1 0 46H0z" fill="%s"/><path d="M0 1h16a23 23 0 0 1 0 46H0" fill="none" stroke="%s" stroke-width="1.5"/>' % (BAR, OL))
S = 'fill="none" stroke="%s" stroke-linecap="round" stroke-linejoin="round"' % T
F = 'fill="%s" stroke="%s" stroke-width="1.6" stroke-linejoin="round"' % (T, T)
add('actionbar_backward', 32, 32, '<path d="M9.5 9v14" %s stroke-width="3"/><path d="M24 9v14l-11-7z" %s/>' % (S, F))
add('actionbar_forward', 32, 32, '<path d="M22.5 9v14" %s stroke-width="3"/><path d="M8 9v14l11-7z" %s/>' % (S, F))
add('actionbar_pause', 32, 32, '<rect x="9" y="8.5" width="5" height="15" rx="1.6" fill="%s"/><rect x="18" y="8.5" width="5" height="15" rx="1.6" fill="%s"/>' % (T, T))
add('actionbar_play', 32, 32, '<path d="M11.5 8.5l12.5 7.5-12.5 7.5z" %s/>' % F)
add('actionbar_pause_w', 32, 32, '<rect x="9" y="8.500" width="5" height="15" rx="1.6" fill="#fff"/><rect x="18" y="8.500" width="5" height="15" rx="1.6" fill="#fff"/>')
add('actionbar_play_w', 32, 32, '<path d="M11.500 8.500l12.500 7.500-12.500 7.500z" fill="#fff" stroke="#fff" stroke-width="1.6" stroke-linejoin="round"/>')
add('actionbar_playlist', 32, 32, '<path d="M8 10.5h16M8 16h16M8 21.5h10" %s stroke-width="2.8"/>' % S)
add('actionbar_close', 32, 32, '<path d="M10 10l12 12M22 10L10 22" %s stroke-width="3.2"/>' % S)
add('actionbar_volume', 32, 32, '<path d="M6.5 13h4l6-5v16l-6-5h-4z" %s/><path d="M20.5 12.2a5.5 5.5 0 0 1 0 7.6M23.5 9.5a9.5 9.5 0 0 1 0 13" %s stroke-width="2.2"/>' % (F, S))
add('actionbar_single', 32, 32, '<circle cx="16" cy="16" r="10" %s stroke-width="2.2"/><path d="M13.6 13.4L16.4 11v10" %s stroke-width="2.6"/>' % (S, S))
add('actionbar_continuous', 32, 32, '<path d="M6 16h18M18.5 10.5L24 16l-5.5 5.5" %s stroke-width="2.8"/>' % S)
add('actionbar_through', 32, 32, '<path d="M5.5 16h14M14.5 10.5L20 16l-5.5 5.5M25 9v14" %s stroke-width="2.8"/>' % S)
add('actionbar_loop', 32, 32, '<path d="M8.5 14.5a7.5 7.5 0 0 1 13.2-3.4l2.3 2.4M24 8.5v5h-5M23.5 17.5a7.5 7.5 0 0 1-13.2 3.4L8 18.5M8 23.5v-5h5" %s stroke-width="2.4"/>' % S)
add('actionbar_shuffle', 32, 32, '<path d="M6 10.5h3.5c6.5 0 6.5 11 13 11H26M22.5 18l3.5 3.5-3.5 3.5M6 21.5h3.5c2.2 0 3.5-1.2 4.6-2.8M17.9 13.3c1.1-1.600 2.4-2.8 4.6-2.8H26M22.5 7l3.5 3.5-3.5 3.5" %s stroke-width="2.4"/>' % S)

# ---- tooltip, wait spinner, screen position, logos
add('tooltip_left', 8, 24, '<path d="M8 0H7a7 7 0 0 0-7 7v10a7 7 0 0 0 7 7h1z" fill="%s"/>' % T)
add('tooltip_tile', 4, 24, '<rect width="4" height="24" fill="%s"/>' % T, False)
add('tooltip_right', 8, 24, '<path d="M0 0h1a7 7 0 0 1 7 7v10a7 7 0 0 1-7 7H0z" fill="%s"/>' % T)
# The loading circle: 16 pictures, the arc a sixteenth of a turn further on in each. WiiMC
# shows them in turn. (It used to turn one picture on the Wii, which left ragged edges.)
for k in range(16):
    add('throbber' + ('_%d' % k if k else ''), 48, 48, '<circle cx="24" cy="24" r="17" fill="none" stroke="#D0D6DC" stroke-width="5"/><path transform="rotate(%s 24 24)" d="M24 7a17 17 0 0 1 17 17" fill="none" stroke="%s" stroke-width="5" stroke-linecap="round"/>' % (k * 22.5, BLUE))
add('screen_position', 68, 64, '<circle cx="34" cy="32" r="4" fill="%s"/><path d="M26 16l8-8 8 8M26 48l8 8 8-8M18 24l-8 8 8 8M50 24l8 8-8 8" %s stroke-width="3.2"/>' % (T, S))
add('logo', 152, 32, '<text x="76" y="26" text-anchor="middle" font-family="NunitoLogo" font-size="30"><tspan fill="%s">Wii</tspan><tspan fill="%s">MC</tspan></text>' % (T, BT))
add('logo_large', 348, 72, '<text x="174" y="58" text-anchor="middle" font-family="NunitoLogo" font-size="68"><tspan fill="#fff">Wii</tspan><tspan fill="%s">MC</tspan></text>' % BLUE)

# =====================================================================================
# Stage 2 (tim27): the pieces of the mock-up layout. Focusable pieces carry a 4 px
# margin for the focus ring, so the image is 8 px wider and taller than the piece.
# =====================================================================================
OLB = '#9AA2AB'   # button outline
def box(w, h, r, state, fill='#fff', base=OL, lip=3):
    """A w x h piece inside a (w+8) x (h+8) image. state: '' plain, 'over' or 'on' pointed at,
    'primary' or 'chosen' solid blue. The piece sits on a lip that shows `lip` below it, in the margin."""
    def face(paint, edge, sw):
        return '<rect x="%s" y="%s" width="%s" height="%s" rx="%s" fill="%s" stroke="%s" stroke-width="%s"/>' % (4 + sw/2.0, 4 + sw/2.0, w - sw, h - sw, r - sw/2.0, paint, edge, sw)
    def rim(sw, g='gRim'):
        return '<rect x="%s" y="%s" width="%s" height="%s" rx="%s" fill="none" stroke="url(#%s)" stroke-width="2"/>' % (5 + sw, 5 + sw, w - 2 - 2*sw, h - 2 - 2*sw, max(r - 1 - sw, 1), g)
    def under(col, op=1): return '<rect x="4" y="%s" width="%s" height="%s" rx="%s" fill="%s" fill-opacity="%s"/>' % (4 + lip, w, h, r, col, op)
    if state in ('on', 'over'):
        return ring(w+8, h+8, r+4) + under('#1E93C4', 0.75) + face('url(#gRowF)' if lip < 3 else 'url(#gFocus)', BLUE, 3) + rim(3)
    if state in ('primary', 'chosen'):
        return under('#15729B') + face('url(#gOn)', '#1A8FC0', 2) + rim(2, 'gRimOn')
    return under('#C3CAD2' if lip < 3 else '#B4BCC5') + face('url(#gRow)' if lip < 3 else 'url(#gFace)', '#C6CCD3' if base == OL2 else '#AEB6BF', 2) + rim(2)
def glyph(body, col, size, ox, oy, sw=1.7):
    return '<g transform="translate(%s,%s) scale(%s)" fill="none" stroke="%s" stroke-width="%s" stroke-linecap="round" stroke-linejoin="round">%s</g>' % (ox, oy, size/24.0, col, sw, body)

# ---- section tabs (44 x 44) and Home tiles
G24 = {
 'home': '<path d="M4 11l8-7 8 7"/><path d="M6 10v9h12v-9"/>',
 'videos': '<rect x="3" y="4" width="18" height="16" rx="2.5"/><path d="M7 4v16M17 4v16M3 9h4M3 15h4M17 9h4M17 15h4"/>',
 'music': '<path d="M4 15v-3a8 8 0 0 1 16 0v3"/><rect x="3" y="14" width="4" height="6" rx="1.5"/><rect x="17" y="14" width="4" height="6" rx="1.5"/>',
 'pandora': '<circle cx="12" cy="12" r="2"/><path d="M7.8 16.2a6 6 0 0 1 0-8.4M16.2 7.8a6 6 0 0 1 0 8.4M4.9 19.1a10 10 0 0 1 0-14.2M19.1 4.9a10 10 0 0 1 0 14.2"/>',
 'radio': '<circle cx="12" cy="12" r="9"/><path d="M3 12h18M12 3c2.8 2.6 4.2 5.6 4.2 9s-1.4 6.4-4.2 9c-2.8-2.6-4.2-5.6-4.2-9S9.2 5.6 12 3z"/>',
 'dvd': '<circle cx="12" cy="12" r="9"/><circle cx="12" cy="12" r="2.5"/>',
 'settings': '<circle cx="12" cy="12" r="3"/><path d="M12 3v3M12 18v3M3 12h3M18 12h3M5.6 5.6l2.1 2.1M16.3 16.3l2.1 2.1M5.6 18.4l2.1-2.1M16.3 7.7l2.1-2.1"/>',
}
for k, g in G24.items():
    add('tab_'+k, 52, 52, box(44, 44, 12, '') + glyph(g, T2, 24, 14, 14))
    add('tab_'+k+'_over', 52, 52, box(44, 44, 12, 'over') + glyph(g, BT, 24, 14, 14))
    add('tab_'+k+'_on', 52, 52, box(44, 44, 12, 'chosen') + glyph(g, '#fff', 24, 14, 14, 1.9))
    if k != 'home':
        add('home_'+k, 64, 64, '<circle cx="32" cy="33" r="31" fill="#fff"/><circle cx="32" cy="32" r="30" fill="url(#gWell)"/><circle cx="32" cy="32" r="29" fill="none" stroke="#5F6E7D" stroke-opacity="0.35" stroke-width="2" clip-path="inset(0 0 55% 0)"/>' + glyph(g, T2, 36, 14, 14, 1.7))
add('tile', 256, 136, box(248, 128, 18, '', lip=4))
add('tile_over', 256, 136, box(248, 128, 18, 'on', lip=4))

# ---- list rows: left end, a 16 px middle that repeats, right end (32 px rows)
def sliced(name, body):
    add(name+'_left', 20, 40, body)
    add(name+'_mid', 16, 40, '<g transform="translate(-20,0)">%s</g>' % body)
    add(name+'_right', 20, 40, '<g transform="translate(-36,0)">%s</g>' % body)
sliced('row', box(48, 32, 10, '', base=OL2, lip=2))
sliced('row_over', box(48, 32, 10, 'on', lip=2))
for name in [n for n in A if n.startswith('icon_')]:   # list icons: 24 x 24 now
    w, h, body, alpha = A[name]
    A[name] = (24, 24, '<g transform="scale(0.75)">%s</g>' % body, alpha)

# ---- scroll bar: 32 px column
def chev(d, col): return '<g transform="translate(8,8) scale(0.6667)"><path d="%s" fill="none" stroke="%s" stroke-width="2.8" stroke-linecap="round" stroke-linejoin="round"/></g>' % ('M5 15l7-7 7 7' if d == 'up' else 'M5 9l7 7 7-7', col)
for d in ('up', 'down'):
    add('scroll_'+d, 32, 32, '<rect y="3" width="32" height="29" rx="10" fill="#B4BCC5"/><rect x="1" y="1" width="30" height="27" rx="9" fill="url(#gFace)" stroke="#AEB6BF" stroke-width="2"/><rect x="3" y="3" width="26" height="23" rx="7" fill="none" stroke="url(#gRim)" stroke-width="2"/><g transform="translate(0,-1.500)">' + chev(d, T) + '</g>')
    add('scroll_'+d+'_over', 32, 32, '<rect y="3" width="32" height="29" rx="10" fill="#1E93C4" fill-opacity="0.75"/><rect x="1.500" y="1.500" width="29" height="26" rx="8.500" fill="url(#gFocus)" stroke="%s" stroke-width="3"/>' % BLUE + '<g transform="translate(0,-1.500)">' + chev(d, BT) + '</g>')
add('scroll_track', 32, 212, '<rect y="1" width="32" height="211" rx="10" fill="#fff"/><rect width="32" height="211" rx="10" fill="url(#gSunk)"/><rect x="1" y="1" width="30" height="209" rx="9" fill="none" stroke="#5F6E7D" stroke-opacity="0.3" stroke-width="2"/>')
add('scroll_thumb', 24, 48, '<rect x="1" width="22" height="48" rx="6" fill="url(#gThumb)" stroke="#1A8FC0" stroke-width="1"/>')
add('scroll_thumb_over', 24, 48, '<rect x="1" width="22" height="48" rx="6" fill="%s"/>' % BT)

# ---- the grey bar along the bottom (rounded top corners), and its controls
# 800 across: the Wii's loader shrinks anything wider than 800 (it had been drawn 856 wide and shrunk, roughly)
add('bar', 800, 100, '<path d="M0 100V28a28 28 0 0 1 28-28h744a28 28 0 0 1 28 28v72z" fill="#AEB6BF"/><path d="M0 100V30a28 28 0 0 1 28-28h744a28 28 0 0 1 28 28v70z" fill="#fff"/><path d="M0 100V32a28 28 0 0 1 28-28h744a28 28 0 0 1 28 28v68z" fill="url(#gBar)"/>')
BT_TXT = 'text-anchor="middle" font-family="NunitoLogo" fill="#fff"'
BADGES = {
 'a': '<circle cx="25" cy="26" r="12" fill="%s"/><text x="25" y="31.2" font-size="15" %s>A</text>' % (T, BT_TXT),
 'b': '<circle cx="25" cy="26" r="12" fill="%s"/><text x="25" y="31.2" font-size="15" %s>B</text>' % (T, BT_TXT),
 'one': '<circle cx="25" cy="26" r="12" fill="%s"/><text x="25" y="31.2" font-size="15" %s>1</text>' % (T, BT_TXT),
 'plus': '<circle cx="25" cy="26" r="12" fill="%s"/><path d="M19.5 26h11M25 20.5v11" stroke="#fff" stroke-width="2.6" stroke-linecap="round"/>' % T,
 'minus': '<circle cx="25" cy="26" r="12" fill="%s"/><path d="M19.5 26h11" stroke="#fff" stroke-width="2.6" stroke-linecap="round"/>' % T,
 'home': '<rect x="13" y="14" width="48" height="24" rx="12" fill="%s"/><text x="37" y="30.2" font-size="11.5" %s>HOME</text>' % (T, BT_TXT),
 '': '',
}
def pill(name, w, badge):
    add(name, w+8, 52, box(w, 44, 22, '', base=OLB) + BADGES[badge])
    add(name+'_over', w+8, 52, box(w, 44, 22, 'on') + BADGES[badge])
pill('pill_b', 92, 'b'); pill('pill_home', 108, 'home'); pill('pill_one', 140, 'one')
pill('pill_plus_s', 104, 'plus'); pill('pill_minus_s', 104, 'minus')
pill('pill_plain', 140, ''); pill('pill_plain_s', 104, '')
add('vol_panel', 48, 164, '<rect y="3" width="48" height="161" rx="15" fill="#B4BCC5"/><rect x="1" y="1" width="46" height="159" rx="14" fill="url(#gFace)" stroke="#AEB6BF" stroke-width="2"/><rect x="3" y="3" width="42" height="155" rx="12" fill="none" stroke="url(#gRim)" stroke-width="2"/>')
add('round', 52, 52, box(44, 44, 22, '', base=OLB))
add('round_primary', 52, 52, box(44, 44, 22, 'primary'))
add('round_over', 52, 52, box(44, 44, 22, 'on'))
for name, w in (('progress_track_wide', 680), ('progress_track_std', 500)):
    add(name, w, 16, '<rect y="3" width="%d" height="11" rx="5.500" fill="#fff"/><rect y="2" width="%d" height="11" rx="5.500" fill="url(#gSunk)"/><rect x="1" y="3" width="%d" height="9" rx="4.500" fill="none" stroke="#5F6E7D" stroke-opacity="0.3" stroke-width="2"/>' % (w, w, w-2))

# =====================================================================================
# The Pandora pages (tim46): the same pieces in white on blue. All names start with pv_.
# =====================================================================================
PB = '#152FB4'     # blue on white
PGL, PGB = 'fill="#fff" fill-opacity="0.14"', 'stroke="#fff" stroke-opacity="0.45"'
def pbox(w, h, r, state):
    """A w x h piece in a (w+8) x (h+8) image, for a blue background. state: '', 'over', 'on' (white)."""
    if state == 'on':
        return '<rect x="4" y="4" width="%s" height="%s" rx="%s" fill="#fff"/>' % (w, h, r)
    if state == 'over':
        return ('<rect width="%s" height="%s" rx="%s" fill="#fff" fill-opacity="0.25"/>' % (w+8, h+8, r+4) +
            '<rect x="5.5" y="5.5" width="%s" height="%s" rx="%s" fill="#4A66E6" stroke="#fff" stroke-width="3"/>' % (w-3, h-3, r-1.5))
    return '<rect x="5" y="5" width="%s" height="%s" rx="%s" %s %s stroke-width="2"/>' % (w-2, h-2, r-1, PGL, PGB)
for st in ('', 'over', 'on'):
    suf = '_' + st if st else ''
    add('pv_tab'+suf, 52, 52, pbox(44, 44, 12, st))
    add('pv_round'+suf, 52, 52, pbox(44, 44, 22, st))
for k, g in G24.items():
    add('pv_t_'+k, 24, 24, glyph(g, '#fff', 24, 0, 0, 1.8))
add('pv_t_pandora_on', 24, 24, glyph(G24['pandora'], PB, 24, 0, 0, 2))
add('pv_antenna', 84, 84, glyph(G24['pandora'], '#fff', 84, 0, 0, 1.7))
def pbadge(txt): return '<circle cx="25" cy="26" r="11.5" fill="#fff"/>' + {
    'b': '<text x="25" y="31.2" font-size="15" text-anchor="middle" font-family="NunitoLogo" fill="%s">B</text>' % PB,
    '1': '<text x="25" y="31.2" font-size="15" text-anchor="middle" font-family="NunitoLogo" fill="%s">1</text>' % PB,
    '+': '<path d="M20 26h10M25 21v10" stroke="%s" stroke-width="2.6" stroke-linecap="round"/>' % PB,
    '-': '<path d="M20 26h10" stroke="%s" stroke-width="2.6" stroke-linecap="round"/>' % PB}[txt]
THUMB = '<rect x="2" y="10" width="4.5" height="11" rx="1.5"/><path d="M8.5 10.5L13 3c2 0 3 1.3 2.7 3.2L15 9.5h5c1.3 0 2.2 1.2 1.9 2.4l-1.7 7c-.3 1.2-1.2 2.1-2.5 2.1H8.5z"/>'
TUP = '<g transform="translate(42,15.500) scale(0.8333)" fill="#fff">%s</g>' % THUMB
TDOWN = '<g transform="translate(42,36.500) scale(0.8333,-0.8333)" fill="#fff">%s</g>' % THUMB
for name, w, b, extra in (('pv_pill_b', 92, 'b', ''), ('pv_pill_one', 140, '1', ''), ('pv_minus_l', 128, '-', TDOWN),
        ('pv_plus_l', 112, '+', TUP), ('pv_minus_i', 76, '-', TDOWN), ('pv_plus_i', 76, '+', TUP)):
    for st in ('', 'over'):
        add(name + ('_over' if st else ''), w+8, 52, pbox(w, 44, 22, st) + pbadge(b) + extra)
# tim63: channel shuffle: white with blue signs when it is on
def shuf(bg, fg, st): return ('<circle cx="25" cy="26" r="11.5" fill="%s"/><text x="25" y="31.2" font-size="15" text-anchor="middle" font-family="NunitoLogo" fill="%s">2</text>' % (bg, fg) +
    '<g transform="translate(43,16)" fill="none" stroke="%s" stroke-width="2.1" stroke-linecap="round" stroke-linejoin="round"><path d="M1 5h3.500l8 10h5.500M1 15h3.500l2.300-2.900M10.200 7.900L12.500 5h5.500"/><path d="M15.500 2l3 3-3 3M15.500 12l3 3-3 3"/></g>' % bg)
for name, w in (('pv_shuf_l', 136), ('pv_shuf_i', 76)):
    for st in ('', 'over', 'on'):
        add(name + ('_' + st if st else ''), w+8, 52, pbox(w, 44, 22, st) + (shuf(PB, '#fff', st) if st == 'on' else shuf('#fff', PB, st)))
PF = 'fill="%s" stroke="%s" stroke-width="1.6" stroke-linejoin="round"'
add('pv_pause', 32, 32, '<rect x="9" y="8.5" width="5" height="15" rx="1.6" fill="%s"/><rect x="18" y="8.5" width="5" height="15" rx="1.6" fill="%s"/>' % (PB, PB))
add('pv_play', 32, 32, '<path d="M11.5 8.5l12.5 7.5-12.5 7.5z" %s/>' % (PF % (PB, PB)))
add('pv_next', 32, 32, '<path d="M22.5 9v14" fill="none" stroke="#fff" stroke-linecap="round" stroke-width="3"/><path d="M8 9v14l11-7z" %s/>' % (PF % ('#fff', '#fff')))
add('pv_volume', 32, 32, '<path d="M6.5 13h4l6-5v16l-6-5h-4z" %s/><path d="M20.5 12.2a5.5 5.5 0 0 1 0 7.6M23.5 9.5a9.5 9.5 0 0 1 0 13" fill="none" stroke="#fff" stroke-linecap="round" stroke-width="2.2"/>' % (PF % ('#fff', '#fff')))
add('pv_prog_track', 680, 16, '<rect x="0" y="4" width="680" height="8" rx="4" fill="#fff" fill-opacity="0.28"/>')
add('pv_prog_left', 8, 16, '<path d="M8 4v8H4a4 4 0 0 1 0-8z" fill="#fff"/>')
add('pv_prog_mid', 4, 16, '<rect y="4" width="4" height="8" fill="#fff"/>')
add('pv_prog_right', 8, 16, '<path d="M0 4v8h4a4 4 0 0 0 0-8z" fill="#fff"/>')
add('pv_prog_line', 4, 16, '<path d="M0 4v8a4 4 0 0 0 4-4 4 4 0 0 0-4-4z" fill="#fff"/>')
add('pv_ring', 116, 116, '<rect x="2" y="2" width="112" height="112" rx="10" fill="none" stroke="#fff" stroke-width="4"/>')
add('pv_plate', 108, 108, '<rect width="108" height="108" rx="8" fill="#3D5CE6"/><rect x="1" y="1" width="106" height="106" rx="7" fill="none" stroke="#fff" stroke-opacity="0.25" stroke-width="2"/>')
add('pv_shuffle', 108, 108, '<rect width="108" height="108" rx="8" fill="#fff"/><g transform="translate(5,3) scale(0.98)" fill="none" stroke="%s" stroke-width="8" stroke-linecap="round" stroke-linejoin="round"><path d="M18 34h13l36 34h13"/><path d="M18 68h13l9-9M56 43l11-9h13"/><path d="M72 23l11 11-11 11M72 57l11 11-11 11"/></g>' % PB)
add('pv_badge', 32, 32, '<circle cx="16" cy="16" r="15" fill="#fff"/><g transform="translate(8,8)" fill="%s"><rect x="1" y="7" width="3.5" height="8" rx="1"/><rect x="6.25" y="2" width="3.5" height="13" rx="1"/><rect x="11.5" y="5" width="3.5" height="10" rx="1"/></g>' % PB)
# the dots of the little sound columns by a title: centred on the wide screen's real pixels (8 units are drawn 7 pixels wide)
add('pv_dot', 8, 8, '<circle cx="2.857" cy="3" r="1.6" fill="#fff"/>')
add('pv_dot_big', 8, 8, '<circle cx="3.429" cy="3.5" r="2.0" fill="#fff"/>')
add('pv_track', 32, 232, '<rect width="32" height="232" rx="10" fill="#061446" fill-opacity="0.45"/>')
add('pv_thumb', 24, 36, '<rect width="24" height="36" rx="6" fill="#fff"/>')
for d in ('up', 'down'):
    add('pv_'+d, 32, 32, '<rect x="1" y="1" width="30" height="30" rx="9" %s %s stroke-width="2"/>' % (PGL, PGB) + chev(d, '#fff'))
    add('pv_'+d+'_over', 32, 32, '<rect x="1.5" y="1.5" width="29" height="29" rx="8.5" fill="#4A66E6" stroke="#fff" stroke-width="3"/>' + chev(d, '#fff'))
add('pv_corner_l', 28, 28, '<path d="M0 28A28 28 0 0 1 28 0v28z" fill="#0A1768"/>')
add('pv_corner_r', 28, 28, '<path d="M28 28A28 28 0 0 0 0 0v28z" fill="#0A1768"/>')

# =====================================================================================
# The wide-screen set (tim47; for the 720-pixel screen since tim49). On a wide screen WiiMC
# draws 720 real pixels across and the TV stretches them: the interface is laid out 853.33
# units across, so a unit is 27/32 of a real pixel. Every picture is therefore drawn a second
# time straight onto those pixels, narrower, so its edges are anti-aliased against the pixels
# the TV really gets. A picture w units wide becomes the next whole number of pixels at or
# above w * 27/32, so it always reaches the piece that follows it. They go to <OUT>_w as
# w_<name>.png, padded on the right with clear columns to a multiple of 4 (textures need
# that), and WiiMC draws them texel for pixel.
# =====================================================================================
# ---- tim57: the box that shows a Pandora station starting, and the tick on stations that start at once
add('dialog_tall', 556, 300, '<rect x="10" y="12" width="536" height="278" rx="18" fill="#000" opacity="0.22" filter="url(#s)"/><rect x="8" y="6" width="540" height="282" rx="16" fill="#fff" stroke="%s" stroke-width="1.5"/>' % OL)
add('step_done', 24, 24, '<circle cx="12" cy="12" r="11" fill="%s"/><path d="M6.500 12.500l3.700 3.700L17.500 8.500" fill="none" stroke="#fff" stroke-width="2.600" stroke-linecap="round" stroke-linejoin="round"/>' % BLUE)
add('step_now', 24, 24, '<circle cx="12" cy="12" r="9.500" fill="#fff" stroke="%s" stroke-width="3"/><circle cx="12" cy="12" r="4" fill="%s"/>' % (BLUE, BLUE))
add('step_wait', 24, 24, '<circle cx="12" cy="12" r="9.500" fill="#fff" stroke="#C4CAD1" stroke-width="3"/>')
add('pv_ready', 28, 28, '<circle cx="14" cy="14" r="13" fill="#fff"/><path d="M8 14.500l4.200 4.200L20.500 10" fill="none" stroke="%s" stroke-width="3" stroke-linecap="round" stroke-linejoin="round"/>' % PB)

# ---- tim58: Settings in three columns (settingsview.cpp)
sliced('row_on', box(48, 32, 10, 'chosen', lip=2))                 # the group that is open
add('set_panel', 264, 296, box(256, 288, 14, ''))                  # what the highlighted setting does
add('radio_on', 24, 24, '<circle cx="12" cy="12" r="10" fill="#fff" stroke="%s" stroke-width="2.5"/><circle cx="12" cy="12" r="5.5" fill="%s"/>' % (BLUE, BLUE))
add('radio_off', 24, 24, '<circle cx="12" cy="12" r="10" fill="#fff" stroke="#AEB6BF" stroke-width="2"/>')
def chevh(d, col): return '<g transform="translate(8,6.5) scale(0.6667)"><path d="%s" fill="none" stroke="%s" stroke-width="2.8" stroke-linecap="round" stroke-linejoin="round"/></g>' % ('M15 5l-7 7 7 7' if d == 'left' else 'M9 5l7 7-7 7', col)
for d in ('left', 'right'):                                        # a value's lower and higher
    add('step_'+d, 32, 32, '<rect y="3" width="32" height="29" rx="10" fill="#B4BCC5"/><rect x="1" y="1" width="30" height="27" rx="9" fill="url(#gFace)" stroke="#AEB6BF" stroke-width="2"/><rect x="3" y="3" width="26" height="23" rx="7" fill="none" stroke="url(#gRim)" stroke-width="2"/>' + chevh(d, T))
    add('step_'+d+'_over', 32, 32, '<rect y="3" width="32" height="29" rx="10" fill="#1E93C4" fill-opacity="0.75"/><rect x="1.500" y="1.500" width="29" height="26" rx="8.500" fill="url(#gFocus)" stroke="%s" stroke-width="3"/>' % BLUE + chevh(d, BT))
add('set_track', 216, 16, '<rect y="3" width="216" height="11" rx="5.500" fill="#fff"/><rect y="2" width="216" height="11" rx="5.500" fill="url(#gSunk)"/><rect x="1" y="3" width="214" height="9" rx="4.500" fill="none" stroke="#5F6E7D" stroke-opacity="0.3" stroke-width="2"/>')
# the scroll thumb in pieces, so that its length can show how much of the list is on the screen
TH = '<rect x="1" width="22" height="48" rx="6" fill="url(#gThumb)" stroke="#1A8FC0" stroke-width="1"/>'
add('sthumb_top', 24, 16, TH)
add('sthumb_mid', 24, 16, '<g transform="translate(0,-16)">%s</g>' % TH)
add('sthumb_bottom', 24, 16, '<g transform="translate(0,-32)">%s</g>' % TH)

import math
SX = 27 / 32.0
WIDE = OUT.rstrip('/') + '_w'
ALLPNG = sorted(n for n in A if not n.endswith('.jpg'))

# with a second argument: only the images whose names start with it
if len(sys.argv) > 2:
    A = {k: v for k, v in A.items() if k.startswith(sys.argv[2])}

def render(svg, w, h):
    open('/tmp/a.svg', 'w').write(svg)
    subprocess.run(['rsvg-convert', '-w', str(w), '-h', str(h), '/tmp/a.svg', '-o', '/tmp/a.png'], check=True)
    im = Image.open('/tmp/a.png').convert('RGBA'); assert im.size == (w, h), (im.size, w, h)
    return im

os.makedirs(OUT, exist_ok=True); os.makedirs(WIDE, exist_ok=True)
for name, (w, h, body, alpha) in A.items():
    assert w % 4 == 0 and h % 4 == 0 and w <= 800 and h <= 800, name     # the Wii's loader cuts anything else down to a multiple of 4, and shrinks anything over 800
    im = render('<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="0 0 %d %d">%s%s</svg>' % (w, h, w, h, DEFS, body), w, h)
    if name.endswith('.jpg'):
        im.convert('RGB').save(os.path.join(OUT, name), 'JPEG', quality=95, subsampling=0, progressive=False)
        continue
    elif not alpha:
        bgc = Image.new('RGB', (w, h), (255, 255, 255)); bgc.paste(im, mask=im.split()[3]); bgc.save(os.path.join(OUT, name + '.png'), optimize=True)
    else:
        im.save(os.path.join(OUT, name + '.png'), optimize=True)
    cw = int(math.ceil(w * SX - 1e-6)); tw = (cw + 3) // 4 * 4     # real pixels the picture takes; texture width
    if '<text' in body:
        # Lettering does not survive being drawn squeezed (the letters drift apart), so a picture with
        # lettering is drawn four times the size with square pixels and averaged down onto the real pixels.
        big = render('<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="0 0 %d %d">%s%s</svg>' % (4*w, 4*h, w, h, DEFS, body), 4*w, 4*h)
        im = Image.new('RGBA', (tw, h), (0, 0, 0, 0)); im.paste(big.convert('RGBa').resize((cw, h), Image.BOX).convert('RGBA'), (0, 0))
    else:
        im = render('<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="0 0 %d %d">%s<g transform="scale(%.8f,1)">%s</g></svg>' % (tw, h, tw, h, DEFS, cw / float(w), body), tw, h)
    if tw > cw:      # nothing may spill into the padding (blurs do)
        im.paste((0, 0, 0, 0), (cw, 0, tw, h))
    if not alpha and tw == cw:
        bgc = Image.new('RGB', (tw, h), (255, 255, 255)); bgc.paste(im, mask=im.split()[3]); bgc.save(os.path.join(WIDE, 'w_' + name + '.png'), optimize=True)
    else:
        if not alpha:     # opaque picture with padding: opaque where the picture is, clear in the padding
            bgc = Image.new('RGBA', (tw, h), (0, 0, 0, 0)); flat = Image.new('RGB', (cw, h), (255, 255, 255)); part = im.crop((0, 0, cw, h)); flat.paste(part, mask=part.split()[3]); bgc.paste(flat, (0, 0)); im = bgc
        im.save(os.path.join(WIDE, 'w_' + name + '.png'), optimize=True)
print(len(A), 'images written to', OUT, 'and', WIDE)

# the list WiiMC uses to find the wide picture that goes with an ordinary one
SRC = os.path.dirname(OUT.rstrip('/'))
open(os.path.join(SRC, 'wideimages.h'), 'w').write('''// Written by tools/skin/gen.py. Do not edit.
#ifndef _WIDEIMAGES_H_
#define _WIDEIMAGES_H_

#include <gccore.h>

#ifdef __cplusplus
extern "C" {
#endif

// The picture drawn for a wide screen's real pixels (three quarters as wide, see
// tools/skin/gen.py) that goes with an ordinary skin picture, or NULL if it has none.
const u8 *WideImageFor(const u8 *png);

#ifdef __cplusplus
}
#endif

#endif
''')
with open(os.path.join(SRC, 'wideimages.cpp'), 'w') as f:
    f.write('// Written by tools/skin/gen.py. Do not edit.\n#include <gccore.h>\n#include "filelist.h"\n#include "wideimages.h"\n\n')
    for n in ALLPNG: f.write('#include "w_%s_png.h"\n' % n)
    f.write('\nstatic const struct { const u8 *plain, *wide; } list[] = {\n')
    for n in ALLPNG: f.write('\t{ %s_png, w_%s_png },\n' % (n, n))
    f.write('};\n\nconst u8 *WideImageFor(const u8 *png)\n{\n\tfor(unsigned i = 0; i < sizeof(list)/sizeof(list[0]); i++)\n\t\tif(list[i].plain == png)\n\t\t\treturn list[i].wide;\n\treturn NULL;\n}\n')
