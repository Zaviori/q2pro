# one real player's track through each learned jump: the 1.6 s to his landing, the track nearest the others' (<map>.tracks)
import sys,math,collections
mv=[]
for l in open(sys.argv[1]):
    a=l.split()
    if len(a)>=13 and a[0] in '123' and not l.startswith('/'): mv.append(a)
N=17
G=collections.defaultdict(list)
for i,m in enumerate(mv):
    if m[0]=='1': G[(int(float(m[7]))//64,int(float(m[8]))//64)].append(i)
AB={i:([float(x) for x in m[4:7]],[float(x) for x in m[7:10]]) for i,m in enumerate(mv) if m[0]=='1'}
R=collections.defaultdict(list)
T=collections.defaultdict(list)
for l in open(sys.argv[2]):
    a=l.split()
    if len(a)>=7: T[a[0]].append((int(a[1]),float(a[2]),float(a[3]),float(a[4]),float(a[6]),float(a[5])))
for tr in T.values():
    n=len(tr); i=N-1; skip={}
    while i<n:
        f,x,y,z=tr[i][:4]
        if tr[i-N+1][0]==f-N+1:
            for gx in(-1,0,1):
                for gy in(-1,0,1):
                    for j in G.get((int(x)//64+gx,int(y)//64+gy),()):
                        A,B=AB[j]
                        if skip.get(j,-99)>i-10 or len(R[j])>=40: continue
                        if abs(x-B[0])<36 and abs(y-B[1])<36 and abs(z-B[2])<12:
                            seg=tr[i-N+1:i+1]
                            # by the takeoff, then to the landing: its last pass by the takeoff within the second before
                            k=[t for t in range(N-11,N-1) if math.hypot(seg[t][1]-A[0],seg[t][2]-A[1])<40 and abs(seg[t][3]-A[2])<28]
                            if k and abs(tr[i][3]-tr[i-1][3])<6:
                                R[j].append([p[1:] for p in seg]); skip[j]=i
        i+=1
out=open(sys.argv[3],'w'); out.write('// the tracks of the players through the jumps: v from to n, then x y z and the yaw and pitch of his view a tenth of a second apart, the last on the landing\n')
n=0; st=collections.Counter()
for j,v in R.items():
    if len(v)<3: continue
    def far(c): return sum(sum(math.dist(c[k][:3],o[k][:3]) for k in range(N)) for o in v)
    c=min(v,key=far)
    rise=max(p[2] for p in c)-min(p[2] for p in c)
    out.write('v %s %s %d %s\n'%(mv[j][1],mv[j][2],N,' '.join('%.1f %.1f %.1f %.1f %.1f'%tuple(p) for p in c))); n+=1
print('tracks for',n,'of',len(AB),'jumps')
