import sys,math,collections; from evlib import Bsp
# wallpos.py log...: the bots' views stopped by a wall within 100, by what was moving them (POS lines)
b=Bsp('gangsta.bsp'); C=collections.defaultdict(lambda:[0,0,0])
for p in sys.argv[1:]:
    for i,l in enumerate(open(p,errors='replace')):
        if not l.startswith('POS ') or i%3: continue
        a=l.split()
        if len(a)<18: continue
        x,y,z,sp=map(float,a[3:7]); op,see,fight=a[7],a[8],a[9]; yaw,pit=float(a[14]),float(a[15]); mv=a[17]
        k='man in sight' if see=='1' else 'jump/ladder move' if mv!='0' else "players' piece (opening/flow)" if op=='1' else 'botlib path + look field, moving' if sp>=50 else 'botlib path + look field, stood'
        e=(x,y,z+22); cp=math.cos(math.radians(pit)); d=(cp*math.cos(math.radians(yaw)),cp*math.sin(math.radians(yaw)),-math.sin(math.radians(pit)))
        c=C[k]; c[0]+=1
        c[1]+=not b.clear(e,tuple(e[j]+d[j]*100 for j in range(3)))
        c[2]+=not b.clear(e,tuple(e[j]+d[j]*200 for j in range(3)))
t=sum(c[0] for c in C.values())
for k,c in sorted(C.items(),key=lambda x:-x[1][0]): print('  %-36s %4.1f%% of frames   wall within 100: %4.1f%%   200: %4.1f%%   (%.1f%% of all frames)'%(k,100*c[0]/t,100*c[1]/c[0],100*c[2]/c[0],100*c[1]/t))
