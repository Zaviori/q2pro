import sys; from evlib import *
# track.py ev frame bot enemy: yaw, offset to the enemy, in sight, speed
F,P=load(sys.argv[1]); b=Bsp('gangsta.bsp'); f0=int(sys.argv[2]); v,s=sys.argv[3:5]
for f in range(f0-6,f0+34,2):
    x=F[f].get(v); y=F[f].get(s); 
    if not x: print(f,'-'); continue
    z=F.get(f+1,{}).get(v,x)
    print(f,'at %5.0f %5.0f %4.0f spd %4.0f dir %4.0f yaw %4.0f top %d sh %d'%(*x['o'],10*math.dist(x['o'][:2],z['o'][:2]),math.degrees(math.atan2(z['o'][1]-x['o'][1],z['o'][0]-x['o'][0])),x['y'],x['top'],x['sh']), '' if not y or y['fr']>=173 else 'off %4.0f d %4.0f %s'%(off(x,y),math.dist(x['o'],y['o']),'SEES' if sees(b,x,y) else ''))
