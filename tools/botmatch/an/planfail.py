# every jump move's story from a game log: planned? found? flown to its end? made? - by whether the jump has a players' run-up
import sys,glob,re,collections,math
cv=set(); mv={}; i=0
for l in open(sys.argv[1]):
    a=l.split()
    if len(a)>=13 and a[0] in '123' and not l.startswith('/'):
        if len(a)>=37: cv.add(str(i))
        mv[str(i)]=(int(a[3]),[float(x) for x in a[4:7]],[float(x) for x in a[7:10]],float(a[10]),float(a[12])>0); i+=1
S=collections.defaultdict(collections.Counter); PF=collections.defaultdict(list); per=collections.defaultdict(lambda:[0,0])
for p in sys.argv[2:]:
    cur={}
    for l in open(p,errors='replace'):
        a=l.split()
        if not a: continue
        if a[0]=='PLAN' and len(a)>=35:
            c=a[2]; d=dict(zip(a[5::2],a[6::2])); d['move']=a[4]
            cur.setdefault(c,{'plans':[],'off':0,'runup':0,'dj':0,'launch':0})['plans'].append(d)
        elif a[0]=='PLANOFF': cur.setdefault(a[2],{'plans':[],'off':0,'runup':0,'dj':0,'launch':0})['off']+=1
        elif a[0]=='RUNUP': cur.setdefault(a[2],{'plans':[],'off':0,'runup':0,'dj':0,'launch':0})['runup']+=1
        elif a[0]=='DJLAUNCH': cur.setdefault(a[2],{'plans':[],'off':0,'runup':0,'dj':0,'launch':0})['launch']+=1
        elif a[0] in('MVEND','MVDROP'):
            c=a[2]; st=cur.pop(c,{'plans':[],'off':0,'runup':0,'dj':0,'launch':0})
            if a[0]=='MVDROP' or a[6]!='1': continue
            m=a[4]; made=a[10]=='1'
            if m not in mv: continue
            k=('curve' if m in cv else 'none','double' if mv[m][4] else 'single')
            pl=[x for x in st['plans'] if x['move']==m]
            found=[x for x in pl if x['found']=='1']
            if not pl: how='never planned'
            elif not found: how='planned, none found'
            elif st['off']: how='plan found, came off it'
            else: how='plan found and flown'
            S[k][(how,made)]+=1; per[(k,m)][0]+=made; per[(k,m)][1]+=1
            for x in pl:
                if x['found']=='0': PF[k].append((x,m))
for k in sorted(S):
    n=sum(S[k].values()); print('%s %s: %d jumps, made %d%%'%(k[0],k[1],n,100*sum(v for (h,md),v in S[k].items() if md)/n))
    for how in('never planned','planned, none found','plan found, came off it','plan found and flown'):
        a,b=S[k][(how,True)],S[k][(how,False)]
        if a+b: print('    %-26s %4d (%2.0f%%)  made %3.0f%%'%(how,a+b,100*(a+b)/n,100*a/(a+b)))
    v=PF[k]
    if v:
        f=lambda x,key:float(x[0][key])
        low=sum(1 for x in v if f(x,'peak')<f(x,'need')-8); 
        box=collections.Counter(x[0]['box'] for x in v)
        ms=sorted(f(x,'miss') for x in v); dz=sorted(f(x,'dz') for x in v); vv=sorted(f(x,'v') for x in v)
        print('    plans not found %d: best try peaked under the height needed %d%% | best miss median %.0f (p75 %.0f) | best dz median %.0f | speed at plan median %.0f | box mode %s | no takeoff tried %d%%'%(len(v),100*low/len(v),ms[len(ms)//2],ms[3*len(ms)//4],dz[len(dz)//2],vv[len(vv)//2],dict(box),100*sum(1 for x in v if x[0]['takeoffs']=='0')/len(v)))
# concentration: how many jumps carry the failures
for k in sorted(S):
    it=[(m,a,n) for (kk,m),(a,n) in per.items() if kk==k]
    fails=sorted(((n-a,m,n) for m,a,n in it),reverse=True); tot=sum(x[0] for x in fails)
    if tot: print('%s %s: %d distinct jumps tried, %d never made (%d tries); the 10 worst hold %d%% of the %d failures: %s'%(k[0],k[1],len(it),sum(1 for m,a,n in it if a==0),sum(n for m,a,n in it if a==0),100*sum(x[0] for x in fails[:10])/tot,tot,' '.join('%s:%d/%d'%(m,f,n) for f,m,n in fails[:10])))
