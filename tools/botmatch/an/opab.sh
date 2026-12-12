#!/bin/bash
# opab.sh <prefix> <lib> <secs>: n/o/n/o, ladder openings forced
export DN_SEE=1 DN_OP=1 DN_POS=1; i=2; for m in n o n o; do c=""; [ $m = o ] && c="+set bot_openladder 0 +set bot_ladderoff 0 +set bot_ladderkeys 0 +set bot_laddertop 0 +set bot_ladderwait 0"; ( ${OPL:+env DN_OPLAD=1} setsid ./game.sh $i $1$i$m $3 $PWD/$2 $c >/dev/null 2>&1 &); i=$((i+1)); sleep 4; done
until ! pgrep -f "[g]ame.sh [0-9] $1" >/dev/null; do sleep 3; done
for m in n o; do echo "=== $m"; for g in games/$1?$m.mvd2; do ./evd $g > ${g%.mvd2}.ev 2>/dev/null; l=${g%.mvd2}.log; echo "$g seg $(grep -aci segm $l) bad $(grep -ac BADVIEW $l) rounds $(grep -ac 'won!' $l) slow $(grep -a SLOWFRAME $l | awk '$3>100' | wc -l) falls $(grep -aciE plummet $l)"; done; (cd an; python3 oplad.py ../games/$1?$m.log; python3 lad.py ../games/$1?$m.ev); done
