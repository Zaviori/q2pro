import sys; from evlib import *
b=Bsp('gangsta.bsp')
# A: shooter S fires at victim V (aim within 4 deg, LOS), V survives, sight then lost >=0.5 s and regained within 8 s: how far is V from where it was at the shot?
# B: shot at (same), V's back (>90 off): facing within 45 after 0.5/1/2 s
def run(p,shooters='hum'):
    F,P=load(p); fs=sorted(F); names={k for f in fs for k in F[f]}
    A=[];B=[];moves=[]
    for s in names:
        hs=any(s in F[f] and F[f][s]['hum'] for f in fs[::20])
        if (shooters=='hum')!=hs: continue
        last={}
        for i,f in enumerate(fs):
            a=F[f].get(s)
            if not a or not a['sh'] or a['fr']>=173: continue
            for v,x in F[f].items():
                if x['team']==a['team'] or x['fr']>=173 or x['top']<0: continue
                if abs(off(a,x))>max(3,math.degrees(math.atan2(24,math.dist(a['o'],x['o'])))) or not sees(b,a,x): continue
                if f-last.get(v,-99)<15: continue
                last[v]=f
                def at(d):
                    g=F.get(f+d,{}); y=g.get(v); z=g.get(s)
                    return (y,z) if y and z and y['fr']<173 and z['fr']<173 and y['top']>=0 else None
                if not at(10): continue
                # B
                if abs(off(x,a))>90:
                    B.append((math.dist(a['o'],x['o']),[abs(off(*at(d))) if at(d) else None for d in (3,5,10,20)]))
                # movement after being shot at, whatever the sight
                moves.append((x['w'],[math.dist(at(d)[0]['o'],x['o']) if at(d) else None for d in (10,20,30)]))
                lost=None
                for d in range(1,90):
                    q=at(d)
                    if not q: break
                    vis=sees(b,q[1],q[0])
                    if not vis and lost is None: lost=d
                    if vis and lost is not None:
                        if d-lost>=5: A.append((d-lost,math.dist(q[0]['o'],x['o']),abs(off(q[0],q[1])),q[0]['top']<20,a['w'])); break
                        lost=None
    return A,B,moves

import os
def one(a): return run(*a)
if __name__=="__main__":
    from multiprocessing import Pool
    A=[];B=[];M=[]
    mode=sys.argv[1]
    with Pool(5) as po:
        for a,bb,m in po.imap_unordered(one,[(p,mode) for p in sys.argv[2:]]): A+=a;B+=bb;M+=m
    if os.environ.get('W'): A=[x for x in A if x[4]==int(os.environ['W'])]
    q=lambda l,p:sorted(l)[int(p*(len(l)-1))] if l else -1
    print('re-peeks',len(A),'moved median %.0f'%q([x[1] for x in A],.5),'under 32: %.0f%%'%(100*sum(x[1]<32 for x in A)/max(1,len(A))),'under 96: %.0f%%'%(100*sum(x[1]<96 for x in A)/max(1,len(A))),'crouched %.0f%%'%(100*sum(x[3] for x in A)/max(1,len(A))),'facing away>60 at the re-peek %.0f%%'%(100*sum(x[2]>60 for x in A)/max(1,len(A))))
    for i,s in enumerate((1,2,3)):
        l=[m[1][i] for m in M if m[1][i] is not None]; print(' moved %ds after shot at: n %d median %.0f, <32: %.0f%%'%(s,len(l),q(l,.5),100*sum(x<32 for x in l)/max(1,len(l))))
    for lo,hi in ((0,600),(600,3000)):
        X=[x for x in B if lo<=x[0]<hi]
        print(' shot at in the back, %d-%d: %d;'%(lo,hi,len(X)),' '.join('facing(<45) after %.1fs %.0f%%'%(t,100*sum(y[1][i]<45 for y in X if y[1][i] is not None)/max(1,sum(y[1][i] is not None for y in X))) for i,t in enumerate((.3,.5,1,2))))
