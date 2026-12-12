import sys,math; from evlib import *; from multiprocessing import Pool
def ad(a,b): return (a-b+180)%360-180
def run(p):
    b=Bsp('gangsta.bsp'); F,P=load(p); fs=sorted(F); T=0; ev=[]; spins=[]
    last={}; c={}
    def vis(f,v,s):
        k=(f,v,s)
        if k not in c: c[k]=sees(b,F[f][v],F[f][s])
        return c[k]
    hum={v for f in fs[::50] for v,a in F[f].items() if a['hum']}
    for f in fs:
        for v,a in F[f].items():
            if a['fr']>=173 or a['top']<0: continue
            T+=1
            # spin: same way 300+ in 2 s
            if last.get((v,'spin'),-99)<f-20:
                s=0;m=0;px=a
                for k in range(1,21):
                    x=F.get(f+k,{}).get(v)
                    if not x or x['fr']>=173: break
                    d=ad(x['y'],px['y']); px=x
                    s=s+d if abs(d)<175 else s; m=max(m,abs(s))
                if m>=300: spins.append((f,v)); last[(v,'spin')]=f
            # faced him in sight, then back to him within 1.5 s, he still in sight
            if f%2: continue
            for s,e in F[f].items():
                if e['team']==a['team'] or e['fr']>=173 or math.dist(a['o'],e['o'])>2500: continue
                if abs(off(a,e))>35 or last.get((v,s),-99)>f-30 or not vis(f,v,s): continue
                last[(v,s)]=f; r=0
                for k in range(3,31):
                    x=F.get(f+k,{}).get(v); y=F.get(f+k,{}).get(s)
                    if not x or not y or x['fr']>=173 or y['fr']>=173: break
                    if abs(off(x,y))>110 and not any(q['team']!=a['team'] and q['fr']<173 and z!=s and abs(off(x,q))<60 and vis(f+k,v,z) for z,q in F[f+k].items()):
                        r=2 if vis(f+k,v,s) else 1
                        if r==2: break
                ev.append((f,v,s,r,math.dist(a['o'],e['o']),a['w'],v in hum))
    return p,T,ev,spins,hum
if __name__=='__main__':
    with Pool(6) as po: L=po.map(run,sys.argv[1:])
    for lab,w in(('bots',False),('people',True)):
        E=[(p,)+e for p,T,ev,sp,h in L for e in ev if e[6]==w]; 
        if E: print(lab,'sightings',len(E),'| back to him in 3 s, in sight %.1f%%, out of sight %.1f%%'%(100*sum(e[4]==2 for e in E)/len(E),100*sum(e[4]==1 for e in E)/len(E)), '| by dist:',' '.join('%d-%d: %.0f%% of %d'%(lo,hi,100*sum(e[4]==2 for e in E if lo<=e[5]<hi)/max(1,sum(lo<=e[5]<hi for e in E)),sum(lo<=e[5]<hi for e in E)) for lo,hi in((0,400),(400,800),(800,1300),(1300,2500))))
    if len(L)>1: 
        t=sum(T for p,T,*_ in L); print('spins per min alive %.2f'%(sum(len(sp) for *_,sp,h in L)/(t/600)))
    else:
        p,T,ev,sp,h=L[0]; print(T,'bot frames; spins',len(sp),'per min %.2f'%(len(sp)/(T/600)), sp[:40]); print('backs',[e[:3]+(int(e[4]),e[5]) for e in ev if e[3]==2 and not e[6]])
