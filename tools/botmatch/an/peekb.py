import sys,math,collections; from evlib import *
# peekb.py W ev...: the same for bots out of .ev files (people left out)
W=int(sys.argv[1]); d=lambda p,q: math.hypot(p[0]-q[0],p[1]-q[1]); C=collections.Counter(); spd=[]; cr=0
for p in sys.argv[2:]:
    F,P=load(p); T=collections.defaultdict(dict)
    for f,vs in F.items():
        for v,a in vs.items():
            if a['w']==W and a['fr']<173: T[v][f]=a
    for tr in T.values():
        last=-99
        for k in sorted(tr):
            s=tr[k]
            if not s['sh']: continue
            if k-last<8: last=k; continue
            last=k
            if any(k+j not in tr for j in (-10,-5,5,10,15)): C['cut short']+=1; continue
            o=s['o']; pre=d(tr[k-10]['o'],o); post=max(d(tr[k+j]['o'],o) for j in range(1,16) if k+j in tr)
            ret=min(d(tr[k+j]['o'],tr[k-10]['o']) for j in range(3,16) if k+j in tr)
            spd.append(d(tr[k-1]['o'],o)*10 if k-1 in tr else 0); cr+=s['top']<20
            if pre<24 and post<24: c='stood (under 24 either side)'
            elif pre>=32 and post>=32 and ret<pre*0.5: c='out and back (peek)'
            elif pre>=32 and post<24: c='came, shot, stayed'
            elif pre<24 and post>=32: c='stood, shot, moved off'
            elif pre>=32 and post>=32: c='shot passing through'
            else: c='shuffle (24-32)'
            C[c]+=1
n=sum(C.values()); print('shots',n,'crouched %.0f%%'%(100*cr/max(1,len(spd))))
for c,v in C.most_common(): print('  %-30s %5d %4.1f%%'%(c,v,100*v/n))
if spd: print('speed at the shot: median %.0f, under 40: %.0f%%, over 200: %.0f%%'%(sorted(spd)[len(spd)//2],100*sum(x<40 for x in spd)/len(spd),100*sum(x>200 for x in spd)/len(spd)))
