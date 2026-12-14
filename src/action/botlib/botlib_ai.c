#include "../g_local.h"
#include "../acesrc/acebot.h"
#include "botlib.h"
int canFire(edict_t *ent);	// p_view.c
// PROF temporary: time per stage of the bots' think, summed over a frame
#include <time.h>
double dn_prof[24];
static double dn_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
#define PROF(i, stmt) do { double _t = dn_now(); stmt; dn_prof[i] += dn_now() - _t; } while (0)
int BOTLIB_FlowWhy(int me);   // FLWHY temporary
int BOTLIB_FlowGoal(int me);
static qboolean bot_reacting[MAX_CLIENTS + 1];   // AIM temporary
static float flick_fix_yaw[MAX_CLIENTS + 1];     // the view a sniper's flick left, for the turn limit's next frame
static int flick_fix_at[MAX_CLIENTS + 1];
// the fire changes for one team only, given DN_AB (an A/B test)   // ABTEST temporary
/*
 * "bot_realkeys": the bots move by their keys alone, as a player's client
 * does - no velocity set or added by hand anywhere: no launch aimed at a
 * landing, no second kick in the air, no air steering past what the keys
 * give, no jump boosts, ladder speeds or braking (11 Dec 2026; before it
 * 3.7% of bot frames had their velocity set). DN_RK=<team>: that team
 * only (A/B, temporary).
 */
qboolean BOTLIB_RealKeys(edict_t *self)
{
	static cvar_t *rk;
	if (!rk)
		rk = gi.cvar("bot_realkeys", "1", 0);
	if (rk->value <= 0)
		return false;
	const char *ab = getenv("DN_RK");
	return !ab || (self->client && self->client->resp.team == atoi(ab));
}

qboolean BOTLIB_FireAB(edict_t *self)
{
	const char *ab = getenv("DN_AB");
	if (!ab)
		return true;
	return self->client && self->client->resp.team == atoi(ab);
}
static float aim_stage[MAX_CLIENTS + 1][3];   // AIM temporary
static float aim_err_now(edict_t *self)
{
	if (!self->enemy)
		return -1;
	vec3_t to, fwd, ang = { self->bot.bi.viewangles[PITCH], self->bot.bi.viewangles[YAW], 0 };
	VectorSubtract(self->enemy->s.origin, self->s.origin, to);
	VectorNormalize(to);
	AngleVectors(ang, fwd, NULL, NULL);
	return RAD2DEG(acosf(Q_clipf(DotProduct(fwd, to), -1, 1)));
}
static qboolean BOTLIB_Reacting(edict_t *e) { int m = e - g_edicts; return m >= 1 && m <= MAX_CLIENTS && bot_reacting[m]; }

/*
 * The hand ("bot_hand", 1). Every view the bot wants - a man, the
 * players' look from a place, a piece's own, a jump's - went out at its
 * own rate, most of them whole within a frame: half the bots' turns of
 * 10-45 degrees were one frame long (the players' 2-13%), a turn of
 * 20-45 had 0.7 of itself in its first frame (the players' 0.2, their
 * fastest frame half of it), and so 16% of frames turned 20 degrees and
 * more against 6% (14 Dec 2026, 64 demos). A hand on a mouse gets a turn
 * going and settles into its end: of what is left to turn "bot_hand_gain"
 * (0.8) a frame, and no more than the frame before plus "bot_hand_a0"
 * (3) degrees plus "bot_hand_a1" (0.35) of what is left; the last
 * "bot_hand_fin" (8) degrees "bot_hand_tail" (0.3) of them a frame - 30
 * degrees go 13, 13, then 1 or 2 a frame, 130 go 48, 66, 13 and the
 * settling. What the wanted view moves by itself, steadily
 * ("bot_hand_ff", 12 degrees a frame at most, the same way as the frame
 * before), is followed whole: a man walking past. A piece's own view is
 * a player's hand already: his turn of the frame is followed whole
 * (BOTLIB_HandOwn). At rest it stays until the view wanted is
 * "bot_hand_hold" (3) degrees off. Pitch the same. A man in sight or
 * heard: x "bot_hand_see" (1.3); under skill 10 slower. The players'
 * histogram of turns is not reached by it (0.86-0.88 of it shared, 0.89
 * before): the bots ask for half as much turning again as the players
 * do, 8 degrees a frame to 5.6, and a hand slow enough to hide that
 * (the fit: a turn 0.3 degrees a frame faster each frame) is no hand.
 */
static struct {
	int     at, want_at;        // the frame the view was noted in, the frame a view was last asked
	float   yaw, pitch;         // the view sent
	float   ry, rp;             // its turn that frame
	float   wy, wp, dwy, dwp;   // the view asked, and its own move
} hand[MAX_CLIENTS + 1];

static int hand_own_at[MAX_CLIENTS + 1];
static float hand_own_dy[MAX_CLIENTS + 1], hand_own_dp[MAX_CLIENTS + 1];

// The view asked this frame is a player's own (a piece's), and this is
// how far he turned it in the frame: that much is followed whole,
// whatever its size - shaped again, a turn of his one frame long took
// three (a piece's frames with the view still 16%, his 27%). What the
// bot's view is off his besides is turned as any other.
void BOTLIB_HandOwn(edict_t *ent, float dyaw, float dpitch)
{
	int me = ent - g_edicts;
	if (me >= 1 && me <= MAX_CLIENTS) {
		hand_own_at[me] = level.framenum;
		hand_own_dy[me] = dyaw;
		hand_own_dp[me] = dpitch;
	}
}

static float hand_axis(float d, float dw, float *pdw, float rate, float gain, float a0, float a1, float ffmax, float fin, float tail)
{
	float ff = ffmax >= 400 ? dw : (fabsf(dw) <= ffmax && dw * *pdw >= 0) ? dw : 0;
	*pdw = dw;
	float r = d - ff, ar = fabsf(r), s;
	if (ar < fin)
		s = max(ar * tail, min(ar, 0.4f));      // settling on it: the last degrees a part a frame
	else {
		float same = r * rate > 0 ? fabsf(rate) : 0;
		s = min(gain * ar, same + a0 + a1 * ar);
		if (s < 1)
			s = 1;
	}
	return ff + (r > 0 ? s : -s);
}

qboolean BOTLIB_HandOn(void)
{
	static cvar_t *bot_hand;
	if (!bot_hand)
		bot_hand = gi.cvar("bot_hand", "1", 0);
	return bot_hand->value > 0;
}

// The view this frame on the way to the wanted one. hold: not turned at all.
void BOTLIB_HandTurn(edict_t *ent, float want_yaw, float want_pitch, qboolean hold, float *yaw, float *pitch)
{
	static cvar_t *gain, *a0, *a1, *ff, *see, *rest, *fin, *tail;
	int me = ent - g_edicts;
	if (!gain) {
		gain = gi.cvar("bot_hand_gain", "0.8", 0);
		fin = gi.cvar("bot_hand_fin", "8", 0);
		tail = gi.cvar("bot_hand_tail", "0.3", 0);
		a0 = gi.cvar("bot_hand_a0", "3", 0);
		a1 = gi.cvar("bot_hand_a1", "0.35", 0);
		ff = gi.cvar("bot_hand_ff", "12", 0);
		see = gi.cvar("bot_hand_see", "1.3", 0);
		rest = gi.cvar("bot_hand_hold", "3", 0);
	}
	if (want_pitch > 180)
		want_pitch -= 360;
	if (me < 1 || me > MAX_CLIENTS) {
		*yaw = want_yaw;
		*pitch = want_pitch;
		return;
	}
	if (hand[me].at != level.framenum - 1) {
		hand[me].yaw = ent->client->v_angle[YAW];
		hand[me].pitch = ent->client->v_angle[PITCH];
		hand[me].ry = hand[me].rp = 0;
	}
	if (hand[me].pitch > 180)
		hand[me].pitch -= 360;
	float dwy = 0, dwp = 0;
	if (hand[me].want_at == level.framenum - 1) {
		dwy = anglemod(want_yaw - hand[me].wy + 180) - 180;
		dwp = want_pitch - hand[me].wp;
	} else
		hand[me].dwy = hand[me].dwp = 0;
	hand[me].want_at = level.framenum;
	hand[me].wy = want_yaw;
	hand[me].wp = want_pitch;
	if (getenv("DN_HAND"))      // HAND temporary
		gi.dprintf("HAND %d c%d want %.1f %.1f was %.1f %.1f own %d %.1f %.1f see %d hold %d k %.2f\n", (int)level.framenum, me, want_yaw, want_pitch, hand[me].yaw, hand[me].pitch,
			hand_own_at[me] == level.framenum, hand_own_dy[me], hand_own_dp[me], ent->bot.see_enemies || BOTLIB_HeardNow(ent), hold, 0.6f + 0.04f * Q_clipf(BOTLIB_SkillLevel(ent), 0, 10));
	if (hold) {
		*yaw = hand[me].yaw;
		*pitch = hand[me].pitch;
		hand[me].dwy = hand[me].dwp = 0;
		return;
	}
	float sk = BOTLIB_SkillLevel(ent), k = 0.6f + 0.04f * Q_clipf(sk, 0, 10);
	if (ent->bot.see_enemies || BOTLIB_HeardNow(ent))
		k *= see->value;
	float g = Q_clipf(gain->value * k, 0.05f, 1);
	float dy = anglemod(want_yaw - hand[me].yaw + 180) - 180, dp = want_pitch - hand[me].pitch;
	float ffm = hand_own_at[me] == level.framenum ? 400 : ff->value;
	if (hand_own_at[me] == level.framenum) {
		dwy = hand_own_dy[me];
		dwp = hand_own_dp[me];
	}
	// a hand at rest stays there until the view wanted is "bot_hand_hold"
	// (3) degrees off, a third of that with a man in sight: the players'
	// view is still in 28% of frames, a man in sight or none, and then
	// moved - the bots' crept after every drift of what they looked at
	// (still in 21%). Not a player's own view: that has his rests in it.
	if (hand_own_at[me] != level.framenum && fabsf(hand[me].ry) < 0.3f && fabsf(hand[me].rp) < 0.3f) {
		float h = rest->value * (ent->bot.see_enemies ? 0.33f : 1);
		if (fabsf(dy) < h && fabsf(dp) < h) {
			*yaw = hand[me].yaw;
			*pitch = hand[me].pitch;
			hand[me].dwy = hand[me].dwp = 0;
			return;
		}
	}
	*yaw = anglemod(hand[me].yaw + hand_axis(dy, dwy, &hand[me].dwy, hand[me].ry, g, a0->value * k, a1->value * k, ffm, fin->value, tail->value));
	*pitch = hand[me].pitch + hand_axis(dp, dwp, &hand[me].dwp, hand[me].rp, g, a0->value * k, a1->value * k, ffm, fin->value, tail->value);
}

// The view the frame ended on, whoever turned it
static void hand_note(edict_t *ent)
{
	int me = ent - g_edicts;
	if (me < 1 || me > MAX_CLIENTS)
		return;
	float y = ent->client->v_angle[YAW], p = ent->client->v_angle[PITCH];
	if (p > 180)
		p -= 360;
	if (hand[me].at == level.framenum - 1) {
		hand[me].ry = anglemod(y - hand[me].yaw + 180) - 180;
		hand[me].rp = p - hand[me].pitch;
	} else
		hand[me].ry = hand[me].rp = 0;
	hand[me].yaw = y;
	hand[me].pitch = p;
	hand[me].at = level.framenum;
}

// a sniper rifle in hand, through the scope
static qboolean bot_sniper_zoomed(edict_t *ent)
{
	return ent->client && ent->client->weapon && ent->client->weapon->typeNum == SNIPER_NUM &&
		ent->client->resp.sniper_mode != SNIPER_1X && gi.cvar("bot_sniperaim", "1", 0)->value > 0;
}

void BOTLIB_Init(edict_t* self)
{
	self->classname = "bot";
	self->suicide_timeout = level.framenum + 15.0 * HZ;

	self->nav = NULL; //rekkie -- surface data

	self->enemy = NULL;
	self->movetarget = NULL;
	self->last_jumppad_node = INVALID;
	self->bot_strafe = 0;
	self->show_node_links = INVALID;
	self->show_node_links_time = 0;

	// Create dummy spawnpoint in non-training modes
	if (!training->value) {
		self->bot_spawnpoint = G_Spawn();
		self->bot_spawnpoint->botflags = 0;
	}

	//RiEvEr - new node pathing system
	memset(&(self->pathList), 0, sizeof(self->pathList));
	self->pathList.head = self->pathList.tail = NULL;
	//R

	self->client->resp.radio.gender = (self->client->pers.gender == GENDER_FEMALE) ? 1 : 0;

	// Save previous data (TODO: copy entire bot.skill struct)
	float prev_skill = self->bot.skill.overall;
	int pId = self->bot.personality.pId;

	memset(&self->bot, 0, sizeof(bot_t));

	// Restore previous data
	self->bot.skill.overall = prev_skill;
	self->bot.personality.pId = pId;

	// Ping
	// Set the average ping this bot will see
	int rng_ping_range = rand() % 5;
	if (rng_ping_range == 0)
		self->bot.bot_baseline_ping = (int)(3 + (random() * 33)); // Low ping bastard
	else if (rng_ping_range <= 3)
		self->bot.bot_baseline_ping = (int)(3 + (random() * 66)); // Average pinger
	else
		self->bot.bot_baseline_ping = (int)(7 + (random() * 227)); // High ping bastard

	// Enemies
	self->bot.old_enemy = NULL;
	self->bot.enemy_in_xhair = false;
	self->bot.enemy_dist = 0;
	self->bot.enemy_height_diff = 0;
	self->bot.enemy_seen_time = 0;
	self->bot.enemy_chase_time = 0;

	//memset(&self->bot.noises, 0, sizeof(int) * MAX_CLIENTS);
	//memset(&self->bot.noise_time, 0, sizeof(int) * MAX_CLIENTS);

	// Nav
	self->bot.state = BOT_MOVE_STATE_NONE; // Init bot navigation
	self->bot.prev_node = INVALID;
	self->bot.current_node = INVALID;
	self->bot.next_node = INVALID;
	self->bot.goal_node = INVALID;
	self->bot.stuck_node = INVALID;
	self->bot.walknode.touched_node = INVALID;
	self->bot.walknode.highlighted_node = INVALID;
	self->bot.walknode.prev_highlighted_node = INVALID;


	// Weapons
	self->bot.last_sniper_zoom_time = 0;
	self->bot.last_weapon_change_time = 0;

	if (teamplay->value) // Reset bot radio at the start of each round
	{
		// Radio
		BOTLIB_PrecacheRadioSounds();
		self->bot.radioTeamReportedIn = false;
		self->bot.radioLastSawAllyTime = 0;
		self->bot.radioTeamReportedInDelay = 75 + (rand() % 101); // Add a random delay between 75 and 175 ricks
		self->bot.radioReportIn = false;
		self->bot.radioReportInTime = 0;
		self->bot.radioReportInDelay = 30 + (rand() % 60); // Add a random delay between 30 and 90 ticks
		self->bot.radioBandaging = false;
		self->bot.radioLastHumanMsg[0] = '\0';
		self->bot.radioReportKills = (rand() % 2); // RNG if this bot will report its kills or not

		// Enemies
		if (ff_afterround->value)
			self->bot.ff_allies_after_rnd = ((rand() % 2) == 0); // 50% chance the bot will attack allies after a TP round ends

		// Update skin to match TP skins
		const char* s = Info_ValueForKey(self->client->pers.userinfo, "skin");
		AssignSkin(self, s, false /* nickChanged */);
	}

	// Bot personalities
	if (bot_personality->value) {
		BOTLIB_LoadBotPersonality(self);

		// Bot skill adjustment based on map and other prefs
		// Simple adjustments for now
		int skillPlus = 0;
		skillPlus += self->bot.personality.map_prefs;
		self->bot.skill.overall += skillPlus; // This will decrease skill if map_prefs is negative, max -1
		if (self->bot.skill.overall > MAX_BOTSKILL)
			self->bot.skill.overall = MAX_BOTSKILL;
	}
}

//rekkie -- Quake3 -- s
//==============
// BOTLIB_BotInputToUserCommand
// Translates bot input to actual Q2 movement calls
//==============
// Hopping and crouch shooting, the way players move.
//
// Hopping: a running bot jumps again the frame it lands (the jump comes
// before ground friction, so a landing costs no speed) and steers in the
// air to gain speed, as players strafe-jump. With sv_airaccelerate 0 the
// air acceleration is PM_Accelerate(wishdir, 300, 1): velocity along the
// wish direction grows up to 300, by at most 300 * frametime a frame, so
// the gain is greatest with the wish direction turned off the velocity by
// acos((300 - 300 * frametime) / speed) - the faster, the wider. The bot
// turns that way toward where it is going (the furthest node of its path
// it can run straight at), and when it is already on line it takes the
// sides by turns, a hop each, the zig-zag a player's hops make.
//   bot_hop           chance per landing to hop on (0 off, 1 always)
//   bot_hop_maxspeed  no gain past this (players reach 500-650)
//
// Crouch shooting: players crouch to shoot (the spread is smaller). When
// a bot opens fire it decides, by "bot_crouchshoot" (a chance per
// engagement), whether to crouch for it, if it still has the shot from
// crouch height; it does not hop while it shoots.

#define HOP_WISH        300     // pmove's maxspeed: the most a move key asks
#define HOP_LOOK        512     // how far down the path it aims
#define HOP_FIRE_HOLD   5       // frames (at 10 Hz) a shot keeps it in the fight

static struct {
	qboolean    hopping;        // in the air from a hop of ours
	int         side;           // which side it gains on when on line: +1/-1
	int         last_fire;      // level.framenum it last fired
	int         fight_start;
	qboolean    crouch;         // this engagement: crouched
} hop_state[MAX_CLIENTS + 1];

// the link type from one node to another, INVALID if none
static int BOTLIB_HopLink(int from, int to)
{
	if (from < 0 || to < 0 || from >= numnodes || to >= numnodes)
		return INVALID;
	for (int l = 0; l < nodes[from].num_links; l++)
		if (nodes[from].links[l].targetNode == to)
			return nodes[from].links[l].targetNodeType;
	return INVALID;
}

static qboolean BOTLIB_HopWalkLink(int type)
{
	return type == NODE_MOVE || type == NODE_STEP;
}

// floor all the way along the straight run from here to `to`: a corner
// cut must not run off an edge
static qboolean BOTLIB_HopFloor(edict_t *ent, const vec3_t to)
{
	static const vec3_t fmins = { -4, -4, 0 }, fmaxs = { 4, 4, 0 };
	vec3_t d;
	VectorSubtract(to, ent->s.origin, d);
	float len = VectorLength(d);
	for (float f = 32; f < len; f += 32) {
		vec3_t p, below;
		VectorMA(ent->s.origin, f / len, d, p);
		VectorCopy(p, below);
		below[2] -= 24 + STEPSIZE + 12;
		trace_t tr = gi.trace(p, (float *)fmins, (float *)fmaxs, below, ent, MASK_PLAYERSOLID);
		if (tr.fraction == 1 && !tr.startsolid)
			return false;
	}
	return true;
}

// a link that is run along: a walk, a step, a drop of a stair or two (the
// demo nav calls many of those drops), or none at all where the bot
// library's current node lags (the line and floor tests then decide)
static qboolean BOTLIB_HopRunLink(int from, int to)
{
	int type = BOTLIB_HopLink(from, to);
	if (BOTLIB_HopWalkLink(type) || type == INVALID)
		return true;
	return type == NODE_STAND_DROP && from >= 0 && to >= 0 && nodes[from].origin[2] - nodes[to].origin[2] <= 2 * STEPSIZE;
}

// where to steer: the furthest node down the path that is walked to, about
// level, within HOP_LOOK, and that a body can run at in a straight line.
// False when the way ahead is no run (a drop, a jump, a ladder next).
static qboolean BOTLIB_HopTarget(edict_t *ent, vec3_t out)
{
	int cur = ent->bot.current_node, next = ent->bot.next_node;
	static const vec3_t mins = { -16, -16, -24 + STEPSIZE }, maxs = { 16, 16, 32 };

	static int why[6];  // SPD temporary
	if (getenv("DN_SPD") && level.framenum % 600 == 0 && (why[0]|why[1]|why[2]|why[3]|why[4]|why[5])) { gi.dprintf("HOPWHY link %d z %d far %d trace %d floor %d ok %d\n", why[0], why[1], why[2], why[3], why[4], why[5]); memset(why, 0, sizeof(why)); }
	if (next < 0 || next >= numnodes || !BOTLIB_HopRunLink(cur, next)) {
		why[0]++;
		return false;
	}
	// the next node itself (or HOP_LOOK of the way to it) a straight run
	// away, no steeper than a stair: off the path (knocked aside, fallen)
	// it is botlib's to find the way back
	{
		vec3_t d, to;
		VectorSubtract(nodes[next].origin, ent->s.origin, d);
		float hor = sqrtf(d[0] * d[0] + d[1] * d[1]);
		if (fabsf(d[2]) > 2 * STEPSIZE + hor) { why[1]++; return false; }
		VectorCopy(nodes[next].origin, to);
		if (hor > HOP_LOOK) {
			VectorMA(ent->s.origin, HOP_LOOK / hor, d, to);
			why[2]++;
		}
		trace_t tr = gi.trace(ent->s.origin, (float *)mins, (float *)maxs, to, ent, MASK_PLAYERSOLID);
		if (tr.fraction < 1) { why[3]++; return false; }
		if (!BOTLIB_HopFloor(ent, to)) { why[4]++; return false; }
		why[5]++;
		VectorCopy(to, out);
		if (hor > HOP_LOOK)
			return true;
	}

	// down the path from the next node
	int i = 0;
	while (i < ent->bot.node_list_count && ent->bot.node_list[i] != next)
		i++;
	for (int prev = next; i + 1 < ent->bot.node_list_count; i++) {
		int n = ent->bot.node_list[i + 1];
		vec3_t d;
		if (n < 0 || n >= numnodes || !BOTLIB_HopRunLink(prev, n) || BOTLIB_HopLink(prev, n) == INVALID)
			break;
		VectorSubtract(nodes[n].origin, ent->s.origin, d);
		if (fabsf(nodes[n].origin[2] - nodes[prev].origin[2]) > 2 * STEPSIZE || VectorLength(d) > HOP_LOOK)
			break;
		trace_t tr = gi.trace(ent->s.origin, (float *)mins, (float *)maxs, nodes[n].origin, ent, MASK_PLAYERSOLID);
		if (tr.fraction < 1)
			break;
		if (!BOTLIB_HopFloor(ent, nodes[n].origin))
			break;          // the straight line runs over a drop
		VectorCopy(nodes[n].origin, out);
		prev = n;
	}
	return true;
}

// the wish direction (horizontal, unit) that gains the most speed while
// turning toward target
static void BOTLIB_HopWish(edict_t *ent, const vec3_t target, float frametime, float maxspeed, vec3_t wish)
{
	// as fast as it may toward the target: the push whose velocity at the end
	// of the frame, stepped as the player movement steps it, comes nearest
	// that (botlib_opening.c) - the strafe angle that gains most when on
	// line, a turn traded for speed when not
	vec3_t v = { ent->velocity[0], ent->velocity[1], 0 }, t, vd;
	if (gi.cvar("bot_hop_search", "1", 0)->value <= 0) {    // A/B temporary: the old fixed angle
		int self = ent - g_edicts;
		float speed = VectorNormalize(v);
		VectorSubtract(target, ent->s.origin, t);
		t[2] = 0;
		if (VectorNormalize(t) < 1)
			VectorCopy(v, t);
		if (speed < 1) {
			VectorCopy(t, wish);
			return;
		}
		float cross = v[0] * t[1] - v[1] * t[0], dot = DotProduct(v, t);
		int side = cross >= 0 ? 1 : -1;
		float theta;
		if (dot < 0.5f)
			theta = M_PI / 2;
		else if (speed >= maxspeed)
			theta = acosf(Q_clipf(dot, -1, 1));
		else {
			float c = (HOP_WISH - HOP_WISH * frametime) / speed;
			theta = c >= 1 ? 0 : acosf(c);
			if (dot > 0.99f)
				side = hop_state[self].side;
		}
		float cs = cosf(theta), sn = sinf(theta) * side;
		wish[0] = v[0] * cs - v[1] * sn;
		wish[1] = v[0] * sn + v[1] * cs;
		wish[2] = 0;
		return;
	}
	VectorSubtract(target, ent->s.origin, t);
	t[2] = 0;
	if (VectorNormalize(t) < 1)
		VectorNormalize2(v, t);
	VectorScale(t, maxspeed, vd);
	BOTLIB_BestPush(v, vd, ent->groundentity != NULL, wish);
	if (VectorLength(wish) < 0.5f)
		VectorCopy(t, wish);
}

// the wish direction as move keys, against the view the move is made with
static void BOTLIB_HopKeys(bot_input_t *bi, const vec3_t wish, usercmd_t *ucmd)
{
	vec3_t angles = { 0, bi->viewangles[YAW], 0 }, forward, right;

	AngleVectors(angles, forward, right, NULL);
	ucmd->forwardmove = SPEED_RUN * DotProduct(wish, forward);
	ucmd->sidemove = SPEED_RUN * DotProduct(wish, right);
}

// Where a hopping player looks: along the way he flies. A strafe jump is
// forward and a side key together, so the move is 45 degrees off the view
// and the view runs with the velocity, ahead of it by what the steering
// angle has past those 45 (turning hard: up to 45 more, into the turn).
// Turned at most HOP_TURN a frame, as a mouse does; the move keys are
// then taken against the view it ends at. Not while it has someone to
// aim at - the aim is botlib's.
static float HopAngle180(float a)
{
	a = fmodf(a + 180, 360);
	return a < 0 ? a + 180 : a - 180;
}

#define HOP_TURN        20      // degrees a frame (10 Hz): about a player's 90th percentile

static void BOTLIB_HopView(edict_t *ent, bot_input_t *bi, usercmd_t *ucmd, const vec3_t wish)
{
	if (ent->bot.see_enemies)
		return;

	float wish_yaw = RAD2DEG(atan2f(wish[1], wish[0])), want = wish_yaw;
	if (ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1] > 100 * 100) {
		float vel_yaw = RAD2DEG(atan2f(ent->velocity[1], ent->velocity[0]));
		float off = HopAngle180(wish_yaw - vel_yaw);
		float lead = fabsf(off) > 45 ? (fabsf(off) - 45) * (off > 0 ? 1 : -1) : 0;
		want = vel_yaw + Q_clipf(lead, -45, 45);
	}
	float cur = bi->viewangles[YAW];
	float turn = Q_clipf(HopAngle180(want - cur), -HOP_TURN * game.framediv, HOP_TURN * game.framediv);
	// framediv: HOP_TURN is per 10 Hz frame; at 40 Hz a quarter of it a frame
	turn /= game.framediv;
	bi->viewangles[YAW] = anglemod(cur + turn);
	ucmd->angles[YAW] = ANGLE2SHORT(bi->viewangles[YAW]);
}

// A hop cannot turn: in the air the velocity changes by at most 300 *
// frametime a frame, so a bot that takes off going the wrong way flies on
// into whatever is there, and the wall stops it dead - the jerk. It takes
// off only going within HOP_ALIGN of where it is heading, with the flight
// clear: a body, at the middle of the jump's height, swept along the
// velocity as far as a hop carries it.
#define HOP_ALIGN       0.82f   // cos 35 degrees
#define HOP_AIRTIME     0.675f  // a 270 u/s jump under 800 gravity

static qboolean BOTLIB_HopClear(edict_t *ent, const vec3_t target)
{
	vec3_t v = { ent->velocity[0], ent->velocity[1], 0 }, t, start, end;
	float speed = VectorNormalize(v);

	VectorSubtract(target, ent->s.origin, t);
	t[2] = 0;
	VectorNormalize(t);
	if (DotProduct(v, t) < HOP_ALIGN)
		return false;

	VectorCopy(ent->s.origin, start);
	start[2] += 24;     // about half way up a 45 unit hop
	VectorMA(start, speed * HOP_AIRTIME, v, end);
	trace_t tr = gi.trace(ent->s.origin, ent->mins, ent->maxs, start, ent, MASK_PLAYERSOLID);
	if (tr.fraction < 1)
		return false;
	tr = gi.trace(start, ent->mins, ent->maxs, end, ent, MASK_PLAYERSOLID);
	return tr.fraction == 1;
}

// a hop from the ground, where the way ahead is a run: true if it jumped
static qboolean BOTLIB_HopTakeoff(edict_t *ent, bot_input_t *bi, usercmd_t *ucmd, float frametime, float chance, float maxspeed)
{
	int self = ent - g_edicts;
	vec3_t target, wish, up, d;
	trace_t tr;

	if (ucmd->upmove != 0 || (ucmd->forwardmove == 0 && ucmd->sidemove == 0))
		return false;
	if (ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1] < 150 * 150)
		return false;         // up to speed first
	if (!BOTLIB_HopTarget(ent, target))
		return false;
	VectorSubtract(target, ent->s.origin, d);
	if (d[0] * d[0] + d[1] * d[1] < 64 * 64)
		return false;
	VectorCopy(ent->s.origin, up);
	up[2] += 40;            // a jump's room overhead
	tr = gi.trace(ent->s.origin, ent->mins, ent->maxs, up, ent, MASK_PLAYERSOLID);
	if (tr.fraction < 1)
		return false;
	if (!BOTLIB_HopClear(ent, target))
		return false;         // line up on the ground first
	if (random() >= chance)
		return false;

	ucmd->upmove = SPEED_RUN;
	hop_state[self].hopping = true;
	hop_state[self].side = hop_state[self].side > 0 ? -1 : 1;     // the other side this hop
	// the jump is made before the friction, and this frame's move is in the air
	BOTLIB_HopWish(ent, target, frametime, maxspeed, wish);
	BOTLIB_HopView(ent, bi, ucmd, wish);
	BOTLIB_HopKeys(bi, wish, ucmd);
	return true;
}

// Running on the ground, a player turns as the mouse does. Botlib's walk
// aims straight at the next node (they are some 50 units apart) and the
// ground acceleration, 300 u/s a frame at 10 Hz, swings the velocity round
// in one frame - and landing fast without hopping on, the friction takes
// most of the speed in that same frame. The move botlib wants is kept,
// turned from the velocity by at most HOP_RUNOUT_TURN a frame, on walks.
#define HOP_RUNOUT_TURN 30      // degrees a frame (10 Hz)
#define HOP_RUNOUT_MIN  150     // u/s: any run, not only a fast landing - botlib's walk turns at once

static void BOTLIB_HopRunOut(edict_t *ent, bot_input_t *bi, usercmd_t *ucmd)
{
	vec3_t angles = { 0, bi->viewangles[YAW], 0 }, forward, right, want, v, wish;
	float speed = sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]);

	if (speed < HOP_RUNOUT_MIN || ucmd->upmove != 0 || (ucmd->forwardmove == 0 && ucmd->sidemove == 0))
		return;
	if (!BOTLIB_HopWalkLink(BOTLIB_HopLink(ent->bot.current_node, ent->bot.next_node)))
		return;         // drops, ladders, jumps: botlib's own
	AngleVectors(angles, forward, right, NULL);
	for (int i = 0; i < 2; i++)
		want[i] = forward[i] * ucmd->forwardmove + right[i] * ucmd->sidemove;
	want[2] = 0;
	VectorNormalize(want);
	VectorSet(v, ent->velocity[0] / speed, ent->velocity[1] / speed, 0);

	float a = HopAngle180(RAD2DEG(atan2f(want[1], want[0]) - atan2f(v[1], v[0])));
	float lim = HOP_RUNOUT_TURN / (float)game.framediv;
	if (fabsf(a) <= lim)
		return;
	float r = DEG2RAD(a > 0 ? lim : -lim), cs = cosf(r), sn = sinf(r);
	wish[0] = v[0] * cs - v[1] * sn;
	wish[1] = v[0] * sn + v[1] * cs;
	wish[2] = 0;
	BOTLIB_HopKeys(bi, wish, ucmd);
}

// the ground turn limit also when not hopping (bot_hop 0, or in a fight
// without the crouch)
static void BOTLIB_HopGroundOnly(edict_t *ent, bot_input_t *bi, usercmd_t *ucmd)
{
	if (ent->groundentity && !ent->waterlevel)
		BOTLIB_HopRunOut(ent, bi, ucmd);
}

static void BOTLIB_Hop(edict_t *ent, bot_input_t *bi, usercmd_t *ucmd, qboolean fired)
{
	static cvar_t *bot_hop, *bot_hop_maxspeed, *bot_crouchshoot;
	int self = ent - g_edicts;
	vec3_t target, wish;

	if (!bot_hop) {
		bot_hop = gi.cvar("bot_hop", "1", 0);
		bot_hop_maxspeed = gi.cvar("bot_hop_maxspeed", "600", 0);
		bot_crouchshoot = gi.cvar("bot_crouchshoot", "0.85", 0);
	}
	if (self < 1 || self > MAX_CLIENTS)
		return;

	// the fight: a shot now, or a moment ago
	if (fired) {
		if (level.framenum - hop_state[self].last_fire > HOP_FIRE_HOLD * game.framediv) {
			// a new engagement: crouch for it, if the shot is there from down low
			hop_state[self].fight_start = level.framenum;
			hop_state[self].crouch = false;
			int tn = ent->client->weapon ? ent->client->weapon->typeNum : 0;
			if (ent->enemy && tn != HC_NUM && tn != M3_NUM && tn != KNIFE_NUM && tn != SNIPER_NUM && random() < bot_crouchshoot->value) {
				ent->s.origin[2] -= 14;
				hop_state[self].crouch = ACEAI_CheckShot(ent);
				ent->s.origin[2] += 14;
			}
		}
		hop_state[self].last_fire = level.framenum;
	}
	qboolean fighting = level.framenum - hop_state[self].last_fire <= HOP_FIRE_HOLD * game.framediv;
	if (fighting && hop_state[self].crouch && ent->groundentity && !ent->waterlevel &&
	    !(bi->actionflags & (ACTION_JUMP | ACTION_BOXJUMP | ACTION_JUMPPAD))) {
		ucmd->upmove = -SPEED_RUN;
		hop_state[self].hopping = false;
		return;
	}

	if (bot_hop->value <= 0 || fighting || ent->client->leg_damage || ent->waterlevel ||
	    (bi->actionflags & (ACTION_JUMP | ACTION_BOXJUMP | ACTION_JUMPPAD | ACTION_CROUCH | ACTION_HOLDJUMP))) {
		hop_state[self].hopping = false;
		if (!(bi->actionflags & (ACTION_JUMP | ACTION_BOXJUMP | ACTION_JUMPPAD | ACTION_CROUCH | ACTION_HOLDJUMP)))
			BOTLIB_HopGroundOnly(ent, bi, ucmd);
		return;
	}
	float frametime = ucmd->msec * 0.001f;
	if (getenv("DN_SPD"))   // SPD temporary
		gi.dprintf("SPD %d c%d %.0f %d %.0f %.0f\n", (int)level.framenum, self, sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]), ent->groundentity != NULL, ent->s.origin[0], ent->s.origin[1]);

	if (!ent->groundentity) {
		// in the air: steer for speed, from a hop of ours only
		if (!hop_state[self].hopping || !BOTLIB_HopTarget(ent, target))
			return;
		BOTLIB_HopWish(ent, target, frametime, bot_hop_maxspeed->value, wish);
		BOTLIB_HopView(ent, bi, ucmd, wish);
		BOTLIB_HopKeys(bi, wish, ucmd);
		ucmd->upmove = 0;       // let go, so the landing can jump again
		return;
	}

	// on the ground: hop on, or start, where the way ahead is a run
	hop_state[self].hopping = false;
	if (BOTLIB_HopTakeoff(ent, bi, ucmd, frametime, bot_hop->value, bot_hop_maxspeed->value))
		return;
	// or run it: at the furthest point down the path it can run straight
	// to, corners cut, strafing for speed as players do on the ground
	if (gi.cvar("bot_hop_search", "1", 0)->value > 0 && ucmd->upmove == 0 && (ucmd->forwardmove || ucmd->sidemove) && BOTLIB_HopTarget(ent, target)) {
		BOTLIB_HopWish(ent, target, frametime, bot_hop_maxspeed->value, wish);
		if (getenv("DN_SPD") && ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1] < 30 * 30) {  // SPD temporary
			trace_t t1 = gi.trace(ent->s.origin, ent->mins, ent->maxs, target, ent, MASK_PLAYERSOLID);
			gi.dprintf("STUCK %d c%d at %.0f %.0f %.0f target %.0f %.0f %.0f cur %d next %d full-hull %.2f startsolid %d hit %s end %.0f %.0f %.0f wish %.2f %.2f\n", (int)level.framenum, self,
				ent->s.origin[0], ent->s.origin[1], ent->s.origin[2], target[0], target[1], target[2], ent->bot.current_node, ent->bot.next_node, t1.fraction, t1.startsolid, t1.ent ? (t1.ent->client ? "player" : (t1.ent->classname ? t1.ent->classname : "?")) : "-", t1.endpos[0], t1.endpos[1], t1.endpos[2], wish[0], wish[1]);
		}
		BOTLIB_HopView(ent, bi, ucmd, wish);
		BOTLIB_HopKeys(bi, wish, ucmd);
		return;
	}
	BOTLIB_HopRunOut(ent, bi, ucmd);
}

// A jump or a ladder of the players' (botlib_moves.c) with an enemy in
// sight: the move has the feet, the aim stays on him - the move turns the
// view its own way, so its keys are turned back to the aim's
// fought crouched and still, fire held in the air: the M4 and MP5, and
// a pistol past bot_pistolcrouch (300) units - the pistol's spread is six
// times its base on the run and 0.65 crouched, and bots fired it running
// (a fifth of their pistol shots at a man in sight went into the ground
// around him, most at 1000 units and further)
static qboolean bot_crouchgun(edict_t *ent)
{
	int tn = ent->client && ent->client->weapon ? ent->client->weapon->typeNum : 0;
	if (tn == M4_NUM || tn == MP5_NUM)
		return true;
	if (tn != MK23_NUM && tn != DUAL_NUM)
		return false;
	float d = gi.cvar("bot_pistolcrouch", "300", 0)->value;
	if (d <= 0)
		return false;
	return !ent->enemy || !ent->enemy->inuse || Distance(ent->s.origin, ent->enemy->s.origin) > d;
}

static qboolean BOTLIB_MoveRunAimed(edict_t *ent, bot_input_t *bi, usercmd_t *ucmd)
{
	vec3_t aim;
	VectorCopy(bi->viewangles, aim);
	if (!BOTLIB_MoveRun(ent, bi, ucmd))
		return false;
	if (!ent->bot.see_enemies || !BOTLIB_MoveIsJump(ent))
		return true;        // (a ladder is climbed by the view on it)
	vec3_t a0 = { 0, bi->viewangles[YAW], 0 }, a1 = { 0, aim[YAW], 0 }, f0, r0, f1, r1, wish;
	AngleVectors(a0, f0, r0, NULL);
	AngleVectors(a1, f1, r1, NULL);
	for (int i = 0; i < 3; i++)
		wish[i] = f0[i] * ucmd->forwardmove + r0[i] * ucmd->sidemove;
	float fm = DotProduct(wish, f1), sm = DotProduct(wish, r1);
	float big = max(fabsf(fm), fabsf(sm));
	if (big > SPEED_RUN) {
		fm *= SPEED_RUN / big;
		sm *= SPEED_RUN / big;
	}
	ucmd->forwardmove = fm;
	ucmd->sidemove = sm;
	VectorCopy(aim, bi->viewangles);
	ucmd->angles[YAW] = ANGLE2SHORT(aim[YAW]);
	ucmd->angles[PITCH] = ANGLE2SHORT(aim[PITCH]);
	return true;
}

static qboolean dn_fightrun(edict_t *ent, bot_input_t *bi, usercmd_t *ucmd) { qboolean r; PROF(21, r = BOTLIB_FightRun(ent, bi, ucmd)); return r; }
void BOTLIB_BotInputToUserCommand(edict_t* ent, bot_input_t* bi, usercmd_t* ucmd, vec3_t delta_angles, int time)
{
	vec3_t angles, forward, right;
	float f, r, u, m;

	//clear the whole structure
	//memset(ucmd, 0, sizeof(usercmd_t));

	//the duration for the user command in milli seconds
	//ucmd->serverTime = time;
	//ucmd->weapon = bi->weapon;



	//set the buttons
	if (bi->actionflags & ACTION_RESPAWN) ucmd->buttons = BUTTON_ATTACK;
	// the reaction, by skill: no shot for a moment after an enemy comes into
	// view ("bot_react": 550 ms less 40 a skill point - 270 at the default
	// 7, 150 at 10; a player's is ~200-250). Seen again within a second, it
	// is the same sighting
	// - the view held where it was too (bot_react_reacting): holding the
	// fire alone while the aim turned on was a steadier first shot, and won
	// the slow bots more rounds
	qboolean reacting = false;
	{
		static int sighted_at[MAX_CLIENTS + 1], seen_at[MAX_CLIENTS + 1];
		int me = ent - g_edicts;
		float react = gi.cvar("bot_react", "1", 0)->value;
		if (me >= 1 && me <= MAX_CLIENTS && react > 0) {
			if (ent->bot.see_enemies) {
				if (level.framenum - seen_at[me] > HZ)
					sighted_at[me] = level.framenum;
				seen_at[me] = level.framenum;
				// (and quicker again over 7: 90 ms at 10 - at 150 the best bots read as slow)
				float sk = BOTLIB_SkillLevel(ent);
				float ms = react * (550 - 40 * sk - 20 * max(sk - 7, 0));
				if ((level.framenum - sighted_at[me]) * 1000.0f / HZ < ms) {
					bi->actionflags &= ~ACTION_ATTACK;
					reacting = true;
				}
			}
		}
	}
	{
		int me_ = ent - g_edicts;     // AIM temporary
		if (me_ >= 1 && me_ <= MAX_CLIENTS)
			bot_reacting[me_] = reacting;
	}
	// an empty gun with a spare magazine: let go of the trigger and reload.
	// The game drops a reload while the trigger is held (the weapon stays
	// FIRING, clicking), and BOTLIB_Reload only runs every 2 s, so a bot
	// with a held M4 trigger stood clicking a whole fight. (The hand cannon
	// is left out: canFire wants both barrels, single mode fires on one.)
	{
		static int empty_since[MAX_CLIENTS + 1];	// EMPTY temporary
		int me = ent - g_edicts;
		qboolean empty = false;
		if (ent->client->weapon && ent->client->curr_weap != HC_NUM && IS_ALIVE(ent) &&
			!(teamplay->value && lights_camera_action > 0)) {
			int t = ent->client->curr_weap;
			if ((t == MK23_NUM || t == DUAL_NUM || t == MP5_NUM || t == M4_NUM ||
				 t == M3_NUM || t == SNIPER_NUM) && !canFire(ent) &&
				ent->client->weaponstate != WEAPON_RELOADING &&
				ent->client->weapon->ammo &&
				ent->client->inventory[ITEM_INDEX(FindItem(ent->client->weapon->ammo))] > 0) {
				empty = true;
				if (gi.cvar("bot_emptyreload", "1", 0)->value) {
					bi->actionflags &= ~ACTION_ATTACK;
					if (ent->client->reload_attempts <= 0) {
						ent->bot.last_weapon_reload_time = 0;
						BOTLIB_Reload(ent);
					}
				}
			}
		}
		if (me >= 1 && me <= MAX_CLIENTS) {
			if (empty && !empty_since[me])
				empty_since[me] = level.framenum;
			if (empty && empty_since[me] && level.framenum - empty_since[me] == 10 && getenv("DN_POS"))
				Com_Printf("EMPTYLONG %s w%d ws%d ra%d band%d/%d rds%d last%d\n", ent->client->pers.netname, ent->client->curr_weap,
					ent->client->weaponstate, ent->client->reload_attempts, ent->client->bandaging, ent->client->bandage_stopped,
					ent->client->m4_rds, ent->bot.last_weapon_reload_time - level.framenum);
			else if (!empty && empty_since[me]) {
				if (getenv("DN_POS"))
					Com_Printf("EMPTY %s %d %d\n", ent->client->pers.netname, ent->client->curr_weap, level.framenum - empty_since[me]);
				empty_since[me] = 0;
			}
		}
	}
	qboolean fired = (bi->actionflags & ACTION_ATTACK) != 0;
	if (bi->actionflags & ACTION_ATTACK) ucmd->buttons |= BUTTON_ATTACK;
	bi->actionflags &= ~ACTION_ATTACK;

	// one of the players' jumps or ladders (botlib_moves.c): made with the
	// keys, so none of the bot library's launches and velocity writes
	// or a player's whole round opening played back (botlib_opening.c)
	qboolean opening = BOTLIB_OpeningActive(ent);
	qboolean special_move = !opening && BOTLIB_MoveActive(ent);
	if (getenv("DN_POS") && BOTLIB_MoveBusy(ent))    // MVF temporary
		gi.dprintf("MVF %d c%d opening %d special %d gnd %d vz %.0f up %d\n", (int)level.framenum, (int)(ent - g_edicts), opening, special_move, ent->groundentity != NULL, ent->velocity[2], ucmd->upmove);
	if (opening || special_move)
		bi->actionflags &= ~(ACTION_JUMP | ACTION_JUMPPAD | ACTION_BOXJUMP | ACTION_MOVEUP | ACTION_MOVEDOWN | ACTION_CROUCH | ACTION_HOLDJUMP);

	/*
	if (bi->actionflags & ACTION_TALK) ucmd->buttons |= BUTTON_TALK;
	if (bi->actionflags & ACTION_GESTURE) ucmd->buttons |= BUTTON_GESTURE;
	if (bi->actionflags & ACTION_USE) ucmd->buttons |= BUTTON_USE_HOLDABLE;
	if (bi->actionflags & ACTION_WALK) ucmd->buttons |= BUTTON_WALKING;
	if (bi->actionflags & ACTION_AFFIRMATIVE) ucmd->buttons |= BUTTON_AFFIRMATIVE;
	if (bi->actionflags & ACTION_NEGATIVE) ucmd->buttons |= BUTTON_NEGATIVE;
	if (bi->actionflags & ACTION_GETFLAG) ucmd->buttons |= BUTTON_GETFLAG;
	if (bi->actionflags & ACTION_GUARDBASE) ucmd->buttons |= BUTTON_GUARDBASE;
	if (bi->actionflags & ACTION_PATROL) ucmd->buttons |= BUTTON_PATROL;
	if (bi->actionflags & ACTION_FOLLOWME) ucmd->buttons |= BUTTON_FOLLOWME;
	*/



	// Radio wave animations
	// Enemy interaction
	if (bi->radioflags & RADIO_ENEMY_DOWN) BOTLIB_Wave(ent, WAVE_POINT);
	else if (bi->radioflags & RADIO_ENEMY_SIGHTED) BOTLIB_Wave(ent, WAVE_FLIPOFF);
	// Assistance required
	else if (bi->radioflags & RADIO_TAKING_FIRE) BOTLIB_Wave(ent, WAVE_FLIPOFF);
	else if (bi->radioflags & RADIO_IM_HIT) BOTLIB_Wave(ent, WAVE_TAUNT);
	else if (bi->radioflags & RADIO_COVER) BOTLIB_Wave(ent, WAVE_TAUNT);
	// Team reporting
	else if (bi->radioflags & RADIO_TEAM_REPORT_IN) BOTLIB_Wave(ent, WAVE_WAVE);
	else if (bi->radioflags & RADIO_REPORTIN) BOTLIB_Wave(ent, WAVE_SALUTE);
	else if (bi->radioflags & RADIO_TEAMMATE_DOWN) BOTLIB_Wave(ent, WAVE_SALUTE);
	// Directions
	else if (bi->radioflags & RADIO_BACK) BOTLIB_Wave(ent, WAVE_POINT);
	else if (bi->radioflags & RADIO_FORWARD) BOTLIB_Wave(ent, WAVE_POINT);
	else if (bi->radioflags & RADIO_UP) BOTLIB_Wave(ent, WAVE_POINT);
	else if (bi->radioflags & RADIO_DOWN) BOTLIB_Wave(ent, WAVE_POINT);
	else if (bi->radioflags & RADIO_LEFT) BOTLIB_Wave(ent, WAVE_POINT);
	else if (bi->radioflags & RADIO_RIGHT) BOTLIB_Wave(ent, WAVE_POINT);







	ent->bot.bi.radioflags = 0; // Clear radio flags


	// Adjust throwing pitch if using throwing knives
	//if (ent->client->weapon == FindItemByNum(KNIFE_NUM) && ent->client->pers.knife_mode == 1) // Throwing knives
	//	bi->viewangles[PITCH] = BOTLIB_ThrowingKnifePitch(ent);


	//set the view angles
	//NOTE: the ucmd->angles are the angles WITHOUT the delta angles
	ucmd->angles[PITCH] = ANGLE2SHORT(bi->viewangles[PITCH]);
	ucmd->angles[YAW] = ANGLE2SHORT(bi->viewangles[YAW]);
	ucmd->angles[ROLL] = ANGLE2SHORT(bi->viewangles[ROLL]);
	/*
	//subtract the delta angles
	for (j = 0; j < 3; j++) {
		temp = ucmd->angles[j] - delta_angles[j];
		ucmd->angles[j] = temp;
	}
	*/


	if (bi->dir[2])
		angles[PITCH] = bi->viewangles[PITCH];
	else
		angles[PITCH] = 0;
	angles[YAW] = bi->viewangles[YAW];
	angles[ROLL] = 0;

	// No movement
	//if (VectorEmpty(bi->dir)) return;
	if ((bi->actionflags & ACTION_HOLDPOS) && !opening)
	{
		// Kill velocity
		bi->actionflags = 0;
		bi->speed = 0;
		if (!BOTLIB_RealKeys(ent)) {	// (keys off: the ground's friction stops it)
			ent->velocity[0] *= 0.9;
			ent->velocity[1] *= 0.9;
			ent->velocity[2] *= 0.9;
		}

		return;
	}
	else
	{
		//NOTE: movement is relative to the REAL view angles
		//get the horizontal forward and right vector
		AngleVectors(angles, forward, right, NULL);
		//bot input speed is in the range [0, 400] - SPEED_RUN
		//bi->speed = bi->speed * 127 / SPEED_RUN;

		// Cap max speed
		if (bi->speed > SPEED_RUN) bi->speed = SPEED_RUN;
		else if (bi->speed < -SPEED_RUN) bi->speed = -SPEED_RUN;

		//set the view independent movement
		f = DotProduct(forward, bi->dir);
		r = DotProduct(right, bi->dir);
		u = fabs(forward[2]) * bi->dir[2];
		m = fabs(f);

		if (fabs(r) > m) {
			m = fabs(r);
		}

		if (fabs(u) > m) {
			m = fabs(u);
		}

		if (m > 0) {
			f *= bi->speed / m;
			r *= bi->speed / m;
			u *= bi->speed / m;
		}

		if (ent->client->leg_damage == 0) // No jumping if legs are broken
			u = 0;

		ucmd->forwardmove = f;
		ucmd->sidemove = r;
		ucmd->upmove = u;
	}

	if (bi->actionflags & ACTION_MOVEFORWARD) ucmd->forwardmove = SPEED_RUN; // 127
	if (bi->actionflags & ACTION_MOVEBACK) ucmd->forwardmove = -SPEED_RUN; // -127
	if (bi->actionflags & ACTION_MOVELEFT) ucmd->sidemove = -SPEED_RUN; // -127
	if (bi->actionflags & ACTION_MOVERIGHT) ucmd->sidemove = SPEED_RUN; // 127


	//jump/moveup
//if (bi->actionflags & ACTION_JUMP && ent->client->leg_damage == 0) ucmd->upmove = SPEED_RUN; // 127

	if ((bi->actionflags & ACTION_HOLDJUMP) && (ent->groundentity)) // Stop holding jump if on ground
	{
		bi->actionflags &= ~ACTION_HOLDJUMP;
	}
	if ((bi->actionflags & ACTION_HOLDJUMP)) // Hold jump if in air
	{
		if (ent->groundentity == NULL)
			ucmd->upmove = SPEED_RUN;
		else
			bi->actionflags &= ~ACTION_HOLDJUMP;
	}
	// an M4 or MP5 with a man in sight: no jumping (the crouch below); the
	// bot library's dodge jumps still went off, with their velocity boost
	if (ent->bot.see_enemies && ent->enemy && bot_crouchgun(ent) &&
		BOTLIB_SkillLevel(ent) > 3 && gi.cvar("bot_riflecrouch", "1", 0)->value > 0)
		bi->actionflags &= ~(ACTION_JUMP | ACTION_BOXJUMP);
	if (bi->actionflags & ACTION_JUMP && ent->client->leg_damage == 0) // Initiate jump if no leg damage
	{
		// Slow down
		//ucmd->forwardmove = 0;
		//ucmd->sidemove = 0;
		//ucmd->upmove = 0;

		//bi->actionflags &= ~ACTION_JUMP;
		//bi->actionflags |= ACTION_HOLDJUMP;
		ucmd->upmove = SPEED_RUN;
		if (ent->groundentity && !BOTLIB_RealKeys(ent)) // Give a slight boost if on ground
			ent->velocity[2] += 50;

		ucmd->forwardmove = SPEED_RUN;
	}
	if (bi->actionflags & ACTION_BOXJUMP && ent->client->leg_damage == 0) // Initiate jump if no leg damage
	{
		// Slow down
		//ucmd->forwardmove = 0;
		//ucmd->sidemove = 0;
		//ucmd->upmove = 0;

		//bi->actionflags &= ~ACTION_JUMP;
		//bi->actionflags |= ACTION_HOLDJUMP;
		ucmd->upmove = SPEED_RUN;
		if (ent->groundentity && !BOTLIB_RealKeys(ent)) // Give a slight boost if on ground
			ent->velocity[2] += 325; // 400

		ucmd->forwardmove = SPEED_RUN;
	}
	if (bi->actionflags & ACTION_JUMPPAD && ent->client->leg_damage == 0) // Initiate jump if no leg damage
	{
		// Check the bot is touching a jump node before attempting to jump
		int nodelist[MAX_NODELIST];
		int nodes_touched = BOTLIB_NodeTouchNodes(ent->s.origin, vec3_origin, 8, ent->mins, ent->maxs, nodelist, MAX_NODELIST, INVALID);
		if (nodes_touched && ent->bot.current_node != INVALID && ent->bot.next_node != INVALID)
		{
			for (int i = 0; i < nodes_touched; i++)
			{
				//Com_Printf("%s %s touched node %d\n", __func__, ent->client->pers.netname, nodelist[i]);
				//if (nodes[nodelist[i]].type & NODE_JUMPPAD)
				if (nodes[nodelist[i]].nodenum == ent->bot.current_node)
				{
					//Com_Printf("%s %s touched jump node %d\n", __func__, ent->client->pers.netname, nodelist[i]);
					// Attempt jump
					BOTLIB_DoParabolaJump(ent, nodes[ent->bot.next_node].origin);
					bi->actionflags &= ~ACTION_JUMPPAD;
					break;
				}
			}
		}
	}
	//crouch/movedown
	if (bi->actionflags & ACTION_CROUCH) ucmd->upmove = -SPEED_RUN; // -127

	//ladder - movedown, moveup
	if (bi->actionflags & ACTION_MOVEDOWN)
	{
		ucmd->forwardmove = 50; // jump/move up
		ucmd->upmove = -SPEED_WALK; // crouch

		// Slow turning speed
		if (!BOTLIB_RealKeys(ent)) {	// (keys: the ladder's own movement)
		ent->velocity[0] *= 0.25;
		ent->velocity[1] *= 0.25;

		ent->velocity[2] = -100; // Slow decent
		}

		//Com_Printf("%s %s ladder down\n", __func__, ent->client->pers.netname);

		//vec3_t dist;
		//VectorNormalize(dist);
		//VectorScale(dist, 20, ent->velocity); // Apply it
	}
	if (bi->actionflags & ACTION_MOVEUP)
	{
		/*
		// Check we're looking in the direction of a ladder
		qboolean on_ladder = false;
		{
			float yaw_rad = 0;
			vec3_t fwd = { 0 }, end = { 0 };
			trace_t tr;

			yaw_rad = DEG2RAD(ent->s.angles[YAW]);
			fwd[0] = cos(yaw_rad);
			fwd[1] = sin(yaw_rad);

			VectorMA(ent->s.origin, 16, fwd, end);

			tr = gi.trace(ent->s.origin, ent->mins, ent->maxs, end, ent, MASK_PLAYERSOLID);

			on_ladder = ((tr.fraction < 1) && (tr.contents & CONTENTS_LADDER));
		}

		if (on_ladder)
		{
			ent->velocity[2] += 10;
			ucmd->upmove = SPEED_WALK;
			Com_Printf("%s %s ladder up\n", __func__, ent->client->pers.netname);
		}
		*/

		//Com_Printf("%s %s ladder up\n", __func__, ent->client->pers.netname);

		ucmd->forwardmove = SPEED_RUN; // jump/move up
		ucmd->upmove = SPEED_RUN; // jump/move up

		// Slow turning speed
		if (!BOTLIB_RealKeys(ent)) {	// (keys: the ladder's own movement)
		ent->velocity[0] *= 0.25;
		ent->velocity[1] *= 0.25;

		// Go up
		ent->velocity[2] = 200; // Slow upward movement
		}

		/*
		// Check if touching ladder with an overly large hitbox
		if (0)
		{
			vec3_t min = { -32, -32, -60 };
			vec3_t max = { 32, 32, 60 };
			trace_t tr = gi.trace(ent->s.origin, min, max, ent->s.origin, ent, MASK_PLAYERSOLID);
			if ((tr.contents & CONTENTS_LADDER) || tr.contents & CONTENTS_SOLID)
			{
				ent->velocity[2] = 200; // Slow upward movement

				//Com_Printf("%s %s ladder up\n", __func__, ent->client->pers.netname);
				return;
			}
		}
		*/

		//ent->movetype == MOVETYPE_FLY;

		/*
		vec3_t dist;
		VectorNormalize(dist);
		VectorScale(dist, 20, ent->velocity); // Apply it

		for (int i = 0; i < 3; i++)
			ent->velocity[i] = 200 * bi->dir[i];
		*/
	}


	if (opening)
		PROF(18, BOTLIB_OpeningRun(ent, bi, ucmd));
	else if (special_move && BOTLIB_MoveRunAimed(ent, bi, ucmd))
		;
	else if (ent->bot.see_enemies && ent->enemy && !(bi->actionflags & (ACTION_JUMPPAD | ACTION_BOXJUMP)) && dn_fightrun(ent, bi, ucmd))
		;       // the fight: a player's feet under botlib's aim
	else {
		if (!ent->bot.see_enemies)
			BOTLIB_FightDone(ent);
		PROF(19, BOTLIB_Hop(ent, bi, ucmd, fired));
		PROF(20, BOTLIB_LookField(ent, bi, ucmd));        // looking where the players look
		if (BOTLIB_RoofHold(ent) || (ent->groundentity && BOTLIB_BandageHold(ent)))
			ucmd->forwardmove = ucmd->sidemove = ucmd->upmove = 0;   // holding on a roof
		BOTLIB_ViewOffWall(ent, bi, ucmd);                      // not at a wall
		BOTLIB_ViewWatch(ent, bi, ucmd);                        // nor its back to a man it just saw
		ucmd->angles[YAW] = ANGLE2SHORT(bi->viewangles[YAW]);
		ucmd->angles[PITCH] = ANGLE2SHORT(bi->viewangles[PITCH]);
		if (!BOTLIB_DodgeRun(ent, bi, ucmd) && !BOTLIB_PeekRun(ent, bi, ucmd))    // just shot at: off the spot; a sniper back out for the next
			BOTLIB_CrouchField(ent, ucmd);      // and crouched where they crouch
	}

	// an M4 or MP5 in a fight: down into a crouch and no shot in the air,
	// as players fight with them - crouched in 73% of their rifle shot
	// frames, in the air in 6% (64 gangsta demos); the bots, taking the
	// jumps of the players' fight pieces and openings while botlib fired,
	// were crouched in 26% and in the air in 23% (11 Dec 2026). The crouch
	// is chosen once a fight ("bot_riflecrouch" x a chance by skill: 0.65
	// at 0, 1 from 5 up), the held fire in the air over skill 3
	BOTLIB_BurstTick(ent, bi, ucmd);     // at range: bursts, then cover
	if (BOTLIB_OpenFireHold(ent)) {      // running its opening on: half the magazine kept
		ucmd->buttons &= ~BUTTON_ATTACK;
		bi->actionflags &= ~ACTION_ATTACK;
	}
	{
		static int rc_fight_at[MAX_CLIENTS + 1];
		static qboolean rc_crouch[MAX_CLIENTS + 1];
		int me = ent - g_edicts;
		// a rifle bot with a man in sight in a nav jump: let go of it on
		// the ground (the fight first, crouched), hold the fire in the air
		// (it shot through its jumps: 50 of 550 rifle shot frames)
		if (bot_crouchgun(ent) && special_move && ent->bot.see_enemies && ent->enemy && IS_ALIVE(ent) &&
			BOTLIB_SkillLevel(ent) > 3 && gi.cvar("bot_riflecrouch", "1", 0)->value > 0) {
			if (!ent->groundentity) {
				ucmd->buttons &= ~BUTTON_ATTACK;
				bi->actionflags &= ~ACTION_ATTACK;
			} else if (BOTLIB_MoveYield(ent))
				special_move = false;
		}
		// (with leg damage too - it stops a jump, not a crouch - and for a
		// shot at where he was, out of sight: half the bots' standing rifle
		// shots were one or the other)
		// a pistol far off: only with the aim on his body. Past 1000 units
		// its spread is wider than him, and the shots aimed a degree off
		// went into the floor round him (most of the bots' pistol shots
		// into the ground with him in sight)
		if ((ucmd->buttons & BUTTON_ATTACK) && ent->enemy && ent->enemy->inuse && ent->bot.see_enemies &&
			ent->client->weapon && (ent->client->weapon->typeNum == MK23_NUM || ent->client->weapon->typeNum == DUAL_NUM)) {
			float far = gi.cvar("bot_pistolrange", "1000", 0)->value;
			vec3_t eye = { ent->s.origin[0], ent->s.origin[1], ent->s.origin[2] + ent->viewheight }, chest, d, ang;
			VectorCopy(ent->enemy->s.origin, chest);
			chest[2] += 8;
			VectorSubtract(chest, eye, d);
			float dist = VectorLength(d);
			if (far > 0 && dist > far) {
				vectoangles(d, ang);
				float ap = ang[PITCH] > 180 ? ang[PITCH] - 360 : ang[PITCH];
				float vp = ent->client->v_angle[PITCH] > 180 ? ent->client->v_angle[PITCH] - 360 : ent->client->v_angle[PITCH];
				float ey = fabsf(anglemod(ent->client->v_angle[YAW] - ang[YAW] + 180) - 180), ep = fabsf(vp - ap);
				float body = RAD2DEG(atanf(14 / dist));
				if (ey > body || ep > body) {
					ucmd->buttons &= ~BUTTON_ATTACK;
					bi->actionflags &= ~ACTION_ATTACK;
				}
			}
		}
		if (me >= 1 && me <= MAX_CLIENTS && bot_crouchgun(ent) && !BOTLIB_CoverActive(ent) && !BOTLIB_OpeningActive(ent) &&
			((ent->bot.see_enemies && ent->enemy) || (ucmd->buttons & BUTTON_ATTACK)) &&
			IS_ALIVE(ent) && ent->waterlevel <= 1 && !special_move) {
			float sk = BOTLIB_SkillLevel(ent);
			if (level.framenum - rc_fight_at[me] > 2 * HZ)
				rc_crouch[me] = random() < gi.cvar("bot_riflecrouch", "1", 0)->value * Q_clipf(0.65f + 0.07f * sk, 0, 1);
			if (sk >= 5 && gi.cvar("bot_riflecrouch", "1", 0)->value >= 1)
				rc_crouch[me] = true;   // the good ones every time (players: 99%, but over a ledge)
			rc_fight_at[me] = level.framenum;
			if (!ent->groundentity && sk > 3 && gi.cvar("bot_rifleair", "1", 0)->value > 0) {
				ucmd->buttons &= ~BUTTON_ATTACK;    // in the air: wait for the ground
				bi->actionflags &= ~ACTION_ATTACK;
			}
			if (rc_crouch[me]) {
				// up only to shoot over a ledge: him seen from a standing
				// eye and not from a crouched one
				vec3_t eye_lo, eye_hi, at;
				VectorCopy(ent->s.origin, eye_lo);
				VectorCopy(ent->s.origin, eye_hi);
				eye_lo[2] += 8;
				eye_hi[2] += 22;
				if (ent->enemy)
					VectorCopy(ent->enemy->s.origin, at);
				else
					VectorCopy(eye_hi, at);
				at[2] += 16;
				qboolean over_ledge = false;
				trace_t lo = { .fraction = 1 };
				if (ent->enemy)
					lo = gi.trace(eye_lo, NULL, NULL, at, ent, MASK_SHOT & ~CONTENTS_MONSTER);
				if (lo.fraction < 1 && lo.ent != ent->enemy) {
					trace_t hi = gi.trace(eye_hi, NULL, NULL, at, ent, MASK_SHOT & ~CONTENTS_MONSTER);
					over_ledge = hi.fraction == 1 || hi.ent == ent->enemy;
				}
				if (!over_ledge && (ent->groundentity || ucmd->upmove > 0)) {
					ucmd->upmove = -SPEED_RUN;  // (no jump: down)
					// down first, then the shot: players are crouched when
					// they fire (the bots fired the frame they went down)
					if (ent->groundentity && !(ent->client->ps.pmove.pm_flags & PMF_DUCKED) && sk >= 5) {
						ucmd->buttons &= ~BUTTON_ATTACK;
						bi->actionflags &= ~ACTION_ATTACK;
					}
				}
			}
			if (getenv("DN_RC"))	// RC temporary
				gi.dprintf("RC %d c%d fire %d gnd %d crouch %d up %d ducked %d vh %d sk %.1f\n", (int)level.framenum, me, (ucmd->buttons & BUTTON_ATTACK) != 0, ent->groundentity != NULL, rc_crouch[me], ucmd->upmove,
					(ent->client->ps.pmove.pm_flags & PMF_DUCKED) != 0, ent->viewheight, sk);
		}
	}

	// a hand at rest: a correction of under "bot_aimhold" degrees is not
	// made this frame (players hold the view still in 61% of their fight
	// frames, the bots 50%)
	{
		static float held_yaw[MAX_CLIENTS + 1], held_pitch[MAX_CLIENTS + 1];
		static int held_at[MAX_CLIENTS + 1];
		int me = ent - g_edicts;
		float hold = gi.cvar("bot_aimhold", "2.5", 0)->value;
		// a sniper through the scope steadies on him: no correction left
		// undone past a quarter of his width (2.5 degrees is two bodies at
		// 1000; the bots' sniper shots landed on him 9% of the time)
		if (bot_sniper_zoomed(ent) && ent->enemy)
			hold = min(hold, RAD2DEG(atanf(8 / max(Distance(ent->s.origin, ent->enemy->s.origin), 64.0f))));
		if (me >= 1 && me <= MAX_CLIENTS) {
			if (ent->bot.see_enemies && hold > 0 && held_at[me] == level.framenum - 1 &&
				fabsf(anglemod(bi->viewangles[YAW] - held_yaw[me] + 180) - 180) < hold &&
				fabsf(bi->viewangles[PITCH] - held_pitch[me]) < hold) {
				bi->viewangles[YAW] = held_yaw[me];
				bi->viewangles[PITCH] = held_pitch[me];
				ucmd->angles[YAW] = ANGLE2SHORT(bi->viewangles[YAW]);
				ucmd->angles[PITCH] = ANGLE2SHORT(bi->viewangles[PITCH]);
			}
			held_yaw[me] = bi->viewangles[YAW];
			held_pitch[me] = bi->viewangles[PITCH];
			held_at[me] = level.framenum;
		}
	}

	// a hand on the mouse in a fight: never dead still on him - small
	// corrections over and under every frame ("bot_aimjitter", degrees, the
	// spread of a frame's kick; the bot library's aim pulls it back). Bots
	// held 85-96% of their fight frames under 3 degrees, players 61%
	if (ent->bot.see_enemies) {
		// (not by skill: a wider drift won the low skill bots more rounds,
		// 36-18 - it swept the aim over him)
		// - only steadier over skill 7: 0.4 of it at 10 (the best bots missed)
		float sd = gi.cvar("bot_aimjitter", "1", 0)->value * (1 - 0.2f * max(BOTLIB_SkillLevel(ent) - 7, 0));
		if (bot_sniper_zoomed(ent))
			sd *= 0.5f;     // the scope halves the hand's sweep
		if (sd > 0) {
			// a slow drift, not new noise each frame: the aim pulled each
			// frame's kick back the next, and the view shook (turning back
			// on itself in 34% of fight frames, players' 12%)
			static float drift_y[MAX_CLIENTS + 1], drift_p[MAX_CLIENTS + 1];
			int me = ent - g_edicts;
			// (u1 drawn once, then limited: max() is a macro and called
			// random() twice - 0 the second time, about once in 33000 fight
			// frames, made the drift infinite, then not a number for good:
			// from there on the bot's view went to 0 0 and its keys to none
			// whenever it had a man in sight, crouched with its back to him.
			// Five of seven had it after a night up, 12 Dec 2026)
			float u1 = random(), u2 = random();
			if (u1 < 1e-6f)
				u1 = 1e-6f;
			float r = sqrtf(-2 * logf(u1));
			float ky = 0, kp = 0;
			if (me >= 1 && me <= MAX_CLIENTS) {
				if (!isfinite(drift_y[me]) || !isfinite(drift_p[me]))
					drift_y[me] = drift_p[me] = 0;
				float ny = drift_y[me] * 0.85f + sd * 0.5f * r * cosf(2 * M_PI * u2);
				float np = drift_p[me] * 0.85f + sd * 0.25f * r * sinf(2 * M_PI * u2);
				ky = ny - drift_y[me];
				kp = np - drift_p[me];
				drift_y[me] = ny;
				drift_p[me] = np;
			}
			vec3_t a0 = { 0, bi->viewangles[YAW], 0 }, a1 = { 0, bi->viewangles[YAW] + ky, 0 }, f0, r0, f1, r1, wish;
			AngleVectors(a0, f0, r0, NULL);
			AngleVectors(a1, f1, r1, NULL);
			for (int i = 0; i < 3; i++)
				wish[i] = f0[i] * ucmd->forwardmove + r0[i] * ucmd->sidemove;
			float fm = DotProduct(wish, f1), sm = DotProduct(wish, r1);
			float big = max(fabsf(fm), fabsf(sm));
			if (big > SPEED_RUN) {
				fm *= SPEED_RUN / big;
				sm *= SPEED_RUN / big;
			}
			ucmd->forwardmove = fm;
			ucmd->sidemove = sm;
			bi->viewangles[YAW] = anglemod(bi->viewangles[YAW] + ky);
			bi->viewangles[PITCH] += kp;
			ucmd->angles[YAW] = ANGLE2SHORT(bi->viewangles[YAW]);
			ucmd->angles[PITCH] = ANGLE2SHORT(bi->viewangles[PITCH]);
		}
	}

	// never a view that is not a number: it is sent as 0 0 and takes the
	// keys with it - the view it has, said once a minute
	if (!isfinite(bi->viewangles[YAW]) || !isfinite(bi->viewangles[PITCH])) {
		static int said_at;
		if (!said_at || level.framenum - said_at > 60 * HZ || level.framenum < said_at) {
			said_at = level.framenum;
			gi.dprintf("BADVIEW %s: view not a number, held\n", ent->client->pers.netname);
		}
		bi->viewangles[YAW] = ent->client->v_angle[YAW];
		bi->viewangles[PITCH] = ent->client->v_angle[PITCH];
		ucmd->angles[YAW] = ANGLE2SHORT(bi->viewangles[YAW]);
		ucmd->angles[PITCH] = ANGLE2SHORT(bi->viewangles[PITCH]);
		ucmd->forwardmove = ucmd->sidemove = 0;
	}

	if (BOTLIB_MoveViewFree(ent) || (!special_move && !BOTLIB_LadderOn(ent)))      // (a ladder is climbed by the view on it)
		BOTLIB_ViewGuard(ent, bi, ucmd);

	// the view as a hand on a mouse turns it: the bot library snaps it
	// round in one frame, players seldom turn more than 30 degrees in a
	// tenth of a second (0.1% of their frames turn 90 or more)
	{
		static float sent_yaw[MAX_CLIENTS + 1], last_turn[MAX_CLIENTS + 1];
		static int sent_at[MAX_CLIENTS + 1];
		int me = ent - g_edicts;
		if (me >= 1 && me <= MAX_CLIENTS && flick_fix_at[me] == level.framenum)
			sent_yaw[me] = flick_fix_yaw[me];       // (the flick's shot turned it on after this)
		if (getenv("DN_TURN") && me >= 1 && me <= MAX_CLIENTS && sent_at[me] == level.framenum) {     // TURN temporary
			float d = anglemod(bi->viewangles[YAW] - sent_yaw[me] + 180) - 180;
			if (fabsf(d) > 90)
				gi.dprintf("TURN %d c%d %.0f opening %d move %d see %d fightpiece %d\n", (int)level.framenum, me, d, opening, special_move, ent->bot.see_enemies, BOTLIB_FightActive(ent));
		}
		if (getenv("DN_TURN") && me >= 1 && me <= MAX_CLIENTS && gi.cvar("bot_turnlimit", "1", 0)->value <= 0) {
			sent_yaw[me] = bi->viewangles[YAW];
			sent_at[me] = level.framenum + 1;
		}
		if (me >= 1 && me <= MAX_CLIENTS && BOTLIB_HandOn() && !special_move && !BOTLIB_LadderOn(ent)) {
			// the hand: yaw and pitch on their way to the wanted view
			float want = bi->viewangles[YAW], y, p;
			BOTLIB_HandTurn(ent, want, bi->viewangles[PITCH], reacting, &y, &p);
			if (y != want) {
				// the keys turned back by as much: the same push in the world
				vec3_t a0 = { 0, want, 0 }, a1 = { 0, y, 0 }, f0, r0, f1, r1, wish;
				AngleVectors(a0, f0, r0, NULL);
				AngleVectors(a1, f1, r1, NULL);
				for (int i = 0; i < 3; i++)
					wish[i] = f0[i] * ucmd->forwardmove + r0[i] * ucmd->sidemove;
				float fm = DotProduct(wish, f1), sm = DotProduct(wish, r1);
				float big = max(fabsf(fm), fabsf(sm));
				if (big > SPEED_RUN) {
					fm *= SPEED_RUN / big;
					sm *= SPEED_RUN / big;
				}
				ucmd->forwardmove = fm;
				ucmd->sidemove = sm;
			}
			bi->viewangles[YAW] = y;
			bi->viewangles[PITCH] = p;
			ucmd->angles[YAW] = ANGLE2SHORT(y);
			ucmd->angles[PITCH] = ANGLE2SHORT(p);
			last_turn[me] = 0;
			sent_yaw[me] = y;
			sent_at[me] = level.framenum + 1;
		} else
		if (me >= 1 && me <= MAX_CLIENTS && gi.cvar("bot_turnlimit", "1", 0)->value > 0 && !special_move && !BOTLIB_LadderOn(ent)) {
			// (a jump or ladder of the players' turns its own view, rate-limited: eased
			// again it missed its run-up - single jumps made 36%, not 56%)
			if (sent_at[me] == level.framenum) {      // turned last frame: from there
				float want = bi->viewangles[YAW];
				float d = anglemod(want - sent_yaw[me] + 180) - 180, ad = fabsf(d);
				float asked = d;
				if (reacting)
					d = ad = 0;     // not yet turned to him: the reaction
				float turn = d;
				if (ad > 25) {
					// eased: what is asked beyond 25 degrees 0.3 taken,
					// 50 at the most - the bots snapped round 4-20 times as
					// often as players (45+ degrees in 5-10% of frames, players
					// 1.4%), which read as jerky
					// (over skill 7 quicker: 0.7 taken and 90 at 10)
					float sk = BOTLIB_SkillLevel(ent), over = max(sk - 7, 0);
					float lim = 25 + (ad - 25) * (0.3f + 0.13f * over), cap = 30 + 3 * sk + 10 * over;   // by skill: 30 at 0, 51 at 7, 90 at 10
					if (lim > cap)
						lim = cap;
					turn = d > 0 ? lim : -lim;
				}
				// and a turn gets going (and stops) over a few frames, as a
				// hand's does: the rate changes "bot_turnaccel" degrees a frame
				// at most. The bot library's aim went from still to its full
				// speed at once - fights jerked (the turn rate changing 20+
				// degrees a frame in 12% of fight frames, players 7.5%)
				float acc = gi.cvar("bot_turnaccel", "18", 0)->value * (0.5f + 0.07f * BOTLIB_SkillLevel(ent) + 0.1f * max(BOTLIB_SkillLevel(ent) - 7, 0));     // by skill: x0.5 at 0, about x1 at 7, x1.5 at 10
				// a man in sight over skill 7: a quicker flick on to him
				// ("bot_flick", the rate's change x2 at 10) - half the rifle
				// frames 20+ degrees off him were the sighting's first 0.2 s
				if ((ent->bot.see_enemies || BOTLIB_HeardNow(ent)) && BOTLIB_FireAB(ent))
					acc *= 1 + (gi.cvar("bot_flick", "2", 0)->value - 1) * Q_clipf((BOTLIB_SkillLevel(ent) - 7) / 3, 0, 1);
				if (acc > 0) {
					float lo = last_turn[me] - acc, hi = last_turn[me] + acc;
					turn = turn < lo ? lo : turn > hi ? hi : turn;
					// never on past what was asked, nor on the wrong way
					if ((d >= 0 && turn > d) || (d < 0 && turn < d) || turn * d < 0)
						turn = d;
				}
				if (turn != asked) {
					float yaw = anglemod(sent_yaw[me] + turn);
					// the keys turned back by as much: the same push in the world
					vec3_t a0 = { 0, want, 0 }, a1 = { 0, yaw, 0 }, f0, r0, f1, r1, wish;
					AngleVectors(a0, f0, r0, NULL);
					AngleVectors(a1, f1, r1, NULL);
					for (int i = 0; i < 3; i++)
						wish[i] = f0[i] * ucmd->forwardmove + r0[i] * ucmd->sidemove;
					float fm = DotProduct(wish, f1), sm = DotProduct(wish, r1);
					float big = max(fabsf(fm), fabsf(sm));
					if (big > SPEED_RUN) {
						fm *= SPEED_RUN / big;
						sm *= SPEED_RUN / big;
					}
					ucmd->forwardmove = fm;
					ucmd->sidemove = sm;
					bi->viewangles[YAW] = yaw;
					ucmd->angles[YAW] = ANGLE2SHORT(yaw);
				}
				last_turn[me] = turn;
			} else
				last_turn[me] = 0;
			sent_yaw[me] = bi->viewangles[YAW];
			sent_at[me] = level.framenum + 1;
		}
	}

	/*
	 * The sniper's shot: a flick. The rifle through the scope has no
	 * spread at any speed, and players fire it moving - half their shots
	 * at 200 u/s and more, 14 a minute carried. The bots' aim wanders 2-6
	 * degrees round a man, fine for an M4's cone and never inside the
	 * rifle's gate (his chest within 14 units: 3.8% of the frames with a
	 * man in sight, an M4's 61%; 3 shots a minute). So, a man in clear
	 * sight for a moment (0.1 s + 0.04 a skill point under 10 + up to
	 * 0.3) and the view within "bot_sniperflick_cone" (12) degrees of
	 * him, the rifle ready: the view goes on to him this frame and the
	 * shot with it, off by a hand's error - "bot_sniperflick_err" (30)
	 * units less "bot_sniperflick_step" (2) a skill point at the target,
	 * more for his speed and its own ("bot_sniperflick" 0: as before).
	 */
	{
		static int fl_from[MAX_CLIENTS + 1], fl_last[MAX_CLIENTS + 1], fl_wait[MAX_CLIENTS + 1], fl_him[MAX_CLIENTS + 1];
		int me = ent - g_edicts;
		edict_t *e = ent->enemy;
		if (me >= 1 && me <= MAX_CLIENTS && gi.cvar("bot_sniperflick", "1", 0)->value > 0 && ent->bot.see_enemies && e && e->inuse && e->client &&
			IS_ALIVE(e) && !reacting && !special_move && !BOTLIB_LadderOn(ent) && bot_sniper_zoomed(ent)) {
			vec3_t eye = { ent->s.origin[0], ent->s.origin[1], ent->s.origin[2] + ent->viewheight }, pt, d, ang;
			VectorCopy(e->s.origin, pt);
			pt[2] += (e->client->ps.pmove.pm_flags & PMF_DUCKED) ? -4 : 8;
			if (gi.trace(eye, NULL, NULL, pt, ent, MASK_SOLID).fraction == 1) {
				float sk = BOTLIB_SkillLevel(ent);
				if (fl_last[me] < level.framenum - 3 || fl_last[me] > level.framenum || fl_him[me] != e - g_edicts) {
					fl_from[me] = level.framenum;
					fl_wait[me] = (int)((0.1f + 0.04f * max(10 - sk, 0) + 0.3f * random()) * HZ);
				}
				fl_last[me] = level.framenum;
				fl_him[me] = e - g_edicts;
				VectorSubtract(pt, eye, d);
				float dist = VectorLength(d);
				vectoangles(d, ang);
				if (ang[PITCH] > 180)
					ang[PITCH] -= 360;
				float cone = gi.cvar("bot_sniperflick_cone", "12", 0)->value;
				float vp = bi->viewangles[PITCH] > 180 ? bi->viewangles[PITCH] - 360 : bi->viewangles[PITCH];
				if (level.framenum - fl_from[me] >= fl_wait[me] && ent->client->weaponstate == WEAPON_READY && ent->client->sniper_rds > 0 &&
					canFire(ent) && fabsf(anglemod(ang[YAW] - bi->viewangles[YAW] + 180) - 180) <= cone && fabsf(ang[PITCH] - vp) <= cone) {
					float sd = max(gi.cvar("bot_sniperflick_err", "30", 0)->value - gi.cvar("bot_sniperflick_step", "2", 0)->value * sk, 4);
					sd *= (1 + sqrtf(e->velocity[0] * e->velocity[0] + e->velocity[1] * e->velocity[1]) / 400) *
						  (1 + sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]) / 600);
					float u1 = random(), u2 = random();
					if (u1 < 1e-6f)
						u1 = 1e-6f;
					float r = sqrtf(-2 * logf(u1));
					float yaw = anglemod(ang[YAW] + RAD2DEG(atan2f(sd * r * cosf(2 * M_PI * u2), dist)));
					float pitch = ang[PITCH] + RAD2DEG(atan2f(sd * 0.6f * r * sinf(2 * M_PI * u2), dist));
					// the keys turned back by as much: the same push in the world
					vec3_t a0 = { 0, bi->viewangles[YAW], 0 }, a1 = { 0, yaw, 0 }, f0, r0, f1, r1, wish;
					AngleVectors(a0, f0, r0, NULL);
					AngleVectors(a1, f1, r1, NULL);
					for (int i = 0; i < 3; i++)
						wish[i] = f0[i] * ucmd->forwardmove + r0[i] * ucmd->sidemove;
					ucmd->forwardmove = Q_clipf(DotProduct(wish, f1), -SPEED_RUN, SPEED_RUN);
					ucmd->sidemove = Q_clipf(DotProduct(wish, r1), -SPEED_RUN, SPEED_RUN);
					bi->viewangles[YAW] = yaw;
					bi->viewangles[PITCH] = pitch;
					ucmd->angles[YAW] = ANGLE2SHORT(yaw);
					ucmd->angles[PITCH] = ANGLE2SHORT(pitch);
					ucmd->buttons |= BUTTON_ATTACK;
					flick_fix_yaw[me] = yaw;
					flick_fix_at[me] = level.framenum + 1;
					fl_from[me] = level.framenum;
					fl_wait[me] = (int)((0.1f + 0.04f * max(10 - sk, 0) + 0.3f * random()) * HZ);
					if (getenv("DN_SEE"))   // FLICK temporary
						gi.dprintf("FLICK %d c%d c%d dist %.0f sd %.0f speed %.0f his %.0f\n", (int)level.framenum, me, fl_him[me], dist, sd,
							sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]), sqrtf(e->velocity[0] * e->velocity[0] + e->velocity[1] * e->velocity[1]));
				}
			}
		}
	}

	if (getenv("DN_SEE")) {     // SPIN2 temporary: each frame turned 25 and more, and who had it
		static float ly[MAX_CLIENTS + 1];
		int me = ent - g_edicts;
		if (me >= 1 && me <= MAX_CLIENTS) {
			vec3_t mo;
			float d = anglemod(bi->viewangles[YAW] - ly[me] + 180) - 180;
			ly[me] = bi->viewangles[YAW];
			if (fabsf(d) >= 25)
				gi.dprintf("SPT %d c%d %.0f open %d move %d see %d heard %d hurt %d man %d round %d lca %d ground %d w %d\n", (int)level.framenum, me, d, opening, special_move, ent->bot.see_enemies,
					BOTLIB_HeardNow(ent), BOTLIB_HurtTurn(ent), BOTLIB_ManWatched(ent, mo), team_round_going, (int)lights_camera_action, ent->groundentity != NULL, ent->client->weapon ? ent->client->weapon->typeNum : 0);
		}
	}

	// Air control: the bot library's - velocity written straight into the
	// bot, up as well (jumps 60 high where a player's go 45). Off with the
	// players' movement doing the moving ("bot_fakemoves 1" for the old)
	if ((bi->actionflags & ACTION_JUMP) && gi.cvar("bot_fakemoves", "0", 0)->value > 0)
		//if (0)
	{
		float wishspeed, addspeed, accelspeed, currentspeed;

		wishspeed = VectorNormalize(bi->dir);
		if (wishspeed > SPEED_RUN) wishspeed = SPEED_RUN;

		currentspeed = DotProduct(ent->velocity, bi->dir);

		addspeed = wishspeed - currentspeed;
		addspeed *= 10.1;
		if (addspeed <= 0) {
			return;
		}

		//accelspeed = ent->accel * FRAMETIME * wishspeed;
		accelspeed = SPEED_RUN * FRAMETIME * wishspeed;
		if (accelspeed > addspeed) {
			accelspeed = addspeed;
		}


		/*
		float z = accelspeed * bi->dir[2];
		if (z < 0)
		{
			// Slow down velocity
			//Com_Printf("%s %s velocity %f\n", __func__, ent->client->pers.netname, z);
			ent->velocity[2] += z;
		}
		*/

		ent->velocity[0] += accelspeed * bi->dir[0];
		ent->velocity[1] += accelspeed * bi->dir[1];
		ent->velocity[2] += accelspeed * bi->dir[2];

		//for (i = 0; i < 3; i++) {
		//	ent->velocity[i] += accelspeed * bi->dir[i];
		//	//ent->velocity[i] = accelspeed * bi->dir[i];
		//}
		//Com_Printf("%s %s velocity[%f %f %f]\n", __func__, ent->client->pers.netname, ent->velocity[0], ent->velocity[1], ent->velocity[2]);
	}

	//bi->actionflags = 0; // Clear action flags
	ent->bot.bi.actionflags = 0;
}

int BOTLIB_AutoAdjustSkill(edict_t * self)
{
	int highest_score = 0; // Highest player score
	int score_diff = 0; // Difference between player and best player's score
	float score_percent_diff = 1.0; // Difference in percent between player and best player's score 

	//Init the variable bot skill
	if (self->bot.skill.overall < 1)
		self->bot.skill.overall = bot_skill->value;

	if (self->client == NULL)
		return 0;

	// Get highest score
	for (int i = 0; i <= num_players; i++)
	{
		if (players[i] == NULL || players[i]->client == NULL) continue;

		if (players[i]->client->resp.score > highest_score)
			highest_score = players[i]->client->resp.score;
	}

	// Find the difference between highest score and our score (the gap between two scores)
	if (self->client->resp.score < highest_score)
	{
		score_diff = highest_score - self->client->resp.score; // Get score gap

		if (score_diff > (int)bot_skill_threshold->value) // If the score gap is greater than threshold
		{
			// Get the diff in percent: 1.0 is equal, 0.5 is half the score of the best player. Higher is better.
			// > 0.75 is normal
			// > 0.5 is okay
			// < 0.5 is poor
			score_percent_diff = (float)self->client->resp.score / (float)highest_score;

			if (score_percent_diff >= 0.75)
			{
				self->bot.skill.overall = bot_skill->value;
				//Com_Printf("%s %s adjusting bot skill [-] [%f]\n", __func__, self->client->pers.netname, bot_skill->value);
				return 0; // Normal
			}
			else if (score_percent_diff >= 0.5)
			{
				self->bot.skill.overall = self->bot.skill.overall + 0.25; // Increase bot skill slower

				if (self->bot.skill.overall > (MAX_BOTSKILL - 1)) // Max skill
					self->bot.skill.overall = bot_skill->value; // Scale skill back down to base level

				//Com_Printf("%s %s adjusting bot skill [+] [%f]\n", __func__, self->client->pers.netname, self->bot.skill.overall);

				return 1; // Okay
			}
			else if (score_percent_diff < 0.5)
			{
				self->bot.skill.overall = self->bot.skill.overall + 0.5; // Increase bot skill faster

				if (self->bot.skill.overall > (MAX_BOTSKILL - 1)) // Max skill
					self->bot.skill.overall = bot_skill->value; // Scale skill back down to base level

				//Com_Printf("%s %s adjusting bot skill [+] [%f]\n", __func__, self->client->pers.netname, self->bot.skill.overall);

				return 2; // Poor
			}
		}
	}

	self->bot.skill.overall = bot_skill->value;
	//Com_Printf("%s %s adjusting bot skill [-] [%f]\n", __func__, self->client->pers.netname, bot_skill->value);
	return 0; // Normal

	/*
	PlayerScores player_scores[MAX_CLIENTS]; // All player scores
	int player_id = 0; // Our player id

	// Check if players have completed at least the first round. We only want to adjust skill after players have an established score.
	qboolean completed_a_round = false;
	for (int i = TEAM1; i <= teamCount; i++)
	{
		if (teams[i].score > 0)
		{
			completed_a_round = true;
			break;
		}
	}
	if (completed_a_round == false) // Ignore the first round
		return 0;

	// Init player scores
	for (int i = 0; i <= num_players; i++)
	{
		if (players[i] == self) // If this is us
			player_id = i; // Store our own id

		player_scores[i].playernum = i; // Store the player id

		// Store the score
		if (players[i] == NULL || players[i]->client == NULL)
			player_scores[i].score = 0; // Zero invalid clients
		else
			player_scores[i].score = players[i]->client->resp.score; // Valid client score

		if (player_scores[i].score > highest_score)
			highest_score = player_scores[i].score;
	}

	// Sort scores from highest to lowest
	qsort(player_scores, num_players, sizeof(PlayerScores), BOTLIB_ScoreCompare);

	// Find where we rank
	int rank = 0;
	for (int i = 0; i <= num_players; i++)
	{
		// Only rank against player's with a score
		//if (player_scores[i].score > 0)
			rank++;

		// Break when we find ourself
		if (player_id == player_scores[i].playernum)
			break;
	}

	float percent = ((float)rank / (float)num_players);

	//Com_Printf("%s %s rank[%d of %d] = %f score[%d]\n", __func__, self->client->pers.netname, rank, num_players, percent, self->client->resp.score);

	// If bot score is in the bottom half (50% or greater) adjust its skill so it can aim to be in the top 10%
	if (percent >= 0.75) // Higher is worse
	{
		self->bot.skill.overall = self->bot.skill.overall + 0.5; // Increase bot skill faster

		if (self->bot.skill.overall > MAX_BOTSKILL) // Max skill
			self->bot.skill.overall = MAX_BOTSKILL;

		//Com_Printf("%s %s adjusting bot skill [+] [%d]\n", __func__, self->client->pers.netname, (int)self->bot.skill.overall);
	}
	else if (percent >= 0.5) // Higher is worse
	{
		self->bot.skill.overall = self->bot.skill.overall + 0.25; // Increase bot skill slower

		if (self->bot.skill.overall > MAX_BOTSKILL) // Max skill
			self->bot.skill.overall = MAX_BOTSKILL;

		//Com_Printf("%s %s adjusting bot skill [+] [%d]\n", __func__, self->client->pers.netname, (int)self->bot.skill.overall);
	}
	else // Return skill back to base level
	{
		self->bot.skill.overall = bot_skill->value;
		//Com_Printf("%s %s adjusting bot skill [-] [%d]\n", __func__, self->client->pers.netname, (int)bot_skill->value);
	}

	// Return skill bracket: low, med, high. Used to recommend a weapon and item
	if (percent < 0.25)
		return 0; // Low
	else if (percent < 0.5)
		return 1; // Med

	return 2; // High
	*/
}

static void BOTLIB_Think_Training(edict_t* self)
{
	int botflags = 0;
	
	if (self->bot_spawnpoint)
		botflags = self->bot_spawnpoint->botflags;

	// Do not move if botflags includes BOT_NOMOVE
	if (botflags & BOT_NOMOVE) {
		self->bot.state = BOT_MOVE_STATE_STAND;
	}

	if (botflags & BOT_NOSHOOT) {
		// Does not attack
		self->enemy = NULL;
		self->bot.bi.actionflags &= ~ACTION_ATTACK;
	}

	if (botflags & BOT_IGNORE_PLAYERS) {
		if (self->enemy && !self->enemy->is_bot) {
			self->enemy = NULL;
			self->bot.bi.actionflags &= ~ACTION_ATTACK;
		}
	}

	if (botflags & BOT_IGNORE_BOTS) {
		if (self->enemy && self->enemy->is_bot) {
			self->enemy = NULL;
			self->bot.bi.actionflags &= ~ACTION_ATTACK;
		}
	}
	
}

static void BOTLIB_Think_Client(edict_t* self)
{
	if (level.framenum % 10 == 0) // Update bot info every 10th frame
	{
		// Set self->client->ping to random bot->bot_baseline_ping, then vary by +-3 (ping jitter)
		int ping_jitter = (rand() % 7); // Positive jitter
		if (ping_jitter && (rand() % 1) == 0)
			ping_jitter -= (ping_jitter * 2); // Negative jitter

		self->bot.bot_ping = self->bot.bot_baseline_ping + ping_jitter;
		if (self->bot.bot_ping < 5) self->bot.bot_ping = 1; // Min ping
		self->client->ping = self->bot.bot_ping;
		
		if (bot_reportasclient->value) {
			SV_BotUpdateInfo(self->client->pers.netname, self->bot.bot_ping, self->client->resp.score); // So the server can fake the bot as a 'client'
		}
	}
}

static void BOTLIB_Think_Respawn(edict_t* self, usercmd_t* ucmd)
{

	// If the bot is dead and we're not respawning, then we're leaving the server
	if (self->bot_spawnpoint && self->bot_spawnpoint->botflags & BOT_NORESPAWN) {
		BOTLIB_RemoveBot(self->client->pers.netname);
	}
	// Let's respawn!
	self->client->buttons = 0;
	ucmd->buttons = BUTTON_ATTACK;
}


static void BOTLIB_Think_Gamemode(edict_t* self)
{
	if (ctf->value) { // CTF Goals
		BOTLIB_CTF_Goals(self);
	} else if (esp->value) { // ESP Goals
		// Do nothing until this is fixed
		BOTLIB_ESP_Goals(self);
	}
	// If nothing else, bot will go into search & destroy mode
	// Check if the bot is in a NAV state (I need a nav) or if NONE
	else if (self->bot.state == BOT_MOVE_STATE_NAV || self->bot.state == BOT_MOVE_STATE_NONE){
		BOTLIB_PickLongRangeGoal(self);
	}

	// Non-teamplay stuck suicide and no training mode
	if (!teamplay->value) {
		if (self->bot.node_travel_time > 120) {
			if (!training->value) {
				killPlayer(self, true);
			}
		}
		// Too often teamplay bots will suicide because there's a bit of waiting around
	} else if (self->bot.node_travel_time > 160 && 
		current_round_length > 60 && 
		!lights_camera_action &&
		!holding_on_tie_check) {
			BOTLIB_PickLongRangeGoal(self);
	}
}

///////////////////////////////////////////////////////////////////////
// Main Think function for bot
///////////////////////////////////////////////////////////////////////
static void BOTLIB_Think_(edict_t* self);
void BOTLIB_Think(edict_t* self)
{
	PROF(7, BOTLIB_Think_(self));
}
static void BOTLIB_Think_(edict_t* self)
{
	BOTLIB_ThreatUpdate();
	usercmd_t ucmd;

	//rekkie -- Fake Bot Client -- s
	PROF(15, BOTLIB_Think_Client(self));
	//rekkie -- Fake Bot Client -- e

	// Set up client movement
	VectorCopy(self->client->ps.viewangles, self->s.angles);
	VectorSet(self->client->ps.pmove.delta_angles, 0, 0, 0);
	memset(&ucmd, 0, sizeof(ucmd));
	vec3_t velw_before;     // VELW temporary
	VectorCopy(self->velocity, velw_before);

	// Make bots end intermission and enter the next map (especially useful to change maps when no 'human' players are around)
	if (level.intermission_framenum)
	{
		ucmd.buttons = BUTTON_ANY; // This button is pressed to end the intermission
		goto end_think;
	}

	// Stop trying to think if the bot can't respawn.
	if (!IS_ALIVE(self) && ((gameSettings & GS_ROUNDBASED) || (self->client->respawn_framenum > level.framenum)))
	{
		goto end_think;
	}

	// Respawn logic
	if (self->deadflag == DEAD_DEAD) {
		PROF(8, BOTLIB_Think_Respawn(self, &ucmd));
	}

	// Don't execute thinking code if not alive
	if (self->deadflag != DEAD_NO || self->health <= 0)
	{
		goto end_think;
	}

	// Make the bot brain dead for a period of time
	if (self->bot.pause_time)
	{
		self->bot.pause_time--; // Reduce timer to zero
		self->bot.bi.speed = 0;
		goto end_think; // Skip bot logic
	}

	// darksaint: reduced this to 15 because bots aren't moving quickly enough on spawn and telefrags are happening
	// Original value was 75
	if (level.framenum < 15) // Wait for a little before processing AI on a new map
		goto end_think; // Skip bot logic

	// Make decisions based on gamemode
	PROF(0, BOTLIB_Think_Gamemode(self));

	if (0) // Always follow player -- && (level.framenum % HZ == 0))
	{
		for (int p = 0; p < num_players; p++) // Cycle based on how many players we find
		{
			if (players[p]->is_bot == false && players[p]->bot.current_node != 0 && players[p]->solid == SOLID_BBOX && players[p]->deadflag == DEAD_NO)
			{
				// Get friendly node
				int n = players[p]->bot.current_node;	// This is for bots and humans. For humans their current node is now updated in p_client.c ClientThink()
				if (n == INVALID)
					continue;

				if (self->bot.goal_node != n)
				{
					Com_Printf("%s %s following %s node %i at %f %f %f\n", __func__, self->client->pers.netname, players[p]->client->pers.netname, n, nodes[n].origin[0], nodes[n].origin[1], nodes[n].origin[2]);
					//BOTLIB_SetGoal(self, n);
				}
			}
		}
	}

	PROF(5, BOTLIB_FindVisibleAllies(self)); // Find visible allies
	PROF(9, BOTLIB_Radio(self, &ucmd));
	PROF(1, self->bot.see_enemies = BOTLIB_FindEnemy(self)); // Find visible enemies
	if (BOTLIB_DrillTick(self)) {   // the jump drill: nobody is fought
		self->bot.see_enemies = false;
		self->enemy = NULL;
	}
	BOTLIB_KnowUpdate(self);	// what it hears; places it finds empty
	PROF(10, BOTLIB_Reload(self)); // Reload the weapon if needed

	// This doesn't mean that the bot sees itself as an enemy
	// self->enemy is which bot the current self->bot is targeting
	if (self->enemy)
	{
		// Chase after the new enemy
		if (self->bot.enemy_chase_time < level.framenum && self->enemy->bot.current_node != self->bot.goal_node)
		{
			qboolean chase_enemy = false;
			if ((FindItem(HC_NAME) == self->client->weapon ||
				FindItem(M3_NAME) == self->client->weapon ||
				FindItem(DUAL_NAME) == self->client->weapon ||
				FindItem(KNIFE_NAME) == self->client->weapon)
				&& self->bot.enemy_dist > 200)
			{
				chase_enemy = true;
				self->bot.enemy_chase_time = level.framenum + 1 * HZ; // Delay next call
			}
			else if (FindItem(SNIPER_NAME) == self->client->weapon)// && self->bot.enemy_dist > 1500)
			{
				chase_enemy = false;
				self->bot.enemy_chase_time = level.framenum + (((rand() % 20) + 10) * HZ); // Delay next call
			}
			else if ((FindItem(M4_NAME) == self->client->weapon || FindItem(MP5_NAME) == self->client->weapon) && self->bot.enemy_dist > 1024)
			{
				chase_enemy = true;
				self->bot.enemy_chase_time = level.framenum + (((rand() % 10) + 10) * HZ); // Delay next call
			}

			if (chase_enemy)
			{
				// Get enemy node
				if (BOTLIB_CanGotoNode(self, self->enemy->bot.current_node, false)) // Make sure we can visit the node they're at
				{
					//self->bot.state = BOT_MOVE_STATE_MOVE;
					//BOTLIB_SetGoal(self, self->enemy->bot.current_node);
					//Com_Printf("%s %s visiting enemy %s node %i [delay: %i vs %i] [wep: %s]\n", __func__, self->client->pers.netname, self->enemy->client->pers.netname, self->enemy->bot.current_node, self->bot.enemy_chase_time, level.framenum, self->client->weapon->pickup_name);
				}
			}
		}
	}

	// If the bot is on a slope, raise it up depending on the slope normal and the bot mins/maxs hit box
	{
		self->bot.touch_ground = gi.trace(self->s.origin, self->mins, self->maxs, tv(self->s.origin[0], self->s.origin[1], self->s.origin[2] - 48), self, (MASK_PLAYERSOLID | MASK_OPAQUE));
	}

	// a player's opening played back: its keys and view are all his, so
	// none of the bot library's movement (it writes velocities) or looking
	qboolean playing_opening = BOTLIB_OpeningActive(self);
	if (!playing_opening && (BOTLIB_MoveBusy(self) || !BOTLIB_BandageHold(self)) && (self->bot.state == BOT_MOVE_STATE_MOVE || self->bot.state == BOT_MOVE_STATE_WANDER || self->bot.state == BOT_MOVE_STATE_STAND))
	{
		PROF(2, BOTLIB_FollowPath(self)); // Get current and next node back from nav code.
		// not over a jump or a ladder of the players' (botlib_moves.c): the
		// keys make it, and the bot library would launch it its own way
		if (!BOTLIB_MoveBusy(self))
			PROF(11, BOTLIB_Wander(self, &ucmd));
	}

	PROF(16, BOTLIB_TouchingLadder(self));
	aim_stage[self - g_edicts][0] = aim_err_now(self);   // AIM temporary
	if (!playing_opening || self->bot.see_enemies)
		PROF(3, BOTLIB_Look(self, &ucmd));       // (an opening kept through a fight: the aim is the bot library's)
	aim_stage[self - g_edicts][1] = aim_err_now(self);   // AIM temporary

	PROF(12, BOTLIB_ChooseWeapon(self));

	// When out of sight of enemies
	if (self->bot.see_enemies == false)
	{
		PROF(13, BOTLIB_Healing(self, &ucmd)); // Check if bot needs to heal
		PROF(13, BOTLIB_ReadyWeapon(self)); // Change to a better weapon

		// Sniper bots should zoom in before an encounter
		if ((rand() % 10) == 0)
			BOTLIB_SniperZoom(self);

	}


	// players fire once they are about on him, not only dead on
	// ("bot_spray", degrees off the aim; they fire in 14% of frames, the
	// bot library's bots in 5%)
	if (self->bot.see_enemies && !self->bot.enemy_in_xhair && self->enemy) {
		// by skill: 14 degrees at 0, 5.6 at the default 7, 2 at 10 - a shot
		// 10 degrees off at 500 units misses by 88, and loose fire lost
		// the bots their rounds
		float spray = gi.cvar("bot_spray", "10", 0)->value * (1.4f - 0.12f * BOTLIB_SkillLevel(self));
		{
			// - and whenever the shot lands on him: within "bot_firebody"
			// (20) units of his middle at his distance, an angle that
			// grows as he nears (4.6 degrees at 250, 1.1 at 1000). Half the
			// rifle frames with him in sight went unfired, off by 2-10
			// degrees at close range
			float dist = max(Distance(self->s.origin, self->enemy->s.origin), 32.0f);
			float body = RAD2DEG(atanf(gi.cvar("bot_firebody", "20", 0)->value / dist));
			// a held trigger on an automatic, as players hold it tracking
			// him: twice that while it is firing ("bot_firehold")
			int tn = self->client->weapon ? self->client->weapon->typeNum : 0;
			if ((tn == M4_NUM || tn == MP5_NUM) && self->client->weaponstate == WEAPON_FIRING)
				body *= BOTLIB_FireAB(self) ? gi.cvar("bot_firehold", "3", 0)->value : 2;
			spray = max(spray, body);
		}
		if (spray > 0) {
			vec3_t fwd, to, ang = { self->bot.bi.viewangles[PITCH], self->bot.bi.viewangles[YAW], 0 };
			AngleVectors(ang, fwd, NULL, NULL);
			VectorSubtract(self->enemy->s.origin, self->s.origin, to);
			VectorNormalize(to);
			if (DotProduct(fwd, to) >= cosf(DEG2RAD(spray)))
				self->bot.enemy_in_xhair = true;
		}
	}

	// gone round a corner: the edge he went behind, aimed at and fired
	BOTLIB_CornerFire(self);

	// a sniper fires on him only: its view as it is (not where it turns to)
	// within his half-width of his chest - the 2 degrees a rifle at skill
	// 10 fires inside is two bodies at a sniper's distance
	// a pistol likewise, on its view as it is: the gate above reads where
	// the view turns to, and close in his angle is wide - the pistols'
	// ground shots left were close fights fired 10-70 degrees off, the
	// view still swinging round onto him ("bot_pistolaim", units off his
	// middle)
	int ptn = self->client->weapon ? self->client->weapon->typeNum : 0;
	if (self->bot.see_enemies && self->enemy && (ptn == MK23_NUM || ptn == DUAL_NUM) && gi.cvar("bot_pistolaim", "0", 0)->value > 0) {
		vec3_t fwd, to, eye = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight };
		AngleVectors(self->client->v_angle, fwd, NULL, NULL);
		VectorCopy(self->enemy->s.origin, to);
		to[2] += 4;
		VectorSubtract(to, eye, to);
		float d = VectorNormalize(to);
		// - but never finer than bot_pistolaim_min (2.5) degrees: 18 units
		// at 1000 is one, tighter than a bot's aim holds, and pistol bots
		// crouched there facing each other with half their shots unfired
		// (11 Dec 2026, live)
		float tol = max(atanf(gi.cvar("bot_pistolaim", "0", 0)->value / max(d, 32.0f)), DEG2RAD(gi.cvar("bot_pistolaim_min", "2.5", 0)->value));
		self->bot.enemy_in_xhair = DotProduct(fwd, to) >= cosf(tol);
	}
	if (self->bot.see_enemies && self->enemy && bot_sniper_zoomed(self)) {
		vec3_t fwd, to, eye = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight };
		AngleVectors(self->client->v_angle, fwd, NULL, NULL);
		VectorCopy(self->enemy->s.origin, to);
		to[2] += 4;
		VectorSubtract(to, eye, to);
		float d = VectorNormalize(to);
		self->bot.enemy_in_xhair = DotProduct(fwd, to) >= cosf(atanf(14 / max(d, 64.0f)));
	}

	if (self->bot.see_enemies)
	{
		if (self->bot.enemy_in_xhair)
			PROF(17, BOTLIB_Attack(self, &ucmd));

		else if (self->client->weapon == FindItemByNum(HC_NUM) && BOTLIB_Infront(self, self->enemy, 0.3))
			PROF(17, BOTLIB_Attack(self, &ucmd));

		else if (self->client->weapon == FindItemByNum(GRENADE_NUM) && BOTLIB_Infront(self, self->enemy, 0.3))
			PROF(17, BOTLIB_Attack(self, &ucmd));
	}

	// Training mode overrides
	if (training->value) {
		BOTLIB_Think_Training(self);
	}

	// Remember where we were, to check if we got stuck.
	//VectorCopy( self->s.origin, self->lastPosition );

	// set bot's view angle
	ucmd.angles[PITCH] = ANGLE2SHORT(self->s.angles[PITCH]);
	ucmd.angles[YAW] = ANGLE2SHORT(self->s.angles[YAW]);
	ucmd.angles[ROLL] = ANGLE2SHORT(self->s.angles[ROLL]);

end_think:

	ucmd.msec = 1000 / BOT_FPS;
	// No pm_time here: the player movement takes a nonzero one for a timer
	// running (a landing, a teleport, a water jump) and skips its ladder
	// and water jump checks while it does - set every frame, it kept the
	// bots off every ladder, which the bot library then faked by setting
	// their velocity. (It was not used for anything else.)

	aim_stage[self - g_edicts][2] = aim_err_now(self);   // AIM temporary
	PROF(4, BOTLIB_BotInputToUserCommand(self, &self->bot.bi, &ucmd, self->bot.bi.viewangles, self->client->ps.pmove.pm_time));

	// The move as a player's client sends it: several commands a server
	// frame, not one of 100 ms. The player movement takes gravity before
	// it moves, so one 100 ms step jumps 33 units high where a player's
	// 25 ms steps make 44 - short of a ledge a player jumps onto - and a
	// strafe's angle holds for the whole step.
	{
		static cvar_t *bot_substeps;
		if (!bot_substeps)
			bot_substeps = gi.cvar("bot_substeps", "8", 0);
		int steps = Q_clip((int)bot_substeps->value, 1, 25);
		int msec = ucmd.msec;
		// a hop through a landing: the jump pressed afresh every other step,
		// as a player jumps the moment he lands (the player movement jumps
		// on a new press only, and a frame's commands are all the same)
		qboolean pulse = BOTLIB_OpeningPulse(self);
		if (BOTLIB_FallGuard(self, &ucmd, pulse))
			pulse = false;
		if (team_round_going)
			PROF(14, BOTLIB_PlaceTick(self));
			BOTLIB_ViewProbe(self);   // VIEW temporary
		if (getenv("DN_POS") && self->health > 0 && self->solid != SOLID_NOT)    // POS temporary
			gi.dprintf("POS %d c%d %.0f %.0f %.0f %.0f %d %d %d %d %d %d %.0f %.1f %.1f %d %d %d %d %d %d\n", (int)level.framenum, (int)(self - g_edicts), self->s.origin[0], self->s.origin[1], self->s.origin[2],
				sqrtf(self->velocity[0] * self->velocity[0] + self->velocity[1] * self->velocity[1]), BOTLIB_OpeningActive(self), self->bot.see_enemies, BOTLIB_FightActive(self),
				(ucmd.buttons & BUTTON_ATTACK) != 0, self->bot.enemy_in_xhair, self->client->weaponstate, self->bot.enemy_dist,
				SHORT2ANGLE(ucmd.angles[YAW]), SHORT2ANGLE(ucmd.angles[PITCH]), self->enemy ? (int)(self->enemy - g_edicts) : 0, BOTLIB_MoveActive(self), BOTLIB_FlowWhy(self - g_edicts), self->bot.state, self->bot.goal_node != INVALID, BOTLIB_FlowGoal(self - g_edicts));
	if (getenv("DN_POS") && self->bot.see_enemies && self->enemy && self->health > 0 && self->solid != SOLID_NOT && team_round_going) {    // AIM temporary
		vec3_t to, ang, fwd;
		VectorSubtract(self->enemy->s.origin, self->s.origin, to);
		float d = VectorNormalize(to);
		AngleVectors(self->client->v_angle, fwd, NULL, NULL);
		float err = RAD2DEG(acosf(Q_clipf(DotProduct(fwd, to), -1, 1)));
		VectorSet(ang, self->bot.bi.viewangles[PITCH], self->bot.bi.viewangles[YAW], 0);
		AngleVectors(ang, fwd, NULL, NULL);
		float werr = RAD2DEG(acosf(Q_clipf(DotProduct(fwd, to), -1, 1)));
		vec3_t la;
		VectorCopy(self->bot.bi.look_at, la);
		float lerr = VectorNormalize(la) > 0 ? RAD2DEG(acosf(Q_clipf(DotProduct(la, to), -1, 1))) : -1;
		gi.dprintf("AIM %d c%d err %.1f dist %.0f fire %d xhair %d ws %d react %d want %.1f lookat %.1f stages %.1f %.1f %.1f w %d %s\n", (int)level.framenum, (int)(self - g_edicts), err, d,
			(ucmd.buttons & BUTTON_ATTACK) != 0, self->bot.enemy_in_xhair, self->client->weaponstate, BOTLIB_Reacting(self), werr, lerr, aim_stage[self - g_edicts][0], aim_stage[self - g_edicts][1], aim_stage[self - g_edicts][2], self->client->weapon ? self->client->weapon->typeNum : 0, self->client->weapon ? self->client->weapon->pickup_name : "none");
	}
	if (getenv("DN_POS") && self->health > 0 && self->solid != SOLID_NOT && team_round_going) {    // VELW temporary
		float dv = Distance(velw_before, self->velocity);
		if (dv > 60)
			gi.dprintf("VELW %d c%d dv %.0f open %d move %d see %d fp %d gnd %d\n", (int)level.framenum, (int)(self - g_edicts), dv,
				BOTLIB_OpeningActive(self), BOTLIB_MoveActive(self), self->bot.see_enemies, BOTLIB_FightActive(self), self->groundentity != NULL);
	}
		for (int st = 0; st < steps; st++) {
			ucmd.msec = msec / steps + (st < msec % steps ? 1 : 0);
			// jump as a player does through a hop: let go for a step after
			// the takeoff, then hold - the first step that touches ground
			// jumps again at once, and one that touches a ledge's top
			// while still rising (under 180 up: half a body's height
			// over the takeoff) adds 270 to what is left: a double jump
			if (pulse || BOTLIB_MoveJumpHold(self))
				ucmd.upmove = (self->client->ps.pmove.pm_flags & PMF_JUMP_HELD) ? 0 : SPEED_RUN;
			// a hop chain's next jump is pressed on a landing inside the
			// frame: the guard looks again there, before it goes
			if (st > 0 && ucmd.upmove > 0 && self->groundentity && BOTLIB_FallGuard(self, &ucmd, true))
				pulse = false;
			if (st > 0)
				BOTLIB_OpeningSubstep(self, &ucmd);     // a piece's keys, afresh for the step
			// a planned jump: its own command for the step, keys and view
			BOTLIB_MovePlanStep(self, &ucmd);
			BOTLIB_BlindFireGate(self, &ucmd);     // a shot at a man out of sight: on the view it leaves on
			ClientThink(self, &ucmd);
			if (!self->inuse || self->health <= 0 || self->client->ps.pmove.pm_type != PM_NORMAL)
				break;
		}
		ucmd.msec = msec;
	}

	if (getenv("DN_SEE") && (ucmd.buttons & BUTTON_ATTACK) && self->enemy && self->enemy->client && self->enemy->client->weapon && self->client->weapon &&    // SHY temporary
		self->enemy->client->weapon->typeNum == SNIPER_NUM && self->client->weapon->typeNum != SNIPER_NUM && Distance(self->s.origin, self->enemy->s.origin) > 800)
		gi.dprintf("SHYFIRE %d c%d t%d c%d dist %.0f see %d leg %d far %d\n", (int)level.framenum, (int)(self - g_edicts), self->client->resp.team, (int)(self->enemy - g_edicts),
			Distance(self->s.origin, self->enemy->s.origin), self->bot.see_enemies, self->client->leg_damage, BOTLIB_SniperFar(self, self->enemy));
	hand_note(self);
	self->nextthink = level.framenum + 1; //(game.framerate / BOT_FPS);
}



/*
 * Corner fire. A man in the fight going out of sight behind cover may
 * peek back: players hold their aim on the edge he went behind and fire
 * at it - a rifle sprayed, a shotgun or handcannon shot once up close, a
 * sniper's one shot a moment on, a knife thrown; one out of ammo pulls a
 * knife and throws that. The aim is the edge itself, not where he was nor
 * the wall: from where he was last seen, chest high, along his way into
 * the cover, the last point the bot's eye still has a clear line to - a
 * shot there passes the corner and meets the shoulder of a man strafing
 * back out. Each time he goes, a roll (bot_cornerfire_base +
 * bot_cornerfire_step * skill: 0.7 at 10) decides the fire; without it
 * the bot only holds the aim there. 0.6-1.5 s, ended by him back in
 * sight (the fight takes over), dead, or someone else seen. It took over
 * "bot_keepfire2" (0.5 s at where he was, rifles and pistols, always).
 */
static struct {
	int         seen_at, until, him, shots, fire_at, view_at;
	vec3_t      seen_o, seen_v, aim, view;     // view: the aim's view, set view_at
	qboolean    on, fire, knife;
} corner[MAX_CLIENTS + 1];

// Where to fire round a corner: into the open beside the edge he went
// behind, not on it. The aim was the last point of his path still in
// sight - the wall's very rim, so the spread and the turn put most of the
// shots into the wall. Now the last point along his way that has
// bot_cornermargin (16) units plus a degree of the distance clear beyond
// it as well, i.e. at least a body's width inside the open side; a man
// standing still went one side or the other: the side the wall is on.
static void corner_edge(edict_t *self, int me)
{
	vec3_t eye = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight };
	vec3_t dir = { corner[me].seen_v[0], corner[me].seen_v[1], 0 }, q, m;
	float sp = VectorNormalize(dir);
	VectorCopy(corner[me].seen_o, corner[me].aim);
	corner[me].aim[2] += 10;       // chest
	float dist = Distance(eye, corner[me].aim);
	float margin = gi.cvar("bot_cornermargin", "16", 0)->value + dist * 0.0175f;
	if (gi.cvar("bot_cornermargin", "16", 0)->value < 0) {     // CORNER temporary: the old aim, to compare
		if (sp < 40)
			return;
		for (float d = 0; d <= 64; d += 4) {
			VectorMA(corner[me].seen_o, d, dir, q);
			q[2] = corner[me].seen_o[2] + 10;
			if (gi.trace(eye, NULL, NULL, q, self, MASK_SOLID).fraction < 1)
				break;
			VectorCopy(q, corner[me].aim);
		}
		return;
	}
	if (sp < 40) {
		// standing: the side of him the wall is on, across the sight line
		vec3_t los, perp;
		VectorSubtract(corner[me].aim, eye, los);
		los[2] = 0;
		VectorNormalize(los);
		VectorSet(perp, -los[1], los[0], 0);
		int blocked = 0;
		for (int s = -1; s <= 1; s += 2) {
			VectorMA(corner[me].aim, s * 40, perp, q);
			if (gi.trace(eye, NULL, NULL, q, self, MASK_SOLID).fraction < 1)
				blocked += s;
		}
		if (!blocked)
			return;                 // open both ways: where he stood
		VectorScale(perp, (float)blocked, dir);
	}
	// along his way from 96 back to 64 on: the furthest point with the
	// margin past it in sight
	qboolean found = false;
	for (float d = -96; d <= 64; d += 4) {
		VectorMA(corner[me].seen_o, d, dir, q);
		q[2] = corner[me].seen_o[2] + 10;
		VectorMA(q, margin, dir, m);
		if (gi.trace(eye, NULL, NULL, q, self, MASK_SOLID).fraction < 1)
			continue;
		if (gi.trace(eye, NULL, NULL, m, self, MASK_SOLID).fraction < 1) {
			if (found)
				break;
			continue;
		}
		VectorCopy(q, corner[me].aim);
		found = true;
	}
	if (found)
		return;
	// no room for the margin: as close to where he went as is in sight
	for (float d = 0; d >= -96; d -= 4) {
		VectorMA(corner[me].seen_o, d, dir, q);
		q[2] = corner[me].seen_o[2] + 10;
		if (gi.trace(eye, NULL, NULL, q, self, MASK_SOLID).fraction == 1) {
			VectorCopy(q, corner[me].aim);
			return;
		}
	}
}

/*
 * The last word on a shot at a man out of sight, on the view the frame
 * actually sends: the corner fire aims, then the look field, the wall
 * view and the rest turned the view on in the same frame and the trigger
 * stayed down - 54% of the corner shots went into a wall short of the
 * aim, some 20 degrees down into the floor, some into a teammate. Held if
 * the line (with its spread, corner_wall_shot's) meets a wall short of
 * the corner's aim - or, with no corner aim, anything within 256 - or a
 * teammate.
 */
void BOTLIB_BlindFireGate(edict_t *self, usercmd_t *ucmd)
{
	int me = self - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || !(ucmd->buttons & BUTTON_ATTACK) || self->bot.see_enemies || !self->client ||
		gi.cvar("bot_blindgate", "1", 0)->value <= 0)
		return;
	int tn = self->client->weapon ? self->client->weapon->typeNum : 0;
	if (tn == KNIFE_NUM || tn == GRENADE_NUM)
		return;     // thrown: their own arcs
	vec3_t ang, fwd, right, up, end;
	if (corner[me].on && corner[me].view_at == level.framenum) {
		// the corner's own fire: on the corner's view, whatever turned
		// the view since in this frame (the look field, the wall view)
		for (int i = 0; i < 2; i++)
			ucmd->angles[i] = ANGLE2SHORT(corner[me].view[i]);     // (as every view here is sent: no delta taken off)
	}
	for (int i = 0; i < 3; i++)
		ang[i] = SHORT2ANGLE(ucmd->angles[i] + self->client->ps.pmove.delta_angles[i]);
	AngleVectors(ang, fwd, right, up);
	vec3_t eye = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight };
	float d = corner[me].on ? Distance(eye, corner[me].aim) : 256;
	float m = gi.cvar("bot_cornerclear", "12", 0)->value + d * 0.03f;
	qboolean held = false;
	for (int k = 0; k < 5 && !held; k++) {
		static const float ox[5] = { 0, 1, -1, 0, 0 }, oy[5] = { 0, 0, 0, 1, -1 };
		VectorMA(eye, d, fwd, end);
		VectorMA(end, ox[k] * m, right, end);
		VectorMA(end, oy[k] * m * 0.5f, up, end);
		trace_t tr = gi.trace(eye, NULL, NULL, end, self, MASK_SHOT);
		if (tr.fraction < 1 && ((1 - tr.fraction) * d > 24 || (tr.ent && tr.ent->client && OnSameTeam(self, tr.ent))))
			held = true;
	}
	if (held) {
		ucmd->buttons &= ~BUTTON_ATTACK;
		self->bot.bi.actionflags &= ~ACTION_ATTACK;
	}
}

// PSHOT temporary: the corner fire's aim, its distance from the eye (-1 none)
float BOTLIB_CornerAimDist(edict_t *self)
{
	int me = self - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || !corner[me].on)
		return -1;
	vec3_t eye = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight };
	return Distance(eye, corner[me].aim);
}

// the shot would go into a wall short of the aim: the line along the view
// the bot turns to, and the one the gun points along now, each with its
// spread round it - bot_cornerclear (12) units plus 3 in a hundred of the
// distance either side, up and down (a burst's spread on the wall's rim
// was the rest of the corner shots that hit it)
static qboolean corner_wall_shot(edict_t *self, const vec3_t aim)
{
	vec3_t eye = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight };
	float d = Distance(eye, aim);
	float m = gi.cvar("bot_cornerclear", "12", 0)->value + d * 0.03f;
	const float *views[2] = { self->bot.bi.viewangles, self->client->v_angle };
	for (int v = 0; v < 2; v++) {
		vec3_t fwd, right, up, end;
		AngleVectors(views[v], fwd, right, up);
		for (int k = 0; k < 5; k++) {
			static const float ox[5] = { 0, 1, -1, 0, 0 }, oy[5] = { 0, 0, 0, 1, -1 };
			VectorMA(eye, d, fwd, end);
			VectorMA(end, ox[k] * m, right, end);
			VectorMA(end, oy[k] * m * 0.5f, up, end);
			trace_t tr = gi.trace(eye, NULL, NULL, end, self, MASK_SOLID);
			if (tr.fraction < 1 && (1 - tr.fraction) * d > 24)
				return true;
		}
	}
	return false;
}

/*
 * No back to a man it saw lately: for bot_watch (3 s) after it last had
 * him in sight, the view stays within bot_watchcone (60) degrees of where
 * he was - the keys turned with it, so the bot goes its way backwards or
 * sideways as players back off a fight - and only then turns to its path.
 * The paths and the look field had it turn its back on a man it had just
 * fought round a corner.
 */
void BOTLIB_ViewWatch(edict_t *self, bot_input_t *bi, usercmd_t *ucmd)
{
	int me = self - g_edicts;
	float secs = gi.cvar("bot_watch", "3", 0)->value;
	if (gi.cvar("bot_viewguard", "1", 0)->value > 0)
		return;         // BOTLIB_ViewGuard, last of all
	if (me < 1 || me > MAX_CLIENTS || secs <= 0 || self->bot.see_enemies || !IS_ALIVE(self) || corner[me].on || BOTLIB_HurtTurn(self) ||
		!corner[me].seen_at || level.framenum < corner[me].seen_at || level.framenum - corner[me].seen_at > secs * HZ)
		return;
	edict_t *h = g_edicts + corner[me].him;
	if (!corner[me].him || !h->inuse || !h->client || !IS_ALIVE(h))
		return;
	vec3_t eye = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight }, to, ang;
	VectorCopy(corner[me].seen_o, to);
	to[2] += 10;
	VectorSubtract(to, eye, to);
	if (VectorLength(to) < 48)
		return;
	vectoangles(to, ang);
	float cone = gi.cvar("bot_watchcone", "60", 0)->value;
	float off = anglemod(bi->viewangles[YAW] - ang[YAW] + 180) - 180;
	if (fabsf(off) <= cone)
		return;
	// back inside the cone, by at most 40 degrees a frame (a mouse's turn)
	float want = ang[YAW] + (off > 0 ? cone : -cone);
	float turn = anglemod(want - bi->viewangles[YAW] + 180) - 180;
	turn = Q_clipf(turn, -40, 40);
	float out = anglemod(bi->viewangles[YAW] + turn);
	if (ucmd) {
		// keys already made for the incoming view: turned with it
		vec3_t a0 = { 0, bi->viewangles[YAW], 0 }, a1 = { 0, out, 0 }, f0, r0, f1, r1, wish;
		AngleVectors(a0, f0, r0, NULL);
		AngleVectors(a1, f1, r1, NULL);
		for (int i = 0; i < 3; i++)
			wish[i] = f0[i] * ucmd->forwardmove + r0[i] * ucmd->sidemove;
		ucmd->forwardmove = DotProduct(wish, f1);
		ucmd->sidemove = DotProduct(wish, r1);
	}
	bi->viewangles[YAW] = out;
	float p = ang[PITCH] > 180 ? ang[PITCH] - 360 : ang[PITCH];
	bi->viewangles[PITCH] = Q_clipf(p, -45, 45);
	if (getenv("DN_POS") && fabsf(off) > 90)   // WATCH temporary
		gi.dprintf("WATCH %d c%d off %.0f\n", (int)level.framenum, me, off);
}

/*
 * The last word on the view out of a fight, whoever set it - a piece, the
 * path, a sound: not its back to a man it saw lately (BOTLIB_ManWatched,
 * within bot_watchcone of his place, the feet going on as they were), and
 * no spinning: more than "bot_spinmax" (200) degrees the same way round
 * in 2 s and the view holds. 300 and more in 2 s the bots did 2.5 times
 * a minute, players 0.19 - the view handed from one of them to the next,
 * each turning it on (12 Dec 2026).
 */
void BOTLIB_ViewGuard(edict_t *self, bot_input_t *bi, usercmd_t *ucmd)
{
	static struct { float turn[64], yaw; int at; } vg[MAX_CLIENTS + 1];
	int me = self - g_edicts, span = min(2 * HZ, 64);
	if (me < 1 || me > MAX_CLIENTS || gi.cvar("bot_viewguard", "1", 0)->value <= 0)
		return;
	float in = bi->viewangles[YAW], out = in, was = self->client->v_angle[YAW];
	if (!IS_ALIVE(self) || vg[me].at != level.framenum - 1)
		memset(vg[me].turn, 0, sizeof(vg[me].turn));
	vg[me].at = level.framenum;
	vg[me].turn[level.framenum % span] = anglemod(was - vg[me].yaw + 180) - 180;    // last frame's, as it came out
	vg[me].yaw = was;
	if (!IS_ALIVE(self) || self->bot.see_enemies || corner[me].on || lights_camera_action > 0)
		return;
	vec3_t o;
	if (!BOTLIB_HurtTurn(self) && BOTLIB_ManWatched(self, o)) {
		float bear = RAD2DEG(atan2f(o[1] - self->s.origin[1], o[0] - self->s.origin[0]));
		float cone = gi.cvar("bot_watchcone", "60", 0)->value, off = anglemod(in - bear + 180) - 180;
		// (held on the side the view is now, not across his bearing and back)
		float now = anglemod(was - bear + 180) - 180;
		if (fabsf(off) > cone)
			out = anglemod(bear + ((fabsf(off) > 120 ? now : off) > 0 ? cone : -cone));
	} else if (!BOTLIB_HurtTurn(self) && !BOTLIB_HeardNow(self)) {
		float net = 0, d = anglemod(in - was + 180) - 180, lim = gi.cvar("bot_spinmax", "200", 0)->value;
		for (int k = 0; k < span; k++)
			net += vg[me].turn[k];
		if (lim > 0 && net * d > 0 && fabsf(net + d) > lim)
			out = was;
	}
	if (out == in)
		return;
	out = anglemod(was + Q_clipf(anglemod(out - was + 180) - 180, -45, 45));
	vec3_t a0 = { 0, in, 0 }, a1 = { 0, out, 0 }, f0, r0, f1, r1, wish;
	AngleVectors(a0, f0, r0, NULL);
	AngleVectors(a1, f1, r1, NULL);
	for (int i = 0; i < 3; i++)
		wish[i] = f0[i] * ucmd->forwardmove + r0[i] * ucmd->sidemove;
	ucmd->forwardmove = DotProduct(wish, f1);
	ucmd->sidemove = DotProduct(wish, r1);
	bi->viewangles[YAW] = out;
	ucmd->angles[YAW] = ANGLE2SHORT(out);
}

static qboolean corner_has_ammo(edict_t *self)
{
	gclient_t *cl = self->client;
	switch (cl->weapon ? cl->weapon->typeNum : 0) {
	case M4_NUM: return cl->m4_rds > 0;
	case MP5_NUM: return cl->mp5_rds > 0;
	case MK23_NUM: return cl->mk23_rds > 0;
	case DUAL_NUM: return cl->dual_rds > 0;
	case M3_NUM: return cl->shot_rds > 0;
	case HC_NUM: return cl->cannon_rds > 0;
	case SNIPER_NUM: return cl->sniper_rds > 0;
	case KNIFE_NUM: return INV_AMMO(self, KNIFE_NUM) > 0;
	default: return false;
	}
}

void BOTLIB_CornerFire(edict_t *self)
{
	int me = self - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || !self->client || !IS_ALIVE(self))
		return;
	static cvar_t *base, *step;
	if (!base) {
		base = gi.cvar("bot_cornerfire_base", "0.1", 0);
		step = gi.cvar("bot_cornerfire_step", "0.06", 0);
	}
	edict_t *e = self->enemy;
	if (self->bot.see_enemies && e && e->client) {
		// in sight: where he is and where he goes, for when he is not
		corner[me].on = false;
		corner[me].seen_at = level.framenum;
		corner[me].him = e - g_edicts;
		VectorCopy(e->s.origin, corner[me].seen_o);
		VectorCopy(e->velocity, corner[me].seen_v);
		return;
	}
	if (self->bot.see_enemies || (teamplay->value && lights_camera_action > 0))
		return;
	if (!corner[me].on) {
		// just gone (the frame after he was seen), and he was the fight's
		if (corner[me].seen_at != level.framenum - 1 || !corner[me].him)
			return;
		edict_t *h = g_edicts + corner[me].him;
		if (!h->inuse || !h->client || !IS_ALIVE(h) || Distance(self->s.origin, h->s.origin) > 1500 || BOTLIB_SniperFar(self, h))
			return;
		corner[me].on = true;
		corner[me].until = level.framenum + (int)((0.6f + 0.9f * random()) * HZ);
		corner[me].fire = random() < base->value + step->value * BOTLIB_SkillLevel(self);
		corner[me].shots = 0;
		corner[me].knife = false;
		corner[me].fire_at = level.framenum + (self->client->weapon && self->client->weapon->typeNum == SNIPER_NUM ? 3 + rand() % 4 : 0);
		corner_edge(self, me);
		// out of ammo with knives on him: out with one, and throw it
		if (corner[me].fire && !corner_has_ammo(self) && INV_AMMO(self, KNIFE_NUM) > 0 &&
			Distance(self->s.origin, h->s.origin) < 900 && BOTLIB_ChangeSpecialWeapon(self, KNIFE_NUM)) {
			self->client->pers.knife_mode = 1;
			corner[me].knife = true;
			corner[me].until = level.framenum + 2 * HZ;
		}
		if (getenv("DN_POS"))   // CORNER temporary
			gi.dprintf("CORNER %d c%d c%d fire %d knife %d w %d dist %.0f edge %.0f\n", (int)level.framenum, me, corner[me].him, corner[me].fire, corner[me].knife,
				self->client->weapon ? self->client->weapon->typeNum : 0, Distance(self->s.origin, h->s.origin), Distance(corner[me].aim, h->s.origin));
	}
	edict_t *h = g_edicts + corner[me].him;
	if (level.framenum > corner[me].until || !h->inuse || !IS_ALIVE(h)) {
		corner[me].on = false;
		return;
	}
	// the aim on the edge, at the turn rate a man in sight gets
	vec3_t eye = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight }, to, ang;
	VectorSubtract(corner[me].aim, eye, to);
	int tn = self->client->weapon ? self->client->weapon->typeNum : 0;
	if (tn == KNIFE_NUM) {
		// thrown at 1200 under gravity: up by the drop over the way
		float d = VectorLength(to), t = d / 1200;
		to[2] += 0.5f * sv_gravity->value * t * t;
	}
	vectoangles(to, ang);
	if (ang[PITCH] > 180)
		ang[PITCH] -= 360;
	// from where it looks now, not from what the look field or a sound
	// asked this frame (a turn to steps heard held it off the edge)
	for (int i = 0; i < 2; i++) {
		float dd = anglemod(ang[i] - self->client->v_angle[i] + 180) - 180;
		self->bot.bi.viewangles[i] = self->client->v_angle[i] + Q_clipf(dd, -30, 30);
	}
	VectorCopy(self->bot.bi.viewangles, corner[me].view);
	corner[me].view[ROLL] = 0;
	corner[me].view_at = level.framenum;
	if (!corner[me].fire || level.framenum < corner[me].fire_at || !corner_has_ammo(self))
		return;
	if (self->client->weaponstate != WEAPON_READY && self->client->weaponstate != WEAPON_FIRING)
		return;
	// on the edge first (within 4 degrees)
	vec3_t fwd;
	AngleVectors(self->bot.bi.viewangles, fwd, NULL, NULL);
	VectorNormalize(to);
	if (DotProduct(fwd, to) < cosf(DEG2RAD(4)))
		return;
	// and its real view not on the wall: the turn and an automatic's
	// recoil walk the shots onto it ("bot_cornerwall")
	if (gi.cvar("bot_cornerwall", "1", 0)->value > 0 && corner_wall_shot(self, corner[me].aim))
		return;
	float dist = Distance(self->s.origin, h->s.origin);
	switch (tn) {
	case M4_NUM: case MP5_NUM: case MK23_NUM: case DUAL_NUM:
		break;                                  // sprayed, or fired on
	case M3_NUM:
		if (dist > 600 || corner[me].shots >= 1) return;
		break;
	case HC_NUM:
		if (dist > 400 || corner[me].shots >= 1) return;
		break;
	case SNIPER_NUM:
		if (corner[me].shots >= 1) return;
		break;
	case KNIFE_NUM:
		self->client->pers.knife_mode = 1;
		if (corner[me].shots >= 2) return;
		break;
	default:
		return;                                 // grenades: not this way
	}
	if (self->client->weaponstate == WEAPON_READY)
		corner[me].shots++;
	self->bot.bi.actionflags |= ACTION_ATTACK;
}

// Return's the optimal pitch for throwing a knife at an enemy
float BOTLIB_ThrowingKnifePitch(edict_t* self)
{
	if (self->enemy == NULL)
		return 0;

	float gravity = sv_gravity->value; // Gravity
	float distanceXYZ = VectorDistance(self->s.origin, self->enemy->s.origin); // Distance XY
	float distanceXY = VectorDistance(self->s.origin, self->enemy->s.origin); // Distance XYZ
	float height_diff = self->enemy->s.origin[2] - self->s.origin[2]; // Height difference
	float initialSpeed = 1200;

	float timeToMaxHeight = sqrtf((initialSpeed * initialSpeed) / (2 * gravity));
	float totalFlightTime = timeToMaxHeight + sqrtf((distanceXYZ / height_diff) + timeToMaxHeight * timeToMaxHeight);

	// Calculate total flight time
	totalFlightTime = sqrtf((2 * distanceXYZ) / sv_gravity->value);

	float horizontalVelocity = distanceXY / totalFlightTime;
	float verticalVelocity = ((horizontalVelocity * horizontalVelocity) + (initialSpeed * initialSpeed)) / (2 * height_diff);

	float launchAngleDegrees = atan2f(verticalVelocity, horizontalVelocity) * (180 / M_PI);
	launchAngleDegrees += 90;
	if (launchAngleDegrees)
	{
		launchAngleDegrees /= 2;

		if (height_diff > 0)
			launchAngleDegrees -= 90;
	}
	if (launchAngleDegrees > 89 || launchAngleDegrees < -89)
		launchAngleDegrees = 0;

	Com_Printf("%s %s pitch[%f]\n", __func__, self->enemy->client->pers.netname, launchAngleDegrees);

	return launchAngleDegrees;

	//ucmd->angles[PITCH] = launchAngleDegrees;
}

void BOTLIB_TouchingLadder(edict_t* self)
{
	//trace_t tr;

	{
		// Check if touching ladder
		{
			float yaw_rad = 0;
			vec3_t fwd = { 0 }, end = { 0 };
			trace_t tr;

			yaw_rad = DEG2RAD(self->s.angles[YAW]);
			fwd[0] = cos(yaw_rad);
			fwd[1] = sin(yaw_rad);

			//VectorMA(self->s.origin, 1, fwd, end);
			//tr = gi.trace(self->s.origin, self->mins, self->maxs, end, self, MASK_PLAYERSOLID);

			VectorMA(self->s.origin, 1, fwd, end);
			vec3_t lmins = { -16, -16, -96 };
			vec3_t lmaxs = { 16, 16, 96 };
			tr = gi.trace(self->s.origin, lmins, lmaxs, end, self, MASK_PLAYERSOLID);

			self->bot.touching_ladder = ((tr.fraction < 1) && (tr.contents & CONTENTS_LADDER));

			if (self->bot.touching_ladder == false)
			{
				VectorMA(self->s.origin, 8, fwd, end);
				tr = gi.trace(self->s.origin, lmins, lmaxs, end, self, MASK_PLAYERSOLID);
				self->bot.touching_ladder = ((tr.fraction < 1) && (tr.contents & CONTENTS_LADDER));
			}
			if (self->bot.touching_ladder == false)
			{
				VectorMA(self->s.origin, 16, fwd, end);
				tr = gi.trace(self->s.origin, lmins, lmaxs, end, self, MASK_PLAYERSOLID);
				self->bot.touching_ladder = ((tr.fraction < 1) && (tr.contents & CONTENTS_LADDER));
			}
			if (self->bot.touching_ladder == false)
			{
				VectorMA(self->s.origin, 32, fwd, end);
				tr = gi.trace(self->s.origin, lmins, lmaxs, end, self, MASK_PLAYERSOLID);
				self->bot.touching_ladder = ((tr.fraction < 1) && (tr.contents & CONTENTS_LADDER));
			}
		}
	}
}

// Record footsteps
void BOTLIB_Footsteps(edict_t *self)
{
	if (self->s.event == EV_FOOTSTEP)
		PlayerNoise(self, self->s.origin, PNOISE_SELF);
}

// Keep a record of player noises and their locations
void BOTLIB_PlayerNoise(edict_t* who, vec3_t where, int type)
{
	// Each player
	for (int i = 0; i < MAX_CLIENTS; i++)
	{
		if (players[i] == who) // Find the right player
		{
			// Assign based on type
			if (type == PNOISE_SELF) // Getting in and out of water, drowning, walking
			{
				botlib_noises.self_time[i] = 120;
				botlib_noises.owner[i] = who;
				VectorCopy(where, botlib_noises.self_origin[i]);

				// Randomize the noise origin a bit
				if (rand() % 2 == 0)
					botlib_noises.self_origin[i][0] += 512;
				else
					botlib_noises.self_origin[i][0] -= 512;

				if (rand() % 2 == 0)
					botlib_noises.self_origin[i][1] += 512;
				else
					botlib_noises.self_origin[i][1] -= 512;

				if (rand() % 2 == 0)
					botlib_noises.self_origin[i][2] += 64;
				else
					botlib_noises.self_origin[i][2] -= 32;
			}
			else if (type == PNOISE_WEAPON) // Weapons with muzzle flash
			{
				botlib_noises.weapon_time[i] = 120;
				botlib_noises.owner[i] = who;
				VectorCopy(where, botlib_noises.weapon_origin[i]);

				// Randomize the noise origin a bit
				if (rand() % 2 == 0)
					botlib_noises.weapon_origin[i][0] += 512;
				else
					botlib_noises.weapon_origin[i][0] -= 512;

				if (rand() % 2 == 0)
					botlib_noises.weapon_origin[i][1] += 512;
				else
					botlib_noises.weapon_origin[i][1] -= 512;

				if (rand() % 2 == 0)
					botlib_noises.self_origin[i][2] += 64;
				else
					botlib_noises.self_origin[i][2] -= 32;
			}
			else if (type == PNOISE_IMPACT) // Knife impact, or grenade explosion
			{
				botlib_noises.impact_time[i] = 120;
				botlib_noises.owner[i] = who;
				VectorCopy(where, botlib_noises.impact_origin[i]);

				// Randomize the noise origin a bit
				if (rand() % 2 == 0)
					botlib_noises.impact_origin[i][0] += 512;
				else
					botlib_noises.impact_origin[i][0] -= 512;

				if (rand() % 2 == 0)
					botlib_noises.impact_origin[i][1] += 512;
				else
					botlib_noises.impact_origin[i][1] -= 512;

				if (rand() % 2 == 0)
					botlib_noises.self_origin[i][2] += 64;
				else
					botlib_noises.self_origin[i][2] -= 32;
			}
		}
	}

	// Code from BASEQ2 -- s
	/*
	edict_t     *noise;

	if (type == PNOISE_WEAPON) {
		if (who->client->silencer_shots) {
			who->client->silencer_shots--;
			return;
		}
	}

	if (deathmatch->value)
		return;

	if (who->flags & FL_NOTARGET)
		return;


	if (!who->mynoise) {
		noise = G_Spawn();
		noise->classname = "player_noise";
		VectorSet(noise->mins, -8, -8, -8);
		VectorSet(noise->maxs, 8, 8, 8);
		noise->owner = who;
		noise->svflags = SVF_NOCLIENT;
		who->mynoise = noise;

		noise = G_Spawn();
		noise->classname = "player_noise";
		VectorSet(noise->mins, -8, -8, -8);
		VectorSet(noise->maxs, 8, 8, 8);
		noise->owner = who;
		noise->svflags = SVF_NOCLIENT;
		who->mynoise2 = noise;
	}

	if (type == PNOISE_SELF || type == PNOISE_WEAPON) {
		noise = who->mynoise;
		level.sound_entity = noise;
		level.sound_entity_framenum = level.framenum;
	} else { // type == PNOISE_IMPACT
		noise = who->mynoise2;
		level.sound2_entity = noise;
		level.sound2_entity_framenum = level.framenum;
	}

	VectorCopy(where, noise->s.origin);
	VectorSubtract(where, noise->maxs, noise->absmin);
	VectorAdd(where, noise->maxs, noise->absmax);
	noise->last_sound_framenum = level.framenum;
	gi.linkentity(noise);
	*/
	// Code from BASEQ2 -- e
}

///////////////////////////////////////////////////////////////////////
// Checks if bot can move (really just checking the ground)
// Also, this is not a real accurate check, but does a
// pretty good job and looks for lava/slime. 
///////////////////////////////////////////////////////////////////////
qboolean BOTLIB_CanMove(edict_t* self, int direction)
{
	vec3_t start, end;
	vec3_t forward, right;
	vec3_t offset;
	vec3_t angles;
	trace_t tr;

	// Now check to see if move will move us off an edge
	VectorCopy(self->s.angles, angles);

	if (direction == MOVE_LEFT)
		angles[1] += 90;
	else if (direction == MOVE_RIGHT)
		angles[1] -= 90;
	else if (direction == MOVE_BACK)
		angles[1] -= 180;

	// Trace ahead to see if safe or hitting wall
	{
		AngleVectors(angles, forward, right, NULL);
		VectorSet(offset, 0, 7, self->viewheight - 8);
		offset[1] = 0;
		G_ProjectSource(self->s.origin, offset, forward, right, start);
		VectorMA(start, 64, forward, end);
		tr = gi.trace(start, NULL, NULL, end, self, MASK_SOLID | MASK_OPAQUE);
		if (tr.fraction < 1.0 || tr.contents & MASK_DEADLY || (tr.ent && (tr.ent->touch == hurt_touch)))
			return false;
	}

	// Trace down to see if safe
	{
		AngleVectors(angles, forward, right, NULL); // Set up the vectors

		//VectorSet(offset, 36, 0, 24);
		//G_ProjectSource(self->s.origin, offset, forward, right, start);

		VectorSet(offset, 36, 0, -110); // RiEvEr reduced drop distance
		G_ProjectSource(self->s.origin, offset, forward, right, end);

		tr = gi.trace(start, NULL, NULL, end, self, MASK_SOLID | MASK_OPAQUE);
		if (((tr.fraction == 1.0) && !((lights_camera_action || self->client->uvTime) && BOTCOL_CanMoveSafely(self, angles))) // avoid falling after LCA
			|| (tr.contents & MASK_DEADLY)							  // avoid SLIME or LAVA
			|| (tr.ent && (tr.ent->touch == hurt_touch)))			  // avoid MOD_TRIGGER_HURT
		{
			return false;
		}
	}


	return true; // yup, can move
}