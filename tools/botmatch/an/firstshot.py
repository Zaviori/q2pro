import sys,math,collections
# firstshot.py name=dump,... : per round and man, when the first shot came after ACTION and how far he had run by then
def run(paths):
    T=collections.defaultdict(dict)
    for i,p in enumerate(paths):
        for l in open(p):
            a=l.split()
            if len(a)<10: continue
            T[(i,a[0])][int(a[1])]=(float(a[2]),float(a[3]),int(a[9]))
    t1=[];d1=[];none=0;n=0; alive8=[]
    for tr in T.values():
        if 41 not in tr: continue
        n+=1; run=0; k=42; fs=None
        while k in tr and k-1 in tr:
            a,b=tr[k-1],tr[k]; d=math.hypot(b[0]-a[0],b[1]-a[1])
            if d>120: break
            run+=d
            if b[2]: fs=k; break
            k+=1
        if fs: t1.append((fs-41)/10); d1.append(run)
        else: none+=1
    q=lambda v,p: sorted(v)[int(len(v)*p)] if v else 0
    print('rounds x men %5d | fired %2.0f%% | first shot after ACTION: p25 %.1f s  median %.1f s  p75 %.1f s | within 3 s %2.0f%%, 5 s %2.0f%%, 8 s %2.0f%% | ground run before it: p25 %4.0f median %4.0f p75 %4.0f'%(n,100*len(t1)/n,q(t1,.25),q(t1,.5),q(t1,.75),100*sum(x<=3 for x in t1)/n,100*sum(x<=5 for x in t1)/n,100*sum(x<=8 for x in t1)/n,q(d1,.25),q(d1,.5),q(d1,.75)))
for g in sys.argv[1:]:
    name,f=g.split('='); print('%-8s'%name,end=' '); run(f.split(','))
