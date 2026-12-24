import sys
from PIL import Image
# show.py <dir> <name> [x y w h zoom]: the 640x480 frame as the TV shows it (stretched to 16:9), or a magnified part
d,n=sys.argv[1],sys.argv[2]
im=Image.open('%s/%s.ppm'%(d,n))
if len(sys.argv)>3:
    x,y,w,h,z=map(int,sys.argv[3:8]); im=im.crop((x,y,x+w,y+h)).resize((int(w*z*4/3),h*z),Image.NEAREST)
else: im=im.resize((854,480),Image.BILINEAR)
im.save('%s/%s%s.png'%(d,n,'_z' if len(sys.argv)>3 else ''))
