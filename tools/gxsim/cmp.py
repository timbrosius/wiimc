import sys
from PIL import Image, ImageDraw
# cmp.py name x y w h zoom out: the same part of the old and new frames, magnified pixel for pixel (stretched to the TV's shape)
n=sys.argv[1]; x,y,w,h,z=map(int,sys.argv[2:7]); out=sys.argv[7]
ims=[Image.open('/tmp/gx/%s/%s.ppm'%(d,n)).crop((x,y,x+w,y+h)).resize((int(w*z*4/3),h*z),Image.NEAREST) for d in ('old','new')]
W=ims[0].size[0]; H=ims[0].size[1]
o=Image.new('RGB',(W,H*2+6),(255,0,255)); o.paste(ims[0],(0,0)); o.paste(ims[1],(0,H+6)); o.save(out)
