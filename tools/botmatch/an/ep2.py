import sys, math, collections
sys.path.insert(0, "/home/antti/q2pro-demo-nav/tools/botmatch")
from score import load
S = "/home/antti/q2pro-bots-scratch"
def ad(a,b): return (a-b+180)%360-180
def eps(trails):
    E=collections.defaultdict(list); n=collections.Counter()
    for fr in trails.values():
        fr.sort(); cur=None; shots=[f[0] for f in fr if f[8]]; si=0
        for i in range(1,len(fr)):
            a,b=fr[i-1],fr[i]
            if b[0]!=a[0]+1: cur=None; continue
            k=b[0]
            while si<len(shots) and shots[si]<k-10: si+=1
            ctx='fight' if si<len(shots) and abs(shots[si]-k)<=10 else 'calm'
            n[ctx]+=1; t=ad(b[5],a[5])
            if abs(t)<1.5:
                if cur: E[cur[3]].append(cur); cur=None
                continue
            if cur and cur[0]*t>0: cur=[cur[0]+t,cur[1]+1,max(cur[2],abs(t)),cur[3],cur[4]+[abs(t)]]
            else:
                if cur: E[cur[3]].append(cur)
                cur=[t,1,abs(t),ctx,[abs(t)]]
    return E,n
def show(tag,E,n):
    for ctx in('calm','fight'):
        mins=n[ctx]/600
        print(tag,ctx,'frames',n[ctx],'episodes/min %.1f'%(len(E[ctx])/mins))
        for lo,hi in((5,10),(10,20),(20,45),(45,90),(90,180)):
            X=[e for e in E[ctx] if lo<=abs(e[0])<hi]
            if not X: continue
            d=sorted(e[1] for e in X); r=sorted(e[2]/abs(e[0]) for e in X); f1=sorted(e[4][0]/abs(e[0]) for e in X)
            q=lambda v,p:v[int(len(v)*p)]
            print('  %3d-%3d: %5.1f/min  frames med %d  peak/total p25 %.2f med %.2f p75 %.2f  first/total med %.2f  1-frame %.0f%%'%(lo,hi,len(X)/mins,q(d,.5),q(r,.25),q(r,.5),q(r,.75),q(f1,.5),100*sum(x==1 for x in d)/len(d)))
P=load(f"{S}/players.txt"); show('players',*eps(P))
B={}
for i,p in enumerate(sys.argv[1:]): B.update(load(p,f"{i}:"))
show('bots',*eps(B))
