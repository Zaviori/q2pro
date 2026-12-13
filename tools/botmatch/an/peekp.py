import sys,math,collections
# peekp.py players.txt [weapon]: how the shots of a weapon were taken - feet in the second before and after
W=int(sys.argv[2]) if len(sys.argv)>2 else 6
T=collections.defaultdict(dict)
for l in open(sys.argv[1]):
    a=l.split()
    if int(a[8])!=W: continue
    T[int(a[0])][int(a[1])]=(float(a[2]),float(a[3]),float(a[4]),int(a[7]),int(a[9]),float(a[6]))
d=lambda p,q: math.hypot(p[0]-q[0],p[1]-q[1])
C=collections.Counter(); out=[];back=[];exp=[];cr=collections.Counter(); spd=[]; lat=[]
for tr in T.values():
    last=-99
    for k in sorted(tr):
        s=tr[k]
        if not s[4]: continue
        if k-last<8: last=k; continue
        last=k
        if any(k+j not in tr for j in (-10,-5,5,10,15)): C['cut short']+=1; continue
        pre=d(tr[k-10],s); post=max(d(tr[k+j],s) for j in range(1,16) if k+j in tr)
        ret=min(d(tr[k+j],tr[k-10]) for j in range(3,16) if k+j in tr)
        sp=d(tr[k-1],s)*10 if k-1 in tr else 0; spd.append(sp)
        if pre<24 and post<24: c='stood (under 24 either side)'
        elif pre>=32 and post>=32 and ret<pre*0.5: c='out and back (peek)'; out.append(pre); 
        elif pre>=32 and post<24: c='came, shot, stayed'
        elif pre<24 and post>=32: c='stood, shot, moved off'
        elif pre>=32 and post>=32: c='shot passing through'
        else: c='shuffle (24-32)'
        C[c]+=1; cr[(c,s[3]<10)]+=1
        if c.startswith('out'):
            # frames from leaving the start (16 off it) to the shot, and from the shot to back within half
            t0=next((j for j in range(10,0,-1) if d(tr[k-j],tr[k-10])>16),0); exp.append(t0)
            t1=next((j for j in range(1,16) if k+j in tr and d(tr[k+j],tr[k-10])<pre*0.5),15); back.append(t1)
            # sideways to the view?
            yaw=math.radians(s[5]); mv=(s[0]-tr[k-10][0],s[1]-tr[k-10][1]); n=math.hypot(*mv)
            lat.append(abs(-math.sin(yaw)*mv[0]+math.cos(yaw)*mv[1])/n)
n=sum(C.values()); print('shots',n)
for c,v in C.most_common(): print('  %-30s %5d %4.1f%%  crouched %2.0f%%'%(c,v,100*v/n,100*cr[(c,True)]/max(1,v)))
med=lambda x: sorted(x)[len(x)//2] if x else 0
print('peeks: out by median %.0f u (p25 %.0f p75 %.0f); shot %.1f s after leaving cover; back within half %.1f s after the shot; moved sideways to the view %.0f%% of the step'%(med(out),sorted(out)[len(out)//4],sorted(out)[3*len(out)//4],med(exp)/10,med(back)/10,100*med(lat)))
print('speed at the shot: median %.0f, under 40: %.0f%%, over 200: %.0f%%'%(med(spd),100*sum(x<40 for x in spd)/len(spd),100*sum(x>200 for x in spd)/len(spd)))
