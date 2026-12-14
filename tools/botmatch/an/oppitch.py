import sys, collections
S="/home/antti/q2pro-bots-scratch"
runs=[]
for l in open(f"{S}/nav_trk/gangsta.openings"):
    if l.startswith('//'): continue
    p=l.split(); n=int(p[1]); v=list(map(int,p[2:2+6*n])); runs.append([v[i*6:i*6+6] for i in range(n)])
print(len(runs),'runs; run 311 frame 0',runs[311][0])
D=collections.Counter(); DY=collections.Counter(); N=0; srcs=collections.Counter()
for path in sys.argv[1:]:
    opf={}; pos={}
    for l in open(path,errors='replace'):
        if l.startswith('OPF '):
            p=l.split(); opf[(int(p[1]),p[2])]=(int(p[4]),int(p[6]),int(p[8]))
        elif l.startswith('POS '):
            p=l.split()
            if len(p)>=22: pos[(int(p[1]),p[2])]=(float(p[14]),float(p[15]),int(p[8]),int(p[17]))
    for k,(run,t,off) in opf.items():
        if k not in pos or run>=len(runs) or t>=len(runs[run]) or t<41: continue
        y,pt,see,mv=pos[k]; f=runs[run][t]
        if see: continue
        dp=pt-f[4]/10; dy=(y-f[3]/10+180)%360-180
        N+=1; D[max(-6,min(6,round(dp/5)))]+=1; DY[min(6,int(abs(dy)//10))]+=1
print('opening frames (no man in sight, after ACTION)',N)
print('pitch sent - his, 5-degree bins:',' '.join('%d:%.0f%%'%(k*5,100*D[k]/N) for k in sorted(D)))
print('yaw off his, 10-degree bins:',' '.join('%d:%.0f%%'%(k*10,100*DY[k]/N) for k in sorted(DY)))
