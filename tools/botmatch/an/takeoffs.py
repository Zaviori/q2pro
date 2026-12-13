# are the learned jumps' takeoff points where players really took off? (a node pair lumps every jump between two nodes into one average)
import sys,math,collections,glob,re
mv=[]; cv=set(); i=0
for l in open(sys.argv[1]):
    a=l.split()
    if len(a)>=13 and a[0] in '123' and not l.startswith('/'):
        if a[0]=='1':
            mv.append((i,int(a[3]),[float(x) for x in a[4:7]],[float(x) for x in a[7:10]],float(a[12])>0,len(a)>=37))
        i+=1
T=collections.defaultdict(list)
for l in open(sys.argv[2]):
    a=l.split()
    if len(a)>=5: T[a[0]].append((int(a[1]),float(a[2]),float(a[3]),float(a[4])))
G=collections.defaultdict(list)   # takeoffs: (x,y,z, landing x,y,z)
for tr in T.values():
    n=len(tr); i=1
    while i<n-3:
        if tr[i+1][0]-tr[i-1][0]==2 and abs(tr[i][3]-tr[i-1][3])<4 and tr[i+1][3]-tr[i][3]>12:
            # flight: until the height stops changing
            k=i+2
            while k<n-1 and tr[k][0]-tr[k-1][0]==1 and k-i<25 and abs(tr[k][3]-tr[k-1][3])>=3: k+=1
            if k<n and tr[k][0]-tr[k-1][0]==1 and k-i<25:
                G[(int(tr[i][1])//96,int(tr[i][2])//96)].append((tr[i][1],tr[i][2],tr[i][3],tr[k][1],tr[k][2],tr[k][3]))
            i=k
        i+=1
print('player jumps found in the demos:',sum(len(v) for v in G.values()))
fails={}
if len(sys.argv)>3:
    per=collections.defaultdict(lambda:[0,0])
    for p in sys.argv[3:]:
        for l in open(p,errors='replace'):
            m=re.match(r'MVEND \d+ c\d+ move (\d+) kind 1 z2 \S+ made (\d)',l)
            if m: per[int(m[1])][0]+=m[2]=='1'; per[int(m[1])][1]+=1
    fails=per
rows=[]
for idx,cnt,a,b,dbl,hascv in mv:
    near=[]
    for gx in(-1,0,1):
        for gy in(-1,0,1):
            for t in G.get((int(a[0])//96+gx,int(a[1])//96+gy),()):
                if math.hypot(t[0]-a[0],t[1]-a[1])<96 and abs(t[2]-a[2])<24 and math.hypot(t[3]-b[0],t[4]-b[1])<120 and abs(t[5]-b[2])<40: near.append(t)
    if len(near)<3: rows.append((idx,dbl,hascv,len(near),None,None,None)); continue
    da=sorted(math.hypot(t[0]-a[0],t[1]-a[1]) for t in near); db=sorted(math.hypot(t[3]-b[0],t[4]-b[1]) for t in near)
    rows.append((idx,dbl,hascv,len(near),da[len(da)//2],db[len(db)//2],sum(1 for x in da if x<28)/len(da)))
def rep(name,sel):
    v=[r for r in rows if sel(r)]
    if not v: return
    w=[r for r in v if r[4] is not None]
    q=lambda xs,p:sorted(xs)[int(len(xs)*p)] if xs else -1
    print('%-34s %4d jumps | fewer than 3 real jumps like it in the demos: %2.0f%% | real takeoffs from its takeoff point: median %3.0f (p75 %3.0f) | real landings from its landing: median %3.0f | real takeoffs within 28 of it: median %2.0f%%'%(name,len(v),100*(len(v)-len(w))/len(v),q([r[4] for r in w],.5),q([r[4] for r in w],.75),q([r[5] for r in w],.5),100*q([r[6] for r in w],.5)))
rep('with a common run-up',lambda r:r[2])
rep('with none, single',lambda r:not r[2] and not r[1])
rep('with none, double',lambda r:not r[2] and r[1])
if fails:
    rep('tried 3+ times, never made',lambda r:fails[r[0]][1]>=3 and fails[r[0]][0]==0)
    rep('tried 3+ times, made under half',lambda r:fails[r[0]][1]>=3 and 0<fails[r[0]][0]<fails[r[0]][1]/2)
    rep('tried 3+ times, made 80%+',lambda r:fails[r[0]][1]>=3 and fails[r[0]][0]>=0.8*fails[r[0]][1])
