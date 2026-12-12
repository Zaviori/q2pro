import sys,os; from evlib import *; from multiprocessing import Pool
# sightings of an enemy by a man with an M4/MP5: what he does, by the enemy's gun and the distance
def run(p):
    b=Bsp('gangsta.bsp'); F,P=load(p); fs=sorted(F); R=[]; seen={}; cache={}
    def vis(f,v,s):
        g=F.get(f,{}); a=g.get(v); e=g.get(s)
        if not a or not e or a['fr']>=173 or e['fr']>=173: return None
        k=(f,v,s)
        if k not in cache: cache[k]=sees(b,a,e)
        return cache[k]
    for f in fs[::2]:
        for v,a in F[f].items():
            if a['w'] not in (2,3) or a['fr']>=173 or a['top']<0: continue
            for s,e in F[f].items():
                if e['team']==a['team'] or e['fr']>=173 or not e['w']: 
                    if not (e['team']!=a['team'] and e['fr']<173): continue
                if f-seen.get((v,s),-999)<20:
                    if vis(f,v,s): seen[(v,s)]=f
                    continue
                if abs(off(a,e))>50 or not vis(f,v,s): continue
                seen[(v,s)]=f
                d0=math.dist(a['o'],e['o']); fire=0; firef=None; los=0; cr=0; n=0; lost=None; bad=False
                for k in range(1,31):
                    x=F.get(f+k,{}).get(v); y=F.get(f+k,{}).get(s)
                    if not x or not y or x['fr']>=173 or y['fr']>=173: break
                    n+=1
                    if k<=20 and x['sh'] and abs(off(x,y))<max(4,math.degrees(math.atan2(40,math.dist(x['o'],y['o'])))): fire+=1; firef=firef or k
                    if k<=20:
                        cr+=x['top']<20
                        if vis(f+k,v,s): los+=1
                        elif lost is None: lost=k
                if n<20: bad=n
                z=F.get(f+30,{}); dd=None
                if v in z and s in z: dd=math.dist(z[v]['o'],z[s]['o'])-d0
                tgt=any(m!=v and q['team']==a['team'] and q['fr']<173 and math.dist(q['o'],e['o'])<500 for m,q in F[f].items())
                R.append(dict(hum=a['hum'],w=e['w'],d=d0,fire=fire,los=los/20,cr=cr/max(1,min(n,20)),lost=lost,dd=dd,n=n,mate=tgt,mv=math.dist(a['o'],z[v]['o']) if v in z else None))
    return R
if __name__=="__main__":
    with Pool(5) as po: R=[r for l in po.map(run,sys.argv[1:]) for r in l]
    h=os.environ.get('H'); R=[r for r in R if h is None or r['hum']==(h=='1')]
    def show(t,X):
        if len(X)<5: return
        dd=sorted(r['dd'] for r in X if r['dd'] is not None); q=lambda p:dd[int(p*(len(dd)-1))] if dd else 0
        Y=[r for r in X if r['n']>=20]; mv=sorted(r['mv'] for r in X if r['mv'] is not None)
        print('  %-28s n %4d  fires in 2 s %3.0f%% (frames %4.1f)  in his sight of the 2 s %3.0f%%  crouched %3.0f%%  moved 3 s %3.0f  dist change 3 s: median %4.0f, p25 %4.0f  dead in 3 s %2.0f%%'%(t,len(X),100*sum(r['fire']>0 for r in X)/len(X),sum(r['fire'] for r in X)/len(X),100*sum(r['los'] for r in Y)/max(1,len(Y)),100*sum(r['cr'] for r in X)/len(X),mv[len(mv)//2] if mv else 0,q(.5),q(.25),100*sum(r['n']<30 for r in X)/len(X)))
    for g,c in(('sniper',lambda r:r['w']==6),('other gun',lambda r:r['w']!=6)):
        for lo,hi in((0,400),(400,700),(700,1000),(1000,1400),(1400,4000)):
            X=[r for r in R if c(r) and lo<=r['d']<hi]; show('%s %d-%d'%(g,lo,hi),X)
    X=[r for r in R if r['w']==6 and r['d']>=800]
    show('sniper 800+, a mate by him',[r for r in X if r['mate']]); show('sniper 800+, no mate by him',[r for r in X if not r['mate']])
