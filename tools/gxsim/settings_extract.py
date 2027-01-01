# settings_extract.py <menu.cpp> <out.h>: the Settings pages as they are in menu.cpp, for the test in settings.cpp
import re, sys
s = open(sys.argv[1], encoding='utf-8', errors='surrogateescape').read()
def fn(sig):
    x = s.index(sig); return s[x:s.index('\n}\n', x) + 3]
a = s.index(" * tim58: the list on a Settings page."); a = s.rindex('/*', 0, a); b = s.index("static void MenuSettingsGlobal()")
out = [fn("static void ChangeMenuNoHistory(int menu)"), fn("static void ChangeMenu(int menu)"), s[a:b]]
for n in ('Global', 'Videos', 'Music', 'DVD', 'OnlineMedia', 'Shuffle', 'Network', 'NetworkSMB', 'NetworkFTP', 'Subtitles', 'About', ''):
    if n == 'NetworkFTP': out.append(fn("static bool isnumeric(char *str)"))
    out.append(fn("static void MenuSettings%s()" % n))
m = s[s.index("#define UI_BACK_BUTTON()"):]; out.insert(0, m[:m.index('\n\n')] + '\n')
open(sys.argv[2], 'w', encoding='utf-8', errors='surrogateescape').write('\n'.join(out))
