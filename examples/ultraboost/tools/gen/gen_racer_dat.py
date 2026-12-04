import json, sys, struct
S=sys.argv[1]
d=json.load(open(S+'/racer.json'))
out=bytearray()
def block(cmd, payload):
    out.extend([cmd]+list(struct.pack('<H',len(payload)))+payload)
for idx,m in enumerate(d['models']):
    block(0xB0,[idx,len(m['v']),0]+[c&255 for p in m['v'] for c in p])
    fb=[idx,len(m['f']),1]
    for order,vcol,ink in m['f']:
        fb+=[x&255 for x in (order+[255])[:4]]+[vcol,ink]
    block(0xB2,fb)
out.append(0)
open(S+'/racer_stream.bin','wb').write(out)
print('stream',len(out))
