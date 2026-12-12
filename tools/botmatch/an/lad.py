import sys,struct,math; from evlib import *
d=open('gangsta.bsp','rb').read(); L=[struct.unpack_from('<ii',d,8+8*i) for i in range(19)]
g=lambda i,f:[x for x in struct.iter_unpack(f,d[L[i][0]:L[i][0]+L[i][1]//struct.calcsize(f)*struct.calcsize(f)])]
pl=g(1,'<ffffi'); br=g(14,'<iii'); bs=g(15,'<Hh')
LAD=[]
for fi,n,c in br:
    if not c&0x20000000: continue
    lo=[-9e9]*3; hi=[9e9]*3
    for p,_ in bs[fi:fi+n]:
        x,y,z,dd,t=pl[p]
        for i,q in enumerate((x,y,z)):
            if q>.999: hi[i]=min(hi[i],dd)
            if q<-.999: lo[i]=max(lo[i],-dd)
    LAD.append((lo,hi))
def near(o,m=3):
    for k,(lo,hi) in enumerate(LAD):
        if lo[0]-16-m<=o[0]<=hi[0]+16+m and lo[1]-16-m<=o[1]<=hi[1]+16+m and lo[2]-32<=o[2]<=hi[2]+24: return k
    return -1
def visits(F):
    fs=sorted(F); names={v for f in fs[::20] for v in F[f]}; out=[]
    for v in names:
        cur=None
        for f in fs+[10**9]:
            a=F.get(f,{}).get(v)
            k=near(a['o']) if a and a['fr']<173 and a['sol'] or a and a['fr']<173 else -1
            if k>=0 and cur and f-cur['t'][-1][0]<=5 and math.dist(a['o'],cur['t'][-1][1])<120: cur['t'].append((f,a['o'],a['y'],a['pi'],a['hum']))
            else:
                if cur and (k>=0 or f-cur['t'][-1][0]>5): out.append(cur); cur=None
                if k>=0: cur=dict(v=v,k=k,t=[(f,a['o'],a['y'],a['pi'],a['hum'])])
    return out
def still(t,r=10):
    # longest span within r units
    best=(0,0); i=0
    for j in range(len(t)):
        while math.dist(t[i][1],t[j][1])>r: i+=1
        if t[j][0]-t[i][0]>best[0]: best=(t[j][0]-t[i][0],i)
    return best
if __name__=='__main__':
    if len(sys.argv)==2:
        for l in LAD: print('ladder',*[round(x) for x in l[0]+l[1]])
    A=[]
    for p in sys.argv[1:]:
        F,P=load(p)
        for c in visits(F):
            t=c['t']; zs=[x[1][2] for x in t]
            s,i=still(t); A.append((p,c['v'],c['k'],t[0][0],t[-1][0]-t[0][0],max(zs)-min(zs),s,t[i][0],t[i][1],t[-1][1][2]-t[0][1][2],t[0][4]))
    for lab,h in(('bots',False),('people',True)):
        B=[a for a in A if a[10]==h]
        C=[a for a in B if a[5]>40]
        print(lab,'visits',len(B),'climbing',len(C),'| still 1s+ %d 2s+ %d 4s+ %d'%tuple(sum(a[6]>=q for a in B) for q in(10,20,40)),'| among climbing 1s+ %d 2s+ %d 4s+ %d'%tuple(sum(a[6]>=q for a in C) for q in(10,20,40)), 'mean time %.1f s'%(sum(a[4] for a in C)/10/max(1,len(C))))
        if len(sys.argv)==2:
            for a in sorted(B,key=lambda a:-a[6])[:40]: print('  ',a[1],'lad',a[2],'f',a[3],'len',a[4],'dz %.0f'%a[5],'net %.0f'%a[9],'still',a[6],'from',a[7],'at',*[round(q) for q in a[8]])
