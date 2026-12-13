import sys,collections,re
# drivers.py log...: the bots' time and speed by what moves them, and the jump moves' outcome
C=collections.defaultdict(list); A=collections.defaultdict(list); ah=0
for p in sys.argv[1:]:
    for l in open(p,errors='replace'):
        if l.startswith('POS '):
            a=l.split()
            if len(a)<18: continue
            sp=float(a[6]); op,see,fight,mv=a[7],a[8],a[9],a[17]
            C['fight' if see=='1' else 'jump/ladder move' if mv!='0' else "players' piece" if op=='1' else 'botlib path'].append(sp)
        elif l.startswith('AHEAD '): ah+=1
        else:
            m=re.match(r'MVEND \d+ c\d+ move \d+ kind 1 z2 (\d) made (\d) .* age (\d+)',l)
            if m: A[(m[1]!='0',m[2])].append(int(m[3]))
t=sum(len(v) for v in C.values()); allv=[x for v in C.values() for x in v]
for k,v in sorted(C.items(),key=lambda x:-len(x[1]))+[('ALL',allv)]:
    n=len(v); f=lambda lo,hi:100*sum(lo<=x<hi for x in v)/n
    print('  %-18s %5.1f%% of time | <50 %4.1f%%  50-250 %4.1f%%  250-350 %4.1f%%  350+ %4.1f%%  mean %3.0f'%(k,100*n/t,f(0,50),f(50,250),f(250,350),f(350,9e9),sum(v)/n))
for k,v in sorted(A.items()): v.sort(); print('  jumps double %d made %s: n %3d  median %.1f s  time %.1f%% of alive'%(k[0],k[1],len(v),v[len(v)//2]/10,100*sum(v)/t))
print('  begun from the run-up start (ahead):',ah)
