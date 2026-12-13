import sys,re,collections
# plan.py log...: the jump planner's cost a frame and what the moves came to
for p in sys.argv[1:]:
    fr=collections.Counter(); n=ok=tot=0; mv=[0,0,0,0]
    for l in open(p,errors='replace'):
        m=re.match(r'PLAN (\d+) c\d+ move \d+ .*found (\d).*pmoves (\d+)',l)
        if m: fr[int(m[1])]+=int(m[3]); n+=1; ok+=int(m[2]); tot+=int(m[3])
        m=re.match(r'MVEND \d+ c\d+ move \d+ kind (\d) z2 (\d) made (\d)',l)
        if m: k=2*(m[2]!='0'); mv[k]+=1; mv[k+1]+=int(m[3])
    big=sorted(f for f,v in fr.items() if v>=4000); runs=sum(1 for f in big if f-1 in fr and fr[f-1]>=4000)
    print('%-28s plans %3d found %3d  pmoves %6d  frames 4000+ %3d, straight after another %2d, worst frame %5d | jumps made %d/%d (%.0f%%) double %d/%d (%.0f%%)'%(p.split('/')[-1],n,ok,tot,len(big),runs,max(fr.values(),default=0),mv[1],mv[0],100*mv[1]/max(1,mv[0]),mv[3],mv[2],100*mv[3]/max(1,mv[2])))
