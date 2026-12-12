import sys; from evlib import *; from multiprocessing import Pool
# the 2.7 s from a "Bandaging" call: moved, crouched, an enemy in sight, how much nearer the nearest enemy
def run(p):
    b=Bsp('gangsta.bsp'); F,P=load(p); R=[]; done={}
    for f,t in P:
        if 'bandaging' not in t.lower() or t[:1]=='[': continue
        for v,a in F.get(f,{}).items():
            if not v or not t.startswith('('+v+')') or a['fr']>=173 or done.get(v,-99)>f-40: continue
            done[v]=f; path=0; cr=0; los=0; n=0; d0=d1=None; pa=a; st=0; losf=[]
            for k in range(0,27):
                x=F.get(f+k,{}).get(v)
                if not x or x['fr']>=173: break
                n+=1; s=math.dist(x['o'],pa['o']); path+=s; st+=s<5; pa=x; cr+=x['top']<20
                E=[e for e in F[f+k].values() if e['team']!=a['team'] and e['fr']<173]
                sn=k%3==0 and any(math.dist(x['o'],e['o'])<2500 and sees(b,x,e) for e in E); losf.append(sn)
                d=min([math.dist(x['o'],e['o']) for e in E] or [None],key=lambda q:q or 0)
                d0=d0 or d; d1=d
            R.append((f,v,n,path,math.dist(pa['o'],a['o']),cr/n,sum(losf)/(n/3),(d0 or 0)-(d1 or 0),n<27,a['hum'],st/n,d0 or 0,losf[0]))
    return R
if __name__=='__main__':
    with Pool(6) as po: L=[r for l in po.map(run,sys.argv[1:]) for r in l]
    q=lambda i,p:sorted(r[i] for r in L)[int(p*(len(L)-1))]
    m=lambda i:sum(r[i] for r in L)/len(L)
    print('n',len(L),'path median %.0f p75 %.0f | still %.0f%% of frames | crouched %.0f%% | in an enemy\'s line %.0f%% of it, any %.0f%%, at the start %.0f%% | nearer the enemy by median %.0f p75 %.0f p90 %.0f | dead %.0f%%'%(q(3,.5),q(3,.75),100*m(10),100*m(5),100*m(6),100*sum(r[6]>0 for r in L)/len(L),100*m(12),q(7,.5),q(7,.75),q(7,.9),100*m(8)))
