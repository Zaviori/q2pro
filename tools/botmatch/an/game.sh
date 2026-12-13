#!/bin/bash
# game.sh <slot> <name> <secs> <lib> [cvars...]
S=/home/antti/q2pro-bots-scratch
h=$1; name=$2; secs=$3; lib=$4; shift 4
B=$S/b$h; rm -rf $B; mkdir -p $B/action
tar xzf $S/action.tgz -C $B/action
mkdir -p $B/action/bots/nav $B/action/demos $B/action/maps; cp $S/nav/* $B/action/bots/nav/
for p in ~/aqmapgen/ref/game/baseaq/*.pkz; do ln -sf $p $B/action/; done
cp $S/gangsta.bsp $B/action/maps/; cp $lib $B/action/gamex86_64.so
echo "// Bots" > $B/action/bots/prev_map_bots.txt
cd $B
( sleep 6; echo "mvdrecord g"; sleep $secs; echo mvdstop; sleep 2; echo quit ) | \
 timeout $((secs+40)) ~/q2pro-demo-nav/build/q2proded +set basedir $B +set game action +set net_port $((28500+h)) \
 +set bot_enable 1 +set deathmatch 1 +set teamplay 1 +set bot_countashuman 1 +set roundtimelimit 2 +set timelimit 0 +set maxclients 16 \
 +set sv_mvd_enable 1 +set sv_mvd_suspend_time 0 +set g_protocol_extensions 0 +set sv_mvd_capture_flags 0 +set sv_mvd_nomsgs 0 +set bot_demo_marks 1 \
 +set bot_skill 10 "$@" +map gangsta +sv bots 4 1 +sv bots 4 2 2>&1 | head -c 90000000 > $S/games/$name.log
mv $B/action/demos/g.mvd2 $S/games/$name.mvd2; rm -rf $B
