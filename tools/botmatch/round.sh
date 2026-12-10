#!/bin/bash
# round.sh <tag> [cvars...]: three recorded 10-minute bots' games on gangsta
# in parallel, scored against the players' demos (score.py)
S=/tmp/claude-1000/s/246103526612/scratchpad/navrun
D=$(dirname $(readlink -f $0))
tag=$1; shift
SECS=${SECS:-600}
SLOTS=${SLOTS:-2 3 4}
for h in $SLOTS; do $D/botgame.sh $h $tag-$h $SECS "$@" & done; wait
for h in $SLOTS; do $D/sdump $S/games/$tag-$h.mvd2 > $S/games/$tag-$h.txt 2>/dev/null; done
echo "== $tag $*"
REF=$(ls $S/games/stock-*.txt 2>/dev/null | paste -sd,)
python3 -I $D/score.py ${REF:+--ref $REF} $(for h in $SLOTS; do echo $S/games/$tag-$h.txt; done)
python3 -I - $(for h in $SLOTS; do echo $S/games/$tag-$h.log; done) <<'P'
import sys
pos = play = see = fight = 0
for f in sys.argv[1:]:
    for l in open(f, errors="replace"):
        if l.startswith("POS "):
            p = l.split(); pos += 1; play += int(p[7])
            if int(p[8]):
                see += 1; fight += len(p) > 9 and int(p[9])
print(f"players' movement: openings and flows {100 * play / max(pos, 1):.0f}% of the time, fight pieces {100 * fight / max(see, 1):.0f}% of the time in a fight;"
      f" botlib's own {100 * (pos - play - fight) / max(pos, 1):.0f}%")
P
