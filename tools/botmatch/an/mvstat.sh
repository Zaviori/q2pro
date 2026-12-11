#!/bin/bash
# mvstat.sh <prefix>: made rate by kind and climb, from the MVEND lines
cd /tmp/claude-1000/s/774365189131/scratchpad/navrun/games
cat $1?.log | grep "^MVEND" | python3 -c "
import sys, collections
n=collections.Counter(); m=collections.Counter()
for l in sys.stdin:
    f=l.split(); d=dict(zip(f[3::2],f[4::2]))
    k=int(d['kind']); made=int(d['made']); dz=float(d['dz'])
    if k==1: key='jump '+('double' if d['z2']=='1' else 'single')+' dz '+('>120' if dz>120 else '56-120' if dz>56 else '<=56')
    else: key={2:'ladder up',3:'ladder down'}.get(k,str(k))
    n[key]+=1; m[key]+=made
for k in sorted(n): print(f'  {k:28s} {n[k]:4d} made {100*m[k]//n[k]:3d}%')
"
echo "  box: $(cat $1?.log | grep '^PLAN' | grep -c 'box 1 ') joint, found $(cat $1?.log | grep '^PLAN' | grep 'box 1 ' | grep -c 'found 1'); stage-1 $(cat $1?.log | grep '^PLAN' | grep -c 'box 2 ') found $(cat $1?.log | grep '^PLAN' | grep 'box 2 ' | grep -c 'found 1'); up on box $(cat $1?.log | grep -c '^BOXUP')"
