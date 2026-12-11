#!/bin/bash
# usage: pptest.sh <lib> <prefix> [cvars]
S=/tmp/claude-1000/s/774365189131/scratchpad/navrun
LIB=$1; P=$2; shift 2
cd $S
for h in 2 3 4 5; do NAVDIR=$S/rb3/action/bots/nav DN_OP=1 LIBSO=$LIB bash tools/botgame.sh $h $P$h 420 +set bot_skill 10 +set bot_sniper_top 0.4 "$@" & sleep 3; done; wait
cd games
grep -h "^perches" ${P}2.log | head -1
echo "PERCH $(cat $P?.log | grep -c '^PERCH ') PERCHED $(cat $P?.log | grep -c '^PERCHED') PUSH $(cat $P?.log | grep -c '^PUSH ') (why1 $(cat $P?.log | grep '^PUSH ' | grep -c 'why 1') why2 $(cat $P?.log | grep '^PUSH ' | grep -c 'why 2'))"
i=0; (for g in ${P}2 ${P}3 ${P}4 ${P}5; do ../tools/sdump2 $g.mvd2 > $g.sd.txt 2>/dev/null; awk -v i=$i 'NF>=13 {$11=i} {print}' $g.sd.txt; i=$((i+1)); done) > $P.sdn.txt
awk 'NF>=13 {n++; if ($5>=128) u++; if ($9==6) {s++; if ($5>=128) su++}} END {printf "upstairs all %.0f%%  sniper %.0f%% (sniper share %.0f%%)\n", 100*u/n, 100*su/s, 100*s/n}' $P.sdn.txt
python3 ../../an/falls3.py $P.sdn.txt | head -1
python3 ../../an/climbs56.py $P.sdn.txt
for g in ${P}2 ${P}3 ${P}4 ${P}5; do echo -n "$g R $(grep -c 'RED won' $g.log) B $(grep -c 'BLUE won' $g.log); "; done; echo
echo "segfaults $(cat $P?.log | grep -c Segmentation), frames >100ms $(grep -h SLOWFRAME $P?.log | awk '$3>100' | wc -l)"
