/*
 * The players' jumps and ladder climbs, made the way the players make them
 *
 * "sv nav_demos" lists the jumps and climbs players made between two nodes
 * often enough (botlib_demonav.c), links each as a walk so the bot
 * library's path search goes through it, and keeps how it is done in
 * bots/nav/<map>.moves. When a bot's path takes it over one, the input
 * below replaces the bot library's for the length of the move: real keys,
 * a real jump and the view a player has - where the bot library would
 * launch the bot by setting its velocity, or climb a ladder the same way.
 *
 *   jump    run up to the takeoff along the jump, fast enough (a hop's
 *           speed counts), jump on the line, steer at the landing in the
 *           air; too slow or off the line: back up and run at it again
 *   ladder  up: to where the players held on, face the way they faced,
 *           forward and up; off at the top toward the exit. down: off
 *           the edge at the ladder facing it, and down
 *
 * The file holds node numbers: it belongs to the .nav saved with it, and
 * is not used with any other (the node count is checked).
 */

#include "../g_local.h"
#include "../acesrc/acebot.h"
#include "botlib.h"

#define MV_HASH         1024
#define MV_TAKEOFF_LAT  28      // off the jump's line by more: line up first
#define MV_BACKUP       120     // how far behind the takeoff a run-up starts
#define MV_JUMP_TIME    6       // seconds a jump may take, run-up and all
#define MV_LADDER_TIME  8
#define MV_TRIES        3
#define MV_WANDER       320     // a jump's run-up this far from the takeoff: let go
#define MV_FLOOR_Z      64      // ...or this far over or under it
#define MV_LAUNCH_NEAR  128     // launched from where it stands this near the takeoff

static struct {
	char        map[MAX_QPATH];
	int         numnodes;       // the nav they were made for
	qboolean    loaded;
	bot_move_t  *moves;
	int         count, cap;
	int         head[MV_HASH];
	int         *next;
	int         *made, *failed;         // per move, this map
	float       *diff;                  // how hard, as the share of the map's moves easier (mv_rate)
} mv;

typedef enum { MV_IDLE, MV_APPROACH, MV_BACKUP_RUN, MV_FLIGHT, MV_CLIMB, MV_DESCEND } mv_phase_t;

static struct {
	int         move;           // index, -1 none
	mv_phase_t  phase;
	int         started;        // level.framenum
	int         tries;
	float       yaw;            // ladder: the facing that touches it, once found
	qboolean    found;
	qboolean    via;            // a launched double jump: on the ledge, launch on
	qboolean    launched;
	int         air;            // frames in the air before its own jump
	vec3_t      aim;            // a launched arc's landing, steered to in the air
	int         kick_at;        // a launched double jump: the frame of its second jump
	float       kick_top;       // and the height it makes for
} mv_bot[MAX_CLIENTS + 1];

static unsigned mv_hash(int from, int to)
{
	return ((unsigned)from * 7919u + (unsigned)to) % MV_HASH;
}

static void mv_index(void)
{
	free(mv.next);
	free(mv.made);
	free(mv.failed);
	mv.next = malloc(sizeof(int) * (mv.cap ? mv.cap : 1));
	mv.made = calloc(mv.cap ? mv.cap : 1, sizeof(int));
	mv.failed = calloc(mv.cap ? mv.cap : 1, sizeof(int));
	for (int i = 0; i < MV_HASH; i++)
		mv.head[i] = -1;
	for (int i = 0; i < mv.count; i++) {
		unsigned h = mv_hash(mv.moves[i].from, mv.moves[i].to);
		mv.next[i] = mv.head[h];
		mv.head[h] = i;
	}
}

static int mv_find(int from, int to)
{
	if (from < 0 || to < 0 || !mv.count || !mv.next)
		return -1;
	for (int i = mv.head[mv_hash(from, to)]; i >= 0; i = mv.next[i])
		if (mv.moves[i].from == from && mv.moves[i].to == to)
			return i;
	return -1;
}

void BOTLIB_MovesClear(void)
{
	free(mv.moves);
	free(mv.next);
	free(mv.made);
	free(mv.failed);
	free(mv.diff);
	memset(&mv, 0, sizeof(mv));
	for (int i = 0; i <= MAX_CLIENTS; i++)
		mv_bot[i].move = -1;
	// made for this map now, by the generator: no file to read
	Q_strlcpy(mv.map, level.mapname, sizeof(mv.map));
	mv.numnodes = numnodes;
	mv.loaded = true;
	mv_index();
}

void BOTLIB_MovesAdd(const bot_move_t *m)
{
	if (mv.count == mv.cap) {
		mv.cap = mv.cap ? mv.cap * 2 : 64;
		mv.moves = realloc(mv.moves, sizeof(*mv.moves) * mv.cap);
	}
	mv.moves[mv.count++] = *m;
	mv.numnodes = numnodes;
	mv_index();
}

static void mv_path(char *out, size_t size)
{
	cvar_t *game = gi.cvar("game", "action", 0), *botdir = gi.cvar("botdir", "bots", 0);
	Q_snprintf(out, size, "./%s/%s/nav/%s.moves", game->string[0] ? game->string : "action", botdir->string, level.mapname);
}

void BOTLIB_MovesSave(void)
{
	char path[MAX_OSPATH];
	FILE *f;

	mv_path(path, sizeof(path));
	if (!(f = fopen(path, "w"))) {
		gi.cprintf(NULL, PRINT_HIGH, "moves: cannot write %s\n", path);
		return;
	}
	fprintf(f, "// %s: the players' jumps and ladder climbs, for the nav of %d nodes\n", level.mapname, numnodes);
	fprintf(f, "// kind from to players  ax ay az  bx by bz  speed yaw z2  (1 jump, 2 ladder up, 3 ladder down)\n");
	fprintf(f, "nodes %d\n", numnodes);
	for (int i = 0; i < mv.count; i++) {
		const bot_move_t *m = &mv.moves[i];
		fprintf(f, "%d %d %d %d  %.1f %.1f %.1f  %.1f %.1f %.1f  %.0f %.1f %.1f\n", m->kind, m->from, m->to, m->count,
			m->a[0], m->a[1], m->a[2], m->b[0], m->b[1], m->b[2], m->speed, m->yaw, m->z2);
	}
	fclose(f);
	gi.cprintf(NULL, PRINT_HIGH, "moves: %d written to %s\n", mv.count, path);
}

/*
 * Difficulty of the players' jumps for bots of a skill, as the pieces'
 * (botlib_opening.c op_rate_all): a double jump weighs 2, the run-up a
 * point per 300 u/s it needs, the climb a point per 100 up; a ladder
 * nothing. Rated as the share of the map's moves scoring lower, a bot
 * plans no path over one rated above its BOTLIB_PathSkillCap.
 */
static void mv_rate(void)
{
	free(mv.diff);
	mv.diff = calloc(mv.count ? mv.count : 1, sizeof(float));
	float *raw = malloc(sizeof(float) * (mv.count ? mv.count : 1));
	if (!mv.diff || !raw) {
		free(raw);
		return;
	}
	for (int i = 0; i < mv.count; i++) {
		const bot_move_t *m = &mv.moves[i];
		raw[i] = m->kind != BOT_MOVE_JUMP ? 0 : (m->z2 > 0 ? 2 : 0) + m->speed / 300 + max(m->b[2] - m->a[2], 0) / 100;
	}
	int hard = 0;
	for (int i = 0; i < mv.count; i++) {
		int lower = 0;
		for (int j = 0; j < mv.count; j++)
			lower += raw[j] < raw[i];
		mv.diff[i] = (float)lower / mv.count;
		hard += mv.diff[i] > 0.79f;
	}
	free(raw);
	gi.dprintf("mv_rate: %d moves rated for %s, %d above a skill 7 bot's\n", mv.count, level.mapname, hard);
	char spread[256];
	BOTLIB_SkillSpread(mv.diff, sizeof(float), mv.count, spread, sizeof(spread));
	gi.dprintf("mv_rate: by the least bot skill that takes them -%s\n", spread);
}

// is the link from->to one of the players' jumps too hard for this bot
qboolean BOTLIB_MoveTooHard(edict_t *ent, int from, int to)
{
	if (!mv.count || !mv.diff || !ent || !ent->is_bot)
		return false;
	int i = mv_find(from, to);
	return i >= 0 && mv.diff[i] > BOTLIB_PathSkillCap(ent);
}

// the planner's cost of the link from->to: the players' harder jumps
// cheaper for the skilled (above 5, by up to "bot_hardjump" (0.8) of the
// cost at 10 for the hardest), so they go the way the good players went
float BOTLIB_MoveCostScale(edict_t *ent, int from, int to)
{
	static cvar_t *bias;
	if (!mv.count || !mv.diff || !ent || !ent->is_bot)
		return 1;
	if (!bias)
		bias = gi.cvar("bot_hardjump", "0.8", 0);
	float k = bias->value * Q_clipf((BOTLIB_SkillLevel(ent) - 5) / 5, 0, 1);
	if (k <= 0)
		return 1;
	int i = mv_find(from, to);
	if (i < 0 || mv.moves[i].kind != BOT_MOVE_JUMP)
		return 1;
	return 1 - k * mv.diff[i];
}

static void mv_load(void)
{
	char path[MAX_OSPATH], line[512];
	FILE *f;
	int file_nodes = -1;

	if (mv.loaded && !strcmp(mv.map, level.mapname) && mv.numnodes == numnodes)
		return;
	free(mv.moves);
	free(mv.next);
	free(mv.made);
	free(mv.failed);
	free(mv.diff);
	memset(&mv, 0, sizeof(mv));
	for (int i = 0; i <= MAX_CLIENTS; i++)
		mv_bot[i].move = -1;
	Q_strlcpy(mv.map, level.mapname, sizeof(mv.map));
	mv.numnodes = numnodes;
	mv.loaded = true;

	mv_path(path, sizeof(path));
	if ((f = fopen(path, "r")) != NULL) {
		while (fgets(line, sizeof(line), f)) {
			bot_move_t m;
			if (line[0] == '/')
				continue;
			if (sscanf(line, "nodes %d", &file_nodes) == 1)
				continue;
			memset(&m, 0, sizeof(m));
			if (sscanf(line, "%d %d %d %d %f %f %f %f %f %f %f %f %f", &m.kind, &m.from, &m.to, &m.count,
				&m.a[0], &m.a[1], &m.a[2], &m.b[0], &m.b[1], &m.b[2], &m.speed, &m.yaw, &m.z2) != 13)
				continue;
			if (m.from < 0 || m.to < 0 || m.from >= numnodes || m.to >= numnodes)
				continue;
			if (mv.count == mv.cap) {
				mv.cap = mv.cap ? mv.cap * 2 : 64;
				mv.moves = realloc(mv.moves, sizeof(*mv.moves) * mv.cap);
			}
			mv.moves[mv.count++] = m;
		}
		fclose(f);
		if (file_nodes != numnodes) {
			gi.dprintf("%s: %s was made for a nav of %d nodes, this one has %d: not used\n", __func__, path, file_nodes, numnodes);
			mv.count = 0;
		}
	}
	mv_index();
	if (mv.count)
		gi.dprintf("%s: %d jumps and ladders for %s\n", __func__, mv.count, level.mapname);
		mv_rate();
}

// the move keys for a horizontal direction, against the view's yaw
static void mv_keys(float yaw, const vec3_t wish, usercmd_t *ucmd)
{
	vec3_t angles = { 0, yaw, 0 }, forward, right;
	AngleVectors(angles, forward, right, NULL);
	ucmd->forwardmove = SPEED_RUN * DotProduct(wish, forward);
	ucmd->sidemove = SPEED_RUN * DotProduct(wish, right);
}

// the view turned to (yaw, pitch) as a mouse turns it: 45 degrees a frame
// at the most (the keys are worked out from the view it has after)
static void mv_view(bot_input_t *bi, usercmd_t *ucmd, float yaw, float pitch)
{
	float dy = anglemod(yaw - bi->viewangles[YAW] + 180) - 180;
	float p0 = bi->viewangles[PITCH] > 180 ? bi->viewangles[PITCH] - 360 : bi->viewangles[PITCH];
	float dp = pitch - p0;
	dy = dy > 45 ? 45 : dy < -45 ? -45 : dy;
	dp = dp > 20 ? 20 : dp < -20 ? -20 : dp;
	bi->viewangles[YAW] = anglemod(bi->viewangles[YAW] + dy);
	bi->viewangles[PITCH] = pitch = p0 + dp;
	ucmd->angles[YAW] = ANGLE2SHORT(bi->viewangles[YAW]);
	ucmd->angles[PITCH] = ANGLE2SHORT(pitch);
}

static float mv_yaw_to(const vec3_t from, const vec3_t to)
{
	return RAD2DEG(atan2f(to[1] - from[1], to[0] - from[0]));
}

static float mv_dist_xy(const vec3_t a, const vec3_t b)
{
	return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]));
}

// a ladder ahead: the player movement looks one unit ahead, flat, but a
// bot standing against it is snapped up to a unit or two off; pressing
// forward closes that, and the climb starts
static qboolean mv_on_ladder(edict_t *ent, float yaw)
{
	vec3_t fwd = { cosf(DEG2RAD(yaw)), sinf(DEG2RAD(yaw)), 0 }, spot;
	VectorMA(ent->s.origin, 3, fwd, spot);
	trace_t tr = gi.trace(ent->s.origin, ent->mins, ent->maxs, spot, ent, MASK_PLAYERSOLID);
	return tr.fraction < 1 && (tr.contents & CONTENTS_LADDER);
}

// the bot library's link from -> to taken out: the paths go round it
static void mv_unlink(int from, int to)
{
	for (int l = 0; l < nodes[from].num_links; l++) {
		if (nodes[from].links[l].targetNode != to)
			continue;
		for (int k = l; k + 1 < nodes[from].num_links; k++)
			nodes[from].links[k] = nodes[from].links[k + 1];
		nodes[from].num_links--;
		return;
	}
}

// let a move go, not made and not failed
static void mv_drop(int me)
{
	if (getenv("DN_POS") && mv_bot[me].move >= 0)    // MVEND temporary
		gi.dprintf("MVDROP %d c%d move %d\n", (int)level.framenum, me, mv_bot[me].move);
	mv_bot[me].move = -1;
	mv_bot[me].phase = MV_IDLE;
}

static void mv_end(int me)
{

	int i = mv_bot[me].move;
	if (i >= 0 && i < mv.count) {
		const bot_move_t *m = &mv.moves[i];
		edict_t *e = g_edicts + me;
		if (e->health > 0) {
			qboolean made = Distance(e->s.origin, nodes[m->to].origin) < 96 && fabsf(e->s.origin[2] - nodes[m->to].origin[2]) < 40;
			if (getenv("DN_POS"))    // MVEND temporary
				gi.dprintf("MVEND %d c%d move %d kind %d z2 %.0f made %d dz %.0f phase %d tries %d at %.0f %.0f %.0f to %.0f %.0f %.0f b %.0f %.0f %.0f a %.0f %.0f %.0f age %d\n", (int)level.framenum, me, i, m->kind, m->z2, made,
					nodes[m->to].origin[2] - nodes[m->from].origin[2], mv_bot[me].phase, mv_bot[me].tries,
					e->s.origin[0], e->s.origin[1], e->s.origin[2], nodes[m->to].origin[0], nodes[m->to].origin[1], nodes[m->to].origin[2],
					m->b[0], m->b[1], m->b[2], m->a[0], m->a[1], m->a[2], (int)level.framenum - mv_bot[me].started);
			if (made)
				mv.made[i]++;
			else {
				mv.failed[i]++;
				// a fresh path, not straight back at it
				e->bot.state = BOT_MOVE_STATE_NAV;
				e->bot.goal_node = INVALID;
				// one the bots keep failing: off the map's paths till the next load
				if (mv.failed[i] >= 3 && mv.failed[i] > 2 * mv.made[i]) {
					mv_unlink(m->from, m->to);
				}
			}
		}
	}
	mv_bot[me].move = -1;
	mv_bot[me].phase = MV_IDLE;
}

// a move under way, or one starting: the bot's next link is one
qboolean BOTLIB_MoveActive(edict_t *ent)
{
	int me = ent - g_edicts;

	if (me < 1 || me > MAX_CLIENTS || numnodes <= 0)
		return false;
	mv_load();
	if (!mv.count)
		return false;
	if (mv_bot[me].move >= 0) {
		const bot_move_t *m = &mv.moves[mv_bot[me].move];
		int limit = (m->kind == BOT_MOVE_JUMP ? MV_JUMP_TIME : MV_LADDER_TIME) * HZ;
		if (ent->health <= 0 || level.framenum - mv_bot[me].started > limit) {
			mv_end(me);
			return false;
		}
		return true;
	}
	if (ent->bot.bi.actionflags & ACTION_HOLDPOS)
		return false;
	int i = mv_find(ent->bot.current_node, ent->bot.next_node);
	if (i < 0)
		return false;
	// a jump's run-up is the bot's own until near: it may come hopping
	const bot_move_t *m = &mv.moves[i];
	if (m->kind == BOT_MOVE_JUMP && mv_dist_xy(ent->s.origin, m->a) > 160)
		return false;
	if (m->kind == BOT_MOVE_JUMP && fabsf(ent->s.origin[2] - m->a[2]) > MV_FLOOR_Z)
		return false;   // the takeoff is on another floor
	if (m->kind == BOT_MOVE_JUMP && ent->client->leg_damage)
		return false;   // cannot jump with leg damage
	if (mv.diff && mv.diff[i] > BOTLIB_PathSkillCap(ent)) {
		// too hard a jump for its skill, on a path not planned around it
		// (a round's opening route, say): a fresh path
		if (ent->bot.goal_node != INVALID) {
			ent->bot.state = BOT_MOVE_STATE_NAV;
			ent->bot.goal_node = INVALID;
		}
		return false;
	}
	if (m->kind != BOT_MOVE_JUMP && mv_dist_xy(ent->s.origin, m->a) > 96)
		return false;   // a ladder: the bot library walks it there
	mv_bot[me].move = i;
	mv_bot[me].phase = m->kind == BOT_MOVE_JUMP ? MV_APPROACH : m->kind == BOT_MOVE_LADDER_UP ? MV_CLIMB : MV_DESCEND;
	mv_bot[me].started = level.framenum;
	mv_bot[me].tries = 0;
	mv_bot[me].via = false;
	mv_bot[me].launched = false;
	mv_bot[me].kick_at = 0;
	mv_bot[me].air = 0;

	mv_bot[me].found = false;
	return true;
}

// The air move that gains the most speed while turning toward the target:
// the wish held at the angle where the air acceleration (30 u/s a frame at
// 10 Hz, to at most 300 along the wish) all goes into the speed, on the
// side the target is; turned hard if the target is over 60 degrees off.
static void mv_strafe(edict_t *ent, const vec3_t target, vec3_t wish)
{
	vec3_t v = { ent->velocity[0], ent->velocity[1], 0 }, t;
	float speed = VectorNormalize(v);
	float frametime = 1.0f / HZ;

	VectorSubtract(target, ent->s.origin, t);
	t[2] = 0;
	if (VectorNormalize(t) < 1 || speed < 1) {
		VectorCopy(speed < 1 ? t : v, wish);
		return;
	}
	float cross = v[0] * t[1] - v[1] * t[0], dot = DotProduct(v, t);
	float side = cross >= 0 ? 1 : -1, theta;
	if (dot < 0.5f)
		theta = M_PI / 2;
	else {
		float c = (300 - 300 * frametime) / speed;
		theta = c >= 1 ? acosf(Q_clipf(dot, -1, 1)) : acosf(c);
	}
	float cs = cosf(theta), sn = sinf(theta) * side;
	wish[0] = v[0] * cs - v[1] * sn;
	wish[1] = v[0] * sn + v[1] * cs;
	wish[2] = 0;
}

// In the air on a jump: the velocity that comes down on the landing is
// the way still to go over the time left to fall to its height. Short of
// it, strafe for speed toward the landing; over it, or off to a side,
// push the difference - the air takes 30 u/s a frame either way.
static void mv_flight(edict_t *ent, const vec3_t landing, vec3_t wish)
{
	float g = sv_gravity ? sv_gravity->value : 800;
	float vz = ent->velocity[2], above = ent->s.origin[2] - landing[2];
	float disc = vz * vz + 2 * g * above;
	vec3_t to = { landing[0] - ent->s.origin[0], landing[1] - ent->s.origin[1], 0 };
	vec3_t v = { ent->velocity[0], ent->velocity[1], 0 }, need, diff;

	if (disc < 0) {             // cannot get up there now: all it has at it
		mv_strafe(ent, landing, wish);
		return;
	}
	float t = (vz + sqrtf(disc)) / g;
	if (t < 0.05f)
		t = 0.05f;
	VectorScale(to, 1 / t, need);
	float speed = VectorLength(v), need_speed = VectorLength(need);
	VectorNormalize2(need, diff);
	float on_line = speed > 1 ? DotProduct(v, diff) / speed : 0;
	if (need_speed > speed + 10 && on_line > 0.87f) {
		mv_strafe(ent, landing, wish);
		return;
	}
	VectorSubtract(need, v, diff);
	if (VectorNormalize2(diff, wish) < 1)
		VectorCopy(diff, wish);
	wish[2] = 0;
}

// A double jump of the players': the second jump comes off a ledge met
// while still rising, a timing the bots' steering seldom hits (4-29% made
// whatever was tried, 10 Dec 2026). Given bot_dj_launch, the takeoff is
// given the arc instead - over the higher end by DJ_CLEAR, down on the
// landing - when a trace along it finds nothing in the way.
#define DJ_CLEAR    48

// the arc from where it stands over the higher end by clear onto to:
// velocity set, if a hull trace along it is clear
static qboolean mv_arc_to(edict_t *ent, const vec3_t to, float clear);

// a little past the landing and over it first: the game's physics runs an
// arc a few units under the exact one, and an arc aimed at the edge itself
// came down on its face, short (as seen 10 Dec 2026)
#define ARC_PAST    20
#define ARC_OVER    10
static qboolean mv_arc(edict_t *ent, const vec3_t to, float clear)
{
	vec3_t d = { to[0] - ent->s.origin[0], to[1] - ent->s.origin[1], 0 }, past;
	VectorNormalize(d);
	VectorMA(to, ARC_PAST, d, past);
	past[2] = to[2] + ARC_OVER;
	// only onto floor at the landing's height: the landing on a box's edge
	// had none past it, and the arc carried the bots over and off the far
	// side (most of the failed jumps, 10 Dec 2026)
	vec3_t below = { past[0], past[1], to[2] - 12 };
	trace_t tr = gi.trace(past, ent->mins, ent->maxs, below, ent, MASK_PLAYERSOLID);
	qboolean floor = !tr.startsolid && tr.fraction < 1 && tr.plane.normal[2] >= 0.7f;
	return (floor && mv_arc_to(ent, past, clear)) || mv_arc_to(ent, to, clear);
}

static char mv_arc_why[64];   // ARC temporary
// the time left to come down to z on this arc, -1 if it never gets up there
static float mv_fall_time(float z, float vz, float tz, float g)
{
	if (z + (vz > 0 ? vz * vz / (2 * g) : 0) < tz)
		return -1;
	return (vz + sqrtf(max(vz * vz + 2 * g * (z - tz), 0.0f))) / g;
}

// the across speed of a launched arc, in the air: whatever lands it on its
// aim when it comes down there - so an arc that slid up a wall at first
// (a bot against the box it jumps onto) still comes down on it
static void mv_steer(const vec3_t pos, float vz, const vec3_t aim, float g, float out[2])
{
	float T = mv_fall_time(pos[2], vz, aim[2] + 2, g);
	out[0] = out[1] = 0;
	if (T < 0)
		return;
	T = max(T, 0.05f);
	out[0] = (aim[0] - pos[0]) / T;
	out[1] = (aim[1] - pos[1]) / T;
	float sp = sqrtf(out[0] * out[0] + out[1] * out[1]);
	if (sp > 600) {
		out[0] *= 600 / sp;
		out[1] *= 600 / sp;
	}
}

static qboolean mv_arc_to(edict_t *ent, const vec3_t to, float clear)
{
	float g = sv_gravity ? sv_gravity->value : 800;
	vec3_t from, d;
	VectorCopy(ent->s.origin, from);
	float top = max(from[2], to[2]) + clear;
	float vz0 = sqrtf(2 * g * (top - from[2]));
	float T = vz0 / g + sqrtf(2 * (top - to[2]) / g);
	VectorSet(d, to[0] - from[0], to[1] - from[1], 0);
	float dxy = VectorNormalize(d);
	float vh = dxy / T;
	// across no faster than a running jump ("bot_arc_xy", 400): a longer
	// reach takes the next, higher clearance - a slower arc, as players
	// make it - instead of a flat lunge (a third of the nav launches went
	// over 400 u/s, players' 4%)
	if (vh > min(600.0f, gi.cvar("bot_arc_xy", "400", 0)->value)) {
		Q_snprintf(mv_arc_why, sizeof(mv_arc_why), "fast%.0f", vh);
		return false;
	}
	// the flight as it will be flown, steered (mv_steer): a wall met on the
	// way up is slid up (the game clips the velocity into it; the steering
	// puts it back), anything else stops it. A straight-line check refused
	// every launch of a bot stood against the box face (10 Dec 2026)
	// higher than a player's jump ("bot_jump_vz", 300 up): a double jump,
	// as players make them - off the ground at 270, and a second jump a
	// frame on adding up to its 270 again (the movement adds a jump to the
	// speed up it has). Launched whole, the bots leapt 90 units up off flat
	// ground at 400-480 u/s (95 of 102 nav launches over 300)
	float jcap = gi.cvar("bot_jump_vz", "280", 0)->value;
	qboolean dbl = jcap > 0 && vz0 > jcap;
	int kick_frames = max(1, (int)(0.1f * HZ + 0.5f));
	float kick_t = (float)kick_frames / HZ;
	vec3_t pos, nx;
	VectorCopy(from, pos);
	float vz = dbl ? 270 : vz0, dt = 0.025f;
	qboolean down = false, kicked = !dbl;
	for (int k = 0; k < 160 && !down; k++) {
		if (!kicked && k * dt >= kick_t - 0.001f) {
			vz = min(sqrtf(2 * g * max(top - pos[2], 0.0f)), vz + 270);
			kicked = true;
		}
		float v[2];
		mv_steer(pos, vz, to, g, v);
		if (!kicked) {
			// before its second jump: the launch's own velocity (the steering
			// finds no landing yet from 270 up, and leaves it so in the air)
			v[0] = d[0] * vh;
			v[1] = d[1] * vh;
		} else if (!v[0] && !v[1] && mv_fall_time(pos[2], vz, to[2] + 2, g) < 0) {
			Q_snprintf(mv_arc_why, sizeof(mv_arc_why), "low%d", k);
			return false;
		}
		nx[0] = pos[0] + v[0] * dt;
		nx[1] = pos[1] + v[1] * dt;
		nx[2] = pos[2] + vz * dt - 0.5f * g * dt * dt;
		float nvz = vz - g * dt;
		if (nvz < 0 && nx[2] <= to[2] + 2) {
			nx[2] = to[2] + 2;      // down onto it
			down = true;
		}
		trace_t tr = gi.trace(pos, ent->mins, ent->maxs, nx, ent, MASK_PLAYERSOLID);
		if (tr.startsolid) {
			Q_snprintf(mv_arc_why, sizeof(mv_arc_why), "solid%d", k);
			return false;
		}
		if (tr.fraction < 1) {
			if (fabsf(tr.plane.normal[2]) < 0.3f && vz > 0 && !down) {
				// a wall on the way up: up along it
				vec3_t upto = { pos[0], pos[1], nx[2] };
				trace_t t2 = gi.trace(pos, ent->mins, ent->maxs, upto, ent, MASK_PLAYERSOLID);
				if (t2.startsolid || t2.fraction < 1) {
					Q_snprintf(mv_arc_why, sizeof(mv_arc_why), "wallup%d/z%.0f", k, pos[2] - from[2]);
					return false;
				}
				VectorCopy(upto, nx);
			} else if (tr.plane.normal[2] >= 0.7f && nvz < 0 && fabsf(tr.endpos[2] - to[2]) < 12) {
				VectorCopy(tr.endpos, nx);      // down on the landing's floor
				down = true;
			} else {
				Q_snprintf(mv_arc_why, sizeof(mv_arc_why), "hit%d/z%.0f/n%.1f%s", k, tr.endpos[2] - from[2], tr.plane.normal[2], tr.ent && tr.ent->client ? "/player" : "");
				return false;
			}
		}
		VectorCopy(nx, pos);
		vz = nvz;
	}
	float miss = sqrtf((pos[0] - to[0]) * (pos[0] - to[0]) + (pos[1] - to[1]) * (pos[1] - to[1]));
	if (!down || miss > 24) {
		Q_snprintf(mv_arc_why, sizeof(mv_arc_why), "miss%.0f", miss);
		return false;
	}
	VectorScale(d, vh, ent->velocity);
	ent->velocity[2] = dbl ? 270 : vz0;
	ent->groundentity = NULL;
	{
		int me = ent - g_edicts;
		if (me >= 1 && me <= MAX_CLIENTS) {
			VectorCopy(to, mv_bot[me].aim);
			mv_bot[me].kick_at = dbl ? (int)level.framenum + kick_frames : 0;
			mv_bot[me].kick_top = top;
		}
	}
	if (getenv("DN_POS"))   // ARC temporary
		gi.dprintf("ARC %d c%d from %.0f %.0f %.0f to %.0f %.0f %.0f clear %.0f T %.2f vh %.0f vz %.0f%s\n", (int)level.framenum, (int)(ent - g_edicts), from[0], from[1], from[2], to[0], to[1], to[2], clear, T, vh, vz0, dbl ? " double" : "");
	return true;
}

// the ledge a player's second jump comes off: the highest ground on the
// way, clear of both ends, over the takeoff
static qboolean mv_ledge(edict_t *ent, const vec3_t a, const vec3_t b, vec3_t ledge)
{
	float best = a[2] + 8;
	qboolean found = false;
	float len = sqrtf((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]));
	if (len < 64)
		return false;
	float hi = max(a[2], b[2]) + 140;
	for (int k = 1; k < 16; k++) {
		float f = k / 16.0f;
		if (f * len < 32 || (1 - f) * len < 32)
			continue;
		vec3_t top = { a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f, hi }, bot = { top[0], top[1], a[2] - 40 };
		trace_t tr = gi.trace(top, ent->mins, ent->maxs, bot, ent, MASK_PLAYERSOLID);
		if (tr.startsolid || tr.allsolid || tr.fraction >= 1 || tr.plane.normal[2] < 0.7f)
			continue;
		if (tr.endpos[2] > best) {
			best = tr.endpos[2];
			VectorCopy(tr.endpos, ledge);
			found = true;
		}
	}
	return found;
}

/*
 * A double jump of the players': the second jump comes off a ledge met
 * while still rising, a timing the bots' steering seldom hits (4-29% made
 * whatever was tried, 10 Dec 2026). Given bot_dj_launch, the takeoff is
 * given an arc instead: straight onto the landing over the higher end
 * (DJ_CLEAR, then higher), or failing that the player's own shape - onto
 * the ledge on the way, and from it (mv_bot.via) onto the landing.
 */
static qboolean mv_dj_launch(edict_t *ent, const bot_move_t *m)
{
	int me = ent - g_edicts;
	if (gi.cvar("bot_dj_launch", "1", 0)->value <= 0 || !ent->groundentity || (ent->client && ent->client->leg_damage))
		return false;     // (with leg damage a player cannot jump at all)
	// low ones last, for under a ceiling
	static const float clears[] = { DJ_CLEAR, 96, 140, 24, 12 };
	const char *how = NULL;
	for (int c = 0; c < 5 && !how; c++)
		if (mv_arc(ent, m->b, clears[c]))
			how = "arc";
	vec3_t ledge;
	if (!how && mv_ledge(ent, ent->s.origin, m->b, ledge) && (mv_arc(ent, ledge, 24) || mv_arc(ent, ledge, 64))) {
		mv_bot[me].via = true;
		how = "ledge";
	}
	if (!how && getenv("DN_POS") && mv_bot[me].tries >= 1)    // ARC temporary
		gi.dprintf("DJFAIL %d c%d move %d %s\n", (int)level.framenum, me, (int)(m - mv.moves), mv_arc_why);
	if (how && getenv("DN_POS"))    // MVEND temporary
		gi.dprintf("DJLAUNCH %d c%d move %d %s\n", (int)level.framenum, me, (int)(m - mv.moves), how);
	if (how)
		mv_bot[me].launched = true;
	return how != NULL;
}

static qboolean mv_jump(edict_t *ent, int me, const bot_move_t *m, bot_input_t *bi, usercmd_t *ucmd)
{
	vec3_t d = { m->b[0] - m->a[0], m->b[1] - m->a[1], 0 }, rel, wish;
	VectorNormalize(d);
	VectorSubtract(ent->s.origin, m->a, rel);
	float along = rel[0] * d[0] + rel[1] * d[1];
	float lat = fabsf(rel[0] * d[1] - rel[1] * d[0]);
	float v_along = ent->velocity[0] * d[0] + ent->velocity[1] * d[1];

	ucmd->upmove = 0;
	qboolean down_jump = m->b[2] < m->a[2] - 8;
	if (!ent->groundentity && mv_bot[me].phase != MV_FLIGHT && !(down_jump && along > 0)) {
		// in the air but not from our jump (came hopping, stepped off a
		// stair, was hit): down first, then the run at it - but not for
		// long: bots wedged on an edge or a ladder over the takeoff, never
		// down, pushed at it the whole 6 s, then took it up again
		if (++mv_bot[me].air > HZ) {
			mv_drop(me);
			ent->bot.state = BOT_MOVE_STATE_NAV;    // a fresh path, from where it is
			ent->bot.goal_node = INVALID;
			return false;
		}
		vec3_t to;
		VectorSubtract(m->a, ent->s.origin, to);
		to[2] = 0;
		if (VectorNormalize(to) < 1)
			VectorCopy(d, to);
		mv_view(bi, ucmd, RAD2DEG(atan2f(to[1], to[0])), 0);
		mv_keys(bi->viewangles[YAW], to, ucmd);
		return true;
	}
	if (ent->groundentity)
		mv_bot[me].air = 0;
	if (!ent->groundentity) {
		// in the air: strafe toward the landing, gaining speed
		if (mv_bot[me].phase == MV_APPROACH || mv_bot[me].phase == MV_BACKUP_RUN)
			mv_bot[me].phase = MV_FLIGHT;       // went off the edge: make what we can of it
		mv_view(bi, ucmd, RAD2DEG(atan2f(ent->velocity[1], ent->velocity[0])), 0);
		// coming down over the landing: the landing's speed already - at
		// the arc's 400-500 u/s the bots bounced off its edge, back up and
		// over the far side, never touching down (10 Dec 2026)
		if (ent->velocity[2] < 0 && mv_dist_xy(ent->s.origin, m->b) < 48 &&
			ent->s.origin[2] > m->b[2] - 4 && ent->s.origin[2] < m->b[2] + 32) {
			float sp = sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]);
			float cap = gi.cvar("bot_dj_landspeed", "160", 0)->value;
			if (cap > 0 && sp > cap) {
				ent->velocity[0] *= cap / sp;
				ent->velocity[1] *= cap / sp;
			}
			ucmd->forwardmove = ucmd->sidemove = 0;
			return true;
		}
		if (mv_bot[me].launched && mv_bot[me].kick_at && level.framenum >= mv_bot[me].kick_at) {
			// a double jump's second jump, as its check flew it
			float g = sv_gravity ? sv_gravity->value : 800;
			float vz = min(sqrtf(2 * g * max(mv_bot[me].kick_top - ent->s.origin[2], 0.0f)), ent->velocity[2] + 270);
			if (vz > ent->velocity[2])
				ent->velocity[2] = vz;
			mv_bot[me].kick_at = 0;
		}
		if (mv_bot[me].launched) {
			// a launched arc lands where it was aimed: no strafing on it
			// (the keys pushed it past the roof it was put on) - steered
			// there, as its check flew it
			ucmd->forwardmove = ucmd->sidemove = 0;
			float v[2];
			mv_steer(ent->s.origin, ent->velocity[2], mv_bot[me].aim, sv_gravity ? sv_gravity->value : 800, v);
			if (v[0] || v[1]) {
				ent->velocity[0] = v[0];
				ent->velocity[1] = v[1];
			}
			return true;
		}
		// high enough to make the landing: no faster than comes down on it.
		// Strafing at it all the way, the bots flew past the boxes they
		// jumped onto and off the far side (48 of 81 failed jumps; 9 short)
		if (gi.cvar("bot_jumpbrake", "1", 0)->value > 0) {
			float g = sv_gravity->value, vz = ent->velocity[2], hz = ent->s.origin[2] - (m->b[2] + 2);
			if (hz + (vz > 0 ? vz * vz / (2 * g) : 0) >= 0) {
				float T = (vz + sqrtf(max(vz * vz + 2 * g * hz, 0.0f))) / g;
				vec3_t to = { m->b[0] - ent->s.origin[0], m->b[1] - ent->s.origin[1], 0 };
				float sp = sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]);
				float need = VectorLength(to) / max(T, 0.05f);
				if (sp > need && DotProduct(to, ent->velocity) > 0) {
					ent->velocity[0] *= need / sp;
					ent->velocity[1] *= need / sp;
					ucmd->forwardmove = ucmd->sidemove = 0;
					return true;
				}
			}
		}
		mv_flight(ent, m->b, wish);
		mv_keys(bi->viewangles[YAW], wish, ucmd);
		return true;
	}
	if (mv_bot[me].phase == MV_FLIGHT && mv_bot[me].via) {
		// down on the ledge of a launched double jump: the second jump
		mv_bot[me].via = false;
		if (!ent->client->leg_damage && (mv_arc(ent, m->b, 24) || mv_arc(ent, m->b, DJ_CLEAR) || mv_arc(ent, m->b, 96))) {
			ucmd->upmove = 0;
			mv_view(bi, ucmd, mv_yaw_to(ent->s.origin, m->b), 0);
			return true;
		}
	}
	if (mv_bot[me].phase == MV_FLIGHT) {
		if (mv_bot[me].launched || (mv_dist_xy(ent->s.origin, m->b) < 96 && ent->s.origin[2] > m->b[2] - 8)) {
			// down from a launch (or any jump, on its landing): a player lands and stops on the roof;
			// at the launch's speed the bots ran on off the far side
			float sp = sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]);
			float cap = gi.cvar("bot_dj_landspeed", "160", 0)->value;
			if (cap > 0 && sp > cap) {
				ent->velocity[0] *= cap / sp;
				ent->velocity[1] *= cap / sp;
			}
		}
		mv_end(me);         // down again: done, made or not
		return false;
	}

	// wandered off it, or on another floor over or under the takeoff: let
	// it go, no failure of the jump's (they ran out the 6 s, 10 Dec 2026)
	if (mv_dist_xy(ent->s.origin, m->a) > MV_WANDER || fabsf(ent->s.origin[2] - m->a[2]) > MV_FLOOR_Z) {
		mv_drop(me);
		return false;
	}
	// near the takeoff, an arc clear from here: off from where it stands -
	// a double jump at once, a jump once the run-up has failed (a takeoff
	// up a ledge, say, the run-up never reached)
	if (mv_dist_xy(ent->s.origin, m->a) < MV_LAUNCH_NEAR && (m->z2 > 0 || mv_bot[me].tries >= 1) && mv_dj_launch(ent, m)) {
		ucmd->upmove = 0;
		mv_bot[me].phase = MV_FLIGHT;
		mv_view(bi, ucmd, mv_yaw_to(ent->s.origin, m->b), 0);
		// no keys on the launch: the air acceleration added a fifth to the
		// arc's speed (143 u/s aimed, 172 flown) and carried the bots past
		// the landing and off the far side of the boxes
		ucmd->forwardmove = ucmd->sidemove = 0;
		return true;
	}

	vec3_t target;
	if (mv_bot[me].phase == MV_BACKUP_RUN) {
		VectorMA(m->a, -MV_BACKUP, d, target);
		if (along < -MV_BACKUP + 24 && lat < MV_TAKEOFF_LAT) {
			mv_bot[me].phase = MV_APPROACH;
			VectorCopy(m->a, target);
		}
	} else if (along > -24) {
		qboolean launched = lat < MV_TAKEOFF_LAT && m->z2 > 0 && mv_dj_launch(ent, m);
		if (launched || (lat < MV_TAKEOFF_LAT && v_along >= m->speed * 0.92f)) {
			// on the line and fast enough: jump (a launched one is off already:
			// a jump pressed on top would add the game's 270 to the arc)
			ucmd->upmove = launched ? 0 : SPEED_RUN;
			mv_bot[me].phase = MV_FLIGHT;
			mv_view(bi, ucmd, mv_yaw_to(m->a, m->b), 0);
			if (launched)
				ucmd->forwardmove = ucmd->sidemove = 0;     // (as above)
			else
				mv_keys(bi->viewangles[YAW], d, ucmd);
			return true;
		}
		if (++mv_bot[me].tries > MV_TRIES) {
			mv_end(me);
			return false;
		}
		mv_bot[me].phase = MV_BACKUP_RUN;
		VectorMA(m->a, -MV_BACKUP, d, target);
	} else if (lat > MV_TAKEOFF_LAT && along > -MV_BACKUP) {
		VectorMA(m->a, -MV_BACKUP, d, target);      // line up behind it
	} else {
		VectorMA(m->a, 24, d, target);              // run through the takeoff
	}
	VectorSubtract(target, ent->s.origin, wish);
	wish[2] = 0;
	if (VectorNormalize(wish) < 1)
		VectorCopy(d, wish);
	mv_view(bi, ucmd, RAD2DEG(atan2f(wish[1], wish[0])), 0);
	mv_keys(bi->viewangles[YAW], wish, ucmd);
	return true;
}

// The facing that has the ladder just ahead, as the player movement
// wants it. A body is a box square to the world: pushed straight into the
// face that touches, it stays put and climbs; pushed at a slant it slides
// along it and off a pole. So the four square ways first.
static qboolean mv_find_facing(edict_t *ent, int me, const bot_move_t *m)
{
	float tries[8];
	int n = 0;

	for (int k = 0; k < 4; k++)
		tries[n++] = k * 90;
	tries[n++] = m->yaw;
	tries[n++] = mv_yaw_to(ent->s.origin, m->a);
	for (int k = 0; k < n; k++) {
		if (mv_on_ladder(ent, tries[k])) {
			mv_bot[me].yaw = tries[k];
			mv_bot[me].found = true;
			return true;
		}
	}
	return false;
}

static qboolean mv_ladder(edict_t *ent, int me, const bot_move_t *m, bot_input_t *bi, usercmd_t *ucmd)
{
	vec3_t wish, pole = { m->a[0], m->a[1], ent->s.origin[2] };
	float dist = mv_dist_xy(ent->s.origin, m->a);
	qboolean up = m->kind == BOT_MOVE_LADDER_UP;


	ucmd->upmove = 0;
	// still touching it the way we held on, or another way now
	qboolean on = mv_bot[me].found && mv_on_ladder(ent, mv_bot[me].yaw);
	// up at the top: the feet over the landing's floor - no grabbing the
	// ladder again from there, it only takes the bot back down it
	qboolean at_top = up && mv_bot[me].found && ent->s.origin[2] >= m->b[2] - 8;
	if (!on && dist < 40 && !at_top)
		on = mv_find_facing(ent, me, m);

	if (getenv("DN_LTOP") && up && ent->s.origin[2] > m->z2 - 80)    // LTOP temporary
		gi.dprintf("LTOP %d c%d move %d at %.0f %.0f %.0f z2 %.0f b %.0f %.0f %.0f on %d found %d yaw %.0f gnd %d vel %.0f %.0f %.0f\n", (int)level.framenum, me, mv_bot[me].move,
			ent->s.origin[0], ent->s.origin[1], ent->s.origin[2], m->z2, m->b[0], m->b[1], m->b[2], on, mv_bot[me].found, mv_bot[me].yaw, ent->groundentity != NULL, ent->velocity[0], ent->velocity[1], ent->velocity[2]);
	if (up) {
		// stood at the landing's height: there, whatever the ground test
		// says (the top of a pole carries a body without being ground)
		if (fabsf(ent->s.origin[2] - m->b[2]) < 8 && fabsf(ent->velocity[2]) < 1 && mv_dist_xy(ent->s.origin, m->b) < 48) {
			mv_end(me);
			return false;
		}
		if (ent->groundentity && ent->s.origin[2] > m->b[2] - 24) {
			mv_end(me);         // at the top
			return false;
		}
		if (mv_bot[me].found && (ent->s.origin[2] >= m->b[2] + 16 || (!on && ent->s.origin[2] >= m->z2 - 16))) {
			// over the top, or high enough on a ladder that runs on past the
			// floor (the feet clear its edge): off it and onto the landing,
			// steering to come down on it - in the air a frame gives 30 u/s
			// either way, on the ladder 25 u/s sideways at most
			mv_flight(ent, m->b, wish);
			float to_yaw = RAD2DEG(atan2f(m->b[1] - ent->s.origin[1], m->b[0] - ent->s.origin[0]));
			mv_view(bi, ucmd, to_yaw, 0);
			mv_keys(to_yaw, wish, ucmd);
			ucmd->upmove = 0;
			return true;
		}
		if (!on) {
			// to the pole, facing it; slow near it, not to slide past
			VectorSubtract(pole, ent->s.origin, wish);
			wish[2] = 0;
			VectorNormalize(wish);
			mv_view(bi, ucmd, RAD2DEG(atan2f(wish[1], wish[0])), 0);
			mv_keys(bi->viewangles[YAW], wish, ucmd);
			if (dist < 48) {
				ucmd->forwardmove *= 0.3f;
				ucmd->sidemove *= 0.3f;
			}
			return true;
		}
		// on it: look up and push into it - the player movement climbs a
		// ladder ahead with the view 15 up or more (holding jump instead
		// would jump off the ground first)
		mv_view(bi, ucmd, mv_bot[me].yaw, -30);
		ucmd->forwardmove = SPEED_RUN;
		ucmd->sidemove = 0;
		ucmd->upmove = 0;
		return true;
	}

	// down: off the edge at the ladder, facing it, then down it
	if (ent->groundentity && ent->s.origin[2] < m->a[2] + 24) {
		mv_end(me);             // at the bottom
		return false;
	}
	VectorSubtract(pole, ent->s.origin, wish);
	wish[2] = 0;
	VectorNormalize(wish);
	if (on) {
		// on it: look down and push into it to go down
		mv_view(bi, ucmd, mv_bot[me].yaw, 30);
		ucmd->forwardmove = SPEED_RUN;
		ucmd->sidemove = 0;
		return true;
	}
	float yaw = RAD2DEG(atan2f(wish[1], wish[0]));
	mv_view(bi, ucmd, yaw, 0);
	mv_keys(yaw, wish, ucmd);
	return true;
}

// the input for a move under way: true if it was made here
qboolean BOTLIB_MoveRun(edict_t *ent, bot_input_t *bi, usercmd_t *ucmd)
{
	int me = ent - g_edicts;

	if (me < 1 || me > MAX_CLIENTS || mv_bot[me].move < 0 || mv_bot[me].move >= mv.count)
		return false;
	const bot_move_t *m = &mv.moves[mv_bot[me].move];
	if (m->kind == BOT_MOVE_JUMP)
		return mv_jump(ent, me, m, bi, ucmd);
	return mv_ladder(ent, me, m, bi, ucmd);
}

// is a move under way (no side effects: the think asks it before the input)
// a double jump in flight, still rising: jump held (after a step's
// release) so the ledge's touch jumps again
qboolean BOTLIB_MoveIsJump(edict_t *ent)
{
	int me = ent - g_edicts;
	return me >= 1 && me <= MAX_CLIENTS && mv.count && mv_bot[me].move >= 0 && mv_bot[me].move < mv.count &&
		mv.moves[mv_bot[me].move].kind == BOT_MOVE_JUMP;
}

qboolean BOTLIB_MoveJumpHold(edict_t *ent)
{
	int me = ent - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || !mv.count || mv_bot[me].move < 0 || mv_bot[me].move >= mv.count)
		return false;
	const bot_move_t *m = &mv.moves[mv_bot[me].move];
	// held for the ledge on the way only: held as it comes down on the
	// landing, it hopped straight off again and bounced on past it (the
	// most of the double jumps missed, 10 Dec 2026); a launched one has
	// its arc and no ledge to meet
	return m->kind == BOT_MOVE_JUMP && m->z2 > 0 && mv_bot[me].phase == MV_FLIGHT && ent->velocity[2] > -50 &&
		!mv_bot[me].launched && ent->s.origin[2] < m->b[2] - 8;
}

qboolean BOTLIB_MoveBusy(edict_t *ent)
{
	int me = ent - g_edicts;
	return me >= 1 && me <= MAX_CLIENTS && mv.count > 0 && mv_bot[me].move >= 0 && mv_bot[me].move < mv.count;
}
