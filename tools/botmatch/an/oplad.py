import sys,re,math,collections,lad
R=[]
for l in open('/home/antti/q2pro-bots-scratch/nav/gangsta.openings'):
    if l[0]!='w': continue
    t=l.split('e')[0].split(); k=int(t[1]); v=list(map(int,t[2:2+6*k])); R.append([v[i*6:i*6+6] for i in range(k)])
W={}
for n,f in enumerate(R):
    k=1
    while k<len(f):
        if f[k][5]&1: k+=1; continue
        e=k
        while e<len(f) and not f[e][5]&1: e+=1
        on=[j for j in range(k,e) if lad.near(f[j][:3],4)>=0]
        if e<len(f) and len(on)>=4 and f[on[-1]][2]-f[on[0]][2]>40: W[n]=(on[0],e,f[e][2],f[on[0]][:3]); break
        k=e
tot=collections.Counter(); times=[]; rec=[]; why=collections.Counter(); fails=[]
for p in sys.argv[1:]:
    pos={}; start={}; end={}
    for l in open(p,errors='replace'):
        if l.startswith('POS '):
            a=l.split(); pos[(int(a[1]),a[2])]=tuple(map(float,a[3:6]))
        elif l.startswith('OPF '):
            m=re.match(r'OPF (\d+) (c\d+) run (\d+) t (\d+)',l)
            if m:
                r=int(m[3])
                if r in W and int(m[4])>=W[r][0]-4 and int(m[4])<=W[r][1]: start.setdefault((m[2],r,int(m[1])//150),(int(m[1]),int(m[4])))
        elif l.startswith('OPEND '):
            m=re.match(r'OPEND (\d+) (c\d+) run (\d+) t (\d+) of \d+ why (\S+)',l)
            if m: end.setdefault((m[2],int(m[3])),[]).append((int(m[1]),m[5]))
    seen={}
    for (c,r,_),(f,t) in sorted(start.items(),key=lambda x:x[1]):
        if seen.get((c,r),-999)>f-300: continue
        seen[(c,r)]=f; up=None; dead=False
        for g in range(f,f+100):
            q=pos.get((g,c))
            if q is None: dead=True; break
            if q[2]>=W[r][2]-10: up=g-f; break
        e=[x for x in end.get((c,r),[]) if f<=x[0]<f+100]; w=e[0][1] if e and (up is None or e[0][0]<f+up) else ''
        tot['n']+=1; tot['up']+=up is not None; tot['up3s']+=up is not None and up<=30; tot['dead']+=dead and up is None
        if up is not None: times.append(up/10); rec.append((W[r][1]-t)/10)
        else: why[w]+=1; fails.append((p[-9:],c,f,r,w,W[r][3],W[r][2],dead))
print(len(W),'openings with ladders |',dict(tot),'| mean up %.1f s, players %.1f s'%(sum(times)/max(1,len(times)),sum(rec)/max(1,len(rec))),'| not up, let go for',dict(why))
if len(sys.argv)<4: print(*fails[:14],sep='\n')
