# Bots that move and fight like players (MVD bots)

Experimental work on the `demo-nav` branch, pushed as
`experimental-mvd-bots`. Bots learn the map and their movement from
players' MVD2 demos, then play with player physics. It started from
upstream issue #295 (actionquake/q2pro), gangsta being the map worked on
and measured. Everything here is in `src/action/botlib/` and
`src/action/acesrc/acebot_ai.c` unless named otherwise.

## What the bots get from the demos

`sv nav_demos [count] [save]` reads the players' demos
(`src/shared/mvdpath.c` parses them; `botlib_demonav.c` uses it) and
writes, under `bots/nav/`:

| File | What |
| --- | --- |
| `<map>.nav` | nodes placed where players stood, neighbours under 96 units linked, players' short drops kept |
| `<map>.moves` | players' jumps, double jumps and ladders, as moves between nodes (`botlib_moves.c`) |
| `<map>.routes` | players' LIGHTS-to-first-shot routes (`sv nav_routes`, `botlib_routes.c`) |
| `<map>.openings` | players' round starts, replayed 1:1 from a spawn (`botlib_opening.c`) |
| `<map>.flows` | 30-frame pieces of players' movement per 96-unit cell, chained between |
| `<map>.fights` | the players' feet in a fight, played under the bot's own aim |

A round is read from LIGHTS until it is decided: half a second after the
last man of a team is down, or after "The round is over" (a round that
ends on time). Until 11 Dec 2026 the reader ran on to the next LIGHTS,
and a fifth of every player frame learned from was the 14 s after a
round was decided - the survivors' walkabout with nobody to shoot them:
59% of the players' damaging falls, and a third of the double jumps used
(the moves made 1214 jumps, 352 double, out of 64 gangsta demos; 895 and
233 now). Every file above has to be made again after a reader change.

The **look field** (`BOTLIB_LookField`) is where players look from each
place and way of moving; bots look there when nobody is in sight. Their
crouching follows the players' crouching the same way (`bot_crouchfield`).

The order of preference: an opening at round start, then flows, then fight
pieces in a fight, and botlib's own paths only where the players left
nothing.

## Physics

`bot_realkeys` (1, since 11 Dec 2026): bots move by their keys alone, as
a player's client does. Nothing sets or adds to a bot's velocity: no
launch aimed at a landing, no second kick in the air, no air steering past
what the keys give, no jump boosts, ladder speeds or braking. Before it,
3.7% of bot frames had their velocity set by hand. With 0 the old way
comes back, described below for reference.

- Replays (openings, flows) press jump on the recorded player's takeoff
  frames and keep it pulsing in the air through a hop chain, so a ledge
  met while rising gives a real double jump. The keys steer toward the
  recorded track in the air as well (about 30 u/s a frame, what the air
  control gives).
- Nav-graph jumps run up and jump on the line. A jump needing more speed
  than running gives (the recorded run-up over 315 u/s) is hopped to, as
  players do: from up to 400 behind, each hop strafed for speed, the last
  timed to land on the takeoff and jump again as it lands. A backing-up
  that stands still (a wall behind) runs from where it is. A takeoff up on
  a box over the bot (24 and more above it, within 260) is planned as two
  jumps: up onto the box toward the takeoff, still moving, then the move's
  own off it; with no plan found it counts as failed, and three failures
  and the bots take another way for the rest of the map.
- Nav-graph jumps are planned (`bot_jumpplan`, 11 Dec 2026): near the
  takeoff the bot steps the game's own player movement ahead from its
  exact state - the run-up, the takeoff step, the jump let go and pressed
  again so the step touching ground or a lip's top jumps again (the
  double jump: 270 on the rise left; players touch rising at 64-162 u/s,
  their second press 0-90 ms before, from a command log of one player's
  double jumps) - over a few ways of steering (at the landing, coasting,
  strafed for speed), and keeps the first that comes down on the landing
  and stops there. Its commands are then the bot's, step for step: the
  same movement makes the same jump. A push of over 6 units (a shot, a
  player in the way) lets the plan go. A search is capped at 8000 steps
  (2600 on average). Double jumps made rose from 55% to 70% (87% of the
  planned ones), single jumps to 79%.
- **Falls** (`bot_fallsafe` 1, 11 Dec 2026): players survive a damaging
  fall (over 540 u/s down, 188 units of free fall) 0.032 times a minute
  in live rounds, the bots did 0.29. Three guards: drop links over 180
  down cost the path finder 8 times their length; a replayed piece with
  such a fall in it is never chosen, and one walking the bot off such an
  edge is let go (the falls were mostly at pieces' seams); and
  `BOTLIB_FallGuard` steps the bot's keys a second ahead before a jump
  (also at a hop chain's landing inside the frame) or at an edge, and a
  damaging landing takes the jump away and brakes. It lets the drop be
  where the players take one: nobody left alive on the other team, an
  enemy below busy firing at someone else, or one the bot has hit for 40
  and more in the last 5 s (`BOTLIB_NoteHit`: its own "You hit..." lines,
  not his health) - finishing him is worth a hurt leg. Jump moves and
  planned jumps are their own (the landing is known), and a drop the nav
  path leads down is taken.
- `bot_substeps` (8): each bot command runs as several pmove steps, like a
  client's 25 ms frames; at 10 Hz a bot jumped only 33 high.

A/B, 12 x 420 s at skill 10 (one team with it, then the other): the
real-keys team won 70 rounds to 49. Its nav jumps are made less often
(63% against 78%, double jumps 40% against 82%): the old launch reached
takeoffs from below and corrected every flight.

The old way (`bot_realkeys 0`):

- **Launch:** velocity set as a jump leaves the ground, aimed at the
  landing, capped at `bot_jump_vz` / `bot_launch_vz` (280) up unless the
  recorded player's own was higher; more is a double jump in two (off at
  270, a second kick 0.1 s later), checked along its arc (`mv_arc_to`);
  `bot_launch_slack` (60), `bot_arc_xy` (400).
- **In flight:** a launched arc steered on to its landing (`mv_steer`),
  the landing speed capped (`bot_dj_landspeed` 160).
- A failed launch bars recorded pieces starting within 48 units of that
  spot for 3 s.

## Skill

`!botskill` / `bot_skill` (the server runs 10). Over 5 the bots lean to
harder jumps and pieces (`bot_hardjump` 0.8, `bot_hardbias` 1,
`bot_pathskill_base` 0.3 + `bot_pathskill_step` 0.07 per point); they keep
a piece going through a sighting longer (`bot_keepmax` 1.5 s,
`bot_keepnear` 384). Over 7 they no longer switch to throwing knives
(`bot_knifeskill` 7). `!botskill` re-picks every bot's loadout; skill 10 is
mostly M4/MP5, the sniper rifle 10% (`bot_sniper_top`).

## Seeing, aiming and firing

| Setting | Default | What |
| --- | --- | --- |
| `bot_fov` | 1 | notice only inside the view: 50 degrees either side, 40 up/down |
| `bot_periph`, `bot_periph_delay` | 75, 0.4 | an enemy in sight unbroken 0.4 s within 75 degrees is noticed too |
| `bot_seeparts` | 1 | an enemy's middle, head or legs in sight counts (it was eye to eye only); the bot aims at the part it sees |
| `bot_hearskill`, `bot_hear_steps`, `bot_hear_shots`, `bot_hear_lead` | 5, 1000, 2000, 1.5 | over skill 5, with nobody in sight, turn to the nearest enemy heard (steps without slippers, shots without a silencer, in the PHS), at the first point on his way within 1.5 s the bot can see |
| `bot_avoid`, `bot_flank`, `bot_huntlate` | 0.2, 0.3, 8 | the fight decision: let him be, flank, or fight |
| `bot_onhim` | 25 | over skill 7, an enemy already within 25 degrees of the aim is fought, never flanked or let be |
| `bot_snapfire2` | 20 | one passed up is still shot when he comes within 20 degrees of the aim, inside 1500 units |
| `bot_spray` | 10 | fire cone by skill, 2 degrees at 10 |
| `bot_firebody` | 20 | and at least the angle that lands on his body at his distance |
| `bot_firehold` | 3 | that cone x3 while an M4 or MP5 is firing (a held trigger) |
| `bot_cornerfire_base`, `bot_cornerfire_step` | 0.1, 0.06 | corner fire: a man in the fight gone behind cover may peek back - the bot holds its aim on the edge he went behind (from his last sighting along his way, chest high, the last point its eye still has a clear line to: past the corner, not into it) 0.6-1.5 s, and with the chance (0.7 at skill 10) fires at it: rifles and pistols sprayed, shotgun within 600 and handcannon within 400 once, the sniper once a moment on, knives thrown (aimed up for the drop); out of ammo with knives on it, it pulls one and throws it. Took over `bot_keepfire2` (0.5 s at where he was, always) |
| `bot_flick`, `bot_turnaccel` | 2, 18 | turn rate; over skill 7 up to x2 faster on to a man in sight |
| `bot_aimhold`, `bot_aimjitter` | 2.5, 1 | a resting hand: small corrections not made, a little jitter |

**Rifles fire crouched** (`bot_riflecrouch` 1): players fire an M4 or MP5
crouched 72% of the time in live rounds, 6% standing still, 16% running.
Over skill 5 a bot with one goes down whenever it is firing or has a man
in sight, and holds the fire until it is down; it stays up only to shoot
over a ledge (him seen from the standing eye, not the crouched one). A
nav jump move under way on the ground is let go for the fight; in the air
it holds fire. At skill 10: 86-90% crouched, from 54% (11 Dec 2026). The
standing shots left are mostly the players' own, replayed in openings.

One aim bug mattered most: `BOTLIB_Look` returned until the view was
within 2 degrees of an old look target, so it never turned to the enemy
(fixed in 15e25cc8). In-sight firing went 9% to 37% with it.

## Results, skill 10 on gangsta

| | Start | Now | Players |
| --- | --- | --- | --- |
| Firing frames per alive minute | 32 | 63-79 (noisy) | 83 |
| M4 firing frames per minute held | - | 77-94 | 142 |
| Time holding the knife | 10% | 0% | 5% |
| Median first shot after ACTION | 7.5 s | 3-4.6 s | 1.1 s |
| Bursts (gaps over 1 s) per alive minute | - | 6.5-7 | 12.2 |
| Jumps landed (nav moves) | 72% | 74%, double jumps 81% | - |
| Launches over 300 up / over 400 across | 33% / 24% | about 16% / 13% | 3% / 4% |

A/B tests (one team on a change, six 7-minute games, rounds won):

| Change | Rounds |
| --- | --- |
| body-wide fire cone, no knife, keep firing 0.3 s | 27-22 |
| held trigger, flick, keep firing 0.5 s, on top of that | 29-22 |
| visible parts, snap fire at passed-up enemies | 29-26 |
| hearing, aimed at him through the wall | 29-19 |
| periphery, on-him rule, snap fire 20, hearing aimed ahead | 38-16 |

The last row's firing-rate numbers are not measured yet. The first
hearing version made first shots later (4.6 s) and cut firing (63 a
minute) despite its win; the aimed-ahead version did not improve the aim
at the first sighting (28 degrees median, unchanged).

## Open

- **First shot and bursts** are still the biggest gap with players. 55%
  of a bot's first sightings in a round are gone within 0.3 s, taken a
  median 28 degrees off its aim; players' first shots are 59% within 5
  degrees, so they are aimed where the enemy appears before he does. The
  look field should already do that and does not, enough.
- About 15% of bot jumps measure 300-360 up, though every launch the code
  sets is 280 or less: a sampling offset in the 10 Hz demos, or jumps
  pressed on slopes. Not traced.
- Height: players are upstairs (z 128 or more) 37% of the time, bots
  about 20%.
- Prefiring is not missing: players fire at nobody within 30 degrees in
  14% of their firing frames, bots in 19%.

## Session of 11 Dec 2026 (the second half): where it stands

Pushed as one commit, `6f6949c8` "experimental changes", on
`origin/experimental-mvd-bots`; the commit-by-commit history of it is
the local branch `demo-nav-detail` (19 commits, c559d18e at the top).
The AWS server runs this library (c559d18e = 6f6949c8), with the nav set
`bots/nav/gangsta.*` rebuilt by d8cedae0 (2220 moves, 509 climbing over
60 - the players' jumps the nav build used to refuse). Backups of every
earlier library sit beside it in `/opt/aqtion/action/` as
`gamearm64.so.bak-*-20261211`.

What went in, each with its switch (0 turns it off on a live server
with rcon, no restart):

| Switch (default) | What |
| --- | --- |
| `bot_role_rush` 150, `bot_role_hold` 0.5, `bot_role_time` 12, `bot_role_switch` 0.25 | rush / hold / sniper roles for the round's first seconds, rated from the players' openings |
| `bot_push` 0.85 | two on one, or more of us near than of them: push together, on one foe |
| `bot_perch`, `bot_stayup` 0.6, `bot_sniperhigh` | snipers and holders to high ground, kept there |
| `bot_climbkeep`, `bot_climbsync`, `bot_climbhand`, `bot_ladderjump`, `bot_boxstage` | climbs finished through a sighting, ladders caught by a jump, box jumps in two stages |
| `bot_ledge` 0.5 (0.9 at skill 10), `bot_ledge_count` 30, `bot_ledge_skill` 1 | passing the takeoff of a climb players used: up it, the skilled more often and the hardest in reach |
| `bot_hardbias`, `bot_hardchain` 0.6, `bot_hardchain_diff` 0.8 | the skilled take hard pieces; after a hard jump, the next one hard too (21% -> 58%) |
| `bot_wallview` 96 | no standing facing a wall |
| `bot_watch` 3, `bot_watchcone` 60 | the view kept within 60 degrees of a man seen in the last 3 s |
| `bot_roof`, `bot_roofpeek(_sound)` 0.5, `bot_roof_hold` 1, `bot_roofstay` 0.5, `bot_roofedge` | roofs (read from the map: sky over, a drop near): the middle held 1-3 s, peeks with him known, no edge trips for nothing |
| `bot_burst_range` 800, `bot_burst_pause` 1 | M4/MP5 at range: bursts, a 1.5-3 s pause, to cover |
| `bot_glimpse_range` 1000, `bot_glimpse_time` 1.5, `bot_glimpse_long` 0.25 | a far glimpse: a short first burst, then after him (not snipers, not on a roof) |
| `bot_opencommit` 0.7, `bot_openmag` 0.5 | the opening run on through a sighting, firing, half the magazine kept |
| `bot_cornermargin` 16, `bot_cornerwall`, `bot_cornerclear` 12, `bot_blindgate` | corner fire into the open beside the edge; no shot at a man out of sight that meets a wall or a teammate |
| `bot_pistolcrouch` 300, `bot_aimeye`, `bot_aimeye_z` 22 | pistols fought crouched past 300; aim taken from the eye |
| `bot_pistolaim` **0** | the pistol's real-view gate - OFF: at range it left pistol bots crouched facing each other, not firing (seen live 11 Dec) |
| `bot_fallsafe_v` 500 | fall guard margin |
| `bot_sniperaim` | sniper fires on its chest only |

`!resetmap` in chat restarts the map (anyone, once in 10 s).

Last measures (four 7-minute bot games, skill 10, against the 64 newest
gangsta demos' players): climbs over 56 up 2.8/min (players 2.8), over
120 1.57 (1.83); roof middle 48% of standing (45%), time on roofs 21%
(31%), edge trips followed by a shot 33% (58%); pause between bursts at
1000+ 1.5-2.3 s (2.3), shots per burst 3 (6-7); corner shots into a
wall 0% (were 66%); damaging falls survived 0.10-0.20/min (0.032).

**Open, for next time:**
- Corner prefire is now rare (64 clean shots in four games against about
  235 before): `bot_cornerclear` may be too strict.
- Roofs: bots are up 21% of the time against 31%, and still walk to the
  edge without a shot two times in three - the bot library's own paths;
  `op_by_roof` only filters the pieces.
- Bursts at range are 3 shots against the players' 6-7: the sight breaks
  them up (the aim leaves him for a frame).
- Falls: what is left is mostly after the round is decided (the guard
  allows it then, as players come down) and 10-30 damage drops.
- Asked and checked, nothing to build: players in 2v1 / 3v1 do not
  surround (angle at the lone man 57 / 63 deg against 53 in 2v2) and
  have no common spot to go to (top spot 3-8% of them, even by where
  he is); they close in slowly (1370 -> 970 units over 12 s).
- Temporary debug to strip before anything goes upstream: SNIPE, PERCH*,
  PUSH, ROLE*, CLIMBHAND, VIEW/VIEWPLAYERS/view_src, LAD, REJ, BOXUP,
  LEDGE*, CHAIN/HARDMADE, WATCH, ROOF/ROOFDBG/ROOFNODE (roof_dump),
  BURST, GLIMPSE, FALL (p_view.c), FALLG reasons (fg_why), PSHOT
  (p_weapon.c pshot_probe, BOTLIB_CornerAimDist), the old-aim switch
  (`bot_cornermargin` < 0), SLOWFRAME/PROF, MVEND/PLAN, CORNER, HIT,
  and the DN_* gates.

**How to pick up:** the test is `tools/botmatch/pptest.sh <lib> <prefix>
[cvars]` (four staggered 420 s games on slots 2-5, skill 10,
`NAVDIR=rb3`, DN_OP on), then the scripts in `tools/botmatch/an/`
(they carry this session's scratch paths in `S=`; the scratch dir is
temporary - rebuild `players2.txt` with `sdump` from the 64 demos and
the nav set from the server):
`combo.sh <prefix>` (corner shots, pistol shots, chains, watch, falls),
`climbs56.py`, `falls3.py`, `falldetail.py`, `mvstat.sh` (made rate by
move kind), `bursts.py` (bursts by range), `roofplay2.py` and
`roofpull.py` (with `gangsta-roofnodes.txt`, the roof nodes the map
check finds: 924), `sit.py`, `sit2.py` (game situations). Deploy:
rsync `src/` to the server, `ninja gamearm64.so`, back up, install,
restart, then 150 s of `bot_countashuman 1` and the journal's SLOWFRAME,
and `bot_countashuman 0` in the same command - only with nobody on.

## 12 Dec 2026: the broken view, and shot at

- **The view at 0 0.** `max(random(), 1e-6f)` in the aim jitter drew
  random() twice (a macro); a 0 the second time, about once in 33000
  fight frames, left the drift not a number for good. That bot then
  looked map east, stood still and held fire whenever it had a man in
  sight, until the server restarted: five of seven after a night up.
  Fixed, the drift and the sent view guarded ("BADVIEW" in the log: it
  happened again, from somewhere else). Forced (the draw 0 once in 100):
  72% of the frames with a man in sight at 0 0 before, 0 after. Short
  test games never show a fault like this: look at a demo from a server
  that has been up for a day.
- **Server demos have no player state for bots**; their entities have
  position and angles (yaw in 1.4 degree steps). A view sitting at exactly
  yaw 0 pitch 0 is the mark of the fault above.
- `bot_undershot` 1: a shot along a line within a body of the bot sends it
  off the spot, 0.8-1.4 s, to cover or sideways (players move 143 units in
  that second and are crouched 26% of it). Not a rifle bot with a
  non-sniper in sight. One team only (`DN_DODGE=<team>`), four 480 s games
  with snipers at 0.6: 21 rounds to 12.
- `bot_hurtturn` 1: hit (8 and more) by a man it does not see, the bot
  lets go of the recorded piece - it played on, back turned, with nobody
  in sight - and turns to him. Shot at with its back turned, facing him
  1 s on: 72% (39 cases), 58% before (34), players 42-50%.
- Temporary: the DODGE print and the `DN_DODGE` gate.

## 12 Dec 2026: no fight with a far sniper

Played against on the server (12:59-13:04, gangsta): the 9 sniper kills
measured in the demo were at 1088-1560 units but one (723), the bots
crouching, standing or shooting back with M4s. `bot_snipershy` (1): a bot
without a sniper rifle does not take on a man with one past
`bot_snipershy_range` (800; a fight begun closer is kept to 950).
`BOTLIB_SniperFar` is the test, asked in `BOTLIB_FindEnemy` ahead of every
shortcut that forces a fight (hurt by him, on its aim, same sighting), in
botlib_ai.c's hurt-by check and by the roof peeks. Instead
`BOTLIB_SniperShun` runs it out of his sight (the dodge) and `shy_try`
plans a way up to where it last saw him over the players' pieces
(`pl_make` with `close`: to within 550, dear where he sees the way; none
all the way, the nearest hidden place 300 nearer). It goes on for him 8 s
after last seeing him.

Exceptions: a teammate in his sight within 500 of him - then it shoots
with the chance `bot_snipershy_help` (0.35, rolled per fight) - and a leg
shot bot, which can not get away. Bots with the sniper rifle are as before.

Measured, 4 M4 bots against 2 snipers and 2 M4s, 4 games of 450 s each
way: killed by a sniper past 800 6 times (rule on) against 26, by a sniper
at any range 28 against 59; frames firing at one past 800 100 against 517,
the 51 looked at all being the exceptions; within 700 of him in 12 s after
51% of the sightings against 40%. Rounds 24-8 against 22-12: no more than
noise (no snipers and no rule in play gave 12-8 and 6-12). The players
themselves do shoot at far snipers (55% within 2 s past 800, 20 demos):
the rule is the user's wish, not the players' numbers.

## 12 Dec 2026: no back to him, no spinning, hidden while bandaging

From the server demo of 14:09-14:55 and 20 player demos (`turn.py`,
`band.py`; "spin" is 300 degrees one way within 2 s):

- **Spinning**: bots 2.5 a minute alive, players 0.19. 85 of 100 were the
  jumps of `botlib_moves.c`: the view went where the feet went, so round
  180 to back up for a run-up, 180 again to run at it, again each failed
  try, and off every wall in the air; a planned jump played back its
  computed yaws (up to 170 degrees in a tenth). `bot_jumplook` (1): the
  view stays on the landing, the keys turned to give the same push -
  `BOTLIB_MovePlanStep` too (the plan holds: 32 of 280 off it, 54 of 320
  before). The rest is capped by `bot_spinmax` (200 degrees in 2 s).
- **Back to a man in sight** within 3 s of facing him: bots 8-10%, players
  2.2%. The watch (`bot_watch`) knew only the man it had fought, not one it
  let be, flanked or would not fight (a far sniper). `BOTLIB_ViewGuard`
  (`bot_viewguard` 1) is the last word on the view out of a fight, for
  anyone seen in the last 3 s (`BOTLIB_ManWatched`). Ladders near the pole
  are left alone: they are climbed by the view on them.
- **Bandaging** (`bot_bandagehide` 1): not begun in the open, to cover if
  an enemy has the line, no new pieces and no path while it lasts; except
  with a teammate within 1000 fighting a man within 1500. Before, it went
  on with whatever it was doing, the hunt too, at a crouch. The players'
  calls: an enemy's line open to them 8% of the time.

Local games, 2 x 420 s each way: spins 0.23 against 3.53 a minute, backs
3.3% against 10.2%, way gone while bandaging 36 against 247 units, jumps
made 249 of 335 against 271 of 438. One team only, 4 x 500 s: 30 rounds to
15, all four games.

## 12 Dec 2026: stuck on ladders

From the server demo of 18:25-18:33 (a bot hung 5.3 s half way up one) and a
drill that has the bots do every ladder of the `.moves` in turn
(`tools/botmatch/an/ladtest.patch`, `ltab.sh`, `lt.py`; `lad.py` finds the
stops at ladders in any demo, `oplad.py` the openings' climbs). Found:

- **Openings with a ladder** (283 climbs in 270 of gangsta's 1600) had no
  ladder code: the bot pushed at the foot till it was let go as "lost".
  `op_tag_ladders` finds them at the load, `op_ladder` hands the climb to
  `botlib_moves.c` (`BOTLIB_LadderBegin` / `Run`), the piece's clock waiting
  (`bot_openladder` 1). Forced to such openings: 55 of 56 up in 1.5 s (the
  players' 1.5), 28 of 71 before.
- **A landing part way up, off to the side**: the player movement holds a
  body to a ladder as long as its view has one ahead, and the view turned to
  the landing still had. `bot_ladderoff` (1) looks the nearest way that lets
  go.
- **Keys before the view had come round** pushed the bot off the ladder:
  `bot_ladderkeys` (1) works them out from the view it has.
- **Two on one ladder**: the lower pushed up into the other's feet and
  neither could move. `bot_ladderwait` (1): the lower one backs down.
- **The top**: some "got off here" spots are over the ladder, with no
  foothold; steered at, the bot fell back down. `bot_laddertop` (1) takes
  floor past the edge. (Always aiming past it was worse: 23 time-outs.)
- A pole come at from its far side (40 units from where players hold on)
  was pushed at, not climbed; a climb down was over before it began where
  the ledge is lower than the hold; dead bots drifting by "failed" ladders,
  and three failures take one off the paths.

The drill, 300 s: time-outs 9-15 of 770 to 1-2 of 800, falls back down
20-30 to 7. Ordinary games, 2 x 900 s each way: stops of a second or more at
a ladder 0 against 3, openings' climbs 9 of 9 against 2 of 8; spins, backs
and falls as they were.

## 13 Dec 2026: one sniper a team, the sniper's shot, views, plan cost

Checked first: the server demo of 13:19-13:27 UTC (a player in it) has no
bot stopped a second at a ladder (5 climbs; the demo before had the 5.3 s
hang). Then, all local, gangsta, skill 10:

- **Slow frames on the server** (75 over 15 ms in those 8 minutes, worst
  63) are mostly the jump planner: a search that fails runs its whole
  budget, 8000 steps of the player movement, and ran again every frame of
  the run-up - found one time in 22. A failed plan is now the run-up's one
  try (`bot_planretry` 1: as before). 3 x 420 s each way: frames with 4000
  steps or more 78 a game to 58, two such on end 26 to 5, jumps made the
  same. The box takeoffs' double search (up to 13000) is still there.
- **One sniper a team** (`BOTLIB_TeamSnipers`, at LIGHTS before the spawn;
  `bot_teamsniper` 1, `bot_teamsniper_min` 4): players and bots counted;
  none - a bot takes the rifle and keeps it; more than one - bots give
  theirs up, never a player's. The openings' roles do not know of the
  players yet (`op_role_pick` counts bots only).
- **The sniper's shot** (`bot_sniperflick` 1, botlib_ai.c): the scoped rifle
  has no spread at any speed and players fire it moving (19554 shots in 64
  demos: 42% passing through, 22% out and back by a median 127 units, 0.6%
  stood; 14.2 shots a minute carried, 24% of them a kill). The bots moved
  as much and fired 2.3 a minute: their aim wanders 2-6 degrees round a
  man, inside the rifle's gate (14 units of his chest) in 3.8% of the
  frames with one in sight, an M4's 61%. Now the view goes on to a man in
  clear sight a moment, within 12 degrees, and fires that frame, off by
  `bot_sniperflick_err` (30) less `_step` (2) a skill point, in units at
  him, more for his speed and its own. With err 34: 6.0 shots a minute,
  12% kills (as many kills as before from 2.4 times the shots); 30 was
  set after and read 20% in games not made for it - measure it.
- **The sniper's peek** (`bot_sniperpeek` 0.5): after its own shot at a man
  300 and more off, cover for the bolt's time (the dodge), then back out
  to where it fired from with the view on where he was, 2.5 s at most.
  17% of the bots' sniper shots are out-and-back now (none before).
- **The look field's ways** (`bot_lookmodes` 1): each place keeps the
  players' views as 16 yaw bins, not their mean - 6307 of 23182 busy
  places look more ways than one - and a bot takes one peak, sooner the
  one toward the enemy's way in or a man known of, for 2-5 s. No gain
  measured (look by place 0.58 against 0.56, single games overlapping):
  the look field has the view a fifth of the time and was no worse than a
  player at walls already.
- **The view over a jump** (`bot_jumpfield` 1): at the landing was at the
  box's side. Running at the takeoff or in the air it is the look field's
  way from there (not into a wall), else up at where it will stand. The
  moves' frames with a wall within 100 units of the eye: 24.5% to 15.2%,
  all frames 13.0% to 10.4% (a player's 9.6% in the server demos); look by
  place 0.55 to 0.58, with the way moved 0.37 to 0.41, pitch 0.71 to 0.76.
- **`bot_jumpahead`** (0): a jump begun from its run-up's start when it is
  the link after next. Built for the moves' lost speed, changed none of
  it (see botlib_moves.c); off.

New measures in `score.py`: `speed by place`, `look by place`, `look by
place+way` (the measure within each place the bots were in, weighted by
their share of it). `an/`: `wall.py` and `wallpos.py` (views stopped by a
wall, by what moved the bot), `drivers.py` (time and speed by the same),
`plan.py` (the planner's cost a frame), `peekp.py`/`peekb.py`/`snmove.py`/
`snhit.py` (sniper shots: footwork, rate, kills), `detail.py`.

**Open, speed**: 350 u/s and over is 18% of the players' frames, 13% of
the bots' by their own velocity (9-10% by the demo's positions). On the
players' pieces the bots have 22-24%; the loss is the jump moves (28-31%
of their time, 9-10% that fast, 18-22% of it stood: a planned jump ends
stopped on its landing, a failed run-up is 120 units back and round),
botlib's own paths (23%, 37-41% of it stood) and fights (9%).

## 13 Dec 2026, evening: the round's start and the mid-round fallbacks

Deployed first: f63944ea to the AWS server at 14:58 UTC (the library
before it `gamearm64.so.bak-snipers-20261213`; 150 s of bots after: 24
slow frames, none over 50 ms). Everything below is local, after it.

**Bots against players from ACTION!** (`an/opening.py`, `an/firstshot.py`):
the bots had the players' speed for 2 s (median 266 u/s to 250) and then
194 to 251-261; ground run by 10 s 2036 to 2217, off the start spot 567
to 694. Players do not hold fire for the route: their first shot is a
median 1.0 s after ACTION! (77% within 3 s; the bots' 4.1 s), fired
running. Found and changed:

- **Openings were cut at his first shot** (`op_trail`; `nav_op_shot` 1 is
  the old cut): a median 1.1 s and 254 units after ACTION!, 47% under a
  second. Whole - to 8 s, his death or first kill - 8.1 s and 1435. The
  file has to be made again (`sv nav_routes 64` over the demos; the 64
  in `~/q2pro-bots-scratch/pdemo` give the same 1600, the cap of 400 a
  spawn): `nav_fullo/` there is the old set with the new openings, and
  `NAV=<dir>` picks the set in `game.sh`. NOT on the server yet.
- **An opening let go in the frame it was chosen**: `approach` was left
  set by a walk to a piece the round before, and the opening went "why
  approach" at t 0 - 23-27% of all openings. Cleared in `op_choose`.
- **Behind him is still on his route** (`bot_opsync` 1): of the openings
  let go "lost"/"gone" (47% of them, a median 2.4-2.9 s in) 86% were a
  body or more behind him along his track, his hop chain at 485 u/s and
  the bot's at 420. The clock is set back to where the bot is (3 s a
  piece at most), as it was before a climb only.
- **Up again on a landing** (`bot_hopland` 1): the hop through a landing
  is armed in the air; a bot down out of step with him ran under him,
  606 u/s to 402 in a frame of friction. On the ground over 320 u/s with
  him in the air and coming down level within 0.8 s: jump.
- `bot_openkeep` 1 (the route kept with a man in sight) with whole
  routes: worse (match 34% to 37, slower). Off as it was.

3 x 480 s each: match 33% to 37%; on the players' pieces 35% of the time
to 47; the bot library's paths 24% to 17; 350 u/s and over 13.7% of
frames to 16.5 (players 18); ground by 10 s 2036 to 2102, off the start
spot 550 to 621. Openings still end early: a quarter "lost" about 3 s
in, 40% at ACTION! for a man in sight or a push.

**What the bots do mid-round that is not the players' movement**
(`an/flwhy.py`, the POS line's last fields): not a lack of pieces - "no
piece starts near" is 0.4% of the time alive. It is `ledge_go`, the
climbs players make, taken by the bot library's path (4.2% of the time,
a median 130 u/s) and a planned jump (12.1%, 204 u/s, a quarter stood):
16%. Roofs 3.6% (held, by design), perches 1.1%, between rounds 4%,
bandaging 2.6%, a shot from nowhere or a dodge 2.7%.

- **The climb by a piece of the players'** (`bot_ledgepiece` 1,
  `ledge_piece`): one that starts within 160 of the bot and lands on that
  ledge is played instead; looked for again every 0.3 s on the way. 114
  of 192 climbs found one. On pieces 45.5% of the time to 51.2, the
  ledge's path 3.9% to 1.8, its planned jumps 11.8% to 7.3; match the
  same (37%). **Open**: of 91 such pieces followed up 31 ended for a man
  in sight, 24 "lost"/"gone" after the takeoff (the jump not made), 16
  on the walk to their start, 4 at their end - the path and the plan
  then take the climb as before.

**The climb's jump, replayed: not fixed** (13 Dec, late). `bot_climbcare`
1 keeps `bot_opsync` and `bot_hopland` away from a climb (the clock set
back onto his frames in the air had the bot hang at the ledge's face;
a hop of its own had it in the air at his takeoff) and takes no ledge
piece he began 150 u/s faster than the bot: climbs lost after the
takeoff 23 of 118 against 22 of 95, nothing gained, left on as harmless.
What is left: the bot on the ground on his line jumps a median 16 units
behind him at 310 u/s to his 351, is 11-40 under him three frames on and
meets the face of the ledge (the popular one is a double jump, off its
edge). Two more ways, 3 x 480 s each, a bot at the ledge's height within
8 s of choosing the climb: 1 (as is) 104 of 209; 2 (the clock held to
take off from his spot) 101 of 225, match 34% to 37; 3 (his run-up, the
jump handed to the planner before his takeoff) 80 of 200, match 34%.
Neither is better; both stay in the code, off. Not deployed.

**The strafe chosen for each step of the frame** (`bot_substrafe` 1,
`BOTLIB_OpeningSubstep`): a piece's keys are worked out again for each
of the frame's 8 steps from the velocity the step before left; one
direction was held for the tenth of a second. 3 x 480 s each: speed 0.87
to 0.89, speed by place 0.70 to 0.72, stops 0.82 to 0.86; turn, path
bend and the match (38%) the same. It does not make the climbs: at the
ledge's height within 8 s 95 of 217 against 102 of 198, lost after the
takeoff 28 of 119 against 30 of 112. Not deployed.

b007ecd3 (`bot_substrafe`) is on the AWS server since 13 Dec, late (the
library before it `gamearm64.so.bak-substrafe-20261213`; 19 slow frames
in 150 s, one over 50 ms).

**The failed climbs, traced** (98 ledge pieces lost after the takeoff in
twelve games): 56% jumped and flew into the ledge's face (the speed gone
in one frame, a median 6 frames after his takeoff), 19% jumped and came
up short with no wall hit, 7% never left the ground, 7% stood at the
takeoff under 60 u/s (blocked on the way), 8% other. Of the 55 at the
face the bot left the ground in his frame (40 of them) and the frame
before the hit was a median 32 units UNDER him (85% by 10 or more) and
24 behind, at 385 u/s to his 341: not late and not slow - his climb has
a second jump in it (up off a box or the edge while still rising) and
the bot, a body off his line, does not touch what he touched. Two
pieces (41167, 41168) are 13 of the 55. The keys cannot replay that; a
plan can (`mv_search`). Next: at his takeoff start the learned move
whose takeoff and landing are his (by place, not by the path's nodes),
planned from where the bot stands - variant 3 went by the nav path and
its approach, and lost more than it made.

**The planned jump from his run-up** (`bot_climbcare` 4, the default now;
`BOTLIB_MoveStartAt`): in the six frames to his takeoff, on the ground,
the learned jump whose takeoff and landing are his (within 96 of each)
is planned from where the bot stands - on its line within 28, 150 u/s
along it, or 40-260 from a takeoff up on a box - and a plan found is
the move, in flight, the piece let go "planned"; one search a piece.
3 x 480 s against 1: 71 searches, 61 found; of 58 such jumps ended 46
made (79%, the path's way makes 65% of its double jumps), a median 1.3 s
in the move (2.0 made and 3.3 failed by the path). The plan that only
puts the bot up on the box was 0 of 8 and is not tried from here. It
reaches few of the ledge pieces yet - 23 of 113 went "planned" (36 let
go for a man in sight, 16 on the walk to their start): lost after the
takeoff 13 of 113 against 18 of 99, at the ledge's height within 8 s
90 of 211 against 78 of 191, the match the same. Not deployed.

e510516a (`bot_climbcare` 4) is on the AWS server since 13 Dec, night
(the library before it `gamearm64.so.bak-planrun-20261213`; 16 slow
frames in 150 s, one over 50 ms).

**Why pieces are let go** (an OPEND line is a chain's end: a piece that
runs out takes the next without one). Mid-round chains: a man in sight
57%, the walk to a start given up 9%, lost or gone 13%, a planned jump
6%, no piece to go on with 7%. Openings: lost 26%, a push 21%, a man in
sight 20%, their end 16%, gone 13%. The man in sight is the rule
`bot_riflecrouch`: with an M4 or MP5, down and fight - and that is the
players' way: their M4/MP5 firing frames are 72% crouched at a median
106 u/s (the bots' 67% and 97). Of 1422 sightings that broke a piece
34% lasted 0.3 s or less (a shot in 19% of those), 41% 0.4-1.0 s (72%),
25% longer (92%), and the bot was on a piece again the frame the man
was gone in 55-83% - so mid-round a sighting costs a chain little.
- `bot_seegrace` 0.3: a sighting's first 0.3 s does not let go of the
  round's opening or of a climb's piece (not when hit, or with him
  within `bot_keepnear`). Ledge pieces let go for a man 12 of 92 against
  21 of 90, openings 21% against 27%; the match and the climbs made the
  same. For every piece (`bot_seegrace_all` 1) the match was 35% to 38
  and the stops' score 0.76 to 0.86: off.
- The walk to a piece's start given up after its 2 s (195 in six games):
  3 ended within 48 of the start, 75 were to a start a step or more
  above or below, 60 had no straight line to it any more, 48 stood.
  Keeping walked-to starts within 20 of the bot's height changed
  nothing (73 against 73) and is out again. Open.
Not deployed.

**The openings lost** (277 "lost"/"gone" in nine games, a median 3 s in):
49% about a climb of his (53 of those 136 jumped into the ledge's face,
28 came up short, 39 lost before the takeoff, a median 0.7 s; the bot in
the air at his takeoff frame in half), 18% beside his track more than
behind, 13% on another level (48 up or down - a gap he hopped over), 8%
after running into something, 10% behind, 2% hung in the air. In an
opening he comes at the climb in a hop chain at 650-800 u/s.
`bot_climbcare` 5 (the landing hop and the clock set back kept on up to
the takeoff where he hopped into the climb): lost and gone 41% of
openings against 40%, nothing gained; in the code, off (4 the default).
With everything since the morning the round's start is the players'
by distance: ground run 10 s after ACTION! 2136-2178 (players 2217,
2036 this morning), off the start spot 697-715 (694; 550).

**The path's jumps planned from where the bot is** (`bot_planhere`,
`mv_here` in `BOTLIB_MoveActive`: the jump that is the path's next link,
or the one after the next node, searched for with the run straight at
the takeoff - `mv_plan_make` box 3 - once a move per 3 s; a plan found is
the move, in flight, and the path is put on the jump's link). A jump is
seldom run at: of 297 met as the next link (3 x 240 s) 121 were first
seen within 40 of the takeoff (the median 46), 129 with the bot under
150 u/s toward it, 14 across its line, 25 being run at.
- 1 (the default; 40-200 off, 150 u/s at it, within 70 degrees of the
  players' line): 66 searches in 3 x 480 s, 29 found, 27 of 27 ended
  made, a median 1.5 s. Too few to show in anything.
- 2 (from a stand too, anywhere behind the takeoff): 189 searches, 66
  found, 54 of 60 made (33 doubles a median 1.7 s) - and nothing gained
  overall: double jumps made 69% against 68, the match 33 against 34,
  the bot library's path 20% of the time against 16 and slower, the
  planner's heavy frames (4000+ pmoves) 242 against 139. Off.
- (In the move's own approach phase it ran 9 times: a move begins with
  the bot at the takeoff.)
Not deployed. What the jumps want is not the detour gone but the bot
coming to them at a run, which is the path's doing, or a plan from the
stand at the takeoff itself.

**The players' run-ups into the jumps** (`bot_runup`, off; `tools/
botmatch/an/runup.py <moves> <players dump> <out>` adds them to a .moves
file as trailing fields - the route generator does not write them yet).
40110 run-ups into 1498 of the 2005 jumps: 0.6 s before the takeoff the
players are a median 37 degrees off the line from takeoff to landing
(over 30 for 59% of the jumps, over 60 for 29%), a median 39 apart among
themselves, take off at a median 316 u/s (the file's speed for the bots
200), and 64% of the run-ups change height (hopped in). A jump gets the
commonest cluster's point (903 jumps; the cluster a median 48% of its
run-ups) and one member's track, 1.0 to 0.2 s before (818).
- 1, the run-up backed up to and run along the line from that point: 6
  games, double jumps made 61% against 66, single 67 against 83, plans
  found 57% against 65.
- 2, the curve followed point by point (joined where the bot is, or at
  its start within 220) and the takeoff along its last piece: 5 games
  to 4. Failed run-ups 109 a game against 198, the moves at 222 u/s
  against 207 and 15.6% stood against 20.4 - and of the jumps that have
  a curve, single made 53% against 84, double 68 against 84.
- 3, the curve in but the takeoff's line the landing's as before: single
  65% against 85, double 72 against 78; the moves 224 u/s against 211.
The jumps the players have a common run-up into are the ones the bots
make already (84%); the ones they fail (58-68% of the doubles) have
none. So the run-up's line is not what fails a jump: off.

**Why the jumps fail** (`an/planfail.py`, 14 baseline games, 2918 jump
moves ended). A plan found and flown to its end is made: 84% of the
doubles with no common run-up, 92% of those with one, 96-98% of the
singles. The failures are the other third of the moves: no plan found
(15% of the no-run-up doubles, made 20%), never planned (10%, 14%), a
plan come off of (13%, 48%). Of 525 searches of theirs that found
nothing, 72% never reached the height (the best try a median 94 under
the landing) and 239 were from the floor under a takeoff up on a box.
And the failures are few jumps: 79 of 429 such jumps tried were never
made, 243 tries of the 480 failed - each game learns them again, three
failures each (mv_end's unlink lasts the map load).
More nodes by the jumps (`an/takeoffs.py`): the learned takeoff is as
far from the players' real ones for the jumps made 80% and up (a median
52) as for the ones never made (37) - the averaging over a node pair is
not what fails them. But 53% of the never-made have fewer than 3 real
jumps like them in the demos, against 7%: pairs of an average takeoff
and an average landing nobody jumped between.

**The jumps' record kept** (`bot_movestats` 1, `mv_stats_load/save`:
bots/nav/<map>.movestats, from to made failed, written when a jump is
unlinked and every 20 ended, read with the moves; a record over 40 is
halved on reading). Seeded from the 14 baseline games (1040 jumps, 50
off the paths at the load), 5 games to 4: double jumps made 77% against
70, single 83 against 79, the time in failed doubles 4.6% of the bots'
time against 6.7. The server's starts empty and fills itself (the
directory must be the server's to write).

**The box climbs by the players' floor takeoff** (`bot_boxleg` 1;
`an/pretake.py <moves> <players dump> <out>` writes fields 38-42).
Where the bot is 24+ under a jump's takeoff the plan was two jumps as
one from wherever it stood: 44% of 582 such searches found one, the
first leg reached in 77% of the rest - it is the second that fails, the
landing a median 98 over the box and no rise left. The players come to
137 of the jumps' takeoffs in mid-rise: off the floor a median 75 away
and 42 under it at 305 u/s, 0.3 s before - floor, box, ledge in one
motion. The bot goes behind that floor takeoff on their line (110
back), runs at it and plans there (`mv_plan_make` box 4: the first
takeoff within 40 of theirs). 5 games to 4: 49 such plans, 34 found
(69%), 28 of 32 flown made; the jumps that have one made 65% against
61 (66 and 80 of them - a dozen a game). Most of the under-the-takeoff
searches are not these: a bot a floor down from a takeoff the players
walked to.

314ac0e1 (the record, the box climbs, the .moves with the floor
takeoffs) is on the AWS server since 13 Dec, late (library before it
`gamearm64.so.bak-movestats-20261213`, moves `gangsta.moves.bak-20261213`;
17 slow frames in 150 s, one over 50 ms; the server writes its
gangsta.movestats).

**The jump drill** (`bot_jumpdrill` 1, 2 every jump; `BOTLIB_DrillTick`;
`BOTS=7 game.sh` for 14 bots; `an/drill.py`): no fights, no pieces - a
bot is put on a node 250-600 from a jump's takeoff, sent over it to the
landing's node, and the end is a DRILL line. 8696 tries of 648 double
jumps: made 73%. A plan found and flown: 51% of the tries, made 99%.
No plan found: 21%, made 41% (2.7 s made, 4.2 failed). Come off the
plan: 16%, made 75% (92% of those after the takeoff, off by a median
8). Never reached in 14 s: 8%. Of 454 jumps tried 3+ times, 16 never
made, 62 under half (42% of the failures). By the rise: 78-84% to 96
up, 65% at 120-150, 51% over. The searches that found nothing: 80% had
run out of the budget (50% with a try already high enough), 11% tried
every way and missed, 6% had no takeoff in reach; 84% were at jumps a
plan is found for at other times; the 21 never found are a median 532
across.
- `bot_plankick` (the flight steered at the players' second-press point
  first, two more ways): 22% none found either way, 73% made. Off.
- `bot_planhint` 1 (what found the jump's plan last, tried first; a
  flight falling 60 under the landing cut short): 2051 pmoves a search
  against 2157-2291, found 67% as before. On; no more than that.
- **Launch pads** (`bot_pads`, off; drill mode 3 with `bot_padout`,
  `bot_drill_mod/rem`, `bot_planbudget` 30000; `an/pads.py`; `<map>.pads`):
  the finder stands a bot on up to 21 spots a jump (the players' place
  0.6 s before; 90-240 back at 0, 30 and 60 degrees aside), searches
  from the stand, flies it, and writes a made one's spot and commands.
  1563 of 2005 jumps got one (75% of the doubles), 89% of the plans
  flown made. In a game the bot walks to the pad, stops, steps the
  commands from where it stands and flies them if they land. 5 games to
  4: 312 pad tries, 175 verified (the bot a mean 5.5 units off; a
  failed one lands a mean 93 from the landing), those made 95% - in
  3.1 s against 1.7-1.8, the moves 23.5% of the time against 19.9 and
  at 203 u/s against 218, and the jumps as a whole no better: doubles
  74% against 73, singles 80 against 81. The pads are the jumps the
  planner can do anyway; the ones with none are made 65%. Off.
  (Two finder bugs on the way: a pad written at any jump's end, not the
  drilled one's - a median 724 from its takeoff; and the hint arrays
  freed in mv_rate, a heap fault 37 s into every game.)

## 14 Dec 2026: the players' tracks

What the jumps with no plan were (`an/jtrace.py`: the players' own
tracks through a learned jump, out of the demos): not what the planner
was looking for. A learned jump is a takeoff and a landing, and its plan
a straight run-up down the line between them, one jump, a flight at the
landing. The players come at it round a bend 30-200 units off that
line; the busiest "double jump" of the map (435 players, 106 up) starts
31 under its recorded takeoff; and the high ones (130-150 up) are a
jump met by a 28-high lip 0.11-0.14 s later - the second jump only adds
to the first's rise while that is still under 180 u/s
(PM_CatagorizePosition), a window of some 10 units of run-up at 300.
Tripling the search budget changed nothing (no plan in 20% of the tries
against 22%).

- **Tracks** (`bot_tracks` 1; `<map>.tracks` from `an/tracks.py`: for
  each learned jump one real track, the 1.6 s to the landing, the one
  nearest the others' - 1836 of gangsta's 2005 jumps): the plan runs
  along the track's points from where the bot is (`mv_track_plan`). The
  run with no jump first (a stair); else every step of the run within
  `bot_track_span` (48) of where the player left the floor is a takeoff
  tried, each flown three ways (along his flight, at the landing, along
  his flight strafed) with the jump pressed again whenever it is free.
  `bot_track_budget` (6000) player-movement steps a search,
  `bot_track_tries` (4) searches a jump. A track with two jumps in it
  (box, then ledge) is planned a jump at a time.
- **A takeoff that holds a step either side** (`bot_track_robust` 1): a
  plan found is flown again from the steps before and after; one that
  works only to the step is kept as a fallback.
- **The replay made exact** (`bot_plansnap` 2). The plan is stepped with
  the view along the push; the bot looks elsewhere and the keys were
  turned under that view as whole numbers under 400: a tenth of a
  degree, an eighth of a unit off the plan somewhere in 80% of plans,
  and a lip met a step late - 35% of the high jumps' plans came off,
  made 63% against 98% flown clean. Now the keys are 23170 along the
  push, shared by the view's angle, the forward share over the cosine
  of a third of the pitch (the movement's forward is the view's; its
  right is level - that alone put nine diagonal plans in ten off). 15%
  of plans differ anywhere. (1: the view turned to the nearest 45
  degrees off the push, whole keys - as exact, but the view swung with
  every strafe, turn score 0.85 against 0.89.)
- **Openings: every jump of the piece planned along the piece**
  (`bot_climbcare` 7; 6: climbs only; `bot_climbplans` 3 searches a
  jump). 4 handed the first climb to the nearest learned jump and let
  the piece go. Now the piece's own frames are the track
  (`BOTLIB_TrackPlan`), a hop chain to where he is down for good, and
  the piece's clock is set to his landing when the plan ends there.
- **The piece's keys by looking ahead** (`bot_opmpc` 2, `bot_mpc_h` 4;
  `BOTLIB_TrackFollow`): each frame the player movement is stepped from
  the bot's real state over the next 4 frames of his track for each way
  of jumping (none; from each step of the frame on, held; at that step
  once), steered step by step at where he was, and the nearest gives
  the frame's commands. 1: half the takeoff steps and 3 frames; 0: the
  old keys. Frames over 15 ms went from 2% to 4% of frames, nine games
  at once on six cores.
- **Both were off through LIGHTS-CAMERA-ACTION** - the planner's old
  guard - which is when the openings are run. Taken out for these two.
- **No push out of an opening** (`bot_openpush` 0): 31% of openings were
  let go for a team push the half second ACTION! came.

The drill (4 games of 14 bots, 420 s), before and now: double jumps
made 75% -> 84-86%; 120-150 up 67% -> 85-86%; over 150 up 48-58% ->
71-82%; jumps made under half the time 29-34 of ~270 -> 11-12.
Normal play (5 games): doubles made 71-73% -> 82-87%, singles 75-81%
-> 82-84%, time in failed doubles 5.8-6.4% -> 2.2%; openings played to
the end 17% -> 38-40%, lost or gone 34-41% -> 20-24%, still on the
player's route 8 s in 15% -> 41-43% (`an/opmatch.py`, `an/oplost.py`).
The match score did not move (33-41% either way).

Temporary lines added: TRACKPLAN, PLANDIFF, OPCLIMB, MPC, DRILL, PAD*, BOXLEG, CURVE, HERECAND, PLANHERE, FLNONE, LEDGEPIECE, HOPLAND, OPSYNC, AHEAD, the
OPF line's `dz along lat pspeed`, the POS line's three last fields
(why no piece, the bot library's state, the goal's kind).

## Where it stands, 13 Dec 2026 (start here)

- f63944ea (snipers, look, jump view) is on the AWS server since 13 Dec
  14:58 UTC and 3ec4d8db with the new `gangsta.openings` since the
  evening (backups `gamearm64.so.bak-openings-20261213`,
  `gangsta.openings.bak-20261213`; 14 slow frames in 150 s, none over
  50 ms). `bot_climbcare` after it is local only.
- The AWS server runs `1066dc8a` since 12 Dec 22:12 UTC; pushed to
  `origin/experimental-mvd-bots` at the same commit. Backup of the library
  before it: `gamearm64.so.bak-ladder-20261212`, beside the live one.
- After the restart: 7 bot-only rounds, no crash, no broken view. **The
  ladder fix has not been seen with a player in the game yet**: the next
  server demo with somebody in it is the check (`evd`, then `lad.py`).
- `~/q2pro-bots-scratch/pdemo` has the 64 newest full gangsta demos from the
  laptop and `players.txt` their dump (one `sdump` run over all of them:
  a run a file restarts the trail ids). In local games the bots count as
  humans (`bot_countashuman 1`), so `evlib`'s scripts list them as people.
- Test setup kept outside the repo in `~/q2pro-bots-scratch` (the old
  scratch directory was in `/tmp`): `game.sh` (a recorded local bot game),
  `ltab.sh` (ladder drill; needs a library built with `an/ladtest.patch`),
  `opab.sh` (A/B of the ladder switches), `evd` (demo to events), the nav
  files, the server demos of 11-12 Dec, `final2.so` (the x86 build of
  `1066dc8a`). Run them from that directory; games land in `games/`.
- Open: the temporary debug lines (see Measuring) are still in the code;
  only gangsta has been worked on.

## 14 Dec 2026, later: turning and pitch

Deployed first: 6f3e1e15 to the AWS server at 03:46 UTC with
`gangsta.tracks` (the library before it `gamearm64.so.bak-tracks-20261214`;
150 s of bots: 67 slow frames, 24 over 25 ms, worst 63 ms, the map load
425 ms - 24 slow frames before it). Everything below is local, after it.

**What was wrong** (`an/look.py`, `an/ep2.py`, `an/lookmode.py`, bots
against the 64 demos, from ACTION!):

- 15% of the bots' frames turned 20 degrees and more, the players' 6%;
  the turn went back on itself in 28-32% of turning frames, theirs 12%.
- The shape of a turn: half the bots' turns of 10-45 degrees were one
  frame long (the players' 2-13%). A player's turn of 20-45 has 0.2 of
  itself in its first frame and half in its fastest, three frames long.
- Pitch: the players look 5 degrees and more down in 43% of frames, the
  bots in 27%; the bots looked 10 and more up in 11%, the players in 4%.
- A piece's view was not its player's (`an/looksrc.py`, the LOOKSRC
  line): the turn toward the enemy's way in took it over 10 degrees off
  his in 59% of frames, the turn toward a man known of in 57%, the turn
  off a wall in 18% - sent within 10 degrees of his in 24% of a piece's
  frames, over 30 off in half, down 5+ in 31% where he was in 47%.

**What changed:**

- `bot_opview` (2): on a piece the view is its player's own, whole - no
  turn toward the enemy's way in, toward a man known of, or off a wall
  (his was at a wall one frame in ten, as the players' are). 1: only in
  a piece of a round with the enemy where it is now, and still toward a
  man known of. 0: as before. Steps heard and a man in sight still take
  the view. `DN_OPV=<team>`: that team only (A/B, temporary).
- `bot_hand` (1): one hand turns every view - the general one
  (the old turn limit's place), the players' look from a place, a jump's
  run-up and its plan. `bot_hand_gain` 0.8 of what is left a frame, no
  faster than the frame before plus `bot_hand_a0` 3 plus `bot_hand_a1`
  0.35 of what is left, the last `bot_hand_fin` 8 degrees
  `bot_hand_tail` 0.3 a frame, `bot_hand_ff` 12 (a steady move of the
  wanted view followed whole), `bot_hand_hold` 3 (at rest until that far
  off), `bot_hand_see` 1.3 (a man in sight). A piece's own view passes
  with its player's turn of the frame whole (`BOTLIB_HandOwn`).
- `bot_trackview` (1): over a learned jump the view is where the track's
  own player looked from the nearest point of it. `<map>.tracks` lines
  now begin `v` and carry yaw and pitch after each point (`an/tracks.py`;
  the old lines still load, without views; the scratch set is `nav_tv`).

**Result** (4 games each, all three on against all off; players' halves
against each other in brackets):

| | off | on |
| --- | --- | --- |
| a piece's view within 10 degrees of its player's | 23% | 100% |
| ... down 5+ where he was in 44-46% | 28% | 46% |
| pitch shared | 0.79 | 0.85 (0.98) |
| pitch change a frame shared | 0.88 | 0.93 |
| look by place / with the way | 0.59 / 0.40 | 0.62 / 0.43 (0.65 / 0.50) |
| move vs look | 0.88 | 0.92 (0.98) |
| turn / fight turn shared | 0.89 / 0.87 | 0.90 / 0.89 (0.99) |
| frames turning 20+ | 15% | 12% (players 6%) |
| turns back on itself | 32% | 25% (players 12%) |
| a 20-45 turn one frame long | 37% | 17-21% (players 2-4%) |
| MATCH | 35% | 41% |

Jumps: doubles made 81% against 83%, singles 80% against 87% (190 and
171 jumps: within two errors of each other, but the same way in three
runs of four - the run-up turned by a slower hand may cost a few).

**Not reached: the turn histogram.** The bots ask for half as much
turning again as the players (8.3 degrees a frame to 5.6; under 3 in 46%
of frames, the players' 59%). Replayed through the hand with other
numbers (`an/handfit.py`, on the HAND lines of `DN_HAND=1`), the only
hand that reaches the players' histogram (0.97) is one that gains 0.3
degrees a frame of speed each frame - it never gets to what it is asked,
which is no hand. The asking is the fault: in a fight the aim asks 12
degrees a frame (`an/srcturn.py`), the plans 11, and a piece's replayed
frames are themselves busier than the players' average (6.8: the bots
are on a route where a player would stand). Next: the fight's aim.

## 14 Dec 2026: rooftops

The second map tried. The files are made the same way as gangsta's, from
the 64 newest full rooftops demos on the laptop:

    q2proded ... +map rooftops +sv nav_demos 64 save +sv nav_routes 64
    sdump demos/*.mvd2 > players.txt
    an/pretake.py rooftops.moves players.txt out   (then out replaces the moves)
    an/tracks.py rooftops.moves players.txt rooftops.tracks

1709 nodes, 1370 jumps (544 double), 300 ladders, 4096 openings, tracks
for 1240 jumps. A server on 6f3e1e15 needs the tracks in the old format
(that commit's `tracks.py`). Local games (4 of 5 minutes, 4 against 4)
ran without a crash, but the bots fall to their death: 21-29 falls a
game of 9-10 rounds, about a third of all lives. Nothing has been tuned
for the map. On the AWS server since 09:26 UTC: `map rooftops` in
`server.cfg` and the map list of `config/action.ini` (backups
`.bak-20261214`; the nav files of 10 Dec in
`bots/nav-bak-rooftops-20261214`). 68 slow frames in 150 s, bots only.

## Measuring

`tools/botmatch/` (scripts carry the scratch paths of the session that
wrote them; set `S` and the paths before use):

| Tool | What |
| --- | --- |
| `botgame.sh <slot> <name> <secs> [cvars]` | a recorded bot-only game (`LIBSO=` the game library to test). Stagger parallel games by a few seconds, or they get the same seed. |
| `round.sh`, `ab.sh`, `score.py` | the movement match score against the players |
| `sdump` (`sdump.c`) | demo to text: trail frame x y z pitch yaw viewheight weapon shot file round team. Build: `gcc -O2 -DUSE_LITTLE_ENDIAN=1 -I inc -I build -o tools/botmatch/sdump tools/botmatch/sdump.c src/shared/mvdpath.c src/shared/shared.c -lm` |
| `shots.py players.txt bot.txt...` | firing frames per alive minute, bursts, first shot, per weapon |
| `phys.py players.txt bot.txt...` | launches, in-air speed changes, landings, ground speed |
| `prefire.py`, `engage.py`, `first.py` | shots against enemies' positions: prefire, enemy near the aim, first shots |
| `sight2fire.py`, `los.py`, `glimpse.py`, `firstlos.py`, `gap.py` | from the bots' logs: sight to fire, notice gates, glimpses, why no fire |

The game logs' debug lines print with `DN_POS=1` / `DN_OP=1` / `DN_SEE=1`
in the server's environment: POS, AIM, LOS, HEAR, MVF, MVEND, ARC,
DJLAUNCH, DJFAIL, LAUNCH, NOLAUNCH, OPEND, DECIDE and others. All are
temporary and should go before anything is proposed upstream.
`DN_AB=<team>` puts the newest changes (`BOTLIB_FireAB`) on one team
only, for A/B tests; unset, every bot has them.

Dead bots in teamplay stay as observers with health and no weapon
(`SOLID_NOT`): leave them out of any statistic.
