# racer_data.inc for RACERMC from racer.json and racer_stream.bin (gen_racer.py, gen_racer_dat.py)
import json, sys
S = sys.argv[1]
d = json.load(open(S + '/racer.json'))
stream = open(S + '/racer_stream.bin', 'rb').read()
lines = [';; racer_data.inc - generated (models as card commands, the track, the map): do not edit']
lines.append('models_stream:')
for i in range(0, len(stream), 16): lines.append('        db ' + ','.join(str(b) for b in stream[i:i+16]))
lines.append('track:')
tr = [v & 255 for sg in d['seg'] for v in sg]
for i in range(0, 1600, 16): lines.append('        db ' + ','.join(str(b) for b in tr[i:i+16]))
lines.append('map_pts:')
for i in range(0, 100, 8): lines.append('        dw ' + ','.join('%d,%d' % (p[0], p[1]) for p in d['map'][i:i+8]))
open('F:/ultraboost/cpc/asm/racer_data.inc', 'w').write('\n'.join(lines) + '\n')
