"""Membuat app/src/main/assets/street/bg_street.jpg: gambar contoh dialog dengan semua tulisannya dihapus (teks digambar di StreetDialog.java).
Pakai: python3 tools/street_art.py   (butuh opencv-python dan numpy; sumber tools/ref/street_mockup.jpg)"""
import cv2, numpy as np
im=cv2.imread('tools/ref/street_mockup.jpg')
g=cv2.cvtColor(im,cv2.COLOR_BGR2GRAY)
H,W=g.shape
DIL=5
def mk(boxes):
    m=np.zeros((H,W),np.uint8)
    for (x0,y0,x1,y1,mode,thr) in boxes:
        sub=g[y0:y1,x0:x1]
        mm=(sub<thr) if mode=='dark' else (sub>thr)
        m[y0:y1,x0:x1]|=(mm*255).astype(np.uint8)
    return cv2.dilate(m,np.ones((DIL,DIL),np.uint8))
DIL=13
paper=mk([(500,172,985,224,'dark',120),(405,255,840,300,'dark',120),(405,398,990,470,'dark',120)])
DIL=5
yy_,xx_=np.mgrid[0:H,0:W]
prot=(g<150)&(yy_>=225)&(yy_<=245)&(xx_>=480)&(xx_<=1000)
prot=cv2.dilate(prot.astype(np.uint8),np.ones((3,3),np.uint8))>0
paper[prot]=0
other=mk([(418,324,900,362,'light',150),(1000,326,1064,360,'dark',110),(450,500,700,540,'dark',100),(815,500,1040,540,'light',170)])
# btn1 label: avoid plate border -> restrict to inside plate
other[:, :]=other
out=cv2.inpaint(im,other,5,cv2.INPAINT_TELEA)
L=[211,233,256,278,300,322,345,367,389,411,434,456,478,501,523,545]
# extend upward
L=[166,188]+L
def cell(y):
    for i in range(len(L)-1):
        if L[i]<=y<L[i+1]: return i
    return None
donor_cells=[3,4,5]  # between 233..300 on right margin
out2=out.copy()
ys,xs=np.where(paper>0)
src=im
alpha=cv2.GaussianBlur(paper.astype(np.float32)/255,(9,9),0)
rep=out.copy()
for y,x in zip(ys,xs):
    i=cell(y)
    if i is None: continue
    j=donor_cells[i%3]
    f=(y-L[i])/(L[i+1]-L[i])
    yy=L[j]+f*(L[j+1]-L[j])
    yy=int(round(yy))
    xx=1090+(x%22)
    rep[y,x]=im[yy,xx]
pm=(paper>0).astype(np.float32)
nm=(1-pm)*(g>150).astype(np.float32)
f32=im.astype(np.float32)
def nblur(img,w,sig):
    num=np.stack([cv2.GaussianBlur(img[...,c]*w,(0,0),sig) for c in range(3)],-1)
    den=cv2.GaussianBlur(w,(0,0),sig)[...,None]+1e-6
    return num/den
A=nblur(f32,nm,6)
B=nblur(rep.astype(np.float32),pm,6)
corr=np.clip(A-B,-25,25)
rep=np.clip(rep.astype(np.float32)+corr*pm[...,None],0,255).astype(np.uint8)
a=alpha[...,None]
res=(rep*a+out*(1-a)).astype(np.uint8)
cv2.imwrite('app/src/main/assets/street/bg_street.jpg',res,[cv2.IMWRITE_JPEG_QUALITY,92])
