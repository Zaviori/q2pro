import sys,re,math,collections
# snhit.py log...: the bots' sniper shots - on him or not (SNIPE lines), flicks, peeks, and who won the kills
n=hit=0; fl=pk=0; ends=collections.Counter(); kills=collections.Counter()
for p in sys.argv[1:]:
    for l in open(p,errors='replace'):
        m=re.match(r'SNIPE \d+ c\d+ mode (\d) spread \d+ ducked \d speed (\S+) err (\S+) dist (\S+) see (\d)',l)
        if m:
            n+=1; hit+=float(m[4])*math.sin(math.radians(float(m[3])))<16
        elif l.startswith('FLICK '): fl+=1
        elif l.startswith('PEEK '): pk+=1
        elif l.startswith('PEEKEND '): ends[l.split()[3]]+=1
        elif 'sniper bullet' in l or 'picked off' in l or 'sniped' in l.lower(): kills['sniper']+=1
        elif "'s M4" in l or 'MP5' in l: kills['auto']+=1
print('sniper shots %d, within a body of him %.0f%%; flicks %d; peeks %d, ended %s; kills by the rifle %d, by M4/MP5 %d'%(n,100*hit/max(1,n),fl,pk,dict(ends),kills['sniper'],kills['auto']))
