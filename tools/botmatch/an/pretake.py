# the jumps whose learned takeoff is a touch in mid-rise (a box top, a lip): where did the players leave the floor before it?
import sys,math,collections
mv=[]; lines=open(sys.argv[1]).read().split('\n')
for l in lines:
    a=l.split()
    if len(a)>=13 and a[0]=='1': mv.append(([float(x) for x in a[4:7]],[float(x) for x in a[7:10]],float(a[12])>0))
    elif len(a)>=13 and a[0] in '23': mv.append(None)
G=collections.defaultdict(list)
for i,m in enumerate(mv):
    if m: G[(int(m[0][0])//64,int(m[0][1])//64)].append(i)
T=collections.defaultdict(list)
for l in open(sys.argv[2]):
    a=l.split()
    if len(a)>=5: T[a[0]].append((int(a[1]),float(a[2]),float(a[3]),float(a[4])))
R=collections.defaultdict(list); N=collections.Counter()
for tr in T.values():
    n=len(tr); i=12
    while i<n-3:
        f,x,y,z=tr[i]; hit=None
        for gx in(-1,0,1):
            for gy in(-1,0,1):
                for j in G.get((int(x)//64+gx,int(y)//64+gy),()):
                    a=mv[j][0]
                    if abs(x-a[0])<28 and abs(y-a[1])<28 and abs(z-a[2])<20:
                        b=mv[j][1]
                        for k in range(i+2,min(i+22,n)):
                            if tr[k][0]-f!=k-i: break
                            if abs(tr[k][1]-b[0])<40 and abs(tr[k][2]-b[1])<40 and abs(tr[k][3]-b[2])<24: hit=(j,k); break
                    if hit: break
                if hit: break
            if hit: break
        if hit and tr[i-12][0]==f-12:
            j,k=hit; N[j]+=1
            # rising into the takeoff: came up 16+ in the 3 frames before it
            lo=min(tr[i-t][3] for t in (1,2,3))
            if z-lo>=16:
                t=i-1
                while t>i-10 and abs(tr[t][3]-tr[t-1][3])>=3: t-=1    # back to where the height was steady: the floor
                if abs(tr[t][3]-tr[t-1][3])<3 and z-tr[t][3]>=16:
                    sp=math.hypot(tr[t][1]-tr[t-1][1],tr[t][2]-tr[t-1][2])*10
                    R[j].append((tr[t][1],tr[t][2],tr[t][3],sp,i-t))
            i=k
        i+=1
out=[]; ji=-1; npre=0; st=[]
for l in lines:
    a=l.split()
    if len(a)>=13 and a[0] in '123' and not l.startswith('/'):
        ji+=1; m=mv[ji]; pre=None
        if m and N[ji]>=3 and len(R[ji])>=3 and len(R[ji])>=0.4*N[ji]:
            v=R[ji]; best=[]
            for p in v:
                c=[q for q in v if abs(q[0]-p[0])<48 and abs(q[1]-p[1])<48 and abs(q[2]-p[2])<20]
                if len(c)>len(best): best=c
            if len(best)>=3:
                k=len(best); pre=(sum(q[0] for q in best)/k,sum(q[1] for q in best)/k,sum(q[2] for q in best)/k,k,sorted(q[3] for q in best)[k//2])
                d0=math.hypot(pre[0]-m[0][0],pre[1]-m[0][1]); h0=m[0][2]-pre[2]
                if not (40<=d0<=160 and 16<=h0<=80): pre=None
            if pre:
                npre+=1; st.append((math.hypot(pre[0]-m[0][0],pre[1]-m[0][1]),m[0][2]-pre[2],pre[4],len(v)/N[ji],m[1][2]-m[0][2],sorted(q[4] for q in best)[k//2],m[2]))
        a=a[:37]+['0']*(37-len(a)) if len(a)<37 else a[:37]
        l=' '.join(a)+('  %.1f %.1f %.1f %d %.0f'%pre if pre else '  0 0 0 0 0')
    out.append(l)
if len(sys.argv)>3: open(sys.argv[3],'w').write('\n'.join(out))
q=lambda xs,p:sorted(xs)[int(len(xs)*p)]
print('jumps whose takeoff the players came to in mid-rise, off a floor below:',npre,'of',sum(1 for m in mv if m),'| doubles among them',sum(s[6] for s in st))
print('  floor takeoff to the learned takeoff: median %.0f away (p25 %.0f p75 %.0f), %.0f below (p25 %.0f p75 %.0f), %.1f s before | their speed leaving the floor median %.0f | landing above the learned takeoff median %.0f'%(q([s[0] for s in st],.5),q([s[0] for s in st],.25),q([s[0] for s in st],.75),q([s[1] for s in st],.5),q([s[1] for s in st],.25),q([s[1] for s in st],.75),q([s[5] for s in st],.5)/10,q([s[2] for s in st],.5),q([s[4] for s in st],.5)))
