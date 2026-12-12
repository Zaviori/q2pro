import re,sys,math
from collections import defaultdict
D=defaultdict(list); cur={}
for p in sys.argv[1:]:
    for l in open(p,errors='replace'):
        m=re.search(r'MVEND (\d+) c(\d+) move (\d+) kind ([23]) z2 (\S+) made (\d) dz (\S+) phase \d tries \d at (\S+) (\S+) (\S+) to (\S+ \S+ \S+) b (\S+) (\S+) (\S+) a (\S+ \S+ \S+) age (\d+)',l)
        if m: cur[m[2]]=(m[3],m[4],int(m[6]),int(m[16]),tuple(float(m[i]) for i in(8,9,10)),tuple(float(m[i]) for i in(12,13,14)),m[15],m[5]); continue
        m=re.search(r'LTAFTER c(\d+) at (\S+) (\S+) (\S+)',l)
        if m and m[1] in cur:
            c=cur.pop(m[1]); o=tuple(float(m[i]) for i in(2,3,4)); D[c[0]].append(c+(o,))
A=[x for v in D.values() for x in v]
T=sorted(x[3] for x in A); fell=[x for x in A if x[2] and x[1]=='2' and x[8][2]-x[5][2]<-40 and math.dist(x[8][:2],x[4][:2])<48]
print(len(A),'done',len(D),'moves | made %.0f%%'%(100*sum(x[2] for x in A)/len(A)),'timeout',sum(t>80 for t in T),'over 3 s',sum(t>30 for t in T),'mean %.1f s median %.1f'%(sum(T)/len(T)/10,T[len(T)//2]/10),'fell back down it',len(fell))
for k,v in sorted(D.items(),key=lambda kv:-sum(x[3]>30 or not x[2] for x in kv[1]))[:22]:
    if any(x[3]>30 or not x[2] for x in v): print(k,'kind',v[0][1],'a',v[0][6],'b',*[round(q) for q in v[0][5]],'z2',v[0][7],'n',len(v),'made',sum(x[2] for x in v),'ages',[x[3] for x in v],'ended',*[round(q) for q in v[-1][4]])
