# the players' real run-ups into each learned jump, against the straight line through takeoff and landing
import sys,math,collections
mv=[]
for l in open(sys.argv[1]):
    a=l.split()
    if len(a)>=13 and a[0]=='1': mv.append((int(a[3]),[float(x) for x in a[4:7]],[float(x) for x in a[7:10]],float(a[10]),float(a[12])>0))
G=collections.defaultdict(list)
for i,m in enumerate(mv): G[(int(m[1][0])//64,int(m[1][1])//64)].append(i)
T=collections.defaultdict(list)
for l in open(sys.argv[2]):
    a=l.split()
    if len(a)>=5: T[a[0]].append((int(a[1]),float(a[2]),float(a[3]),float(a[4])))
R=collections.defaultdict(list)
for tr in T.values():
    n=len(tr); i=7
    while i<n-3:
        f,x,y,z=tr[i]; hit=None
        for gx in(-1,0,1):
            for gy in(-1,0,1):
                for j in G.get((int(x)//64+gx,int(y)//64+gy),()):
                    a=mv[j][1]
                    if abs(x-a[0])<28 and abs(y-a[1])<28 and abs(z-a[2])<20:
                        b=mv[j][2]
                        for k in range(i+2,min(i+22,n)):
                            if tr[k][0]-f!=k-i: break
                            if abs(tr[k][1]-b[0])<40 and abs(tr[k][2]-b[1])<40 and abs(tr[k][3]-b[2])<24: hit=(j,k); break
                    if hit: break
                if hit: break
            if hit: break
        if hit and tr[i-6][0]==f-6:
            j,k=hit; p=tr[i-6]; q=tr[i-1]
            cv=[tr[i-t][1:4] for t in (10,8,6,4,2)] if i>=10 and tr[i-10][0]==f-10 else None
            R[j].append((p[1],p[2],p[3],math.hypot(x-q[1],y-q[2])*10,max(abs(tr[t][3]-tr[t-1][3]) for t in range(i-5,i+1))>6,cv))
            i=k
        i+=1
import os
if len(sys.argv)>3:
    lines=open(sys.argv[1]).read().split('\n'); o=[]; ji=0; nrun=0; share=[]; ncurve=0
    for l in lines:
        a=l.split()
        if len(a)>=13 and a[0]=='1':
            v=[p for p in R.get(ji,[]) if 48<=math.hypot(mv[ji][1][0]-p[0],mv[ji][1][1]-p[1])<=300 and abs(p[2]-mv[ji][1][2])<=40]
            best=[]
            for p in v:
                c=[q for q in v if abs(q[0]-p[0])<56 and abs(q[1]-p[1])<56 and abs(q[2]-p[2])<24]
                if len(c)>len(best): best=c
            if len(best)>=3:
                n=len(best); nrun+=1; share.append(n/len(v))
                l=' '.join(a[:17]+['0']*(17-len(a[:17])))+'  %.1f %.1f %.1f %d %.0f'%(sum(q[0] for q in best)/n,sum(q[1] for q in best)/n,sum(q[2] for q in best)/n,n,sorted(q[3] for q in best)[n//2])
                cs=[q[5] for q in best if q[5] and math.hypot(q[5][0][0]-mv[ji][1][0],q[5][0][1]-mv[ji][1][1])<420]
                # the curve: the member whose whole track is nearest the others' (a mean of tracks cuts corners)
                if len(cs)>=3:
                    def far(c): return sum(sum(math.hypot(c[k][0]-o[k][0],c[k][1]-o[k][1]) for k in range(5)) for o in cs)
                    c=min(cs,key=far); ncurve+=1
                    l+='  '+' '.join('%.1f %.1f %.1f'%tuple(pt) for pt in c)
            ji+=1
        o.append(l)
    open(sys.argv[3],'w').write('\n'.join(o))
    share.sort(); print('written',sys.argv[3],'| jumps given a run-up:',nrun,'of',len(mv),'| with a curve:',ncurve,'| the cluster\'s share of the run-ups median %.0f%%'%(100*share[len(share)//2]))
ang=[];sp=[];spread=[];dist=[];hop=0;tot=0;w=[]
for j,v in R.items():
    if len(v)<3: continue
    cnt,a,b,ms,dbl=mv[j]; d=math.atan2(b[1]-a[1],b[0]-a[0])
    as_=[math.atan2(a[1]-p[1],a[0]-p[0]) for p in v if math.hypot(a[0]-p[0],a[1]-p[1])>30]
    if len(as_)<3: continue
    dd=sorted(abs((x-d+math.pi)%(2*math.pi)-math.pi)*180/math.pi for x in as_)
    med=dd[len(dd)//2]; ang.append(med); w.append(len(v))
    spread.append(dd[3*len(dd)//4]-dd[len(dd)//4])
    s=sorted(p[3] for p in v); sp.append((s[len(s)//2],ms))
    ds=sorted(math.hypot(a[0]-p[0],a[1]-p[1]) for p in v); dist.append(ds[len(ds)//2])
    hop+=sum(p[4] for p in v); tot+=len(v)
q=lambda v,p:sorted(v)[int(len(v)*p)]
print('jumps with 3+ run-ups found:',len(ang),'of',len(mv),'| run-ups',tot)
print('angle of the players\' run-up (0.6 s before) off the takeoff-landing line, per jump median: p25 %.0f median %.0f p75 %.0f p90 %.0f | over 30 deg: %d%%, over 60: %d%%'%(q(ang,.25),q(ang,.5),q(ang,.75),q(ang,.9),100*sum(x>30 for x in ang)/len(ang),100*sum(x>60 for x in ang)/len(ang)))
print('  weighted by use: over 30 deg %d%%, over 60 %d%%'%(100*sum(w[i] for i in range(len(ang)) if ang[i]>30)/sum(w),100*sum(w[i] for i in range(len(ang)) if ang[i]>60)/sum(w)))
print('spread between players (p75-p25 of the angle) median %.0f'%q(spread,.5))
print('distance covered in that 0.6 s: p25 %.0f median %.0f p75 %.0f'%(q(dist,.25),q(dist,.5),q(dist,.75)))
print('takeoff speed: players median %.0f (p25 %.0f p75 %.0f) | the file\'s speed for the bots median %.0f'%(q([x[0] for x in sp],.5),q([x[0] for x in sp],.25),q([x[0] for x in sp],.75),q([x[1] for x in sp],.5)))
print('height changing in the run-up (hopping in, or stairs): %d%% of run-ups'%(100*hop/tot))
