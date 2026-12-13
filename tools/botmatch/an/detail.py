import sys,collections; sys.path.insert(0,'/home/antti/q2pro-demo-nav/tools/botmatch'); import score
# detail.py group=a.txt,b.txt ...: per game the speed and look measures against the players, and the speed histogram
P=score.load(score.S+'/players.txt'); pf,pn=score.features(P)
M=["speed","speed by place","look by place","look by place+way","move vs look","pitch"]
ph=pf["speed"]; pt=sum(ph.values())
print('%-10s'%'', ' '.join('%-18s'%m for m in M))
H={}
for g in sys.argv[1:]:
    name,files=g.split('='); agg=collections.Counter(); rows=[]
    for f in files.split(','):
        bf,bn=score.features(score.load(f)); agg.update(bf["speed"])
    H[name]=agg
print('\nspeed, share of frames (u/s)   players  '+'  '.join('%7s'%n for n in H))
for lo,hi in((0,2),(2,6),(6,10),(10,12),(12,14),(14,16),(16,20),(20,25)):
    print('  %4d-%-4d                     %5.1f%%  '%(lo*25,hi*25,100*sum(v for k,v in ph.items() if lo<=k<hi)/pt),'  '.join('%6.1f%%'%(100*sum(v for k,v in h.items() if lo<=k<hi)/sum(h.values())) for h in H.values()))
