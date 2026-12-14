import sys, collections
def ad(a,b): return (a-b+180)%360-180
T=collections.defaultdict(collections.Counter)
for path in sys.argv[1:]:
    last={}; act=-1
    for l in open(path, errors='replace'):
        if l.startswith('ROLE '):
            act=int(l.split()[1])+41; continue
        if not l.startswith('POS '): continue
        p=l.split()
        if len(p)<22: continue
        f=int(p[1]); c=p[2]; sp=float(p[6]); op=int(p[7]); see=int(p[8]); fight=int(p[9]); yaw=float(p[14]); pit=float(p[15]); mv=int(p[17]); why=int(p[18])
        mode='pre-ACTION' if f<act or act<0 else 'fight' if fight else 'see' if see else 'op+plan' if op and mv else 'opening' if op else 'plan' if mv else 'flow%d'%why
        pr=last.get(c); last[c]=(f,yaw,pit,pr[3] if pr and pr[0]==f-1 else None,mode)
        if not pr or pr[0]!=f-1: continue
        t=ad(yaw,pr[1]); last[c]=(f,yaw,pit,t,mode)
        for m in (mode,'ALL'):
            a=abs(t); T[m]['n']+=1
            T[m]['t20+']+=a>=20; T[m]['t<3']+=a<3; T[m]['sum']+=a; T[m]['t0']+=a<0.5; T[m]['mid']+=3<=a<20
            T[m]['dp6+']+=abs(pit-pr[2])>=6
            T[m]['pdown']+=pit>=5; T[m]['pup']+=pit<=-10; T[m]['plevel']+=abs(pit)<1
            if pr[3] is not None and abs(t)>1 and abs(pr[3])>1:
                T[m]['both']+=1; T[m]['rev']+=t*pr[3]<0
            if pr[4]!=mode: T[m]['enter']+=1; T[m]['enter20']+=a>=20
N=T['ALL']['n']
print('mode      share  turn20+ (share of all 20+)  rev%  dpitch6+  down5+ up10+ level  | 20+ on mode change')
for m,c in sorted(T.items(), key=lambda x:-x[1]['n']):
    n=c['n']
    print('%-9s mean %4.1f still %2.0f%% 3-20: %2.0f%% | %4.0f%%  %4.0f%%  (%3.0f%%)  %4.0f%%  %4.0f%%   %4.0f%% %4.0f%% %4.0f%% | %d of %d'%(m,c['sum']/n,100*c['t0']/n,100*c['mid']/n,100*n/N,100*c['t20+']/n,100*c['t20+']/T['ALL']['t20+'],100*c['rev']/max(1,c['both']),100*c['dp6+']/n,100*c['pdown']/n,100*c['pup']/n,100*c['plevel']/n,c['enter20'],c['enter']))
