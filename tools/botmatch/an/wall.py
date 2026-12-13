import sys,math; from evlib import *; from multiprocessing import Pool
# wall.py ev...: how often a view ends at a wall close by, with no shot within a second (bots and people apart)
def run(p):
    b=Bsp('gangsta.bsp'); F,P=load(p); fs=sorted(F); R={}
    shot={}
    for f in fs:
        for v,a in F[f].items():
            if a['sh']: shot.setdefault(v,[]).append(f)
    import bisect
    for f in fs[::3]:
        for v,a in F[f].items():
            if a['fr']>=173 or a['top']<0 or (a['sol']==0 and not a['hum']): continue
            s=shot.get(v,[]); i=bisect.bisect_left(s,f-10)
            if i<len(s) and s[i]<=f+10: continue
            e=(a['o'][0],a['o'][1],a['o'][2]+(a['vh'] if a['hum'] else 22))
            cp=math.cos(math.radians(a['pi'])); d=(cp*math.cos(math.radians(a['y'])),cp*math.sin(math.radians(a['y'])),-math.sin(math.radians(a['pi'])))
            r=R.setdefault(a['hum'],[0,0,0,0])
            r[0]+=1
            for k,q in enumerate((100,200,400)):
                if not b.clear(e,tuple(e[i]+d[i]*q for i in range(3))): r[1+k]+=1
    return R
if __name__=='__main__':
    with Pool(6) as po: L=po.map(run,sys.argv[1:])
    for h,lab in((False,'bots'),(True,'people')):
        t=[sum(R.get(h,[0,0,0,0])[k] for R in L) for k in range(4)]
        if t[0]: print('%-6s frames %6d  view stopped within 100: %4.1f%%  200: %4.1f%%  400: %4.1f%%'%(lab,t[0],100*t[1]/t[0],100*t[2]/t[0],100*t[3]/t[0]))
