#!/bin/bash
# ab.sh <prefix> <lib> <secs>: team 1 M4s against team 2 with two snipers; rule on (o) / off (f) for team 1
i=2; for m in o f o f; do t=1; [ $m = f ] && t=9; (DN_SNTEAM=2 DN_SHY=$t DN_SEE=1 setsid ./game.sh $i $1$i$m $3 $PWD/$2 >/dev/null 2>&1 &); i=$((i+1)); sleep 4; done
until ! pgrep -f "game.sh [0-9] $1" >/dev/null; do sleep 5; done
for g in $1{2o,4o,3f,5f}; do ./evd games/$g.mvd2 > games/$g.ev 2>/dev/null; echo "$g seg $(grep -ci segm games/$g.log) goes $(grep -c '^SHYPLAN.*goes' games/$g.log) help $(grep -c SHYHELP games/$g.log) farfire $(grep -c '^SHYFIRE.* t1 ' games/$g.log) | $(grep -hoE '(Police|Crazies) won!' games/$g.log | sort | uniq -c | tr '\n' ' ') slow>100 $(grep SLOWFRAME games/$g.log | awk '$3>100' | wc -l)"; done
cd an; python3 shyab.py $1
