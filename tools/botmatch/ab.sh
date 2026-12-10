#!/bin/bash
# ab.sh <tagA> "<cvars A>" <tagB> "<cvars B>": two variants, three games each,
# side by side (slots 2-4 and 5-7)
S=/tmp/claude-1000/s/246103526612/scratchpad/navrun
D=$(dirname $(readlink -f $0))
(SLOTS="5 6 7" $D/round.sh $3 $4 > $S/$3.out 2>&1 &)
SLOTS="2 3 4" $D/round.sh $1 $2 > $S/$1.out 2>&1
sleep 5
while pgrep -f "q2proded.*2850[567]" >/dev/null; do sleep 5; done
sleep 3
for t in $1 $3; do echo "== $t"; grep -v "^bots\|^ *stock" $S/$t.out | sed 1d; done
