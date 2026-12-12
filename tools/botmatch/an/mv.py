import sys,re,glob,collections
for m in 'no':
    C=collections.defaultdict(lambda:[0,0])
    for g in glob.glob('games/%s?%s.log'%(sys.argv[1],m)):
        for l in open(g,errors='replace'):
            q=re.match(r'MVEND \d+ c\d+ move \d+ kind (\d) z2 (-?\d+) made (\d)',l)
            if q: k=('jump' if int(q[2])<=0 else 'double') if q[1]=='0' else 'ladder'+q[1]; C[k][0]+=int(q[3]); C[k][1]+=1
    print(m,{k:'%d/%d'%tuple(v) for k,v in C.items()})
