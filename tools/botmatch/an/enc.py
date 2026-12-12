import sys; from evlib import *
F,P=load(sys.argv[1]); b=Bsp('gangsta.bsp'); lo,hi=int(sys.argv[2]),int(sys.argv[3]); H='grayslowfowl'; who=sys.argv[4] if len(sys.argv)>4 else None
pr=defaultdict(list)
for f,t in P: 
    if t not in pr[f]: pr[f].append(t)
prev={}
for f in range(lo,hi):
    for t in pr.get(f,[]): print('   ---',f,t[:110])
    h=F[f].get(H)
    if not h: continue
    out=[]
    for n,a in F[f].items():
        if a['team']!='b' or (who and who not in n): prev[n]=a; continue
        q=prev.get(n); sp=math.dist(a['o'][:2],q['o'][:2])*10 if q else 0; prev[n]=a
        v=sees(b,a,h)
        out.append("%s d%4d %s off%4d v%3d %s%s w%d hoff%4d"%(n[-6:],math.dist(a['o'],h['o']),'SEE' if v else ' . ',off(a,h),sp,'C' if a['top']<20 else '-','*' if a['sh'] else ' ',a['w'],off(h,a)))
    print(f,'H%s v%3d'%('*' if h['sh'] else ' ',math.dist(h['o'][:2],prev['_h']['o'][:2])*10 if '_h' in prev else 0),' || '.join(out)); prev['_h']=h
