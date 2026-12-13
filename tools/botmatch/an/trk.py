import glob,collections,sys
R=[]
for p in sys.argv[1:]:
    tp={}
    for l in open(p,errors='replace'):
        a=l.split()
        if not a: continue
        if a[0]=='TRACKPLAN': tp.setdefault(a[2],[]).append(dict(zip(a[3::2],a[4::2])))
        elif a[0]=='DRILL':
            d=dict(zip(a[3::2],a[4::2])); t=[x for x in tp.pop(a[2],[]) if x['move']==d['move']]
            R.append((d,t))
n=len(R); wt=[r for r in R if r[1]]; fd=[r for r in wt if any(x['found']=='1' for x in r[1])]
mk=lambda g:100*sum(r[0]['made']=='1' for r in g)/max(len(g),1)
print('attempts',n,'made %d%%'%mk(R),'| track tried',len(wt),'| track plan found',len(fd),'(%d%%) made %d%%'%(100*len(fd)/len(wt),mk(fd)))
nf=[r for r in wt if not any(x['found']=='1' for x in r[1])]; nt=[r for r in R if not r[1]]
print('track tried, none found:',len(nf),'made %d%%'%mk(nf),'| no track try:',len(nt),'made %d%%'%mk(nt))
hi=lambda g:[r for r in g if float(r[0]['rise'])>=110]
print('RISE 110+: attempts',len(hi(R)),'made %d%%'%mk(hi(R)),'| found',len(hi(fd)),'made %d%%'%mk(hi(fd)),'| none found',len(hi(nf)),'made %d%%'%mk(hi(nf)),'| no try',len(hi(nt)),'made %d%%'%mk(hi(nt)))
c=collections.Counter()
for r in nf:
    x=r[1][-1]; jk=int(x.get('jk',0)); kc=int(x.get('kc',0)); pk=float(x.get('peak',0)); b=float(x['best']); dz=float(x['dz'])
    c['no jump in the track' if jk<0 else 'never by the track takeoff' if kc<0 else 'peak under the landing' if pk<0 else 'high enough, landed %s'%('near (<100)' if 0<=b<100 else 'far/never')]+=1
print('the failed, last try:',dict(c))
c=collections.Counter(); 
for r in nt: c[(r[0]['made'],'short' if int(r[0]['age'])<30 else 'long')]+=1
print('no try (made,dur):',dict(c))
fl=[r for r in fd if r[0]['made']=='0']; print('found but failed:',len(fl))
