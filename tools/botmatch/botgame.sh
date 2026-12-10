#!/bin/bash
# botgame.sh <slot 2..5> <name> <seconds> [cvars...]: one recorded bots' game on gangsta
# -> $S/games/<name>.mvd2 and $S/games/<name>.log; MAP=<map> for another map (its nav set in $S/nav or $S/r1)
S=/tmp/claude-1000/s/246103526612/scratchpad/navrun
h=$1; name=$2; secs=$3; shift 3
M=${MAP:-gangsta}
# LIB=stock: the upstream bots (aqtion's library, its own generated nav)
B=$S/b$h
if [ ! -d $B/action ]; then
  mkdir -p $B/action/bots/nav
  for f in $S/b2/action/*; do n=$(basename $f); [ "$n" = bots ] || [ "$n" = demos ] || ln -s $(readlink -f $f) $B/action/$n; done
fi
if [ "$LIB" = stock ]; then
  ln -sfn /tmp/claude-1000/s/246103526612/scratchpad/stock/build/gamex86_64.so $B/action/gamex86_64.so
  rm -f $B/action/bots/nav/$M.*
  set -- +set bot_navautogen 1 "$@"
else
  ln -sfn ${LIBSO:-$S/base5/action/gamex86_64.so} $B/action/gamex86_64.so
  if [ -e $S/nav/$M.nav ]; then cp $S/nav/$M.* $B/action/bots/nav/; else cp $S/r1/action/bots/nav/$M.* $B/action/bots/nav/; fi
fi
mkdir -p $S/games $B/action/demos
echo "// Bots" > $B/action/bots/prev_map_bots.txt
rm -f $B/action/demos/g.mvd2
cd $B
( sleep 6; echo "mvdrecord g"; sleep $secs; echo mvdstop; sleep 2; echo quit ) | \
  DN_POS=1 DN_OP=1 DN_SEE=1 timeout $((secs + 40)) /home/antti/q2pro-demo-nav/build/q2proded +set basedir $B +set game action \
  +set net_port $((28500 + h)) +set bot_enable 1 +set deathmatch 1 +set teamplay 1 +set bot_countashuman 1 \
  +set roundtimelimit 2 +set timelimit 0 +set maxclients 16 +set sv_mvd_enable 1 +set sv_mvd_suspend_time 0 +set g_protocol_extensions 0 +set sv_mvd_capture_flags 0 +set sv_mvd_nomsgs 0 +set bot_demo_marks 1 "$@" \
  +map $M +sv bots 4 1 +sv bots 4 2 2>&1 | grep -v "^OPF" | head -c 40000000 > $S/games/$name.log
mv $B/action/demos/g.mvd2 $S/games/$name.mvd2
