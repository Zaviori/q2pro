import sys,math,collections
# opening.py name=dump[,dump] ...: the first seconds after ACTION - speed, ground covered and how far from where they stood
def load(paths):
    T=collections.defaultdict(dict)
    for i,p in enumerate(paths):
        for l in open(p):
            a=l.split()
            if len(a)<10: continue
            k=int(a[1])
            if k<=41+100: T[(i,a[0])][k]=(float(a[2]),float(a[3]),float(a[4]))
    return T
def stats(T):
    sp=collections.defaultdict(list); path=collections.defaultdict(list); net=collections.defaultdict(list); air=collections.defaultdict(list)
    for tr in T.values():
        if 41 not in tr: continue
        o=tr[41]; run=0; ok=True
        for k in range(42,142):
            if k not in tr or k-1 not in tr: break
            a,b=tr[k-1],tr[k]; d=math.hypot(b[0]-a[0],b[1]-a[1])
            if d>120: break
            run+=d; w=(k-42)//20
            sp[w].append(d*10)
            if (k-41)%20==0: path[(k-41)//10].append(run); net[(k-41)//10].append(math.hypot(b[0]-o[0],b[1]-o[1]))
    return sp,path,net
med=lambda v:sorted(v)[len(v)//2] if v else 0
R={}
for g in sys.argv[1:]:
    n,f=g.split('='); R[n]=stats(load(f.split(',')))
print('%-9s'%'', ' '.join('%-30s'%('%d-%d s after ACTION'%(2*w,2*w+2)) for w in range(5)))
for n,(sp,path,net) in R.items():
    print('%-9s'%n,' '.join('%-30s'%('med %3.0f  350+ %2.0f%%  <150 %2.0f%%'%(med(sp[w]),100*sum(x>=350 for x in sp[w])/max(1,len(sp[w])),100*sum(x<150 for x in sp[w])/max(1,len(sp[w])))) for w in range(5)))
print()
for n,(sp,path,net) in R.items():
    print('%-9s ground covered (median) at'%n,'  '.join('%ds %4.0f'%(t,med(path[t])) for t in(2,4,6,8,10)),'| from the start spot','  '.join('%ds %4.0f'%(t,med(net[t])) for t in(2,4,6,8,10)),'| rounds',len(path[2]))
