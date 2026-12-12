import struct,math,re
from collections import defaultdict
class Bsp:
    def __init__(s,p):
        d=open(p,'rb').read(); L=[struct.unpack_from('<ii',d,8+8*i) for i in range(19)]
        g=lambda i,f:[x for x in struct.iter_unpack(f,d[L[i][0]:L[i][0]+L[i][1]//struct.calcsize(f)*struct.calcsize(f)])]
        s.pl=g(1,'<ffffi'); s.no=[(n[0],n[1],n[2]) for n in g(4,'<iii6hHH')]; s.lc=[l[0] for l in g(8,'<ihh3h3hHHHH')]
    def clear(s,a,b,n=0):
        st=[(n,a,b)]
        while st:
            n,a,b=st.pop()
            while n>=0:
                p,c0,c1=s.no[n]; x,y,z,d,t=s.pl[p]
                da=a[0]*x+a[1]*y+a[2]*z-d; db=b[0]*x+b[1]*y+b[2]*z-d
                if da>=0 and db>=0: n=c0; continue
                if da<0 and db<0: n=c1; continue
                f=da/(da-db); m=tuple(a[i]+(b[i]-a[i])*f for i in range(3))
                if da>=0: st.append((c1,m,b)); b=m; n=c0
                else: st.append((c0,m,b)); b=m; n=c1
            if s.lc[-1-n]&1: return False
        return True
R=re.compile(r'S (\d+) (\d+) (\d) (\S+) (\S+) (\S+) (\S+) (\S+) fr(\d+) w(\d+) sh(\d) sol(-?\d+) vh(-?\d+) (.*)\|(.*)')
def load(p):
    F=defaultdict(dict); P=[]
    for l in open(p,errors='replace'):
        if l[0]=='S':
            m=R.match(l)
            if not m or int(m[2])>31 or not m[14]: continue
            f=int(m[1]); sol=int(m[12])&0xffff
            F[f][m[14].strip()]=dict(o=tuple(float(m[i]) for i in(4,5,6)),pi=float(m[7]),y=float(m[8]),fr=int(m[9]),w=int(m[10]),sh=int(m[11]),sol=sol,top=((sol>>10)&63)*8-32,vh=int(m[13]),team=m[15].split(' vh')[0],hum=m[3]=='1')
        elif l[0] in 'PT' and l[1:2]==' ' and l.split(' ')[1].isdigit() and l.count(' ')>1:
            _,f,t=l.rstrip('\n').split(' ',2)
            if not P or P[-1]!=(int(f),t): P.append((int(f),t))
    return F,P
def adiff(a,b): return (a-b+180)%360-180
def off(a,b):
    return adiff(math.degrees(math.atan2(b['o'][1]-a['o'][1],b['o'][0]-a['o'][0])),a['y'])
def sees(bsp,a,b):
    ea=(a['o'][0],a['o'][1],a['o'][2]+(a['vh'] if a['hum'] else (a['top']-10 if a['sol'] else 22)))
    o=b['o']; h=b['top'] if b['sol'] else 32
    return any(bsp.clear(ea,(o[0],o[1],o[2]+z)) for z in (0,h-6,-18))
