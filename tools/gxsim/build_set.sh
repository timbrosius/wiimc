#!/bin/bash
# build_set.sh <WiiMC source dir> <out dir> -DNEW: the Settings pages with the real page code (settings.cpp)
set -e
S=$1; O=$2; DEF=$3; mkdir -p $O/gen
python3 - "$S" "$O" <<'P'
import os,sys,re
S,O=sys.argv[1],sys.argv[2]
asm=['.section .rodata']
for d in ('images','images_w','fonts','lang'):
    p=os.path.join(S,d)
    if not os.path.isdir(p): continue
    for f in sorted(os.listdir(p)):
        n=re.sub(r'[^A-Za-z0-9_]','_',f)
        open(os.path.join(O,'gen',n+'.h'),'w').write('#include <gccore.h>\nextern const u8 %s[]; extern const u8 %s_end[]; extern const u32 %s_size;\n'%(n,n,n))
        asm+=['.global %s, %s_end, %s_size'%(n,n,n),'.balign 32','%s: .incbin "%s"'%(n,os.path.join(p,f)),'%s_end:'%n,'.balign 4','%s_size: .int %s_end - %s'%(n,n,n)]
open(os.path.join(O,'gen','data.S'),'w').write('\n'.join(asm)+'\n')
v=open(os.path.join(S,'video.cpp'),encoding='latin-1').read()
a=v.index('void Menu_DrawImg(f32 xpos'); a=v.rindex('/****',0,a); b=v.index('bool safe_gc;')
open(os.path.join(O,'gen','vdraw.cpp'),'w').write('#include <gccore.h>\n#include <math.h>\n#include "video.h"\nextern Mtx GXmodelView2D;\n'+v[a:b])
P
I="-I$PWD/stub -I$O/gen -I$S -I$S/utils -I$S/libwiigui -I/usr/include/freetype2"
F="-g -O1 -w -fpermissive $DEF"
gcc -c $O/gen/data.S -o $O/data.o
OBJS="$O/data.o $PWD/gx.o"
for f in libwiigui/gui_element.cpp libwiigui/gui_image.cpp libwiigui/gui_imagedata.cpp libwiigui/gui_text.cpp libwiigui/gui_button.cpp libwiigui/gui_window.cpp libwiigui/gui_trigger.cpp libwiigui/gui_tooltip.cpp utils/FreeTypeGX.cpp utils/jmemsrc.cpp settingsview.cpp settingsinfo.cpp libwiigui/gui_optionbrowser.cpp wideimages.cpp; do
  [ -f $S/$f ] || continue
  o=$O/$(basename $f .cpp).o; g++ $F $I -c $S/$f -o $o; OBJS="$OBJS $o"
done
gcc $F $I -c $S/utils/pngu.c -o $O/pngu.o
[ -f $S/visualizer.c ] && gcc ${F/-fpermissive/} $I -c $S/visualizer.c -o $O/visualizer.o && OBJS="$OBJS $O/visualizer.o"
g++ $F $I -c $O/gen/vdraw.cpp -o $O/vdraw.o
python3 settings_extract.py $S/menu.cpp $O/gen/pages.h
g++ $F $I -c settings.cpp -o $O/scene.o
g++ -o $O/sim $O/scene.o $O/vdraw.o $O/pngu.o $OBJS -ljpeg -lfreetype -lpng -lpthread -lm
