import sys; from evlib import *
for p in sys.argv[1:]:
    F,P=load(p); n=defaultdict(lambda:[0,0,0,0]); hum=set()
    act=False
    for f in sorted(F):
        for k,a in F[f].items():
            if a['fr']>=173 or a['top']<0: continue
            c=n[k]; c[0]+=1; 
            if a['hum']: hum.add(k)
            if abs(adiff(a['y'],0))<.8 and abs(a['pi'])<1: c[1]+=1; c[2]+=a['top']<20
    print(p)
    for k,c in n.items():
        if c[0]>50: print('  %-16s %s frames %5d yaw0 %5d (%.0f%%) crouched of them %d'%(k,'HUM' if k in hum else 'bot',c[0],c[1],100*c[1]/c[0],c[2]))
