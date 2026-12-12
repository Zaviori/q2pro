import sys,re,collections
# 300+ degrees one way in 2 s, from SPT lines: which state turned it
C=collections.Counter(); D=collections.Counter(); ex={}
for p in sys.argv[1:]:
    B=collections.defaultdict(list)
    for l in open(p,errors='replace'):
        m=re.match(r'SPT (\d+) c(\d+) (-?\d+) (.*)',l)
        if m: B[m[2]].append((int(m[1]),int(m[3]),m[4]))
    for c,L in B.items():
        last=-99
        for i,(f,d,st) in enumerate(L):
            if f<last+20: continue
            W=[x for x in L[i:i+20] if x[0]<f+20]; s=0
            for j,x in enumerate(W):
                s+=x[1]
                if abs(s)>=300:
                    t=collections.Counter()
                    for y in W[:j+1]:
                        k=re.sub(r' ground.*','',y[2]); t[k]+=y[1]
                    k=max(t,key=lambda q:abs(t[q])); C[k]+=1; last=f; ex.setdefault(k,(p,c,f)); break
for k,n in C.most_common(14): print(n,k,ex[k])
