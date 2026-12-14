import sys, math, collections, json, os, random
sys.path.insert(0, "/home/antti/q2pro-demo-nav/tools/botmatch")
S="/home/antti/q2pro-bots-scratch"
def ad(a,b): return (a-b+180)%360-180
# players' histograms (cached)
if not os.path.exists('phist.json'):
    from score import load, features
    pf,_=features(load(f"{S}/players.txt"))
    json.dump({'turn':{str(k):v for k,v in pf['turn'].items()},'fight':{str(k):v for k,v in pf['fight turn'].items()}},open('phist.json','w'))
PH=json.load(open('phist.json'))
PT=[PH['turn'].get(str(i),0) for i in range(31)]; PF=[PH['fight'].get(str(i),0) for i in range(31)]
def norm(h):
    t=sum(h); return [x/t for x in h]
PT=norm(PT); PF=norm(PF)
# bot sequences
SEQ=[]   # per bot: list of (frame, hand or None, final_yaw, fight)
for path in sys.argv[1:]:
    pos=collections.defaultdict(dict); hand=collections.defaultdict(dict); act=-1; acts={}
    for l in open(path,errors='replace'):
        if l.startswith('ROLE '): act=int(l.split()[1])+41
        elif l.startswith('POS '):
            p=l.split()
            if len(p)>=22: pos[p[2]][int(p[1])]=(float(p[14]),int(p[10])); acts[int(p[1])]=act
        elif l.startswith('HAND '):
            p=l.split()
            if len(p)>=17: hand[p[2]][int(p[1])]=(float(p[4]),float(p[7]),int(p[10]),float(p[11]),int(p[14]),int(p[16]),float(p[18]))
    for c,P in pos.items():
        fs=sorted(P); att=[f for f in fs if P[f][1]]
        import bisect
        seq=[]
        for f in fs:
            i=bisect.bisect_left(att,f-10); fight=i<len(att) and att[i]<=f+10
            seq.append((f,hand[c].get(f),P[f][0],fight,acts[f]>=0 and f>=acts[f]))
        SEQ.append(seq)
def axis(d,dw,pdw,rate,g,a0,a1,ffmax,fin,own,tail):
    ff = dw if own else (dw if abs(dw)<=ffmax and dw*pdw>=0 else 0)
    r=d-ff; ar=abs(r)
    if ar<fin: s=ar if tail>=1 else max(ar*tail,min(ar,0.4))
    else:
        same=abs(rate) if r*rate>0 else 0
        s=min(g*ar,same+a0+a1*ar); s=max(s,min(ar,1))
    return ff+(s if r>0 else -s)
def sim(par, actual=False):
    g0,a0,a1,ffmax,fin,hold,seek,tail=par
    HT=[0]*31; HF=[0]*31
    for seq in SEQ:
        yaw=None; rate=0; pf=None; pw=None; pdw=0
        for f,h,fy,fight,counted in seq:
            if pf is None or f!=pf+1: yaw=fy; rate=0; pw=None; pdw=0; pf=f; continue
            if h is None or actual: ny=fy; pw=None; pdw=0
            else:
                want,was,own,ody,see,hd,k=h
                if hd: ny=yaw
                else:
                    kk=k*(seek if see else 1); g=min(1,max(0.05,g0*kk))
                    dw=ody if own else (ad(want,pw) if pw is not None else 0)
                    d=ad(want,yaw)
                    if not own and abs(rate)<0.3 and abs(d)<hold*(0.33 if see else 1): ny=yaw; pdw=0
                    else:
                        t=axis(d,dw,pdw,rate,g,a0*kk,a1*kk,ffmax,fin,own,tail); pdw=dw if (own or (abs(dw)<=ffmax)) else dw
                        ny=yaw+t
                pw=want
            t=abs(ad(ny,yaw)); rate=ad(ny,yaw); yaw=ny; pf=f
            if counted:
                b=min(int(t//3),30); HT[b]+=1
                if fight: HF[b]+=1
    HT=norm(HT); HF=norm(HF)
    return sum(min(a,b) for a,b in zip(HT,PT)), sum(min(a,b) for a,b in zip(HF,PF)), HT
base=tuple(map(float,os.environ.get("BASE","0.6,3,0.25,12,4,3,1.3,1").split(",")))
print('as sent  : turn %.3f fight %.3f'%sim(base,True)[:2])
o=sim(base); print('model at defaults: turn %.3f fight %.3f'%o[:2])
print('players  :',' '.join('%.0f'%(100*x) for x in PT[:12])); print('model    :',' '.join('%.0f'%(100*x) for x in o[2][:12]))
rng=random.Random(2); best=(o[0]+o[1],base)
names='gain a0 a1 ff fin hold see tail'.split()
for it in range(int(os.environ.get('N','250'))):
    b=best[1]
    par=tuple(max(lo,min(hi,v*math.exp(rng.gauss(0,0.35)) if v>0 else rng.uniform(lo,hi))) if rng.random()<0.4 else v for v,(lo,hi) in zip(b,[(0.15,1),(0,6),(0,0.5),(0,40),(0.3,10),(0,8),(0.7,2.5),(0.2,1)]))
    if par==b: continue
    o=sim(par); sc=o[0]+o[1]
    if sc>best[0]: best=(sc,par); print('it',it,'turn %.3f fight %.3f'%o[:2],' '.join('%s %.2f'%(n,v) for n,v in zip(names,par)),flush=True)
o=sim(best[1]); print('best     :',' '.join('%.0f'%(100*x) for x in o[2][:12]))
