# round-start routes: how far the bots get along the players' openings, and how like the players the first 10 s are
import sys,collections
frames=collections.Counter(); kept=collections.Counter(); N=0; L=[]; frac=[]
for p in sys.argv[1:]:
    for l in open(p,errors='replace'):
        if l.startswith('OPEND') and 'flow 0' in l:
            a=l.split(); d=dict(zip(a[3::2],a[4::2])); t=int(d['t']); n=int(d['of']); N+=1; L.append(t/10); frac.append(t/max(n,1))
            for s in range(0,10):
                if n>s*10: frames[s]+=1; kept[s]+= t>=min((s+1)*10,n-1)
L.sort(); frac.sort()
print('openings',N,'| on the player\'s route for: median %.1f s, mean %.1f s | share of the piece played: median %.0f%%, mean %.0f%%'%(L[len(L)//2],sum(L)/N,100*frac[len(frac)//2],100*sum(frac)/N))
print('still on his route after N s (of pieces that long): '+'  '.join('%d s %d%%'%(s+1,100*kept[s]/frames[s]) for s in range(8) if frames[s]>20))
