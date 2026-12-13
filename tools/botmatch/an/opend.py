import sys,re,collections
# opend.py log...: how the bots' openings ended, and how far along
why=collections.Counter(); allp=[]; sync=hop=0; falls=0
for p in sys.argv[1:]:
    for l in open(p,errors='replace'):
        m=re.match(r'OPEND \d+ c\d+ run \d+ t (\d+) of (\d+) why (\S+) flow (\d)',l)
        if m and m[4]=='0': why[m[3]]+=1; allp.append((int(m[1]),int(m[2])))
        elif l.startswith('OPSYNC'): sync+=1
        elif l.startswith('HOPLAND'): hop+=1
        elif l.startswith('FALL '): falls+=1
n=len(allp); q=lambda v,p:sorted(v)[int(len(v)*p)]
T=[x[0]/10 for x in allp]; L=[x[1]/10 for x in allp]
print('  openings %d | followed for (s from LIGHTS): p25 %.1f median %.1f p75 %.1f | route length median %.1f | to its end %2.0f%% | resyncs %d, hops on landing %d, damaging falls %d'%(n,q(T,.25),q(T,.5),q(T,.75),q(L,.5),100*why['end']/max(1,n),sync,hop,falls))
print('  ended:','  '.join('%s %d%%'%(k,round(100*v/n)) for k,v in why.most_common()))
