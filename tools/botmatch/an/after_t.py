import sys; from evlib import *; from multiprocessing import Pool
import os
def run(p):
    b=Bsp('gangsta.bsp'); F,P=load(p); fs=sorted(F); names={k for f in fs for k in F[f]}; R=[]
    for s in names:
        if not os.environ.get('ALL') and not any(s in F[f] and F[f][s]['hum'] for f in fs[::20]): continue
        last={}
        for f in fs:
            a=F[f].get(s)
            if not a or not a['sh'] or a['fr']>=173: continue
            for v,x in F[f].items():
                if x['team']==a['team'] or x['fr']>=173 or x['top']<0 or f-last.get(v,-99)<15: continue
                if abs(off(a,x))>max(3,math.degrees(math.atan2(24,math.dist(a['o'],x['o'])))) or not sees(b,a,x): continue
                last[v]=f; T=[]
                for d in range(0,11):
                    g=F.get(f+d,{}); y=g.get(v); z=g.get(s)
                    if not y or not z or y['fr']>=173 or y['top']<0: break
                    T.append((y,sees(b,y,z) if z['fr']<173 else False))
                if len(T)<11: continue
                lost=next((i for i in range(11) if not T[i][1]),99)
                R.append(dict(vt=x['team'],g='sniper' if a['w']==6 else 'other',vw=x['w'],lost=lost,mv=math.dist(T[10][0]['o'],x['o']),cr=sum(t[0]['top']<20 for t in T)/11,fire=sum(t[0]['sh'] for t in T),off0=abs(off(x,a)),d=math.dist(a['o'],x['o'])))
    return R
if __name__=="__main__":
    with Pool(5) as po: R=[r for l in po.map(run,sys.argv[1:]) for r in l]
    def show(n,X):
        if X: 
            m=sorted(x['mv'] for x in X); print('  %-34s n %4d moved in 1 s: median %3.0f, <32 %3.0f%%  crouched %.0f%%  fires back %.0f%%'%(n,len(X),m[len(m)//2],100*sum(x<32 for x in m)/len(m),100*sum(x['cr'] for x in X)/len(X),100*sum(x['fire']>0 for x in X)/len(X)))
    import re
    T=os.environ['VT']; R=[r for r in R if T in r['vt']]
    show('all',R)
    for g in('sniper','other'):
        show(g+', shooter gone within 0.5 s',[r for r in R if r['g']==g and r['lost']<=5]); show(g+', shooter stays in sight',[r for r in R if r['g']==g and r['lost']>5])
    show('victim not firing back',[r for r in R if not r['fire']]); show('victim firing back',[r for r in R if r['fire']])
    show('victim has M4/MP5',[r for r in R if r['vw'] in (2,3)]);
