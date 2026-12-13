# where openings are lost: the last OPF lines before each OPEND lost/gone
import sys,collections
C=collections.Counter(); N=0; T=[]; ex=collections.defaultdict(list)
for p in sys.argv[1:]:
    hist=collections.defaultdict(list); climb={}
    for l in open(p,errors='replace'):
        a=l.split()
        if not a: continue
        if a[0]=='OPF':
            d=dict(zip(a[3::2],a[4::2])); hist[a[2]].append(d); hist[a[2]]=hist[a[2]][-25:]
        elif a[0]=='OPCLIMB': climb[a[2]]=(int(a[1]),dict(zip(a[3::2],a[4::2])))
        elif a[0]=='OPEND' and 'flow 0' in l:
            d=dict(zip(a[3::2],a[4::2])); N+=1
            if d['why'] in('lost','gone'):
                h=[x for x in hist[a[2]] if x['run']==d['run']]
                if h:
                    x=h[-1]; dz=float(x['dz']); al=float(x['along']); lat=float(x['lat'])
                    # when did it start going wrong: first of the last frames with off > 48
                    bad=next((i for i,y in enumerate(h) if float(y['off'])>48 and all(float(z['off'])>48 for z in h[i:])),len(h)-1)
                    y=h[bad]; c=climb.get(a[2])
                    k=('under him (%s)'%('after a planned climb' if c and int(a[1])-c[0]<25 else 'no plan')) if dz<-40 else 'over him' if dz>40 else 'behind on his line' if al<-64 and abs(lat)<64 else 'beside his line' if abs(lat)>=64 else 'ahead/near'
                    C[k]+=1; T.append(int(d['t']))
                    ex[k].append('t%s start: gnd %s rgnd %s sp %s psp %s dz %s al %s lat %s | end: gnd %s sp %s psp %s dz %.0f al %.0f lat %.0f'%(y['t'],y['gnd'],y['rgnd'],y['speed'],y['pspeed'],y['dz'],y['along'],y['lat'],x['gnd'],x['speed'],x['pspeed'],dz,al,lat))
            hist[a[2]]=[]; climb.pop(a[2],None)
tot=sum(C.values()); print('openings',N,'lost/gone',tot,'(%d%%)'%(100*tot/N),'median t %.1f s'%(sorted(T)[len(T)//2]/10))
for k,v in C.most_common():
    print('%3d (%2d%%) %s'%(v,100*v/tot,k))
    for e in ex[k][:int(sys.argv[0] and 6)]: print('       ',e)
