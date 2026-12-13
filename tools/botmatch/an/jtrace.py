# what players do at a jump: their tracks from 1.5 s before the landing, relative to the learned takeoff and landing
import sys,math,collections
mv=[]
for l in open(sys.argv[1]):
    a=l.split()
    if len(a)>=13 and a[0] in '123' and not l.startswith('/'): mv.append(a)
want=[int(x) for x in sys.argv[3].split(',')]; show=int(sys.argv[4]) if len(sys.argv)>4 else 4
T=collections.defaultdict(list)
for l in open(sys.argv[2]):
    a=l.split()
    if len(a)>=5: T[a[0]].append((int(a[1]),float(a[2]),float(a[3]),float(a[4])))
for w in want:
    m=mv[w]; A=[float(x) for x in m[4:7]]; B=[float(x) for x in m[7:10]]
    d=(B[0]-A[0],B[1]-A[1]); L=math.hypot(*d); d=(d[0]/L,d[1]/L)
    print('== jump %d: players %s, rise %.0f, across %.0f, kick %s, takeoff %.0f %.0f %.0f landing %.0f %.0f %.0f'%(w,m[3],B[2]-A[2],L,' '.join(m[13:17]),*A,*B))
    tr_out=[]
    for tr in T.values():
        n=len(tr); i=16
        while i<n:
            f,x,y,z=tr[i]
            if abs(x-B[0])<36 and abs(y-B[1])<36 and abs(z-B[2])<12 and tr[i-16][0]==f-16:
                seg=tr[i-16:i+1]
                # came via near the takeoff?
                if any(math.hypot(p[1]-A[0],p[2]-A[1])<40 and abs(p[3]-A[2])<24 for p in seg) and seg[0][3]<B[2]-30:
                    tr_out.append(seg); i+=20; continue
            i+=1
    print('  tracks found:',len(tr_out))
    # stats: floor height they start from (min z in the 1.5 s), number of rises (jumps), the heights of the touches
    lows=[]; jumps=[]; dur=[]; sp=[]
    for seg in tr_out:
        zs=[p[3] for p in seg]; lo=min(zs); lows.append(lo-A[2])
        k=sum(1 for t in range(2,len(zs)) if zs[t]-zs[t-1]>10 and zs[t-1]-zs[t-2]<=6); jumps.append(k)
        # from the last frame at the low floor to landing
        t0=max(t for t in range(len(zs)) if zs[t]-lo<3); dur.append(len(zs)-1-t0)
        sp.append(math.hypot(seg[t0][1]-seg[max(t0-2,0)][1],seg[t0][2]-seg[max(t0-2,0)][2])*5)
    if tr_out:
        q=lambda v,p:sorted(v)[int(len(v)*p)]
        print('  lowest floor in the 1.5 s before, relative to the learned takeoff: p25 %.0f median %.0f p75 %.0f | upward kicks seen: %s | from leaving that floor to the landing: median %.1f s | speed leaving it median %.0f'%(q(lows,.25),q(lows,.5),q(lows,.75),dict(collections.Counter(jumps)),q(dur,.5)/10,q(sp,.5)))
    for seg in tr_out[:show]:
        print('   '+' '.join('%4.0f,%3.0f,%3.0f'%((p[1]-A[0])*d[0]+(p[2]-A[1])*d[1],(p[1]-A[0])*d[1]-(p[2]-A[1])*d[0],p[3]-A[2]) for p in seg[2:]))
