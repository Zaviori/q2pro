import sys, collections
def ad(a,b): return (a-b+180)%360-180
C=collections.defaultdict(collections.Counter)
for path in sys.argv[1:]:
    pos={}; src={}; act=-1; acts={}
    for l in open(path,errors='replace'):
        if l.startswith('ROLE '): act=int(l.split()[1])+41
        elif l.startswith('POS '):
            p=l.split()
            if len(p)>=22: pos[(int(p[1]),p[2])]=(float(p[14]),float(p[15]),int(p[7]),int(p[8]),int(p[17]),int(p[9])); acts[int(p[1])]=act
        elif l.startswith('LOOKSRC '):
            p=l.split(); src[(int(p[1]),p[2])]=(p[4],float(p[-2]),float(p[8]))
    for (f,c),v in pos.items():
        if f<acts[f] or acts[f]<0 or (f-1,c) not in pos: continue
        a=pos[(f-1,c)]; s1=src.get((f,c)); s0=src.get((f-1,c))
        if s1 is None and s0 is None: continue
        k=('src %s'%s1[0] if s0 and s1 and s0[0]==s1[0] else 'into piece' if s0 is None else 'out of piece' if s1 is None else 'src %s>%s'%(s0[0],s1[0]))
        t=abs(ad(v[0],a[0])); x=C[k]; x['n']+=1; x['sum']+=t; x['still']+=t<0.5; x['big']+=t>=20; x['mid']+=3<=t<20
        if s0 and s1 and s0[0]==s1[0]:
            w=abs(ad(s1[1],s0[1])); x['wsum']+=w; x['wbig']+=w>=20
            h=abs(ad(s1[2],s0[2])); x['hsum']+=h; x['hbig']+=h>=20; x['hstill']+=h<0.5
N=sum(x['n'] for x in C.values())
for k,x in sorted(C.items(),key=lambda z:-z[1]['n']):
    n=x['n']; print('%-12s %4.1f%%  sent: mean %4.1f still %2.0f%% 3-20 %2.0f%% 20+ %2.0f%% | asked: mean %4.1f 20+ %2.0f%% | his frames: mean %4.1f still %2.0f%% 20+ %2.0f%%'%(k,100*n/N,x['sum']/n,100*x['still']/n,100*x['mid']/n,100*x['big']/n,x['wsum']/n,100*x['wbig']/n,x['hsum']/n,100*x['hstill']/n,100*x['hbig']/n))
