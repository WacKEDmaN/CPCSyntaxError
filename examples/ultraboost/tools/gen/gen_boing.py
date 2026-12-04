import json,sys
S=sys.argv[1]
d=json.load(open(S+'/sphere.json')); V=d['v']; F=d['f']
def chunks(nums,start,step=10,per=24):
    out=[];n=start
    for i in range(0,len(nums),per):
        out.append('%d DATA %s'%(n,','.join(str(x) for x in nums[i:i+per])));n+=step
    return out
vflat=[c for v in V for c in v]
fflat=[]
for f in F: fflat+=(f+[-1])[:4]
data=["5000 ' the ball: 50 vertices (12 round, 4 rings, 2 poles; radius 100), then 60 faces a b c d (-1: a triangle), clockwise seen from outside"]
data+=chunks(vflat,5010)+chunks(fflat,5200)
prog=open(S+'/boing_body.bas').read()
text=prog+'\n'.join(data)+'\n'
for ln in text.splitlines(): assert len(ln)<=255,(ln[:8],len(ln))
open('F:/ultraboost/cpc/disk/BOING.BAS','w').write(text)
vl=['        db '+','.join(str(c) for c in v) for v in V]
fl=['        db '+','.join(str(x) for x in (f+[255])[:4]) for f in F]
open(S+'/sphere_v.inc','w').write('\n'.join(vl)+'\n')
open(S+'/sphere_f.inc','w').write('\n'.join(fl)+'\n')
print('ok')
