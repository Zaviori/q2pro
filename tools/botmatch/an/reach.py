import sys,re,math; from evlib import *
B=Bsp("gangsta.bsp")
# each time a bot first sees a sniper past 800: within 12 s is it inside 700 of him, dead, or the sniper dead
for lab,gs in(('ON','2o 4o'),('OFF','3f 5f')):
    N=C=D=S=W=0; far=[]
    for p in sys.argv[1:]:
      for g in gs.split():
        F,P=load('../games/%s%s.ev'%(p,g)); last={}
        for f in sorted(F)[::5]:
            G=F[f]
            for v,a in G.items():
                if 'cop' not in a['team'] or a['fr']>=173 or a['w']==6: continue
                for s,e in G.items():
                    if 'nut' not in e['team'] or e['w']!=6 or e['fr']>=173: continue
                    if f-last.get((v,s),-999)<120 or math.dist(a['o'],e['o'])<800: continue
                    from evlib import sees
                    if not sees(B,a,e): continue
                    last[(v,s)]=f; N+=1; r=None
                    for k in range(2,121,2):
                        x=F.get(f+k,{}).get(v); y=F.get(f+k,{}).get(s)
                        if not x or x['fr']>=173: r='D'; break
                        if not y or y['fr']>=173: r='S'; break
                        if math.dist(x['o'],y['o'])<700: r='C'; break
                    C+=r=='C'; D+=r=='D'; S+=r=='S'
    print(lab,'sightings',N,'| got inside 700 %.0f%%  died first %.0f%%  sniper died first %.0f%%  none in 12 s %.0f%%'%(100*C/N,100*D/N,100*S/N,100*(N-C-D-S)/N))
