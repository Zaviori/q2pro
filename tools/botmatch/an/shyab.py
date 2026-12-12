import sys,os,vshy; from multiprocessing import Pool
G='../games/'; P=sys.argv[1]
J=[(G+f,f[-4]) for f in sorted(os.listdir(G)) if f.startswith(P) and f.endswith('.ev')]
with Pool(4) as po: L=po.map(vshy.run,[j[0] for j in J])
for on in (1,0):
    R=[r for (f,t),l in zip(J,L) for r in l if 'cop' in r['vt'] and (t=='o')==bool(on)]
    print('RULE','ON' if on else 'OFF')
    for lab,c in (('sniper 800+',lambda r:r['w']==6 and r['d']>=800),('sniper <800',lambda r:r['w']==6 and r['d']<800),('other gun 800+',lambda r:r['w']!=6 and r['d']>=800)):
        X=[r for r in R if c(r)]
        if not X: continue
        dd=sorted(r['dd'] for r in X if r['dd'] is not None); Y=[r for r in X if r['n']>=20]; mv=sorted(r['mv'] for r in X if r['mv'] is not None)
        print('  %-15s n %3d fires in 2 s %3.0f%% frames %.1f | in his sight %3.0f%% | crouched %3.0f%% | moved in 3 s %3.0f | 3 s later nearer by %4.0f (p75 %4.0f) | dead in 3 s %3.0f%%'%(lab,len(X),100*sum(r['fire']>0 for r in X)/len(X),sum(r['fire'] for r in X)/len(X),100*sum(r['los'] for r in Y)/max(1,len(Y)),100*sum(r['cr'] for r in X)/len(X),mv[len(mv)//2] if mv else 0,-dd[len(dd)//2] if dd else 0,-dd[len(dd)//4] if dd else 0,100*sum(r['n']<30 for r in X)/len(X)))

    # every sniper kill on team 1: how far
    from evlib import load; import math
    K=[]
    for f,t in J:
        if (t=='o')!=bool(on): continue
        F,Pr=load(f)
        for fr,x in Pr:
            if any(w in x for w in ('sniper bullet','sniped','picked off')):
                g=F.get(fr-2,{}); a=[(k,v) for k,v in g.items() if k and x.startswith(k)]; b=[(k,v) for k,v in g.items() if k and x.rstrip().endswith(k)]
                if a and b and 'cop' in a[0][1]['team']: K.append(math.dist(a[0][1]['o'],b[0][1]['o']))
    print('  killed by snipers: %d, past 800: %d'%(len(K),sum(k>800 for k in K)))
