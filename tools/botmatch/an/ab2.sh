#!/bin/bash
# ab2.sh <prefix> <lib> <secs>: n(ew) against o(ld, the cvars off), two games each
i=2; for m in n o n o; do c=""; [ $m = o ] && c="+set bot_viewguard 0 +set bot_bandagehide 0 +set bot_jumplook 0"; (DN_SEE=1 DN_POS=1 setsid ./game.sh $i $1$i$m $3 $PWD/$2 $c >/dev/null 2>&1 &); i=$((i+1)); sleep 4; done
until ! pgrep -f "game.sh [0-9] $1" >/dev/null; do sleep 5; done
for m in n o; do echo "=== $m"; for g in games/$1?$m.mvd2; do ./evd $g > ${g%.mvd2}.ev 2>/dev/null; l=${g%.mvd2}.log; echo "$g seg $(grep -aci segm $l) bad $(grep -ac BADVIEW $l) bandages $(grep -ac '): Bandaging' $l) cover $(grep -ac BANDCOVER $l) rounds $(grep -ac 'won!' $l) slow>100 $(grep -a SLOWFRAME $l | awk '$3>100' | wc -l) falls $(grep -aciE plummet $l)"; done
(cd an; python3 turn.py ../games/$1?$m.ev; python3 band.py ../games/$1?$m.ev); cat games/$1?$m.log | grep -a ^SPIN | cut -d' ' -f4- | sed 's/hp.*//' | sort | uniq -c | sort -rn | head -4; done; python3 an/mv.py $1
