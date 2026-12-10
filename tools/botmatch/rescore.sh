#!/bin/bash
# rescore.sh <tag>...: score the recorded games of each tag again
S=/tmp/claude-1000/s/246103526612/scratchpad/navrun
D=$(dirname $(readlink -f $0))
R=$(ls $S/games/stock-*.txt | paste -sd,)
for t in "$@"; do
  echo "== $t"
  python3 -I $D/score.py --ref $R $S/games/$t-[0-9].txt | sed 1,2d
  grep -h "players' movement" $S/$t.out 2>/dev/null
done
