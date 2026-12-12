import sys,re,collections; from evlib import *; import turn
# the turned backs of a game with what the bot's log says of it: needs the frame offset between the log and the demo
for g in sys.argv[1:]:
    F,P=load('../games/%s.ev'%g); num={}
    for l in open('../games/%s.ev'%g,errors='replace'):
        if l[0]=='S':
            m=R.match(l)
            if m: num[m[14].strip()]=int(m[2])
    T=collections.defaultdict(dict); L=open('../games/%s.log'%g,errors='replace').read().split('\n')
    for l in L:
        m=re.match(r'SPT (\d+) c(\d+) (-?\d+) (.*)',l)
        if m: T[int(m[2])][int(m[1])]=(int(m[3]),m[4])
    best=None
    for base in (0,1):
        for o in range(-200,200):
            s=0;n=0
            for v,c in num.items():
                for f,(d,_) in list(T.get(c+base,{}).items())[:60]:
                    a=F.get(f+o,{}).get(v); b=F.get(f+o-1,{}).get(v)
                    if a and b: n+=1; s+=abs(adiff(a['y'],b['y'])-d)<6
            if n and (best is None or s/n>best[0]): best=(s/n,o,base)
    q,o,base=best; print(g,'offset',o,'base',base,'match %.2f'%q)
    p,Tt,ev,sp,h=turn.run('../games/%s.ev'%g)
    W=collections.defaultdict(list)
    for l in L:
        m=re.match(r'([A-Z]+) (\d+) c(\d+) ',l)
        if m: W[int(m[3])].append((int(m[2]),l))
    C=collections.Counter()
    for e in [e for e in ev if e[3]==2]:
        f,v,s=e[:3]; c=num[v]+base
        X=[l for ff,l in W[c] if f-o-1<=ff<=f-o+30 and not l.startswith(('NOD','OP ','TRACK'))]
        k=collections.Counter(' '.join(x for x in re.findall(r'(open \d|move \d|see \d|heard \d|hurt \d|man \d)',l)) for l in X if l.startswith('SPT')).most_common(1)
        C[k[0][0] if k else 'no big turn']+=1
        if len(sys.argv)<3 : print(e[:3],'d %.0f'%e[4],'| '+' | '.join(l[:75] for l in X[:7]))
    for k,n in C.most_common(): print('  ',n,k)
