#!/bin/bash
# combo.sh <prefix>: corner shots into a wall, hard-jump chains, watch turns, falls
cd /tmp/claude-1000/s/774365189131/scratchpad/navrun/games
P=$1
for g in $P?.log; do awk '$1=="CORNER" {cd[$3]=$(NF-2); ca[$3]=$2} $1=="PSHOT" && $9==0 && ($3 in ca) && $2-ca[$3]<=20 {n++; if ($5!="man" && $7+0 < cd[$3]-64) w++} END {print n+0, w+0}' $g; done | awk -v p=$P '{n+=$1; w+=$2} END {printf "%s: corner shots %d, into a wall well short of him %.0f%%\n", p, n, 100*w/(n?n:1)}'
cat $P?.log | grep "^PSHOT" | awk -v p=$P '{for(i=4;i<NF;i+=2) d[$i]=$(i+1);
  if (d["see"]==0) {n++; if ((d["hit"]=="wall"||d["hit"]=="ground"||d["hit"]=="ceiling") && d["dist"]+0 < d["edist"]-48) w++}
  else {s++; g+=(d["hit"]=="ground"); m+=(d["hit"]=="man")}}
  END {printf "%s: shots without him in sight %d, into a wall short of him %.0f%% | in sight %d: ground %.0f%%, on a man %.0f%%\n", p, n, 100*w/n, s, 100*g/s, 100*m/s}'
# chains: after a hard jump made, how often the next piece chosen within 4 s is a hard double jump
for g in $P?.log; do awk '$1=="HARDMADE" {h[$3]=$2} $1=="DIFF" {c=$3; if (c in h && $2-h[c]<=40 && $2>=h[c]) {n++; if ($6>0 && $4>=0.6) k++} if ($6>0 && $4>=0.6) all_h++; all++}
  END {print n+0, k+0, all_h+0, all+0}' $g; done | awk '{n+=$1; k+=$2; ah+=$3; a+=$4} END {printf "  chains: next pick a hard double jump after a hard one made %d of %d (%.0f%%), of all picks %.0f%%\n", k, n, 100*k/(n?n:1), 100*ah/(a?a:1)}'
echo "  HARDMADE $(cat $P?.log | grep -c '^HARDMADE') CHAIN filters $(cat $P?.log | grep -c '^CHAIN ') back-turns caught (WATCH) $(cat $P?.log | grep -c '^WATCH ')"
cat $P?.log | grep "^FALL " | awk '{for(i=4;i<NF;i+=2) d[$i]=$(i+1); n++; if (d["guard"]!=6) {e++; t+=d["dmg"]}} END {printf "  fall damage events %d, with enemies alive %d (damage %d)\n", n, e, t}'
