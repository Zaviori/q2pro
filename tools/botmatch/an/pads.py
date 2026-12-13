# the drill's pad files into one <map>.pads: the shortest plan per jump
import sys
best={}
for p in sys.argv[2:]:
    for l in open(p):
        a=l.split()
        if len(a)<8: continue
        n=int(a[6])
        if len(a)!=7+5*n: continue
        k=(a[0],a[1])
        if k not in best or n<int(best[k][6]): best[k]=a
with open(sys.argv[1],'w') as f:
    f.write('// launch pads: from to box x y z n, then n of fwd side up yaw msec\n')
    for a in best.values(): f.write(' '.join(a)+'\n')
print('pads',len(best),'| box climbs',sum(a[2]=='4' for a in best.values()),'| steps median',sorted(int(a[6]) for a in best.values())[len(best)//2] if best else 0)
