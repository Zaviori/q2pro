#!/bin/bash
# ltab.sh <prefix> <lib> <secs> : drill, cvar sets given after as quoted strings
p=$1 l=$2 t=$3; shift 3; i=2
for c in "$@"; do (DN_LADTEST=1 DN_POS=1 setsid ./game.sh $i $p$i $t $PWD/$l +set roundtimelimit 10 $c >/dev/null 2>&1 &); i=$((i+1)); sleep 4; done
until ! pgrep -f "[g]ame.sh [0-9] $p" >/dev/null; do sleep 3; done
i=2; for c in "$@"; do echo "=== $c"; python3 an/lt.py games/$p$i.log; i=$((i+1)); done
