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

The **look field** (`BOTLIB_LookField`) is where players look from each
place and way of moving; bots look there when nobody is in sight. Their
crouching follows the players' crouching the same way (`bot_crouchfield`).

The order of preference: an opening at round start, then flows, then fight
pieces in a fight, and botlib's own paths only where the players left
nothing.

## Physics

Bots run player movement (`bot_groundphysics`, `bot_airphysics`): keys on
the ground, gravity and air control in the air. The things still set by
hand ("cheats") are the launches:

- **Launch:** velocity set as a jump leaves the ground, aimed at the
  landing. Limits added 10 Dec 2026, after players were measured to leave
  the ground under 300 up in 97% of their jumps and under 400 across in
  96% (the bots: a third over 300, a quarter over 400):
  - `bot_jump_vz` / `bot_launch_vz` (280): no single launch higher, unless
    the recorded player's own was.
  - A jump needing more is a **double jump in two**: off at 270, a second
    kick 0.1 s later adding up to 270 more (the movement code adds a jump
    to speed already rising, `PM_CheckJump`). The arc check
    (`mv_arc_to`) flies exactly that. The second kick has no lip under it
    yet; a player's does.
  - `bot_launch_slack` (60): an opening launch goes at most this much
    faster across than the bot or the recorded player was running; a late
    bot lands short on the same floor rather than lunging.
  - `bot_arc_xy` (400): a nav jump longer than this across takes the next,
    higher clearance.
- **In flight:** a launched arc is steered on to its landing
  (`mv_steer`), and on coming down over it the speed is capped
  (`bot_dj_landspeed` 160). Measured against players, the in-air speed
  changes and landings already look like theirs.
- `bot_substeps` (8): each bot command runs as several pmove steps, like a
  client's 25 ms frames; at 10 Hz a bot jumped only 33 high.
- A failed launch bars recorded pieces starting within 48 units of that
  spot for 3 s; a bot once picked up and dropped two pieces every frame
  for 110 s, frozen.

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
| `bot_keepfire2` | 0.5 | keep firing 0.5 s at where he went out of sight |
| `bot_flick`, `bot_turnaccel` | 2, 18 | turn rate; over skill 7 up to x2 faster on to a man in sight |
| `bot_aimhold`, `bot_aimjitter` | 2.5, 1 | a resting hand: small corrections not made, a little jitter |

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
