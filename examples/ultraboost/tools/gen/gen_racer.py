import math, json, sys
S = sys.argv[1]
def cross(p,q): return [p[1]*q[2]-p[2]*q[1],p[2]*q[0]-p[0]*q[2],p[0]*q[1]-p[1]*q[0]]
class Mesh:
    def __init__(s): s.v=[]; s.f=[]
    def add_part(s, pts, faces, centre):
        base=len(s.v); s.v += pts
        for idx, vcol, ink in faces:
            vs=[s.v[base+i] for i in idx]
            fc=[sum(p[k] for p in vs)/len(vs) for k in range(3)]
            n=[fc[k]-centre[k] for k in range(3)]
            p0,p1,p2=vs[0],vs[1],vs[2]
            cr=cross([p1[k]-p0[k] for k in range(3)],[p2[k]-p0[k] for k in range(3)])
            order=[base+i for i in idx]
            if sum(cr[k]*n[k] for k in range(3))>0: order=order[::-1]   # cross inward: clockwise from outside
            s.f.append((order,vcol,ink))
    def box(s, x0,x1,y0,y1,z0,z1, col, skip=('bottom',)):
        pts=[(x0,y0,z0),(x1,y0,z0),(x1,y1,z0),(x0,y1,z0),(x0,y0,z1),(x1,y0,z1),(x1,y1,z1),(x0,y1,z1)]
        sides={'back':(0,1,2,3),'front':(4,5,6,7),'top':(0,1,5,4),'bottom':(3,2,6,7),'left':(0,3,7,4),'right':(1,2,6,5)}
        c=((x0+x1)/2,(y0+y1)/2,(z0+z1)/2)
        faces=[(sides[k],)+col.get(k,col['all']) for k in sides if k not in skip]
        s.add_part(pts, faces, c)
# y is down: negative y is up. 'top' is y0 (the smaller y)
def car(body):
    m=Mesh(); dark=(0x6B,1); black=(0x00,7)
    m.box(-44,44,-26,-8,-56,56,{'all':body})
    m.box(-34,34,-46,-26,-30,24,{'all':dark})
    for sx in (-1,1):
        for z0,z1 in ((-50,-32),(32,50)):
            m.box(min(sx*36,sx*47),max(sx*36,sx*47),-12,0,z0,z1,{'all':black},skip=('bottom','top'))
    return m
def tree():
    m=Mesh(); m.box(-8,8,-26,0,-8,8,{"all":(0x50,11)},skip=("bottom","top"))
    base=[(round(42*math.cos(a)),-26,round(42*math.sin(a))) for a in [i*math.pi/3 for i in range(6)]]
    pts=base+[(0,-126,0)]
    faces=[((i,(i+1)%6,6),0xA0,3) for i in range(6)]
    m.add_part(pts, faces, (0,-60,0))
    return m
def rock():
    m=Mesh()
    pts=[(-40,0,-30),(40,0,-30),(40,0,30),(-40,0,30),(-15,-35,0),(15,-35,0)]
    faces=[((0,1,5,4),0x92,14),((3,2,5,4),0x92,14),((0,4,3),0x92,14),((1,5,2),0x92,14)]
    m.add_part(pts, faces, (0,-12,0))
    return m
def sign():
    m=Mesh(); m.box(-4,4,-70,0,-4,4,{'all':(0x92,6)},skip=('bottom','top'))
    m.box(-40,40,-110,-70,-5,5,{'all':(0x1C,4),'back':(0xFC,9),'front':(0xFC,9)})
    return m
models=[tree(),rock(),sign(),car((0x1C,4)),car((0x03,8)),car((0xFC,9)),car((0x1F,10))]
for i,m in enumerate(models):
    assert len(m.v)<=64 and len(m.f)<=64, (i,len(m.v),len(m.f))
    assert all(-128<=c<=127 for p in m.v for c in p)
# ---- the track: a closed spline, resampled into N equal segments
N=400
ctrl=[(0,0),(60,0),(110,10),(130,50),(110,85),(70,80),(55,100),(70,125),(40,150),(-10,140),(-35,110),(-20,80),(-45,55),(-30,15)]
def cr(p0,p1,p2,p3,t):
    return tuple(0.5*((2*p1[k])+(-p0[k]+p2[k])*t+(2*p0[k]-5*p1[k]+4*p2[k]-p3[k])*t*t+(-p0[k]+3*p1[k]-3*p2[k]+p3[k])*t*t*t) for k in range(2))
dense=[]
n=len(ctrl)
for i in range(n):
    for j in range(200):
        dense.append(cr(ctrl[i-1],ctrl[i],ctrl[(i+1)%n],ctrl[(i+2)%n],j/200))
L=[0]
for i in range(1,len(dense)+1): L.append(L[-1]+math.dist(dense[i-1],dense[i%len(dense)]))
total=L[-1]
pts=[]; k=0
for s in range(N):
    target=s*total/N
    while L[k+1]<target: k+=1
    t=(target-L[k])/(L[k+1]-L[k]); a=dense[k]; b=dense[(k+1)%len(dense)]
    pts.append((a[0]+(b[0]-a[0])*t, a[1]+(b[1]-a[1])*t))
head=[math.atan2(pts[(i+1)%N][1]-pts[i][1], pts[(i+1)%N][0]-pts[i][0]) for i in range(N)]
dth=[]
for i in range(N):
    d=head[(i+1)%N]-head[i]
    while d>math.pi: d-=2*math.pi
    while d<-math.pi: d+=2*math.pi
    dth.append(d)
# smooth the turning a little, then scale so the tightest bend is 6
sm=[sum(dth[(i+j)%N] for j in range(-2,3))/5 for i in range(N)]
K=6/max(abs(x) for x in sm)
curve=[max(-7,min(7,round(x*K))) for x in sm]
# hills: two big, three small, closing
h=[1200*math.sin(2*math.pi*i/N*2)+500*math.sin(2*math.pi*i/N*5+1) for i in range(N+1)]
hill=[]; acc=0
for i in range(N):
    want=round((h[i+1]-h[0])/8)
    d=max(-20,min(20,want-acc)); hill.append(d); acc+=d
obj=[0]*N; objx=[0]*N
for i in range(N):
    if i<6: continue
    if abs(curve[i])>=3 and abs(curve[i-1])<3:            # signs on the outside, entering a bend
        for j in range(0,8,2):
            if i-6+j<N: obj[i-6+j]=3; objx[i-6+j]=(19 if curve[i]>0 else -19)
for i in range(6,N):
    if obj[i]: continue
    if i%13==0: obj[i]=2; objx[i]=(21 if (i//13)%2 else -21)
    elif i%3==0: obj[i]=1; objx[i]=((24+(i*7)%12) if (i//3)%2 else -(24+(i*5)%12))
for v in objx: assert -40<=v<=40
seg=[(curve[i],hill[i],obj[i],objx[i]) for i in range(N)]
# map: every 4th point into a box (CPC graphics: x 330..630, y 40..380)
mx=[p[0] for p in pts]; my=[p[1] for p in pts]
sc=min(290/(max(mx)-min(mx)), 330/(max(my)-min(my)))
mapp=[(int(330+(pts[i][0]-min(mx))*sc), int(40+(pts[i][1]-min(my))*sc)) for i in range(0,N,4)]
json.dump({'models':[{'v':m.v,'f':m.f} for m in models],'seg':seg,'map':mapp,'K':K},open(S+'/racer.json','w'))
print('curves',min(curve),max(curve),'hill acc',acc,'faces',[len(m.f) for m in models],'verts',[len(m.v) for m in models])
print('objects',sum(1 for o in obj if o))
