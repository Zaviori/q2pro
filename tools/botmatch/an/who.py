import sys; from evlib import *
F,P=load('../demo/ev.txt'); b=Bsp('gangsta.bsp')
n,lo,hi=sys.argv[1],int(sys.argv[2]),int(sys.argv[3])
for f in range(lo,hi,int(sys.argv[4]) if len(sys.argv)>4 else 1):
    a=[v for k,v in F[f].items() if n in k]
    if not a: continue
    a=a[0]; print(f,'yaw %3.0f pi %3.0f pos %s fr%d top%d w%d'%(a['y'],a['pi'],tuple(int(x) for x in a['o']),a['fr'],a['top'],a['w']),' | '.join('%s off%4d d%4d%s'%(k[-6:],off(a,v),math.dist(a['o'],v['o']),' SEE' if sees(b,a,v) else '') for k,v in F[f].items() if v['team']!=a['team'] and v['fr']<173))
