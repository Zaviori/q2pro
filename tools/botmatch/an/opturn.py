import sys, collections
S="/home/antti/q2pro-bots-scratch"
def ad(a,b): return (a-b+180)%360-180
runs=[]
for l in open(f"{S}/nav_trk/gangsta.openings"):
    if l.startswith('//'): continue
    p=l.split(); n=int(p[1]); v=list(map(int,p[2:2+6*n])); runs.append([v[i*6:i*6+6] for i in range(n)])
DT=collections.Counter(); N=0; sb=sh=0; stb=sth=0; cls=collections.Counter(); ex=[]
for path in sys.argv[1:]:
    opf={}; pos={}; src={}; act=-1; acts={}
    for l in open(path,errors='replace'):
        if l.startswith('ROLE '): act=int(l.split()[1])+41
        elif l.startswith('OPF '):
            p=l.split(); opf[(int(p[1]),p[2])]=(int(p[4]),int(p[6])); acts[int(p[1])]=act
        elif l.startswith('POS '):
            p=l.split()
            if len(p)>=22: pos[(int(p[1]),p[2])]=(float(p[14]),float(p[15]),int(p[8]),int(p[17]))
        elif l.startswith('LOOKSRC '):
            p=l.split(); src[(int(p[1]),p[2])]=p[4]
    for (f,c),(run,t) in opf.items():
        if run>=len(runs) or f<acts[f] or (f-1,c) not in opf or (f,c) not in pos or (f-1,c) not in pos: continue
        if src.get((f,c))!='1' or src.get((f-1,c))!='1': continue
        r0,t0=opf[(f-1,c)]
        if r0!=run: cls['piece change']+=1; continue
        dt=t-t0; DT[max(-3,min(4,dt))]+=1
        R=runs[run]
        if not(0<=t0+1<len(R) and 0<=t+1<len(R)): continue
        his=abs(ad(R[min(t+1,len(R)-1)][3]/10,R[min(t0+1,len(R)-1)][3]/10)); bot=abs(ad(pos[(f,c)][0],pos[(f-1,c)][0]))
        N+=1; sb+=bot; sh+=his; stb+=bot<0.5; sth+=his<0.5
        k='dt=1' if dt==1 else 'dt!=1'
        cls[k]+=1; cls[k+' bot']+=bot; cls[k+' his']+=his; cls[k+' botbig']+=bot>=20; cls[k+' hisbig']+=his>=20
        if dt==1 and bot>=20 and his<5 and len(ex)<12: ex.append((path[-8:-4],f,c,run,t,round(bot),round(his)))
print('piece frames, his view',N,'| clock step:',' '.join('%d:%.0f%%'%(k,100*v/sum(DT.values())) for k,v in sorted(DT.items())), '| piece changes',cls['piece change'])
print('mean turn bot %.1f his (as replayed) %.1f | still bot %.0f%% his %.0f%%'%(sb/N,sh/N,100*stb/N,100*sth/N))
for k in('dt=1','dt!=1'):
    n=cls[k]; print(' %s: %d frames, mean turn bot %.1f his %.1f, 20+ bot %.0f%% his %.0f%%'%(k,n,cls[k+' bot']/n,cls[k+' his']/n,100*cls[k+' botbig']/n,100*cls[k+' hisbig']/n))
print(ex)
