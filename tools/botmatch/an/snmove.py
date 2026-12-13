import sys,math,collections
# snmove.py players.txt | W ev...: a weapon's carriers - how fast they move, how often they fire
def rep(lab,sp,shots,cr,n):
    sp.sort(); print('%-7s frames %6d  speed median %3.0f  still(<40) %2.0f%%  walking(40-150) %2.0f%%  running(150-330) %2.0f%%  faster %2.0f%% | crouched %2.0f%% | shots a minute %.1f'%(lab,n,sp[len(sp)//2],100*sum(x<40 for x in sp)/len(sp),100*sum(40<=x<150 for x in sp)/len(sp),100*sum(150<=x<330 for x in sp)/len(sp),100*sum(x>=330 for x in sp)/len(sp),100*cr/n,shots/(n/600)))
if sys.argv[1].endswith('.txt'):
    W=6; T=collections.defaultdict(dict)
    for l in open(sys.argv[1]):
        a=l.split()
        if int(a[8])==W: T[int(a[0])][int(a[1])]=(float(a[2]),float(a[3]),int(a[7]),int(a[9]))
    sp=[];sh=cr=n=0
    for tr in T.values():
        last=-9
        for k,s in tr.items():
            n+=1; cr+=s[2]<10
            if s[3] and k-last>=8: sh+=1
            if s[3]: last=k
            if k-1 in tr: sp.append(10*math.hypot(s[0]-tr[k-1][0],s[1]-tr[k-1][1]))
    rep('players',sp,sh,cr,n)
else:
    sys.path.insert(0,'an'); from evlib import load
    W=int(sys.argv[1]); sp=[];sh=cr=n=0
    for p in sys.argv[2:]:
        F,P=load(p); T=collections.defaultdict(dict)
        for f,vs in F.items():
            for v,a in vs.items():
                if a['w']==W and a['fr']<173: T[v][f]=a
        for tr in T.values():
            last=-9
            for k in sorted(tr):
                s=tr[k]; n+=1; cr+=s['top']<20
                if s['sh'] and k-last>=8: sh+=1
                if s['sh']: last=k
                if k-1 in tr: sp.append(10*math.hypot(s['o'][0]-tr[k-1]['o'][0],s['o'][1]-tr[k-1]['o'][1]))
    if n: rep('bots',sp,sh,cr,n)
