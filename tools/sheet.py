"""sheet.py out.png in1 in2 ... : contact sheet of screenshots, two or three per row"""
import sys; from PIL import Image
fs=sys.argv[2:]; ims=[Image.open(f).convert('RGB') for f in fs]; c=2 if len(ims)<=4 else 3; w=1400//c; hs=[int(i.height*w/i.width) for i in ims]; h=max(hs); r=-(-len(ims)//c); S=Image.new('RGB',(w*c,h*r))
for k,i in enumerate(ims): S.paste(i.resize((w,hs[k])),(k%c*w,k//c*h))
S.save(sys.argv[1])
