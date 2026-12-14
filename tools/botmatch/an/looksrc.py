import sys, collections
def ad(a,b): return (a-b+180)%360-180
src=collections.Counter(); L=['blend','way','known','wall','watch']; C={l:collections.Counter() for l in L}; n=0; act=-1
fin=collections.Counter()
for path in sys.argv[1:]:
    act=-1
    for l in open(path,errors='replace'):
        if l.startswith('ROLE '): act=int(l.split()[1])+41; continue
        if not l.startswith('LOOKSRC '): continue
        p=l.split()
        if p[5]=='side': del p[5:7]
        if int(p[1])<act: continue
        src[p[4]]+=1
        if p[4]!='1': continue
        n+=1
        v=[(float(p[6]),float(p[7]))]+[(float(p[9+3*i]),float(p[10+3*i])) for i in range(5)]
        for i,l2 in enumerate(L):
            dy=abs(ad(v[i+1][0],v[i][0])); dp=v[i+1][1]-v[i][1]
            c=C[l2]; c['y10']+=dy>10; c['y30']+=dy>30; c['p3']+=abs(dp)>3; c['sp']+=dp; c['any']+=dy>1 or abs(dp)>1
        dy=abs(ad(v[5][0],v[0][0])); fin['y10']+=dy<=10; fin['y30']+=dy>30; fin['dp']+=v[5][1]-v[0][1]; fin['hisdown']+=v[0][1]>=5; fin['down']+=v[5][1]>=5
tot=sum(src.values())
print('view source after ACTION:',' '.join('%s:%.0f%%'%(k,100*v/tot) for k,v in sorted(src.items())),'(1 his view, 2 heard, 3 flank end, 4 approach, 5 man in sight)')
print('his-view frames',n)
for l2 in L:
    c=C[l2]; print('  %-6s changes it %4.0f%%  yaw >10: %4.0f%%  >30: %4.0f%%  pitch >3: %4.0f%%  mean pitch shift %+.1f'%(l2,100*c['any']/n,100*c['y10']/n,100*c['y30']/n,100*c['p3']/n,c['sp']/n))
print('  end: within 10 of his %.0f%%, over 30 off %.0f%%, mean pitch shift %+.1f; down 5+: his %.0f%% sent %.0f%%'%(100*fin['y10']/n,100*fin['y30']/n,fin['dp']/n,100*fin['hisdown']/n,100*fin['down']/n))
