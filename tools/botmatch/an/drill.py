# the jump drill's record: what the bots make of each of the players' jumps, and what the failures have in common
import sys,re,collections,glob
D=collections.defaultdict(list); plans=collections.defaultdict(list)
for p in sys.argv[1:]:
    pl={}; off={}
    for l in open(p,errors='replace'):
        a=l.split()
        if not a: continue
        if a[0]=='PLAN' and len(a)>=35: pl.setdefault(a[2],[]).append(dict(zip(a[5::2],a[6::2]),move=a[4]))
        elif a[0]=='PLANOFF': off[a[2]]=off.get(a[2],0)+1
        elif a[0]=='DRILL':
            d=dict(zip(a[3::2],a[4::2])); c=a[2]
            pp=[x for x in pl.pop(c,[]) if x['move']==d['move']]; o=off.pop(c,0)
            how='never began' if d['made']=='-1' and d.get('began','0')=='0' else 'began, timed out' if d['made']=='-1' else 'never planned' if not pp else 'none found' if not any(x['found']=='1' for x in pp) else 'came off the plan' if o else 'flown'
            D[int(d['move'])].append((d['made']=='1',how,float(d['rise']),float(d['across']),int(d['players']),int(d['age']),int(d['pre']),int(d['run']),pp))
n=sum(len(v) for v in D.values()); made=sum(x[0] for v in D.values() for x in v)
print('attempts %d over %d double jumps | made %d%%'%(n,len(D),100*made/n))
H=collections.Counter(); HM=collections.Counter()
for v in D.values():
    for x in v: H[x[1]]+=1; HM[x[1]]+=x[0]
for k,c in H.most_common(): print('   %-18s %5d (%2.0f%%)  made %3.0f%%'%(k,c,100*c/n,100*HM[k]/c))
# per jump
rate=sorted((sum(x[0] for x in v)/len(v),m,len(v)) for m,v in D.items() if len(v)>=3)
b=collections.Counter()
for r,m,c in rate: b['never' if r==0 else 'under half' if r<0.5 else '50-89%' if r<0.9 else '90%+']+=1
print('jumps tried 3+ times: %d | %s'%(len(rate),'  '.join('%s %d (%.0f%%)'%(k,b[k],100*b[k]/len(rate)) for k in('never','under half','50-89%','90%+'))))
fails=sum(len(v)-sum(x[0] for x in v) for v in D.values())
bad=[m for r,m,c in rate if r<0.5]
print('the jumps made under half the time hold %d%% of all failed attempts'%(100*sum(len(D[m])-sum(x[0] for x in D[m]) for m in bad)/fails))
def tab(name,key,bins):
    print(name)
    for lo,hi in bins:
        v=[x for vv in D.values() for x in vv if lo<=key(x)<hi]
        if len(v)>=20: print('   %6.0f-%-6.0f %5d attempts  made %3.0f%%  | no plan found %2.0f%%  never began %2.0f%%'%(lo,hi,len(v),100*sum(x[0] for x in v)/len(v),100*sum(x[1]=='none found' for x in v)/len(v),100*sum(x[1] in('never began','began, timed out') for x in v)/len(v)))
tab('by the rise from takeoff to landing',lambda x:x[2],[(-200,0),(0,24),(24,48),(48,72),(72,96),(96,120),(120,150),(150,250)])
tab('by the distance across',lambda x:x[3],[(0,100),(100,160),(160,220),(220,300),(300,380),(380,460)])
tab('by how many players made it',lambda x:x[4],[(3,4),(4,6),(6,10),(10,20),(20,50),(50,5000)])
# the failing searches of bad jumps
v=[pp for m in bad for x in D[m] for pp in x[8] if pp['found']=='0']
if v:
    f=lambda p,k:float(p[k])
    box=collections.Counter(p['box'] for p in v)
    low=sum(1 for p in v if f(p,'peak')<f(p,'need')-8)
    print('searches that found nothing, on the jumps made under half: %d | peaked under the height needed %d%% | by mode (0 flat, 1 box two-in-one, 2 box up, 3 here, 4 floor takeoff): %s | no takeoff reached %d%%'%(len(v),100*low/len(v),dict(box),100*sum(p['takeoffs']=='0' for p in v)/len(v)))
    short=[f(p,'need')-f(p,'peak') for p in v if p['box']=='0']
    if short:
        short.sort(); print('   flat searches: short of the height by median %.0f (p25 %.0f p75 %.0f); best miss across median %.0f'%(short[len(short)//2],short[len(short)//4],short[3*len(short)//4],sorted(f(p,'miss') for p in v if p['box']=='0')[len(short)//2]))
print('worst (move made/tries rise across players):',' '.join('%d:%d/%d r%.0f a%.0f p%d'%(m,sum(x[0] for x in D[m]),len(D[m]),D[m][0][2],D[m][0][3],D[m][0][4]) for r,m,c in rate[:14]))
