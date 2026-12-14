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
#define MV_RUN_MAX      290     // a run-up needing more than this hops to it (bot_realkeys)
#define MV_HOP_BACK     400     // ...from this far behind the takeoff
#define MV_HOP_TIME     0.675f  // a hop's time in the air on the flat: 2 x 270 / 800

#define MV_PLAN_MAX     224
typedef struct {
	short   fwd, side, up;
	short   yaw;            // ANGLE2SHORT
	byte    msec;
} mv_cmd_t;
/*
 * A jump's launch pad ("bot_pads", 1; bots/nav/<map>.pads, made by the
 * jump drill's mode 3 and tools/botmatch/an/pads.py): a spot to stand on
 * and the commands that made the jump from a stand there, run-up and
 * all. The bot walks to it, stops, steps the commands through the
 * player movement from where it really stands, and if that comes down
 * on the landing they are its plan - no search (in the drill 80% of the
 * searches that found nothing had run out of their budget, at jumps a
 * plan is found for at other times; a plan flown is made 99%).
 */
#define MV_TRACK_N  32
typedef struct {
	int     n;
	int     jk1;        // its last takeoff's point + 1, where the caller knows it (0: found by the heights)
	int     maxsteps;   // a plan no longer than this from the takeoff on (0: any) - his own time and a quarter
	float   p[MV_TRACK_N][3];
	float   v[MV_TRACK_N][2];   // his view there: yaw, pitch (hasv)
	qboolean hasv;
} mv_track_t;

typedef struct mv_pad_s {
	vec3_t      o;
	int         box, n;
	mv_cmd_t    *c;
} mv_pad_t;

static struct {
	char        map[MAX_QPATH];
	int         numnodes;       // the nav they were made for
	qboolean    loaded;
	bot_move_t  *moves;
	int         count, cap;
	int         head[MV_HASH];
	int         *next;
	int         *made, *failed;         // per move, this map
	mv_track_t  *tracks;                // per move: a player's track through it (n 0: none)
	struct mv_pad_s *pads;              // per move: its launch pad (n 0: none)
	signed char *hint_strat;            // per move: the way of steering that found its plan last, + 1 (0: none yet)
	float       *hint_along;            // ...and its takeoff along the line
	float       *diff;                  // how hard, as the share of the map's moves easier (mv_rate)
} mv;

typedef enum { MV_IDLE, MV_APPROACH, MV_BACKUP_RUN, MV_FLIGHT, MV_CLIMB, MV_DESCEND } mv_phase_t;

static struct {
	int         move;           // index, -1 none
	mv_phase_t  phase;
	int         started;        // level.framenum
	int         tries;
	float       yaw;            // ladder: the facing that touches it, once found
	qboolean    reach;          // ladder: it starts over the head, jump to catch it
	qboolean    found;
	qboolean    via;            // a launched double jump: on the ledge, launch on
	qboolean    launched;
	int         air;            // frames in the air before its own jump
	vec3_t      aim;            // a launched arc's landing, steered to in the air
	int         kick_at;        // a launched double jump: the frame of its second jump
	float       kick_top;       // and the height it makes for
	qboolean    hop;            // in the air on a hop of its run-up
	qboolean    final;          // ...the one that lands on the takeoff: jump again as it lands
	int         stall;          // frames a backing-up has stood still
	qboolean    here_tried;     // a plan from where it stood was searched for (bot_planhere)
	int         track_tries, track_at, track_t0, track_state;   // the players' track: plans tried, when, since when; 2 done with
	int         pad_state;      // the jump's launch pad: 0 on the way to it, 2 done with
	int         pad_t0;
	int         boxleg;         // a box climb by the players' floor takeoff: 0 to behind it, 1 running at it, 2 done with
	int         cidx;           // the point of the players' curve in it runs at next (-1: not on it yet, 5: past it)
	qboolean    kicked;         // its second jump made (its upward speed rose in the air)
	qboolean    was_air;
	float       last_vz;
} mv_bot[MAX_CLIENTS + 1];

static struct {
	mv_cmd_t    c[MV_PLAN_MAX];
	short       o[MV_PLAN_MAX][3];  // the origin each command leaves, as the movement keeps it
	int         n, idx;
	qboolean    on, tried;
	qboolean    stage1;     // the plan only puts it up on the box: the jump planned from there
	qboolean    off_noted;
	float       look;       // the view wanted over the plan, turned at a mouse's rate (the view shown is its eighth)
	qboolean    free;       // no learned jump's: a caller's track (the view is the caller's)
} mv_plan[MAX_CLIENTS + 1];

/*
 * The line a jump is run at along ("bot_runup", 1): the players' own, from
 * where most of them were 0.6 s before the takeoff - a median 37 degrees
 * off the line from the takeoff to the landing (over 30 for 59% of the
 * jumps, over 60 for 29%), which is where the run-up was backed up to
 * and planned from - or that line, for a jump with no run-up of theirs.
 */
static float mv_dist_xy(const vec3_t a, const vec3_t b);
static void mv_line(const bot_move_t *m, vec3_t d)
{
	d[0] = m->b[0] - m->a[0];
	d[1] = m->b[1] - m->a[1];
	d[2] = 0;
	float mode = gi.cvar("bot_runup", "0", 0)->value;
	// (3: his curve in, but the takeoff's line the landing's as it was - with
	// the takeoff along the curve's last piece the jumps that have a curve
	// were made 53% single and 68% double against 84 and 84)
	if (m->run_n > 0 && mode > 0 && mode < 3) {
		d[0] = m->a[0] - m->run[0];
		d[1] = m->a[1] - m->run[1];
		// 2: his curve in, and the takeoff along its last piece
		if (mode >= 2 && m->curve_n == 5) {
			int k = mv_dist_xy(m->curve[4], m->a) >= 24 ? 4 : 3;
			if (mv_dist_xy(m->curve[k], m->a) >= 24) {
				d[0] = m->a[0] - m->curve[k][0];
				d[1] = m->a[1] - m->curve[k][1];
			}
		}
	}
	VectorNormalize(d);
}

// a jump the bot runs at faster than it can run: hopped to, as players do
static qboolean mv_hops(edict_t *ent, const bot_move_t *m)
{
	return BOTLIB_RealKeys(ent) && m->speed * 0.92f > MV_RUN_MAX;
}

static unsigned mv_hash(int from, int to)
{
	return ((unsigned)from * 7919u + (unsigned)to) % MV_HASH;
}

static void mv_pads_free(void)
{
	for (int i = 0; mv.pads && i < mv.count; i++)
		free(mv.pads[i].c);
	free(mv.pads);
	mv.pads = NULL;
}

static void mv_index(void)
{
	free(mv.next);
	free(mv.made);
	free(mv.failed);
	mv.next = malloc(sizeof(int) * (mv.cap ? mv.cap : 1));
	mv.made = calloc(mv.cap ? mv.cap : 1, sizeof(int));
	mv.failed = calloc(mv.cap ? mv.cap : 1, sizeof(int));
	free(mv.hint_strat);
	free(mv.hint_along);
	mv.hint_strat = calloc(mv.cap ? mv.cap : 1, 1);
	mv.hint_along = calloc(mv.cap ? mv.cap : 1, sizeof(float));
	for (int i = 0; i < MV_HASH; i++)
		mv.head[i] = -1;
	for (int i = 0; i < mv.count; i++) {
		unsigned h = mv_hash(mv.moves[i].from, mv.moves[i].to);
		mv.next[i] = mv.head[h];
		mv.head[h] = i;
	}
}

// The players' most used climbing jump (more than 56 up, at least
// mincount of them) taking off within r of at and about at its height:
// its landing node, -1 none
// hard: 0 the most used, 1 the hardest (by its rating) a bot of the
// cap's skill takes
int BOTLIB_MoveClimbNear(const vec3_t at, float r, int mincount, vec3_t land, float hard, float cap)
{
	int best = -1;
	float bs = -1e9f;
	for (int i = 0; i < mv.count; i++) {
		const bot_move_t *m = &mv.moves[i];
		if (m->kind != BOT_MOVE_JUMP || m->count < mincount || m->b[2] - m->a[2] <= 56 || fabsf(m->a[2] - at[2]) > 48)
			continue;
		if (Distance(m->a, at) > r || (mv.diff && mv.diff[i] > cap))
			continue;
		float sc = (1 - hard) * logf(1 + m->count) + hard * 10 * (mv.diff ? mv.diff[i] : 0);
		if (sc <= bs)
			continue;
		bs = sc;
		best = i;
	}
	if (best < 0)
		return -1;
	VectorCopy(mv.moves[best].b, land);
	return mv.moves[best].to;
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
	free(mv.hint_strat);
	free(mv.hint_along);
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
	fprintf(f, "// kind from to players  ax ay az  bx by bz  speed yaw z2  kx ky kz kfrac (second press; 1 jump, 2 ladder up, 3 ladder down)\n");
	fprintf(f, "nodes %d\n", numnodes);
	for (int i = 0; i < mv.count; i++) {
		const bot_move_t *m = &mv.moves[i];
		fprintf(f, "%d %d %d %d  %.1f %.1f %.1f  %.1f %.1f %.1f  %.0f %.1f %.1f  %.1f %.1f %.1f %.2f", m->kind, m->from, m->to, m->count,
			m->a[0], m->a[1], m->a[2], m->b[0], m->b[1], m->b[2], m->speed, m->yaw, m->z2,
			m->kick[0], m->kick[1], m->kick[2], m->kick_frac);
		// the players' run-up (tools/botmatch/an/runup.py adds them)
		if (m->run_n > 0)
			fprintf(f, "  %.1f %.1f %.1f %d %.0f", m->run[0], m->run[1], m->run[2], m->run_n, m->run_speed);
		for (int k = 0; m->run_n > 0 && k < m->curve_n; k++)
			fprintf(f, "%s%.1f %.1f %.1f", k ? " " : "  ", m->curve[k][0], m->curve[k][1], m->curve[k][2]);
		// (the floor takeoff, an/pretake.py, is the 38th field on: not written back here)
		fprintf(f, "\n");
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
	static cvar_t *bias, *fallsafe;
	if (!fallsafe)
		fallsafe = gi.cvar("bot_fallsafe", "1", 0);
	// a drop that hurts (188 units of free fall and more): the long way
	// round first, as players go - a link of the players' own is no sign
	// they took it often, nor unhurt
	if (fallsafe->value > 0 && ent && ent->is_bot && from >= 0 && to >= 0 && from < numnodes && to < numnodes &&
		nodes[from].origin[2] - nodes[to].origin[2] > 180)
		return 8;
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

static void mv_stats_load(void);
static void mv_pads_load(void);
static void mv_tracks_load(void);
static void drill_note(int me, int i, qboolean made, int age);
static void dpad_note(int me, int i, qboolean made);
qboolean BOTLIB_DrillPads(void);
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
	free(mv.hint_strat);
	free(mv.hint_along);
	mv_pads_free();
	free(mv.tracks);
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
			int got = sscanf(line, "%d %d %d %d %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %d %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %d %f", &m.kind, &m.from, &m.to, &m.count,
				&m.a[0], &m.a[1], &m.a[2], &m.b[0], &m.b[1], &m.b[2], &m.speed, &m.yaw, &m.z2,
				&m.kick[0], &m.kick[1], &m.kick[2], &m.kick_frac, &m.run[0], &m.run[1], &m.run[2], &m.run_n, &m.run_speed,
				&m.curve[0][0], &m.curve[0][1], &m.curve[0][2], &m.curve[1][0], &m.curve[1][1], &m.curve[1][2], &m.curve[2][0], &m.curve[2][1], &m.curve[2][2],
				&m.curve[3][0], &m.curve[3][1], &m.curve[3][2], &m.curve[4][0], &m.curve[4][1], &m.curve[4][2],
				&m.pre[0], &m.pre[1], &m.pre[2], &m.pre_n, &m.pre_speed);
			if (got < 13)
				continue;
			if (got < 22)
				m.run_n = 0;
			m.curve_n = got >= 37 && m.run_n > 0 && (m.curve[4][0] || m.curve[4][1]) ? 5 : 0;
			if (got < 42)
				m.pre_n = 0;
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
	mv_stats_load();
	mv_pads_load();
	mv_tracks_load();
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
// (from the view the bot really has: the bot library's look, run before,
// leaves its own turn in bi - near a ladder node it set one each frame,
// and the move's turn from there came up 20-70 degrees short of the
// ladder every frame: 93 of 180 climbs stood at its foot for 8 s)
static float mv_look(edict_t *ent, const bot_move_t *m, float was, float *pitch);
static void mv_view_ent(edict_t *ent, bot_input_t *bi, usercmd_t *ucmd, float yaw, float pitch)
{
	if (ent && ent->client && gi.cvar("bot_moveview", "1", 0)->value > 0) {
		bi->viewangles[YAW] = ent->client->v_angle[YAW];
		bi->viewangles[PITCH] = ent->client->v_angle[PITCH];
	}
	if (ent && ent->client && BOTLIB_HandOn()) {
		// the hand turns it
		float y, p;
		BOTLIB_HandTurn(ent, yaw, pitch, false, &y, &p);
		bi->viewangles[YAW] = y;
		bi->viewangles[PITCH] = p;
		ucmd->angles[YAW] = ANGLE2SHORT(y);
		ucmd->angles[PITCH] = ANGLE2SHORT(p);
		return;
	}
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

// a ladder ahead from dz higher up: one that starts over the head, which
// the players jump to catch (most of the grabs on gangsta are 40-130 up
// from the floor; the bots stood under them till the move timed out, 49
// of 61 climbs failed)
static qboolean mv_on_ladder_at(edict_t *ent, float yaw, float dz)
{
	vec3_t fwd = { cosf(DEG2RAD(yaw)), sinf(DEG2RAD(yaw)), 0 }, from, spot;
	VectorCopy(ent->s.origin, from);
	from[2] += dz;
	trace_t up = gi.trace(ent->s.origin, ent->mins, ent->maxs, from, ent, MASK_PLAYERSOLID);
	if (up.fraction < 1)
		return false;   // a ceiling in the way
	VectorMA(from, 3, fwd, spot);
	trace_t tr = gi.trace(from, ent->mins, ent->maxs, spot, ent, MASK_PLAYERSOLID);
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

/*
 * The jumps' record kept over map loads ("bot_movestats", 1), in
 * bots/nav/<map>.movestats: from, to, made, failed. A jump failed three
 * times and over twice as often as made is off the map's paths - but
 * that was forgotten with every load, and each game failed the same
 * ones again: 79 of 429 double jumps tried in 14 games were never made,
 * 243 of the 480 failed tries. Read with the moves, written when a jump
 * is unlinked and every 20 jumps ended.
 */
static int mv_stats_dirty;

static void mv_stats_path(char *out, size_t size)
{
	cvar_t *game = gi.cvar("game", "action", 0), *botdir = gi.cvar("botdir", "bots", 0);
	Q_snprintf(out, size, "./%s/%s/nav/%s.movestats", game->string[0] ? game->string : "action", botdir->string, level.mapname);
}

static void mv_stats_save(void)
{
	char path[MAX_OSPATH];
	FILE *f;

	mv_stats_dirty = 0;
	if (gi.cvar("bot_movestats", "1", 0)->value <= 0 || !mv.count)
		return;
	mv_stats_path(path, sizeof(path));
	if (!(f = fopen(path, "w")))
		return;
	fprintf(f, "// %s: the bots' record on the players' jumps - from to made failed\nnodes %d\n", level.mapname, numnodes);
	for (int i = 0; i < mv.count; i++)
		if (mv.made[i] + mv.failed[i] > 0)
			fprintf(f, "%d %d %d %d\n", mv.moves[i].from, mv.moves[i].to, mv.made[i], mv.failed[i]);
	fclose(f);
}

static void mv_unlink(int from, int to);
static int mv_find(int from, int to);

static void mv_stats_load(void)
{
	char path[MAX_OSPATH], line[128];
	FILE *f;
	int file_nodes = -1, dead = 0, n = 0;

	if (gi.cvar("bot_movestats", "1", 0)->value <= 0 || !mv.count)
		return;
	mv_stats_path(path, sizeof(path));
	if (!(f = fopen(path, "r")))
		return;
	while (fgets(line, sizeof(line), f)) {
		int from, to, made, failed;
		if (sscanf(line, "nodes %d", &file_nodes) == 1)
			continue;
		if (file_nodes != numnodes || sscanf(line, "%d %d %d %d", &from, &to, &made, &failed) != 4)
			continue;
		if (from < 0 || to < 0 || from >= numnodes || to >= numnodes)
			continue;
		int i = mv_find(from, to);
		if (i < 0)
			continue;
		// (an old record weighs less: a jump may come good with the code)
		while (made + failed > 40) {
			made /= 2;
			failed /= 2;
		}
		mv.made[i] = made;
		mv.failed[i] = failed;
		n++;
		if (failed >= 3 && failed > 2 * made) {
			mv_unlink(from, to);
			dead++;
		}
	}
	fclose(f);
	gi.dprintf("%s: the record of %d jumps for %s, %d off the paths\n", __func__, n, level.mapname, dead);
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
			// (a ladder: up or down it is made - the node after it can be a
			// run further on, and three "failed" take it off the paths)
			qboolean made = Distance(e->s.origin, nodes[m->to].origin) < (m->kind == BOT_MOVE_JUMP ? 96 : 200) && fabsf(e->s.origin[2] - nodes[m->to].origin[2]) < 40;
			if (getenv("DN_POS"))    // MVEND temporary
				gi.dprintf("MVEND %d c%d move %d kind %d z2 %.0f made %d dz %.0f phase %d tries %d at %.0f %.0f %.0f to %.0f %.0f %.0f b %.0f %.0f %.0f a %.0f %.0f %.0f age %d\n", (int)level.framenum, me, i, m->kind, m->z2, made,
					nodes[m->to].origin[2] - nodes[m->from].origin[2], mv_bot[me].phase, mv_bot[me].tries,
					e->s.origin[0], e->s.origin[1], e->s.origin[2], nodes[m->to].origin[0], nodes[m->to].origin[1], nodes[m->to].origin[2],
					m->b[0], m->b[1], m->b[2], m->a[0], m->a[1], m->a[2], (int)level.framenum - mv_bot[me].started);
			if (BOTLIB_DrillPads()) {
				dpad_note(me, i, made);
				mv_bot[me].move = -1;
				mv_bot[me].phase = MV_IDLE;
				return;
			}
			if (BOTLIB_DrillOn()) {
				drill_note(me, i, made, (int)level.framenum - mv_bot[me].started);
				mv_bot[me].move = -1;
				mv_bot[me].phase = MV_IDLE;
				return;
			}
			if (made) {
				mv.made[i]++;
				if (mv.diff && mv.diff[i] >= gi.cvar("bot_hardchain_diff", "0.8", 0)->value)
					BOTLIB_NoteHardJump(e);
			}
			else {
				mv.failed[i]++;
				// a fresh path, not straight back at it
				e->bot.state = BOT_MOVE_STATE_NAV;
				e->bot.goal_node = INVALID;
				// one the bots keep failing: off the map's paths till the next load
				if (mv.failed[i] >= 3 && mv.failed[i] > 2 * mv.made[i]) {
					mv_unlink(m->from, m->to);
					mv_stats_dirty = 20;
				}
			}
			if (++mv_stats_dirty >= 20)
				mv_stats_save();
		}
	}
	mv_bot[me].move = -1;
	mv_bot[me].phase = MV_IDLE;
}

static qboolean mv_plan_make(edict_t *ent, int me, const bot_move_t *m, const vec3_t d, int box);

/*
 * A learned jump started by place, from a run-up the bot is already on:
 * the move whose takeoff and landing are these (a piece of the players'
 * at its climb - his second jump, up off a box or the ledge's edge while
 * still rising, is not made by his keys replayed a body off his line: 55
 * of 98 failed climbs flew into the ledge's face a median 32 units under
 * him), planned from where the bot stands and at the speed it has. No
 * path to the takeoff's node, no approach, no backing up: a plan found
 * is the move, in flight; none found, false, and nothing is changed.
 * *tried: a search was run (each is the whole budget when it fails).
 */
qboolean BOTLIB_MoveStartAt(edict_t *ent, const vec3_t takeoff, const vec3_t land, qboolean *tried)
{
	int me = ent - g_edicts, best = -1;
	float bd = 1e9f;

	*tried = false;
	if (me < 1 || me > MAX_CLIENTS || !mv.count || mv_bot[me].move >= 0 || mv_plan[me].on || !ent->groundentity ||
		ent->client->leg_damage || ent->client->ps.pmove.pm_type != PM_NORMAL || lights_camera_action || !BOTLIB_RealKeys(ent))
		return false;
	for (int i = 0; i < mv.count; i++) {
		const bot_move_t *m = &mv.moves[i];
		if (m->kind != BOT_MOVE_JUMP || fabsf(m->b[2] - land[2]) > 40 || mv_dist_xy(m->b, land) > 96 || mv_dist_xy(m->a, takeoff) > 96 ||
			fabsf(m->a[2] - takeoff[2]) > 64 || mv_find(m->from, m->to) != i || (mv.diff && mv.diff[i] > BOTLIB_PathSkillCap(ent)))
			continue;
		float d = mv_dist_xy(m->a, takeoff) + mv_dist_xy(m->b, land);
		if (d < bd) {
			bd = d;
			best = i;
		}
	}
	if (best < 0)
		return false;
	const bot_move_t *m = &mv.moves[best];
	vec3_t d = { m->b[0] - m->a[0], m->b[1] - m->a[1], 0 }, rel;
	VectorNormalize(d);
	VectorSubtract(ent->s.origin, m->a, rel);
	float along = rel[0] * d[0] + rel[1] * d[1], lat = fabsf(rel[0] * d[1] - rel[1] * d[0]);
	float v_along = ent->velocity[0] * d[0] + ent->velocity[1] * d[1];
	int box;
	if (m->a[2] - ent->s.origin[2] > 24) {
		// the takeoff up on a box: the two jumps planned as one
		if (mv_dist_xy(ent->s.origin, m->a) < 40 || mv_dist_xy(ent->s.origin, m->a) > 260)
			return false;
		box = 1;
	} else {
		if (fabsf(m->a[2] - ent->s.origin[2]) > 24 || lat >= MV_TAKEOFF_LAT || v_along < 150 || along > 24 || along <= -(v_along / HZ) - 60)
			return false;
		box = 0;
	}
	*tried = true;
	qboolean found = mv_plan_make(ent, me, m, d, box);
	// (not the plan that only puts it up on the box, the jump planned again
	// from there: 0 of 8 so begun were made)
	if (getenv("DN_POS"))   // STARTAT temporary
		gi.dprintf("STARTAT %d c%d move %d box %d found %d along %.0f lat %.0f v %.0f\n", (int)level.framenum, me, best, box, found, along, lat, v_along);
	if (!found)
		return false;
	mv_bot[me].move = best;
	mv_bot[me].phase = MV_FLIGHT;
	mv_bot[me].started = level.framenum;
	mv_bot[me].tries = 0;
	mv_bot[me].via = mv_bot[me].launched = false;
	mv_bot[me].kick_at = 0;
	mv_bot[me].air = 0;
	mv_bot[me].hop = mv_bot[me].final = false;
	mv_bot[me].stall = 0;
	mv_plan[me].tried = true;
	mv_plan[me].stage1 = box == 2;
	mv_bot[me].kicked = mv_bot[me].was_air = false;
	mv_bot[me].found = mv_bot[me].reach = false;
	return true;
}

/*
 * The jump the path comes to next, planned from where the bot is
 * ("bot_planhere", 1) while it runs at the takeoff's node from any side:
 * a move began only at that node, the bot all but stood there, and the
 * jump was 120 units back, round and a run at it. A plan found is the
 * move, in flight, and the path is put on the jump's link; none found,
 * nothing is changed, and that move is not searched for again for 3 s
 * (a search that fails costs its whole budget).
 */
static struct { int move, frame; } mv_here_at[MAX_CLIENTS + 1];

static qboolean mv_here(edict_t *ent, int me, int j)
{
	const bot_move_t *m = &mv.moves[j];
	if (m->kind != BOT_MOVE_JUMP || !ent->groundentity || ent->client->leg_damage || !BOTLIB_RealKeys(ent) || mv_plan[me].on ||
		ent->client->ps.pmove.pm_type != PM_NORMAL || lights_camera_action || gi.cvar("bot_jumpplan", "1", 0)->value <= 0 ||
		fabsf(m->a[2] - ent->s.origin[2]) > 24 || (mv.diff && mv.diff[j] > BOTLIB_PathSkillCap(ent)))
		return false;
	if ((mv_here_at[me].move == j && level.framenum - mv_here_at[me].frame < 3 * HZ) || level.framenum - mv_here_at[me].frame < 3)
		return false;
	vec3_t d = { m->b[0] - m->a[0], m->b[1] - m->a[1], 0 }, d1 = { m->a[0] - ent->s.origin[0], m->a[1] - ent->s.origin[1], 0 };
	VectorNormalize(d);
	float dist = VectorNormalize(d1), v1 = ent->velocity[0] * d1[0] + ent->velocity[1] * d1[1];
	if (getenv("DN_POS") && dist <= 260) {  // HERECAND temporary
		static int cand_at[MAX_CLIENTS + 1], cand_mv[MAX_CLIENTS + 1];
		if (cand_mv[me] != j || level.framenum - cand_at[me] > 30 || dist < 60) {
			gi.dprintf("HERECAND %d c%d move %d dist %.0f v %.0f cos %.2f speed %.0f first %d\n", (int)level.framenum, me, j, dist, v1, d1[0] * d[0] + d1[1] * d[1],
				sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]), cand_mv[me] != j || level.framenum - cand_at[me] > 30);
			cand_mv[me] = j;
			cand_at[me] = level.framenum;
		}
	}
	// running at it, and not across the players' line by more than 70 degrees
	// (2: from a stand too, and from anywhere behind the takeoff - the jump
	// is the path's next link a median 46 units from it and the bot slow:
	// of 297 so met, 25 were being run at)
	qboolean wide = gi.cvar("bot_planhere", "1", 0)->value >= 2;
	if (dist < 40 || dist > gi.cvar("bot_planhere_far", "200", 0)->value || v1 < (wide ? -50 : 150) || d1[0] * d[0] + d1[1] * d[1] < (wide ? 0 : 0.34f))
		return false;
	mv_here_at[me].move = j;
	mv_here_at[me].frame = level.framenum;
	qboolean found = mv_plan_make(ent, me, m, d, 3);
	if (getenv("DN_POS"))   // PLANHERE temporary
		gi.dprintf("PLANHERE %d c%d move %d found %d dist %.0f v %.0f cos %.2f z2 %.0f\n", (int)level.framenum, me, j, found, dist, v1, d1[0] * d[0] + d1[1] * d[1], m->z2);
	if (!found)
		return false;
	mv_bot[me].move = j;
	mv_bot[me].phase = MV_FLIGHT;
	mv_bot[me].started = level.framenum;
	mv_bot[me].tries = 0;
	mv_bot[me].via = mv_bot[me].launched = false;
	mv_bot[me].kick_at = 0;
	mv_bot[me].air = 0;
	mv_bot[me].hop = mv_bot[me].final = false;
	mv_bot[me].stall = 0;
	mv_bot[me].kicked = mv_bot[me].was_air = false;
	mv_bot[me].here_tried = true;
	mv_bot[me].found = false;
	mv_bot[me].reach = false;
	ent->bot.current_node = m->from;
	ent->bot.next_node = m->to;
	return true;
}

// a move under way, or one starting: the bot's next link is one
qboolean BOTLIB_MoveActive(edict_t *ent)
{
	int me = ent - g_edicts;

	if (me < 1 || me > MAX_CLIENTS || numnodes <= 0)
		return false;
	if (ent->health <= 0 || ent->solid == SOLID_NOT) {
		// dead, or watching: no move, and none counted as failed (a dead
		// bot drifting by a ladder failed it three times over, and three
		// takes a ladder off the map's paths)
		mv_bot[me].move = -1;
		mv_bot[me].phase = MV_IDLE;
		return false;
	}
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
	if (BOTLIB_DrillPads())
		return false;       // the pad finder's jumps only
	int i = mv_find(ent->bot.current_node, ent->bot.next_node);
	/*
	 * The jump after the next node, seen coming ("bot_jumpahead", 0: off, see below). A
	 * move began with the bot at its takeoff - the path's node - come
	 * from any side and all but stood: 300 run-ups in 600 s of two games
	 * failed in the move's first frame (36% off the line, 63% on it at a
	 * median -11 u/s along it), each one 120 units back, round and at it
	 * again. The moves were a quarter of the bots' time (a made double
	 * jump 2 s, a failed one 3.3), half of it under 250 u/s, and over
	 * half of all their frames with the view at a wall. A player comes
	 * to a jump already running at it. So with the takeoff within 320
	 * and the way to the run-up's start and from there to the takeoff
	 * clear, the move begins here, at the run-up's start - not by way of
	 * the takeoff.
	 * Off: 3 x 480 s each way it began 666 moves so and changed nothing
	 * that it was for - the moves 31% of the time against 28, a made
	 * double jump 2.0 s against 1.9, 350 u/s and over 13.1% of frames
	 * against 12.9 - with a quarter more jumps tried (double jumps made
	 * 63% against 65) and more plan searches.
	 */
	qboolean ahead = false;
	if (gi.cvar("bot_planhere", "1", 0)->value > 0 && ent->groundentity) {
		int j = i;
		for (int k = 0; j < 0 && k + 1 < ent->bot.node_list_count && k + 1 < MAX_NODELIST; k++)
			if (ent->bot.node_list[k] == ent->bot.next_node)
				j = mv_find(ent->bot.node_list[k], ent->bot.node_list[k + 1]);
		if (j >= 0 && mv_here(ent, me, j))
			return true;
	}
	if (i < 0 && gi.cvar("bot_jumpahead", "0", 0)->value > 0 && ent->groundentity) {
		for (int k = 0; k + 1 < ent->bot.node_list_count && k + 1 < MAX_NODELIST; k++) {
			if (ent->bot.node_list[k] != ent->bot.next_node)
				continue;
			int j = mv_find(ent->bot.node_list[k], ent->bot.node_list[k + 1]);
			if (j >= 0 && mv.moves[j].kind == BOT_MOVE_JUMP && mv_dist_xy(ent->s.origin, mv.moves[j].a) < 320 &&
				fabsf(ent->s.origin[2] - mv.moves[j].a[2]) < 20) {
				const bot_move_t *mj = &mv.moves[j];
				vec3_t d = { mj->b[0] - mj->a[0], mj->b[1] - mj->a[1], 0 }, start, a = { mj->a[0], mj->a[1], ent->s.origin[2] };
				VectorNormalize(d);
				VectorMA(a, -MV_BACKUP, d, start);
				if (gi.trace(ent->s.origin, ent->mins, ent->maxs, start, ent, MASK_PLAYERSOLID).fraction == 1 &&
					gi.trace(start, ent->mins, ent->maxs, a, ent, MASK_PLAYERSOLID).fraction == 1) {
					i = j;
					ahead = true;
				}
			}
			break;
		}
	}
	if (i < 0)
		return false;
	// a jump's run-up is the bot's own until near: it may come hopping
	const bot_move_t *m = &mv.moves[i];
	if (m->kind == BOT_MOVE_JUMP && !ahead && mv_dist_xy(ent->s.origin, m->a) > (mv_hops(ent, m) ? MV_HOP_BACK + 80 : 160))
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
	if (ahead) {
		// behind the takeoff on its line already: at it; else to the run-up's start
		vec3_t d = { m->b[0] - m->a[0], m->b[1] - m->a[1], 0 };
		VectorNormalize(d);
		float along = (ent->s.origin[0] - m->a[0]) * d[0] + (ent->s.origin[1] - m->a[1]) * d[1];
		float lat = fabsf((ent->s.origin[0] - m->a[0]) * d[1] - (ent->s.origin[1] - m->a[1]) * d[0]);
		if (along > -MV_BACKUP + 24 || lat > MV_TAKEOFF_LAT)
			mv_bot[me].phase = MV_BACKUP_RUN;
		if (getenv("DN_POS"))   // AHEAD temporary
			gi.dprintf("AHEAD %d c%d move %d along %.0f lat %.0f phase %d\n", (int)level.framenum, me, i, along, lat, mv_bot[me].phase);
	}
	mv_bot[me].started = level.framenum;
	mv_bot[me].tries = 0;
	mv_bot[me].via = false;
	mv_bot[me].launched = false;
	mv_bot[me].kick_at = 0;
	mv_bot[me].air = 0;
	mv_bot[me].hop = mv_bot[me].final = false;
	mv_bot[me].stall = 0;
	mv_plan[me].on = mv_plan[me].tried = mv_plan[me].stage1 = false;
	mv_bot[me].kicked = mv_bot[me].was_air = false;
	mv_bot[me].here_tried = false;
	mv_bot[me].cidx = -1;
	mv_bot[me].boxleg = 0;
	mv_bot[me].pad_state = 0;
	mv_bot[me].pad_t0 = 0;
	mv_bot[me].track_tries = mv_bot[me].track_at = mv_bot[me].track_t0 = mv_bot[me].track_state = 0;

	mv_bot[me].found = false;
	mv_bot[me].reach = false;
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
	if (gi.cvar("bot_dj_launch", "1", 0)->value <= 0 || !ent->groundentity || (ent->client && ent->client->leg_damage) || BOTLIB_RealKeys(ent))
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

/*
 * A jump planned with the game's own player movement and played back
 * command by command, as a player's hands do it (bot_jumpplan). From the
 * bot's state at the frame's start, the run-up's steps are stepped ahead;
 * off each step within reach of the players' takeoff, the jump is flown
 * by a few ways of steering - the key let go after the takeoff and down
 * again at once, so the step that touches ground or a lip's top jumps
 * again (270 on what rise is left: the double jump, 11 Dec 2026 command
 * log) - until one comes down on the landing. Its commands are then the
 * bot's, step for step, and the same movement makes the same jump; one
 * that comes out off the plan (pushed, blocked) is let go.
 */

extern edict_t *pm_passent;
trace_t q_gameabi PM_trace(const vec3_t start, const vec3_t mins, const vec3_t maxs, const vec3_t end);

static int mv_plan_steps(void)
{
	cvar_t *subs = gi.cvar("bot_substeps", "8", 0);
	return Q_clip((int)subs->value, 1, 25);
}

// the msec of step i from the frame's start: the frame's 100 shared out
// as the bots' think loop shares it
static int mv_plan_msec(int i)
{
	int steps = mv_plan_steps(), st = i % steps, frame = 1000 / HZ;
	return frame / steps + (st < frame % steps ? 1 : 0);
}

static void mv_plan_cmd(pmove_t *pm, const mv_cmd_t *c)
{
	pm->cmd.msec = c->msec;
	pm->cmd.angles[YAW] = c->yaw - pm->s.delta_angles[YAW];
	pm->cmd.angles[PITCH] = -pm->s.delta_angles[PITCH];
	pm->cmd.angles[ROLL] = -pm->s.delta_angles[ROLL];
	pm->cmd.forwardmove = c->fwd;
	pm->cmd.sidemove = c->side;
	pm->cmd.upmove = c->up;
	pm->cmd.buttons = 0;
	pm->cmd.impulse = 0;
	pm->cmd.lightlevel = 0;
}

// one search of the planner, from the state in *pm at step n0: a run-up
// along d (the line through ref), takeoffs at `lo`..`hi` along it from
// ref (nearest `pref` first), each flown by the ways of steering at
// `goal`; true when one comes down on it - and with `settle`, stops there
// with no keys. The commands and the origins they leave go into out from
// n0, *n_end is where they end and *pm the state there.
typedef struct {
	int     nruns, tried, takeoffs, k, strat;
	float   along;          // the found plan's takeoff, along the line from the reference
	float   best_miss, best_dz, best_peak;
} mv_diag_t;

/*
 * The players' second press ("bot_plankick", 1): where a double jump of
 * theirs found ground again in mid-rise (m->kick). The planner's flight
 * was steered at the landing from the takeoff on, and touched a lip only
 * where the straight line happened to cross one: in the drill (8696
 * tries of 648 double jumps) no plan was found for 31% of the tries at
 * jumps with such a point against 15% of the others, a third of them
 * high enough and within 40 of the landing. Two more ways of steering
 * for those: at the kick point until past it or down on it, then at the
 * landing - plain (5) and strafed (6).
 */
static const float *mv_search_kick;
static float mv_plan_lo = -48;     // the flat search's first takeoff, along the line (the drill's pads: from further back)
/*
 * What found a jump's plan last time, tried first ("bot_planhint", 1): the
 * way of steering and how far short of the takeoff it left the ground. Of
 * 1884 drill tries with no plan, 80% had run out of the budget, not of
 * ways (most with a try already high enough), and 84% were at jumps a
 * plan is found for at other times. And a flight that cannot come to
 * anything is cut short: falling, 60 under the landing.
 */
static int mv_search_hint_strat = -1;
static float mv_search_hint_along;

static qboolean mv_search(pmove_t *pm, int n0, const vec3_t ref, const vec3_t d, const vec3_t goal, float lo, float hi, float pref,
	float floor_z, qboolean settle, mv_cmd_t *outc, short (*outo)[3], int *n_end, int budget, mv_diag_t *dg)
{
	static pmove_state_t pre[MV_PLAN_MAX];
	static mv_cmd_t prec[MV_PLAN_MAX], fc[MV_PLAN_MAX];
	static short fo[MV_PLAN_MAX][3], preo[MV_PLAN_MAX][3];
	static byte gnd[MV_PLAN_MAX];
	pmove_state_t start = pm->s;
	int airs = 0;
	gnd[n0] = pm->groundentity != NULL || (pm->s.pm_flags & PMF_ON_GROUND);

	// the run-up, stepped on: the line's heading, kept on it
	int jmax = n0;
	for (int j = n0; j < n0 + 64 && j < MV_PLAN_MAX - 1; j++) {
		vec3_t o = { pm->s.origin[0] * 0.125f, pm->s.origin[1] * 0.125f, pm->s.origin[2] * 0.125f };
		float along = (o[0] - ref[0]) * d[0] + (o[1] - ref[1]) * d[1];
		pre[j] = pm->s;
		jmax = j;
		if (along > hi)
			break;
		vec3_t ahead;
		VectorMA(ref, along + 96, d, ahead);
		prec[j].yaw = ANGLE2SHORT(mv_yaw_to(o, ahead));
		prec[j].fwd = SPEED_RUN;
		prec[j].side = prec[j].up = 0;
		prec[j].msec = mv_plan_msec(j);
		mv_plan_cmd(pm, &prec[j]);
		gi.Pmove(pm);
		dg->nruns++;
		VectorCopy(pm->s.origin, preo[j]);
		gnd[j + 1] = pm->groundentity != NULL;
		// off an edge: a step or two in the air is a lip or a bump; more is
		// a fall, and the run-up ends there
		airs = pm->groundentity ? 0 : airs + 1;
		if (airs > 2)
			break;
	}

	int order[64], no = 0;
	float key[64];
	for (int j = n0; j <= jmax && no < 64; j++) {
		if (!gnd[j])
			continue;   // a takeoff is from the ground
		float along = (pre[j].origin[0] * 0.125f - ref[0]) * d[0] + (pre[j].origin[1] * 0.125f - ref[1]) * d[1];
		if (along >= lo && along <= hi) {
			key[no] = fabsf(along - (mv_search_hint_strat >= 0 ? Q_clipf(mv_search_hint_along, lo, hi) : pref));
			order[no++] = j;
		}
	}
	for (int x = 1; x < no; x++)
		for (int y = x; y > 0 && key[y] < key[y - 1]; y--) {
			float tk = key[y]; key[y] = key[y - 1]; key[y - 1] = tk;
			int to = order[y]; order[y] = order[y - 1]; order[y - 1] = to;
		}
	dg->takeoffs += no;

	for (int oi = 0; oi < no; oi++) {
		int k = order[oi];
		static const int order_kick[7] = { 0, 5, 3, 6, 4, 1, 2 };
		int ns = mv_search_kick ? 7 : 5;
		for (int si = (mv_search_hint_strat >= 0 && mv_search_hint_strat < ns ? -1 : 0); si < ns && dg->nruns < budget; si++) {
			int strat = si < 0 ? mv_search_hint_strat : mv_search_kick ? order_kick[si] : si;
			if (si >= 0 && strat == mv_search_hint_strat && mv_search_hint_strat < ns)
				continue;       // tried first
			qboolean kicked = false;
			pm->s = pre[k];
			dg->tried++;
			int n = k;
			qboolean ok = false;
			for (int st = 0; n < MV_PLAN_MAX && st < 120; st++, n++) {
				vec3_t o = { pm->s.origin[0] * 0.125f, pm->s.origin[1] * 0.125f, pm->s.origin[2] * 0.125f };
				float dxy = mv_dist_xy(o, goal);
				qboolean at_landing = o[2] > goal[2] - 12 && dxy < 96;
				mv_cmd_t *c = &fc[n];
				c->msec = mv_plan_msec(n);
				float to_g = mv_yaw_to(o, goal);
				if (strat >= 5 && !kicked) {
					// past it (against the way from the takeoff's step), or down again
					vec3_t t0 = { pre[k].origin[0] * 0.125f, pre[k].origin[1] * 0.125f, 0 };
					float kx = mv_search_kick[0] - t0[0], ky = mv_search_kick[1] - t0[1];
					if ((o[0] - mv_search_kick[0]) * kx + (o[1] - mv_search_kick[1]) * ky > -8 * sqrtf(kx * kx + ky * ky) / max(sqrtf(kx * kx + ky * ky), 1) * 2 ||
						(st > 2 && pm->groundentity))
						kicked = true;
					else
						to_g = mv_yaw_to(o, mv_search_kick);
				}
				c->yaw = ANGLE2SHORT(to_g);
				c->side = 0;
				// 0: keys at the landing all the way; 1: none after the
				// takeoff (no faster than it left); 2: at it, let go over the
				// landing; 3: strafed for speed all the way (the wish angled
				// off the flight just enough that the air's 1/80 of 300 a step
				// all adds); 4: strafed until 160 off, then at it
				c->fwd = strat == 1 && st > 0 ? 0 : strat == 2 && dxy < 64 ? 0 : SPEED_RUN;
				float vx = pm->s.velocity[0] * 0.125f, vy = pm->s.velocity[1] * 0.125f, hv = sqrtf(vx * vx + vy * vy);
				if (st > 0 && (strat == 3 || strat == 6 || (strat == 4 && dxy > 160)) && hv > 50) {
					float vyaw = RAD2DEG(atan2f(vy, vx));
					float off = anglemod(to_g - vyaw + 180) - 180;
					float th = hv > 296 ? RAD2DEG(acosf(296 / hv)) : 0;
					if (fabsf(off) < 60)
						c->yaw = ANGLE2SHORT(vyaw + (off >= 0 ? th : -th));
				}
				c->up = st == 0 ? SPEED_RUN : (at_landing || (pm->s.pm_flags & PMF_JUMP_HELD)) ? 0 : SPEED_RUN;
				mv_plan_cmd(pm, c);
				gi.Pmove(pm);
				dg->nruns++;
				VectorCopy(pm->s.origin, fo[n]);
				if (pm->s.origin[2] * 0.125f - ref[2] > dg->best_peak)
					dg->best_peak = pm->s.origin[2] * 0.125f - ref[2];
				if (mv_search_hint_strat >= -1 && gi.cvar("bot_planhint", "1", 0)->value > 0 && !pm->groundentity && pm->s.velocity[2] < 0 &&
					pm->s.origin[2] * 0.125f < goal[2] - 60 && st > 4)
					break;          // falling, well under the landing: nothing comes of it
				if (st > 2 && pm->groundentity) {
					vec3_t e = { pm->s.origin[0] * 0.125f, pm->s.origin[1] * 0.125f, pm->s.origin[2] * 0.125f };
					if (mv_dist_xy(e, goal) < dg->best_miss) {
						dg->best_miss = mv_dist_xy(e, goal);
						dg->best_dz = e[2] - goal[2];
					}
					if (mv_dist_xy(e, goal) < 48 && fabsf(e[2] - goal[2]) < 24) {
						n++;
						ok = true;
						if (!settle)
							break;      // up there, still moving: the next jump's run-up
						// and stays there? no keys until it has stopped (at
						// 300 the bots slid off the far side of a box they
						// landed on); the steps are the plan's
						for (int w = 0; w < 48 && n < MV_PLAN_MAX; w++, n++) {
							float hv2 = sqrtf((float)pm->s.velocity[0] * pm->s.velocity[0] + (float)pm->s.velocity[1] * pm->s.velocity[1]) * 0.125f;
							if (hv2 < 40 && pm->groundentity)
								break;
							mv_cmd_t *c2 = &fc[n];
							c2->msec = mv_plan_msec(n);
							c2->yaw = c->yaw;
							c2->fwd = c2->side = c2->up = 0;
							mv_plan_cmd(pm, c2);
							gi.Pmove(pm);
							dg->nruns++;
							VectorCopy(pm->s.origin, fo[n]);
						}
						vec3_t e2 = { pm->s.origin[0] * 0.125f, pm->s.origin[1] * 0.125f, pm->s.origin[2] * 0.125f };
						if (!pm->groundentity || mv_dist_xy(e2, goal) > 64 || fabsf(e2[2] - goal[2]) > 16)
							ok = false;
						break;
					}
					if (e[2] < floor_z - 40)
						break;      // fell (a floor over it, short: hopped on from)
				}
			}
			if (ok) {
				dg->k = k;
				dg->strat = strat;
				dg->along = (pre[k].origin[0] * 0.125f - ref[0]) * d[0] + (pre[k].origin[1] * 0.125f - ref[1]) * d[1];
				memcpy(outc + n0, prec + n0, sizeof(mv_cmd_t) * (k - n0));
				memcpy(outo + n0, preo + n0, sizeof(short) * 3 * (k - n0));
				memcpy(outc + k, fc + k, sizeof(mv_cmd_t) * (n - k));
				memcpy(outo + k, fo + k, sizeof(short) * 3 * (n - k));
				*n_end = n;
				return true;
			}
		}
	}
	pm->s = start;
	return false;
}

static void mv_plan_pm(edict_t *ent, pmove_t *pm)
{
	memset(pm, 0, sizeof(*pm));
	pm->s = ent->client->ps.pmove;
	pm->s.gravity = sv_gravity->value;
	for (int i = 0; i < 3; i++) {
		pm->s.origin[i] = ent->s.origin[i] * 8;
		pm->s.velocity[i] = ent->velocity[i] * 8;
	}
	pm->trace = PM_trace;
	pm->pointcontents = gi.pointcontents;
}

/*
 * The plan for the move: its jump from the run-up it is on - or, with the
 * takeoff up on a box or ledge over the bot (`box`), two jumps: first up
 * onto it by the takeoff, still moving, then the move's own off it, as
 * the players got up there (the bots used to have to fail it three times
 * and go round).
 */
static qboolean mv_plan_make(edict_t *ent, int me, const bot_move_t *m, const vec3_t d, int box)
{
	pmove_t pm;
	mv_diag_t dg;
	memset(&dg, 0, sizeof(dg));
	dg.best_miss = 1e9f;
	dg.best_peak = -1e9f;
	dg.k = dg.strat = -1;
	mv_plan_pm(ent, &pm);
	edict_t *old_pass = pm_passent;
	pm_passent = ent;
	int n = 0, n1 = -1;
	qboolean found;
	// (the jump's own flight: a box climb's first leg is not it)
	const float *kick = m->kick_frac > 0 && gi.cvar("bot_plankick", "0", 0)->value > 0 ? m->kick : NULL;
	mv_search_kick = box == 0 || box == 3 ? kick : NULL;
	int mi = m - mv.moves;
	qboolean hint = gi.cvar("bot_planhint", "1", 0)->value > 0 && mv.hint_strat && (box == 0 || box == 3);
	mv_search_hint_strat = hint && mv.hint_strat[mi] > 0 ? mv.hint_strat[mi] - 1 : hint ? -1 : -2;
	mv_search_hint_along = hint ? mv.hint_along[mi] : 0;
	if (!box) {
		found = mv_search(&pm, 0, m->a, d, m->b, mv_plan_lo, 36, 0, m->a[2], true, mv_plan[me].c, mv_plan[me].o, &n, (int)gi.cvar("bot_planbudget", "8000", 0)->value, &dg);
	} else if (box == 3) {
		// from where it is: the run straight at the takeoff, not along the
		// players' line through it, and the flight steered at the landing
		vec3_t d1 = { m->a[0] - ent->s.origin[0], m->a[1] - ent->s.origin[1], 0 };
		VectorNormalize(d1);
		found = mv_search(&pm, 0, m->a, d1, m->b, -48, 36, 0, m->a[2], true, mv_plan[me].c, mv_plan[me].o, &n, (int)gi.cvar("bot_planhere_budget", "5000", 0)->value, &dg);
	} else if (box == 4) {
		// the box climb the players' way: off the floor where they left it
		// (within 40 along their line), up onto the takeoff still rising,
		// and from the step that touches it on to the landing
		vec3_t d1 = { m->a[0] - m->pre[0], m->a[1] - m->pre[1], 0 };
		float L = VectorNormalize(d1);
		found = mv_search(&pm, 0, m->a, d1, m->a, -L - 40, -max(L - 40, 16), -L, ent->s.origin[2], false, mv_plan[me].c, mv_plan[me].o, &n1, 5000, &dg);
		if (found) {
			dg.best_miss = 1e9f;
			mv_search_kick = kick;
			found = mv_search(&pm, n1, m->a, d, m->b, -96, 60, 0, m->a[2], true, mv_plan[me].c, mv_plan[me].o, &n, 8000, &dg);
		}
	} else if (box == 2) {
		// up onto it alone, stopping there: the move's jump is planned
		// again from standing on it (both at once ran out of the budget
		// in half the tries, often 15-60 short)
		vec3_t d1 = { m->a[0] - ent->s.origin[0], m->a[1] - ent->s.origin[1], 0 };
		VectorNormalize(d1);
		found = mv_search(&pm, 0, m->a, d1, m->a, -240, -16, -90, ent->s.origin[2], true, mv_plan[me].c, mv_plan[me].o, &n, 5000, &dg);
	} else {
		vec3_t d1 = { m->a[0] - ent->s.origin[0], m->a[1] - ent->s.origin[1], 0 };
		VectorNormalize(d1);
		// up onto it: taken off 16-240 short of the takeoff
		found = mv_search(&pm, 0, m->a, d1, m->a, -240, -16, -90, ent->s.origin[2], false, mv_plan[me].c, mv_plan[me].o, &n1, 5000, &dg);
		if (found) {
			dg.best_miss = 1e9f;
			// up there still moving, often past the takeoff already: off
			// any step of it near enough
			mv_search_kick = kick;
			found = mv_search(&pm, n1, m->a, d, m->b, -96, 60, 0, m->a[2], true, mv_plan[me].c, mv_plan[me].o, &n, 8000, &dg);
		}
	}
	mv_search_kick = NULL;
	mv_search_hint_strat = -1;
	if (found && hint) {
		mv.hint_strat[mi] = dg.strat + 1;
		mv.hint_along[mi] = dg.along;
	}
	pm_passent = old_pass;
	if (getenv("DN_POS"))   // PLAN temporary
		gi.dprintf("PLAN %d c%d move %d z2 %.0f found %d takeoff_step %d strat %d steps %d tried %d pmoves %d miss %.0f dz %.0f peak %.0f need %.0f v %.0f takeoffs %d box %d up %d\n", (int)level.framenum, me, (int)(m - mv.moves),
			m->z2, found, dg.k, dg.strat, found ? n : 0, dg.tried, dg.nruns, dg.best_miss, dg.best_dz, dg.best_peak, m->b[2] - m->a[2],
			sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]), dg.takeoffs, box, n1);
	if (found) {
		mv_plan[me].n = n;
		mv_plan[me].idx = 0;
		mv_plan[me].on = true; mv_plan[me].off_noted = false;
	}
	return found;
}

/*
 * The fall guard: the bot's keys for the frame stepped on a second ahead
 * (jumped once, held after); a landing at over 540 u/s down - where
 * falling damage starts, 188 units of free fall - takes the jump away and
 * brakes against the run. Players come off the roofs that way when shot
 * off them; the bots hopped off them in their fights and the players'
 * pieces 4 times as often as players (0.29 survived damaging falls a
 * minute against 0.067, 11 Dec 2026). A jump move and a planned jump are
 * the moves' own (their landings are known), and a drop the nav path
 * leads down is taken. True if it stepped in.
 */
// the damage a bot has done each man lately, and when: what a player
// knows from his "You hit..." lines - not the man's health. A bot's
// hits more than HIT_WINDOW apart start the sum over.
#define HIT_WINDOW  (5 * HZ)
static struct { int sum, at; } bot_hits[MAX_CLIENTS + 1][MAX_CLIENTS + 1];

void BOTLIB_NoteHit(edict_t *bot, edict_t *victim, int take)
{
	int me = bot - g_edicts, him = victim - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || him < 1 || him > MAX_CLIENTS || take <= 0)
		return;
	if (level.framenum - bot_hits[me][him].at > HIT_WINDOW)
		bot_hits[me][him].sum = 0;
	bot_hits[me][him].sum += take;
	bot_hits[me][him].at = level.framenum;
	if (getenv("DN_POS"))   // HIT temporary
		gi.dprintf("HIT %d c%d c%d take %d w %d\n", (int)level.framenum, me, him, take, bot->client->weapon ? bot->client->weapon->typeNum : 0);
}

// how much of him this bot has hit off lately (0 past the window)
static int bot_hurt(int me, int him)
{
	if (level.framenum - bot_hits[me][him].at > HIT_WINDOW)
		return 0;
	return bot_hits[me][him].sum;
}

static int fg_why[MAX_CLIENTS + 1];   // FALL temporary: why the guard last stood aside
int BOTLIB_FallWhy(int me) { return fg_why[me]; }

qboolean BOTLIB_FallGuard(edict_t *ent, usercmd_t *ucmd, qboolean jumping)
{
	static cvar_t *safe;
	if (!safe)
		safe = gi.cvar("bot_fallsafe", "1", 0);
	int me = ent - g_edicts;
	if (!ent->groundentity)
		return false;   // (the reason kept is the last on the ground)
	if (me > 0 && me <= MAX_CLIENTS) fg_why[me] = 0;
	if (safe->value <= 0 || me < 1 || me > MAX_CLIENTS || !ent->groundentity || ent->health <= 0 ||
		ent->client->ps.pmove.pm_type != PM_NORMAL || ent->waterlevel >= 2 || (mv.count && mv_bot[me].move >= 0) || mv_plan[me].on)
		{ fg_why[me > 0 && me <= MAX_CLIENTS ? me : 0] = 1; return false; }
	if (ucmd->upmove > 0)
		jumping = true;
	float hv = sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]);
	if (!jumping) {
		// walking: only at an edge with nothing under the step ahead
		if (hv < 60 && !ucmd->forwardmove && !ucmd->sidemove)
			{ fg_why[me > 0 && me <= MAX_CLIENTS ? me : 0] = 2; return false; }
		vec3_t ahead, down;
		VectorCopy(ent->s.origin, ahead);
		float sp = max(hv, 200.0f);
		ahead[0] += ent->velocity[0] / max(hv, 1.0f) * sp * 0.15f;
		ahead[1] += ent->velocity[1] / max(hv, 1.0f) * sp * 0.15f;
		if (hv < 60) {
			vec3_t f, r;
			AngleVectors(tv(0, SHORT2ANGLE(ucmd->angles[YAW] + ent->client->ps.pmove.delta_angles[YAW]), 0), f, r, NULL);
			VectorCopy(ent->s.origin, ahead);
			VectorMA(ahead, 30 * ucmd->forwardmove / 400.0f, f, ahead);
			VectorMA(ahead, 30 * ucmd->sidemove / 400.0f, r, ahead);
		}
		trace_t tr = gi.trace(ent->s.origin, ent->mins, ent->maxs, ahead, ent, MASK_PLAYERSOLID);
		VectorCopy(tr.endpos, ahead);
		// from the body's middle, not its box: the box finds the rim of a
		// lower ledge it then slides off (the step itself is the sim's)
		VectorCopy(ahead, down);
		down[2] -= 190 + 24;
		tr = gi.trace(ahead, NULL, NULL, down, ent, MASK_PLAYERSOLID | MASK_WATER);
		if (tr.fraction < 1 || tr.startsolid)
			{ fg_why[me > 0 && me <= MAX_CLIENTS ? me : 0] = 3; return false; }
	}
	// what the players come down for: nobody left to shoot them (the round
	// decided), or a man under them busy with someone else - firing, not
	// at this one (16 of every 20 of their damaging falls with an enemy
	// near; most of those enemies were dead 4 s on)
	{
		qboolean any = false;
		for (int i = 1; i <= game.maxclients; i++) {
			edict_t *e = g_edicts + i;
			if (!e->inuse || !e->client || !IS_ALIVE(e) || e->solid == SOLID_NOT || OnSameTeam(ent, e))
				continue;
			any = true;
			if (e->s.origin[2] > ent->s.origin[2] - 100 || Distance(e->s.origin, ent->s.origin) > 700)
				continue;
			qboolean firing = e->client->weaponstate == WEAPON_FIRING || (e->client->buttons & BUTTON_ATTACK);
			vec3_t fwd, to;
			AngleVectors(e->client->v_angle, fwd, NULL, NULL);
			VectorSubtract(ent->s.origin, e->s.origin, to);
			VectorNormalize(to);
			if (firing && DotProduct(fwd, to) < 0.9f)
				{ fg_why[me > 0 && me <= MAX_CLIENTS ? me : 0] = 4; return false; }
			// one it has hurt (40 and more lately), worth a hurt leg to finish
			if (bot_hurt(me, i) >= 40 && Distance(e->s.origin, ent->s.origin) < 500)
				{ fg_why[me > 0 && me <= MAX_CLIENTS ? me : 0] = 5; return false; }
		}
		if (!any)
			{ fg_why[me > 0 && me <= MAX_CLIENTS ? me : 0] = 6; return false; }
	}
	// a drop the path leads down
	if (ent->bot.next_node >= 0 && ent->bot.next_node < numnodes && nodes[ent->bot.next_node].origin[2] < ent->s.origin[2] - 150 &&
		mv_dist_xy(nodes[ent->bot.next_node].origin, ent->s.origin) < 400)
		{ fg_why[me > 0 && me <= MAX_CLIENTS ? me : 0] = 7; return false; }

	pmove_t pm;
	memset(&pm, 0, sizeof(pm));
	pm.s = ent->client->ps.pmove;
	pm.s.gravity = sv_gravity->value;
	for (int i = 0; i < 3; i++) {
		pm.s.origin[i] = ent->s.origin[i] * 8;
		pm.s.velocity[i] = ent->velocity[i] * 8;
	}
	pm.trace = PM_trace;
	pm.pointcontents = gi.pointcontents;
	edict_t *old_pass = pm_passent;
	pm_passent = ent;
	pm.cmd = *ucmd;
	pm.cmd.msec = 25;
	pm.cmd.buttons = 0;
	if (jumping)
		pm.cmd.upmove = SPEED_RUN;
	qboolean hurt = false, air = false;
	float z0 = ent->s.origin[2], vz = 0;
	for (int st = 0; st < 48; st++) {
		gi.Pmove(&pm);
		pm.cmd.upmove = 0;
		if (pm.waterlevel >= 2)
			break;
		if (!pm.groundentity) {
			air = true;
			vz = pm.s.velocity[2] * 0.125f;
			if (pm.s.origin[2] * 0.125f < z0 - 400) {
				hurt = true;
				break;
			}
		} else if (air) {
			hurt = vz < -gi.cvar("bot_fallsafe_v", "500", 0)->value;   // damage from 548: a margin (it came 10-30 short)
			break;
		}
	}
	if (!pm.groundentity && !hurt && air && pm.s.origin[2] * 0.125f < z0 - 170 && vz < -gi.cvar("bot_fallsafe_v", "500", 0)->value)
		hurt = true;     // still falling, and fast
	pm_passent = old_pass;
	if (!hurt)
		{ fg_why[me > 0 && me <= MAX_CLIENTS ? me : 0] = 8; return false; }
	if (getenv("DN_POS"))   // FALLG temporary
		gi.dprintf("FALLG %d c%d jump %d hv %.0f open %d see %d\n", (int)level.framenum, me, jumping, hv, BOTLIB_OpeningActive(ent), ent->bot.see_enemies);
	ucmd->upmove = 0;
	// brake: the keys against the run
	if (hv > 20) {
		vec3_t f, r, v = { ent->velocity[0] / hv, ent->velocity[1] / hv, 0 };
		AngleVectors(tv(0, SHORT2ANGLE(ucmd->angles[YAW] + ent->client->ps.pmove.delta_angles[YAW]), 0), f, r, NULL);
		ucmd->forwardmove = -SPEED_RUN * DotProduct(v, f);
		ucmd->sidemove = -SPEED_RUN * DotProduct(v, r);
	} else
		ucmd->forwardmove = ucmd->sidemove = 0;
	return true;
}

/*
 * The plan's keys under a view ("bot_plansnap", 1). The plan is stepped
 * with the view along the push; the bot looks elsewhere - at the landing,
 * where the players looked, where his track's player did - and the keys
 * were turned under that view as fractions of forward and side. Rounded
 * to whole numbers that is a tenth of a degree off the planned push, an
 * eighth of a unit off the planned place somewhere in four plans of five
 * - and a lip met a step late: of the high jumps' track plans 35% came
 * off, the height going wrong 0.15 s and more after the takeoff, and
 * were made 63% against 98% flown clean. So the view is the wanted one
 * turned to the nearest 45 degrees off the push, where the keys are
 * whole - forward, forward and a side, a side - as a player's are: the
 * push is the planned one to the float's last digits, and the view at
 * most 22 off where it would look (it keeps its eighth until 30 off).
 */
static short mv_plan_snap(int me, const mv_cmd_t *c, float want_yaw, float pitch, usercmd_t *ucmd)
{
	static signed char last_k[MAX_CLIENTS + 1];
	if (gi.cvar("bot_plansnap", "2", 0)->value >= 2) {
		/*
		 * 2: the wanted view itself, and the keys as fine as a command
		 * holds - 23170 along the push, shared between forward and side by
		 * the view's angle off it, the forward share over the cosine of a
		 * third of the pitch (the movement's forward is the view's and
		 * shorter by that; its right is level). 1/23000 of rounding where
		 * whole keys under 400 had 1/400. The eighths of 1 moved the view
		 * with every swing of a strafed flight's push.
		 */
		short vy = ANGLE2SHORT(want_yaw);
		float t = DEG2RAD(SHORT2ANGLE((short)(c->yaw - vy)));
		if (pitch > 180)
			pitch -= 360;
		float cp = cosf(DEG2RAD(Q_clipf(pitch, -89, 89) / 3));
		float mag = c->fwd >= 300 ? 23170.0f : (float)c->fwd;
		ucmd->forwardmove = (short)lrintf(Q_clipf(mag * cosf(t) / cp, -32000, 32000));
		ucmd->sidemove = (short)lrintf(-mag * sinf(t));
		return vy;
	}
	float off = anglemod(want_yaw - SHORT2ANGLE(c->yaw) + 180) - 180;
	int k = (int)lrintf(off / 45);
	if (mv_plan[me].idx > 1 && fabsf(off - last_k[me] * 45) < 30)
		k = last_k[me];
	last_k[me] = (signed char)k;
	// (side is to the right; the view turned left by 45k, the push is right of it by as much)
	static const signed char kf[8] = { 1, 1, 0, -1, -1, -1, 0, 1 }, ks[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
	int q = ((k % 8) + 8) % 8;
	float mag = sqrtf((float)c->fwd * c->fwd + (float)c->side * c->side);
	float m = (kf[q] && ks[q]) ? mag * 0.70710678f : mag;
	ucmd->forwardmove = (short)lrintf(kf[q] * m);
	ucmd->sidemove = (short)lrintf(ks[q] * m);
	if (kf[q] && ks[q] && mag >= 300) {
		// forward and a side under a view that looks up or down: the
		// movement's forward is the view's, a third of its pitch still in
		// it and shorter by that cosine, its right is level - 45 degrees
		// of keys are not 45 of push (0.4 degrees out at a pitch of 30,
		// and nine plans in ten an eighth off again). The forward key
		// that much harder, and both as large as a command holds, so the
		// rounding is 1/23000: the speed is capped at the run's either way
		if (pitch > 180)
			pitch -= 360;
		float cp = cosf(DEG2RAD(Q_clipf(pitch, -89, 89) / 3));
		ucmd->forwardmove = (short)lrintf(kf[q] * 23170.0f / cp);
		ucmd->sidemove = (short)(ks[q] * 23170);
	}
	return (short)(c->yaw + k * 8192);
}

// The planned command for this movement step, if a plan runs
qboolean BOTLIB_MovePlanStep(edict_t *ent, usercmd_t *ucmd)
{
	int me = ent - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || !mv_plan[me].on)
		return false;
	int i = mv_plan[me].idx;
	if (i > 0) {
		const short *o = mv_plan[me].o[i - 1], *now = ent->client->ps.pmove.origin;
		if (getenv("DN_POS") && !mv_plan[me].off_noted && (o[0] != now[0] || o[1] != now[1] || o[2] != now[2])) {   // PLANDIFF temporary
			mv_plan[me].off_noted = true;
			const mv_cmd_t *pc = &mv_plan[me].c[i - 1];
			gi.dprintf("PLANDIFF %d c%d step %d of %d off %d %d %d gnd %d vel %.0f %.0f %.0f prevcmd f %d u %d msec %d sub %d flags %d ptime %d\n", (int)level.framenum, me, i, mv_plan[me].n,
				now[0] - o[0], now[1] - o[1], now[2] - o[2], ent->groundentity != NULL, ent->velocity[0], ent->velocity[1], ent->velocity[2], pc->fwd, pc->up, pc->msec, i % mv_plan_steps(),
				ent->client->ps.pmove.pm_flags, ent->client->ps.pmove.pm_time);
		}
		// (a shot's knockback moves it a unit or two between frames: on;
		// pushed further, or blocked, the plan is no longer its jump)
		if (abs(o[0] - now[0]) > 48 || abs(o[1] - now[1]) > 48 || abs(o[2] - now[2]) > 48) {
			if (getenv("DN_POS"))   // PLAN temporary
				gi.dprintf("PLANOFF %d c%d step %d of %d off %.1f %.1f %.1f\n", (int)level.framenum, me, i, mv_plan[me].n,
					(now[0] - o[0]) * 0.125f, (now[1] - o[1]) * 0.125f, (now[2] - o[2]) * 0.125f);
			mv_plan[me].on = false;
			ucmd->upmove = 0;
			return false;
		}
	}
	if (i >= mv_plan[me].n) {
		// done, down on the landing: the frame's last steps with no keys
		// (its last command's jump and forward, kept, hopped it on off it)
		mv_plan[me].on = false;
		ucmd->forwardmove = ucmd->sidemove = ucmd->upmove = 0;
		return false;
	}
	const mv_cmd_t *c = &mv_plan[me].c[i];
	mv_plan[me].idx++;
	ucmd->msec = c->msec;
	ucmd->forwardmove = c->fwd;
	ucmd->sidemove = c->side;
	ucmd->upmove = c->up;
	short yaw = c->yaw;
	float pitch = 0;
	qboolean snap = gi.cvar("bot_plansnap", "2", 0)->value > 0 && c->side == 0 && c->fwd >= 0;
	if (mv_plan[me].free && snap && mv_plan[me].n > mv_plan_steps()) {
		// the caller's view, to the eighth nearest it
		short vy = ucmd->angles[YAW] + ent->client->ps.pmove.delta_angles[YAW];
		yaw = mv_plan_snap(me, c, SHORT2ANGLE(vy), SHORT2ANGLE((short)(ucmd->angles[PITCH] + ent->client->ps.pmove.delta_angles[PITCH])), ucmd);
		ucmd->angles[YAW] = yaw - ent->client->ps.pmove.delta_angles[YAW];
		ent->bot.bi.viewangles[YAW] = SHORT2ANGLE(yaw);
		return true;
	}
	if (mv_plan[me].free) {
		// the caller's view (the player's own, of the piece), the keys turned under it
		short vy = ucmd->angles[YAW] + ent->client->ps.pmove.delta_angles[YAW];
		float t = DEG2RAD(SHORT2ANGLE((short)(c->yaw - vy)));
		ucmd->forwardmove = (short)lrintf(c->fwd * cosf(t) + c->side * sinf(t));
		ucmd->sidemove = (short)lrintf(c->side * cosf(t) - c->fwd * sinf(t));
		return true;
	}
	if (gi.cvar("bot_jumplook", "1", 0)->value > 0 && mv_bot[me].move >= 0 && mv_bot[me].move < mv.count) {
		// the plan's push in the world under a view of its own: at the
		// landing, or within the watch of a man seen lately, turned 45
		// degrees in a tenth of a second at most (the plan's own yaws
		// swung up to 170 in one, strafing for speed)
		const bot_move_t *m = &mv.moves[mv_bot[me].move];
		float was = i ? ent->bot.bi.viewangles[YAW] : ent->client->v_angle[YAW];
		float wp, wasp = i ? ent->bot.bi.viewangles[PITCH] : ent->client->v_angle[PITCH];
		float want = mv_look(ent, m, was, &wp);
		if (wasp > 180)
			wasp -= 360;
		pitch = wasp + Q_clipf(wp - wasp, -c->msec * 0.2f, c->msec * 0.2f);
		vec3_t o;
		if (BOTLIB_ManWatched(ent, o)) {
			float bear = mv_yaw_to(ent->s.origin, o), cone = gi.cvar("bot_watchcone", "60", 0)->value;
			want = bear + Q_clipf(anglemod(want - bear + 180) - 180, -cone, cone);
		}
		float lim = c->msec * 0.45f;
		if (BOTLIB_HandOn()) {
			// the hand's turn for the frame, spread over its steps
			static struct { int at, j; float y0, p0, y1, p1; } hf[MAX_CLIENTS + 1];
			if (hf[me].at != level.framenum) {
				hf[me].at = level.framenum;
				hf[me].j = 0;
				hf[me].y0 = was;
				hf[me].p0 = wasp;
				BOTLIB_HandTurn(ent, want, wp, false, &hf[me].y1, &hf[me].p1);
				// (from the view the frame began on, whatever the hand had noted)
				hf[me].y0 = anglemod(hf[me].y1 - Q_clipf(anglemod(hf[me].y1 - was + 180) - 180, -90, 90));
			}
			float f = Q_clipf((hf[me].j + 1) / (float)mv_plan_steps(), 0, 1);
			hf[me].j++;
			float look = anglemod(hf[me].y0 + (anglemod(hf[me].y1 - hf[me].y0 + 180) - 180) * f);
			pitch = hf[me].p0 + (hf[me].p1 - hf[me].p0) * f;
			mv_plan[me].look = look;
			if (snap)
				yaw = mv_plan_snap(me, c, look, pitch, ucmd);
			else {
				yaw = ANGLE2SHORT(look);
				float t = DEG2RAD(SHORT2ANGLE((short)(c->yaw - yaw)));
				ucmd->forwardmove = (short)lrintf(c->fwd * cosf(t) + c->side * sinf(t));
				ucmd->sidemove = (short)lrintf(c->side * cosf(t) - c->fwd * sinf(t));
			}
		} else if (snap) {
			// (the wanted view itself turned no faster than before: the eighth follows it)
			if (!i)
				mv_plan[me].look = was;
			mv_plan[me].look = anglemod(mv_plan[me].look + Q_clipf(anglemod(want - mv_plan[me].look + 180) - 180, -lim, lim));
			yaw = mv_plan_snap(me, c, mv_plan[me].look, pitch, ucmd);
		} else {
			yaw = ANGLE2SHORT(anglemod(was + Q_clipf(anglemod(want - was + 180) - 180, -lim, lim)));
			float t = DEG2RAD(SHORT2ANGLE((short)(c->yaw - yaw)));
			// (side is to the right: the yaw's turn the other way)
			float fwd = c->fwd * cosf(t) + c->side * sinf(t), side = c->side * cosf(t) - c->fwd * sinf(t);
			ucmd->forwardmove = (short)lrintf(fwd);
			ucmd->sidemove = (short)lrintf(side);
		}
	}
	ucmd->angles[YAW] = yaw - ent->client->ps.pmove.delta_angles[YAW];
	ucmd->angles[PITCH] = ANGLE2SHORT(pitch) - ent->client->ps.pmove.delta_angles[PITCH];
	ucmd->angles[ROLL] = -ent->client->ps.pmove.delta_angles[ROLL];
	ent->bot.bi.viewangles[YAW] = SHORT2ANGLE(yaw);
	ent->bot.bi.viewangles[PITCH] = pitch;
	return true;
}

/*
 * Where to look over a jump. At the landing (bot_jumplook) was a wall a
 * quarter of the time: the landing is up on a box or a ledge, and flat
 * at it from below is its side - the moves were 26% of the bots' frames
 * and over half of all their frames with the view stopped within 100
 * units (16.7% of them on the server, a player's 9.6%; 13 Dec 2026).
 * "bot_jumpfield" (1): running at the takeoff or in the air, the view is
 * where the players looked from there moving that way (the look field,
 * one of its ways, not at a wall) - else at the landing, as it was, but
 * up at where it will stand, not flat at the box. Backing up for a
 * run-up it stays on the landing: the view that went with the feet there
 * was the spinning.
 */
static float mv_look(edict_t *ent, const bot_move_t *m, float was, float *pitch)
{
	float want = was;
	*pitch = 0;
	if (mv_dist_xy(ent->s.origin, m->b) > 48) {
		want = mv_yaw_to(ent->s.origin, m->b);
		if (gi.cvar("bot_jumpfield", "1", 0)->value > 0)
			*pitch = Q_clipf(-RAD2DEG(atan2f(m->b[2] + 22 - (ent->s.origin[2] + ent->viewheight), mv_dist_xy(ent->s.origin, m->b))), -35, 35);
	}
	// "bot_trackview" (1): where the track's own player looked from the
	// point of it nearest - through the run-up and the flight his eyes
	// were down on the lip and the landing (5 degrees and more down in
	// 47% of the players' frames in the air, the bots' 23%: theirs were
	// up at the landing's top)
	int mi = m - mv.moves;
	if (mv.tracks && mi >= 0 && mi < mv.count && mv.tracks[mi].n && mv.tracks[mi].hasv && gi.cvar("bot_trackview", "1", 0)->value > 0) {
		const mv_track_t *tk = &mv.tracks[mi];
		int best = -1;
		float bd = 96 * 96;
		for (int k = 0; k < tk->n; k++) {
			float dx = tk->p[k][0] - ent->s.origin[0], dy = tk->p[k][1] - ent->s.origin[1], dz = tk->p[k][2] - ent->s.origin[2];
			float dd = dx * dx + dy * dy + dz * dz;
			if (dd < bd) {
				bd = dd;
				best = k;
			}
		}
		if (best >= 0) {
			*pitch = tk->v[best][1];
			return tk->v[best][0];
		}
	}
	if (gi.cvar("bot_jumpfield", "1", 0)->value > 0) {
		vec3_t d = { m->b[0] - m->a[0], m->b[1] - m->a[1], 0 };
		VectorNormalize(d);
		float fy, fp;
		if ((!ent->groundentity || ent->velocity[0] * d[0] + ent->velocity[1] * d[1] > 50) && BOTLIB_FieldLook(ent, &fy, &fp)) {
			want = fy;
			*pitch = fp;
		}
	}
	return want;
}

// The view over a jump: near it, at the landing - the run-up backed into
// and the flight too, as a player keeps his eyes on where he jumps. It
// looked the way it walked: round 180 to back up, 180 again to run at it,
// and again each failed try, and with the velocity off every wall it
// touched - 85 of 100 spins of 300 degrees in 2 s were these, its back to
// whoever was there (12 Dec 2026). Over the landing, as it is.
static void mv_jump_view(edict_t *ent, const bot_move_t *m, bot_input_t *bi, usercmd_t *ucmd, float walk_yaw)
{
	float yaw = walk_yaw, pitch = 0;
	if (gi.cvar("bot_jumplook", "1", 0)->value > 0 && mv_dist_xy(ent->s.origin, m->a) < 260)
		yaw = mv_look(ent, m, ent->client->v_angle[YAW], &pitch);
	mv_view_ent(ent, bi, ucmd, yaw, pitch);
}

/*
 * The players' own way through a jump ("bot_tracks", 1; bots/nav/
 * <map>.tracks, tools/botmatch/an/tracks.py: one real track a jump, the
 * 1.6 s to his landing, a tenth of a second apart). A learned jump is two
 * points, a takeoff and a landing, and the plan a straight run-up, a jump
 * and a flight at the landing. What the players do between the two is
 * often not that: the most used "double jump" of gangsta (435 players,
 * 106 up over 91) is a run up a stair of crates at 290 u/s with no jump
 * in it, begun on the floor 31 under the "takeoff" - no plan was ever
 * found for it, nor a spot to stand a search on. So the track is the
 * plan's guide: from where the bot is, by a point of the track, the keys
 * run at the track's points one after another, with a few ways of
 * jumping (never; when the next point is over the bot by 14, or by 30;
 * held through, as a double jump's), each stepped through the player
 * movement - and the first that comes down on the landing is the plan,
 * as any other. 4 x 200 steps at the most a try.
 */
static void mv_tracks_load(void)
{
	char path[MAX_OSPATH];
	static char line[4096];
	FILE *f;
	int n = 0;
	cvar_t *game = gi.cvar("game", "action", 0), *botdir = gi.cvar("botdir", "bots", 0);

	free(mv.tracks);
	mv.tracks = NULL;
	if (!mv.count || gi.cvar("bot_tracks", "1", 0)->value <= 0)
		return;
	Q_snprintf(path, sizeof(path), "./%s/%s/nav/%s.tracks", game->string[0] ? game->string : "action", botdir->string, level.mapname);
	if (!(f = fopen(path, "r")))
		return;
	mv.tracks = calloc(mv.count, sizeof(mv_track_t));
	while (mv.tracks && fgets(line, sizeof(line), f)) {
		char *q = line;
		if (line[0] == '/')
			continue;
		// (v: each point with his view after it, yaw and pitch)
		qboolean views = line[0] == 'v';
		if (views)
			q++;
		int from = strtol(q, &q, 10), to = strtol(q, &q, 10), tn = strtol(q, &q, 10);
		if (tn < 4 || tn > MV_TRACK_N || from < 0 || to < 0 || from >= numnodes || to >= numnodes)
			continue;
		int i = mv_find(from, to);
		if (i < 0 || mv.tracks[i].n)
			continue;
		int k;
		for (k = 0; k < tn; k++) {
			char *e;
			mv.tracks[i].p[k][0] = strtof(q, &e);
			if (e == q)
				break;
			mv.tracks[i].p[k][1] = strtof(e, &q);
			mv.tracks[i].p[k][2] = strtof(q, &q);
			if (views) {
				mv.tracks[i].v[k][0] = strtof(q, &q);
				mv.tracks[i].v[k][1] = strtof(q, &q);
			}
		}
		if (k == tn) {
			mv.tracks[i].hasv = views;
			mv.tracks[i].n = tn;
			n++;
		}
	}
	fclose(f);
	gi.dprintf("%s: the players' tracks through %d of the jumps of %s\n", __func__, n, level.mapname);
}

// the track's point nearest the bot, of those it can still start from (on its floor); -1 none within `near`
static int mv_track_at(edict_t *ent, const mv_track_t *tk, float near, float *dist)
{
	int best = -1;
	float bd = near;
	for (int k = 0; k < tk->n - 3; k++) {
		if (fabsf(tk->p[k][2] - ent->s.origin[2]) > (ent->groundentity ? 24 : 56))
			continue;
		float d = mv_dist_xy(ent->s.origin, tk->p[k]);
		if (d < bd) {
			bd = d;
			best = k;
		}
	}
	if (dist)
		*dist = bd;
	return best;
}

/*
 * The plan along the track. The run first, with no jump in it, stepped
 * along the track's points from where the bot is - if that alone comes to
 * the landing (a stair, a ramp) it is the plan. Else the takeoff is
 * searched for by the moment: the track's own is where the player left
 * the floor for the last time (jump_k, a tenth of a second coarse), and
 * the high double jumps need it to a hundredth - the second jump only
 * adds to the first's rise when the feet find a lip while still going up
 * at under 180 (PM_CatagorizePosition), which is 0.11-0.14 s after the
 * first press for a jump that needs all of it: some 10 units of run-up
 * at 300. So every step of the run within `bot_track_span` (48) of that
 * point is a takeoff tried, nearest first, each flown three ways (along
 * the track's own flight; straight at the landing; along the track
 * strafed for speed) with the jump key pressed again whenever it is free
 * - "bot_track_budget" (6000) player-movement steps a search at most,
 * the bots' thinking time for these.
 */
static qboolean mv_track_takeoff(const mv_track_t *tk, int k)
{
	// (the low point before a rise: the floor, or a hop's bounce between two samples)
	// (the first tenth of a jump is 8 up if it began at the sample, less if after it: 5, with more to come)
	if (k < 0 || k >= tk->n - 1 || tk->p[k + 1][2] - tk->p[k][2] < 5 || (k > 0 && tk->p[k][2] - tk->p[k - 1][2] > 4))
		return false;
	return tk->p[k + 1][2] - tk->p[k][2] > 8 || (k + 2 < tk->n && tk->p[k + 2][2] - tk->p[k][2] > 14);
}

static int mv_track_jump_k(const mv_track_t *tk)
{
	if (tk->jk1 > 0 && tk->jk1 <= tk->n - 1)
		return tk->jk1 - 1;
	for (int k = tk->n - 2; k >= 0; k--)
		if (mv_track_takeoff(tk, k))
			return k;
	return -1;
}

// where the jump from k comes down: two tenths level (a jump's top is not: 4 units a tenth either side); -1 not within the track
static int mv_track_landing(const mv_track_t *tk, int k)
{
	for (int i = k + 2; i + 1 < tk->n; i++)
		if (fabsf(tk->p[i][2] - tk->p[i - 1][2]) <= 3 && fabsf(tk->p[i + 1][2] - tk->p[i][2]) <= 3)
			return i - 1;
	return -1;
}

static qboolean mv_track_settle(pmove_t *pm, int me, int *np, const float *goal, short yaw, int *runs)
{
	int n = *np;
	for (int w = 0; w < 48 && n < MV_PLAN_MAX; w++, n++) {
		float hv = sqrtf((float)pm->s.velocity[0] * pm->s.velocity[0] + (float)pm->s.velocity[1] * pm->s.velocity[1]) * 0.125f;
		if (hv < 40 && pm->groundentity)
			break;
		mv_cmd_t *c2 = &mv_plan[me].c[n];
		c2->msec = mv_plan_msec(n);
		c2->yaw = yaw;
		c2->fwd = c2->side = c2->up = 0;
		mv_plan_cmd(pm, c2);
		gi.Pmove(pm);
		(*runs)++;
		VectorCopy(pm->s.origin, mv_plan[me].o[n]);
	}
	*np = n;
	vec3_t e2 = { pm->s.origin[0] * 0.125f, pm->s.origin[1] * 0.125f, pm->s.origin[2] * 0.125f };
	return pm->groundentity && mv_dist_xy(e2, goal) < 64 && fabsf(e2[2] - goal[2]) < 16;
}

static qboolean mv_track_plan(edict_t *ent, int me, const mv_track_t *tk, const float *goal, qboolean settle, int logmove)
{
	static pmove_state_t pre[MV_PLAN_MAX];
	static byte gnd[MV_PLAN_MAX], pt[MV_PLAN_MAX];
	pmove_t pm;
	float dist;
	int s0 = mv_track_at(ent, tk, gi.cvar("bot_track_near", "40", 0)->value, &dist);
	if (s0 < 0)
		return false;
	mv_plan_pm(ent, &pm);
	edict_t *old_pass = pm_passent;
	pm_passent = ent;
	float zmin = 1e9f;
	for (int k = 0; k < tk->n; k++)
		zmin = min(zmin, tk->p[k][2]);
	int budget = (int)gi.cvar("bot_track_budget", "6000", 0)->value;
	float span = gi.cvar("bot_track_span", "48", 0)->value;
	int jk = mv_track_jump_k(tk);
	qboolean ok = false;
	int n = 0, runs = 0, way = -1, tried = 0, kc = -1, jmax = 0;
	int nbs = -1, run_n = 0;
	static mv_cmd_t runc[MV_PLAN_MAX];
	static short runo[MV_PLAN_MAX][3];
	float best = 1e9f, bestdz = 0, kcd = 1e9f, peak = -1e9f;

	// the run, no jump in it
	int t = s0 + 1;
	int airs = 0;
	qboolean landed = ent->groundentity != NULL;     // (come at it in the air, a hop before his takeoff: down first)
	for (n = 0; n < MV_PLAN_MAX - 60; n++) {
		vec3_t o = { pm.s.origin[0] * 0.125f, pm.s.origin[1] * 0.125f, pm.s.origin[2] * 0.125f };
		while (t < tk->n - 1) {
			const float *c = tk->p[t], *nx = tk->p[t + 1];
			float ahead = (c[0] - o[0]) * (nx[0] - c[0]) + (c[1] - o[1]) * (nx[1] - c[1]);
			if (mv_dist_xy(o, c) < 28 || ahead < 0)
				t++;
			else
				break;
		}
		pre[n] = pm.s;
		gnd[n] = pm.groundentity != NULL || (n == 0 && ent->groundentity);
		pt[n] = t;
		jmax = n;
		if (jk >= 0 && gnd[n] && fabsf(o[2] - tk->p[jk][2]) < 20 && mv_dist_xy(o, tk->p[jk]) < kcd) {
			kcd = mv_dist_xy(o, tk->p[jk]);
			kc = n;
		}
		const float *aim = t >= tk->n - 1 ? goal : tk->p[t];
		mv_cmd_t *c = &mv_plan[me].c[n];
		c->msec = mv_plan_msec(n);
		c->yaw = ANGLE2SHORT(mv_yaw_to(o, aim));
		c->side = c->up = 0;
		c->fwd = SPEED_RUN;
		mv_plan_cmd(&pm, c);
		gi.Pmove(&pm);
		runs++;
		VectorCopy(pm.s.origin, mv_plan[me].o[n]);
		vec3_t e = { pm.s.origin[0] * 0.125f, pm.s.origin[1] * 0.125f, pm.s.origin[2] * 0.125f };
		if (pm.groundentity && mv_dist_xy(e, goal) < 48 && fabsf(e[2] - goal[2]) < 24) {
			n++;
			ok = !settle || mv_track_settle(&pm, me, &n, goal, c->yaw, &runs);
			way = 0;
			if (ok && tk->jk1 > 0 && kc >= 0) {
				// the caller's track has a jump in it: the run alone only if no jump is found
				ok = false;
				run_n = n;
				memcpy(runc, mv_plan[me].c, sizeof(mv_cmd_t) * n);
				memcpy(runo, mv_plan[me].o, sizeof(short) * 3 * n);
			}
			break;
		}
		if (pm.groundentity)
			landed = true;
		airs = pm.groundentity || !landed ? 0 : airs + 1;
		if (e[2] < zmin - 48 || airs > 12 || n > 150 || (t >= tk->n - 1 && mv_dist_xy(e, goal) < 24) || (jk >= 0 && t > jk + 3 && n > kc + 16 && kc >= 0))
			break;
	}

	// the takeoffs about the player's, nearest first
	if (!ok && jk >= 0 && kc >= 0) {
		static mv_cmd_t fc[MV_PLAN_MAX], keepc[MV_PLAN_MAX], prec[MV_PLAN_MAX];
		static short fo[MV_PLAN_MAX][3], keepo[MV_PLAN_MAX][3], preo[MV_PLAN_MAX][3];
		int keep_n = 0, keep_k = 0, keep_way = 0, keep_nb = -1, final_k = -1;
		// (the run's own commands: a flight copied into the plan covers them from its takeoff on)
		memcpy(prec, mv_plan[me].c, sizeof(mv_cmd_t) * (jmax + 1));
		memcpy(preo, mv_plan[me].o, sizeof(short) * 3 * (jmax + 1));
		int stepspan = 0;
		{
			float hv = sqrtf((float)pre[kc].velocity[0] * pre[kc].velocity[0] + (float)pre[kc].velocity[1] * pre[kc].velocity[1]) * 0.125f;
			stepspan = (int)(span / max(hv * mv_plan_msec(0) * 0.001f, 1.0f));
			stepspan = Q_clip(stepspan, 4, 40);
		}
		int robust = (int)gi.cvar("bot_track_robust", "1", 0)->value;
		for (int oi = 0; oi <= 2 * stepspan && !ok && runs < budget; oi++) {
			int k = kc + ((oi & 1) ? (oi + 1) / 2 : -(oi / 2));
			if (k < 0 || k > jmax || !gnd[k])
				continue;
			for (int fw = 0; fw < 3 && !ok && runs < budget; fw++) {
				// the takeoff, and - found - the steps on either side of it
				// with the same flight: a plan that only works to the step
				// is lost to an eighth of a unit (the replay's keys are
				// turned under a view of their own, and four plans in five
				// are an eighth off somewhere), the lip met one step late
				// with the rise over 180 and no second jump
				int nb = 0, fn = 0;
				for (int pass = 0; pass < (robust > 0 ? 3 : 1); pass++) {
					int kk = pass == 0 ? k : pass == 1 ? k + 1 : k - 1;
					if (pass > 0 && (kk < 0 || kk > jmax || !gnd[kk]))
						continue;
					pm.s = pre[kk];
					if (pass == 0)
						tried++;
					int ft = max(pt[kk], jk + 1);
					qboolean got = false;
					n = kk;
					for (int st = 0; n < MV_PLAN_MAX - 50 && st < (tk->maxsteps > 0 ? min(tk->maxsteps, 200) : 110); st++, n++) {
						vec3_t o = { pm.s.origin[0] * 0.125f, pm.s.origin[1] * 0.125f, pm.s.origin[2] * 0.125f };
						while (ft < tk->n - 1) {
							const float *c = tk->p[ft], *nx = tk->p[ft + 1];
							float ahead = (c[0] - o[0]) * (nx[0] - c[0]) + (c[1] - o[1]) * (nx[1] - c[1]);
							if (mv_dist_xy(o, c) < 28 || ahead < 0)
								ft++;
							else
								break;
						}
						float dxy = mv_dist_xy(o, goal);
						qboolean at_landing = o[2] > goal[2] - 12 && dxy < 96;
						const float *aim = fw == 1 || ft >= tk->n - 1 || at_landing ? goal : tk->p[ft];
						mv_cmd_t *c = &fc[n];
						c->msec = mv_plan_msec(n);
						float to_g = mv_yaw_to(o, aim);
						c->yaw = ANGLE2SHORT(to_g);
						c->side = 0;
						c->fwd = SPEED_RUN;
						float vx = pm.s.velocity[0] * 0.125f, vy = pm.s.velocity[1] * 0.125f, hv = sqrtf(vx * vx + vy * vy);
						if (fw == 2 && st > 0 && hv > 50 && !at_landing) {
							float vyaw = RAD2DEG(atan2f(vy, vx));
							float off = anglemod(to_g - vyaw + 180) - 180;
							float th = hv > 296 ? RAD2DEG(acosf(296 / hv)) : 0;
							if (fabsf(off) < 60)
								c->yaw = ANGLE2SHORT(vyaw + (off >= 0 ? th : -th));
						}
						c->up = st == 0 ? SPEED_RUN : (at_landing || (pm.s.pm_flags & PMF_JUMP_HELD)) ? 0 : SPEED_RUN;
						mv_plan_cmd(&pm, c);
						gi.Pmove(&pm);
						runs++;
						VectorCopy(pm.s.origin, fo[n]);
						vec3_t e = { pm.s.origin[0] * 0.125f, pm.s.origin[1] * 0.125f, pm.s.origin[2] * 0.125f };
						if (e[2] - goal[2] > peak)
							peak = e[2] - goal[2];
						if (!pm.groundentity && pm.s.velocity[2] < 0 && e[2] < goal[2] - 60 && st > 4)
							break;
						if (st > 2 && pm.groundentity) {
							if (mv_dist_xy(e, goal) < best) {
								best = mv_dist_xy(e, goal);
								bestdz = e[2] - goal[2];
							}
							if (mv_dist_xy(e, goal) < 48 && fabsf(e[2] - goal[2]) < 24) {
								n++;
								if (pass == 0) {
									memcpy(mv_plan[me].c + kk, fc + kk, sizeof(mv_cmd_t) * (n - kk));
									memcpy(mv_plan[me].o + kk, fo + kk, sizeof(short) * 3 * (n - kk));
									got = !settle || mv_track_settle(&pm, me, &n, goal, c->yaw, &runs);
									fn = n;
								} else
									got = true;
								break;
							}
							if (e[2] < zmin - 48)
								break;
						}
					}
					if (pass == 0 && !got)
						break;
					if (pass > 0 && got)
						nb++;
				}
				if (!fn)
					continue;
				if (nb >= 2 || robust <= 0) {
					ok = true;
					n = fn;
					way = 1 + fw;
					keep_nb = -1;
					final_k = k;
				} else if (nb > keep_nb) {
					// the best so far, if none holds on both sides
					keep_nb = nb;
					keep_n = fn;
					keep_k = k;
					keep_way = 1 + fw;
					memcpy(keepc + k, mv_plan[me].c + k, sizeof(mv_cmd_t) * (fn - k));
					memcpy(keepo + k, mv_plan[me].o + k, sizeof(short) * 3 * (fn - k));
				}
				nbs = nb;
			}
		}
		if (!ok && keep_nb >= 0) {
			// (the run before it is the same for all: the plan's first steps)
			final_k = keep_k;
			memcpy(mv_plan[me].c + keep_k, keepc + keep_k, sizeof(mv_cmd_t) * (keep_n - keep_k));
			memcpy(mv_plan[me].o + keep_k, keepo + keep_k, sizeof(short) * 3 * (keep_n - keep_k));
			ok = true;
			n = keep_n;
			way = keep_way;
			nbs = keep_nb;
		}
		if (ok && final_k > 0) {
			memcpy(mv_plan[me].c, prec, sizeof(mv_cmd_t) * final_k);
			memcpy(mv_plan[me].o, preo, sizeof(short) * 3 * final_k);
		}
	}
	if (!ok && run_n) {
		memcpy(mv_plan[me].c, runc, sizeof(mv_cmd_t) * run_n);
		memcpy(mv_plan[me].o, runo, sizeof(short) * 3 * run_n);
		n = run_n;
		way = 0;
		ok = true;
	}
	pm_passent = old_pass;
	if (getenv("DN_POS"))   // TRACK temporary
		gi.dprintf("TRACKPLAN %d c%d move %d found %d strat %d steps %d pmoves %d at %d of %d off %.0f v %.0f best %.0f dz %.0f rise %.0f jk %d kc %d tried %d peak %.0f nbs %d\n", (int)level.framenum, me, logmove, ok, ok ? way : -1, ok ? n : 0, runs,
			s0, tk->n, dist, sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]), best < 1e8f ? best : -1, bestdz, goal[2] - ent->s.origin[2], jk, kc, tried, peak, nbs);
	if (ok) {
		mv_plan[me].n = n;
		mv_plan[me].idx = 0;
		mv_plan[me].on = true;
		mv_plan[me].off_noted = false;
		mv_plan[me].free = false;
	}
	return ok;
}

/*
 * The track's plan from where the bot is on it. A track with two jumps in
 * it - up on a box, then off the box to the ledge - is planned a jump at a
 * time: the first to where the player came down from it, still moving,
 * and the rest from there when the bot is down (the caller comes again).
 * *staged: this plan is not the last.
 */
static qboolean mv_track_plan_staged(edict_t *ent, int me, const mv_track_t *tk, const float *goal, int logmove, qboolean *staged)
{
	*staged = false;
	int s0 = mv_track_at(ent, tk, gi.cvar("bot_track_near", "40", 0)->value, NULL);
	if (s0 < 0)
		return false;
	int last = mv_track_jump_k(tk);
	for (int k = max(s0 - 1, 0); k < last; k++) {
		if (!mv_track_takeoff(tk, k))
			continue;
		int l = mv_track_landing(tk, k);
		if (l < 0 || l > last || l > tk->n - 4 || tk->p[l][2] - tk->p[k][2] < 12)
			break;
		static mv_track_t sub;
		sub = *tk;
		sub.n = l + 2;
		sub.jk1 = 0;
		sub.maxsteps = 0;
		*staged = true;
		return mv_track_plan(ent, me, &sub, tk->p[l], false, logmove);
	}
	return mv_track_plan(ent, me, tk, goal, true, logmove);
}

/*
 * A plan along a track of the caller's - a player's own way up, out of
 * the piece the bot is playing (botlib_opening.c, "bot_climbcare" 6) -
 * with no learned jump about it: the plan's keys under the caller's view.
 * pts: a tenth of a second apart, the last on the landing.
 */
qboolean BOTLIB_TrackPlan(edict_t *ent, const float (*pts)[3], int n, int takeoff, int frames, int logid)
{
	static mv_track_t tk;
	int me = ent - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || n < 4 || mv_bot[me].move >= 0 || (mv_plan[me].on && mv_plan[me].n > mv_plan_steps()) ||
		ent->client->leg_damage || ent->client->ps.pmove.pm_type != PM_NORMAL || !BOTLIB_RealKeys(ent))
		return false;
	if (n > MV_TRACK_N) {
		pts += n - MV_TRACK_N;
		takeoff -= n - MV_TRACK_N;
		n = MV_TRACK_N;
	}
	tk.n = n;
	tk.jk1 = takeoff >= 0 ? takeoff + 1 : 0;
	tk.maxsteps = frames > 0 ? (frames * 5 / 4 + 2) * mv_plan_steps() : 0;
	memcpy(tk.p, pts, sizeof(float) * 3 * n);
	if (!mv_track_plan(ent, me, &tk, tk.p[n - 1], false, logid))
		return false;
	mv_plan[me].free = true;
	mv_plan[me].tried = false;
	mv_plan[me].stage1 = false;
	return true;
}

/*
 * A player's track followed by looking ahead ("bot_opmpc", 2; the
 * openings and the other pieces, botlib_opening.c). The piece's keys were
 * worked out a frame at a time from a model of the movement - friction
 * and acceleration, no world in it - with his jump pressed where his
 * frame said he was off the ground, a tenth of a second coarse. In a hop
 * chain at 500 u/s that is 50 units of where the feet come down; of 111
 * openings lost in four games 103 had gone wrong in the air, beside his
 * line, under a lip he had cleared or over one he had not. Here every
 * frame's keys are chosen by stepping the real player movement from the
 * bot's real state over the next `bot_mpc_h` (4) frames of his track,
 * once for each way of jumping - not at all; pressed from each of the
 * frame's steps on and again whenever the key is free (a hop chain, and a
 * second jump off a lip); pressed at that step once - each steered step by
 * step at where he was at the frame's end, and the one that ends its
 * frames nearest him (height counted double) gives this frame's
 * commands. Next frame the same again from where the bot then is: no
 * plan to come off. The cost is the thinking: up to 17 ways x 4 frames x
 * 8 steps of player movement a bot a frame at 2; at 1 half the takeoff
 * steps and 3 frames; 0 the old keys.
 * pts[h]: where he is at the end of frame h from now. duck: he is crouched.
 */
float BOTLIB_BestPush1(const vec3_t v, const vec3_t vd, qboolean ground, vec3_t wish);

qboolean BOTLIB_TrackFollow(edict_t *ent, const float (*pts)[3], int n, qboolean duck)
{
	int me = ent - g_edicts;
	int level_ = (int)gi.cvar("bot_opmpc", "2", 0)->value;
	if (me < 1 || me > MAX_CLIENTS || level_ <= 0 || n < 1 || mv_bot[me].move >= 0 || (mv_plan[me].on && !mv_plan[me].free) ||
		ent->client->ps.pmove.pm_type != PM_NORMAL || !BOTLIB_RealKeys(ent))
		return false;
	int steps = mv_plan_steps();
	int H = Q_clip((int)gi.cvar("bot_mpc_h", level_ >= 2 ? "4" : "3", 0)->value, 1, 8);
	if (H > n)
		H = n;
	if (steps * H > MV_PLAN_MAX)
		return false;
	pmove_t pm;
	mv_plan_pm(ent, &pm);
	pmove_state_t start = pm.s;
	edict_t *old_pass = pm_passent;
	pm_passent = ent;
	static mv_cmd_t cc[32], bestc[32];
	static short co[32][3], besto[32][3];
	float best = 1e30f;
	int bestcand = -1, runs = 0;
	qboolean touched = ent->groundentity != NULL;   // the no-jump run found ground in its first frame
	int stride = level_ >= 2 ? 1 : 2;
	// cand 0: no jump; 1..steps: pressed from step s on, again whenever free; steps+1..2*steps: pressed at s once
	for (int cand = 0; cand <= 2 * steps; cand++) {
		int s = cand == 0 ? -1 : (cand - 1) % steps;
		qboolean hold = cand >= 1 && cand <= steps;
		if (cand > 0 && !touched && !(hold && s == 0))
			continue;       // in the air all the frame: when to press is no question
		if (cand > 0 && (s % stride))
			continue;
		pm.s = start;
		float err = 0;
		qboolean gnd = ent->groundentity != NULL;
		for (int h = 0; h < H; h++) {
			for (int st = 0; st < steps; st++) {
				int idx = h * steps + st;
				vec3_t o = { pm.s.origin[0] * 0.125f, pm.s.origin[1] * 0.125f, pm.s.origin[2] * 0.125f };
				vec3_t v = { pm.s.velocity[0] * 0.125f, pm.s.velocity[1] * 0.125f, 0 }, vd, wish;
				float left = (steps - st) * (0.001f * 1000 / HZ / steps);
				vd[0] = (pts[h][0] - o[0]) / left;
				vd[1] = (pts[h][1] - o[1]) / left;
				vd[2] = 0;
				float vl = sqrtf(vd[0] * vd[0] + vd[1] * vd[1]);
				if (vl > 900) {
					vd[0] *= 900 / vl;
					vd[1] *= 900 / vl;
				}
				mv_cmd_t c;
				float keys = vl < 12 && gnd ? 0 : BOTLIB_BestPush1(v, vd, gnd, wish);
				c.msec = mv_plan_msec(st);
				c.side = 0;
				if (keys > 0) {
					c.yaw = ANGLE2SHORT(RAD2DEG(atan2f(wish[1], wish[0])));
					c.fwd = keys >= 299 ? SPEED_RUN : (short)keys;
				} else {
					c.yaw = ANGLE2SHORT(RAD2DEG(atan2f(v[1], v[0])));
					c.fwd = 0;
				}
				qboolean press = hold ? idx >= s : idx == s;
				c.up = press && !(pm.s.pm_flags & PMF_JUMP_HELD) ? SPEED_RUN : 0;
				if (!c.up && duck && h == 0 && cand == 0)
					c.up = -SPEED_RUN;
				mv_plan_cmd(&pm, &c);
				gi.Pmove(&pm);
				runs++;
				gnd = pm.groundentity != NULL;
				if (cand == 0 && h == 0 && gnd)
					touched = true;
				if (h == 0) {
					cc[st] = c;
					VectorCopy(pm.s.origin, co[st]);
				}
			}
			float dx = pm.s.origin[0] * 0.125f - pts[h][0], dy = pm.s.origin[1] * 0.125f - pts[h][1], dz = pm.s.origin[2] * 0.125f - pts[h][2];
			err += dx * dx + dy * dy + 4 * dz * dz;
			if (err >= best)
				break;
		}
		if (err < best) {
			best = err;
			bestcand = cand;
			memcpy(bestc, cc, sizeof(mv_cmd_t) * steps);
			memcpy(besto, co, sizeof(short) * 3 * steps);
		}
	}
	pm_passent = old_pass;
	if (bestcand < 0)
		return false;
	memcpy(mv_plan[me].c, bestc, sizeof(mv_cmd_t) * steps);
	memcpy(mv_plan[me].o, besto, sizeof(short) * 3 * steps);
	mv_plan[me].n = steps;
	mv_plan[me].idx = 0;
	mv_plan[me].on = true;
	mv_plan[me].free = true;
	mv_plan[me].off_noted = true;
	mv_plan[me].tried = mv_plan[me].stage1 = false;
	if (getenv("DN_MPC"))   // MPC temporary
		gi.dprintf("MPC %d c%d cand %d err %.0f runs %d gnd %d\n", (int)level.framenum, me, bestcand, sqrtf(best / H), runs, ent->groundentity != NULL);
	return true;
}

qboolean BOTLIB_PlanOn(edict_t *ent)
{
	int me = ent - g_edicts;
	return me >= 1 && me <= MAX_CLIENTS && mv_plan[me].on && mv_plan[me].n > mv_plan_steps();
}

static void mv_pads_load(void)
{
	char path[MAX_OSPATH];
	static char line[24000];
	FILE *f;
	int n = 0;
	cvar_t *game = gi.cvar("game", "action", 0), *botdir = gi.cvar("botdir", "bots", 0);

	mv_pads_free();
	if (!mv.count || gi.cvar("bot_pads", "0", 0)->value <= 0)
		return;
	Q_snprintf(path, sizeof(path), "./%s/%s/nav/%s.pads", game->string[0] ? game->string : "action", botdir->string, level.mapname);
	if (!(f = fopen(path, "r")))
		return;
	mv.pads = calloc(mv.count, sizeof(mv_pad_t));
	while (mv.pads && fgets(line, sizeof(line), f)) {
		// from to box x y z n, then n of fwd side up yaw msec
		char *q = line;
		if (line[0] == '/')
			continue;
		int from = strtol(q, &q, 10), to = strtol(q, &q, 10), box = strtol(q, &q, 10);
		float x = strtof(q, &q), y = strtof(q, &q), z = strtof(q, &q);
		int cn = strtol(q, &q, 10);
		if (cn < 4 || cn > MV_PLAN_MAX || from < 0 || to < 0 || from >= numnodes || to >= numnodes)
			continue;
		int i = mv_find(from, to);
		if (i < 0 || mv.pads[i].n)
			continue;
		mv_cmd_t *c = malloc(sizeof(mv_cmd_t) * cn);
		if (!c)
			break;
		int k;
		for (k = 0; k < cn; k++) {
			char *e;
			c[k].fwd = strtol(q, &e, 10);
			if (e == q)
				break;
			c[k].side = strtol(e, &q, 10);
			c[k].up = strtol(q, &q, 10);
			c[k].yaw = strtol(q, &q, 10);
			c[k].msec = strtol(q, &q, 10);
		}
		if (k < cn) {
			free(c);
			continue;
		}
		VectorSet(mv.pads[i].o, x, y, z);
		mv.pads[i].box = box;
		mv.pads[i].n = cn;
		mv.pads[i].c = c;
		n++;
	}
	fclose(f);
	gi.dprintf("%s: launch pads for %d of the jumps of %s\n", __func__, n, level.mapname);
}

// the pad's commands stepped from where the bot stands: its plan if they
// come down on the landing
static qboolean mv_pad_try(edict_t *ent, int me, const bot_move_t *m, const mv_pad_t *pad)
{
	pmove_t pm;
	mv_plan_pm(ent, &pm);
	edict_t *old_pass = pm_passent;
	pm_passent = ent;
	for (int i = 0; i < pad->n; i++) {
		mv_plan[me].c[i] = pad->c[i];
		mv_plan[me].c[i].msec = mv_plan_msec(i);
		mv_plan_cmd(&pm, &mv_plan[me].c[i]);
		gi.Pmove(&pm);
		VectorCopy(pm.s.origin, mv_plan[me].o[i]);
	}
	pm_passent = old_pass;
	vec3_t e = { pm.s.origin[0] * 0.125f, pm.s.origin[1] * 0.125f, pm.s.origin[2] * 0.125f };
	qboolean ok = pm.groundentity && mv_dist_xy(e, m->b) < 64 && fabsf(e[2] - m->b[2]) < 16;
	if (getenv("DN_POS"))   // PAD temporary
		gi.dprintf("PADTRY %d c%d move %d ok %d off %.0f miss %.0f dz %.0f\n", (int)level.framenum, me, (int)(m - mv.moves), ok, mv_dist_xy(ent->s.origin, pad->o), mv_dist_xy(e, m->b), e[2] - m->b[2]);
	if (ok) {
		mv_plan[me].n = pad->n;
		mv_plan[me].idx = 0;
		mv_plan[me].on = true; mv_plan[me].off_noted = false;
	}
	return ok;
}

static qboolean mv_jump(edict_t *ent, int me, const bot_move_t *m, bot_input_t *bi, usercmd_t *ucmd)
{
	vec3_t d, rel, wish, target0;
	mv_line(m, d);
	VectorSubtract(ent->s.origin, m->a, rel);
	float along = rel[0] * d[0] + rel[1] * d[1];
	float lat = fabsf(rel[0] * d[1] - rel[1] * d[0]);
	float v_along = ent->velocity[0] * d[0] + ent->velocity[1] * d[1];

	if (mv_plan[me].on) {
		// a planned jump playing: its commands are the bot's (the think
		// loop's steps take them); only the view here
		mv_bot[me].phase = MV_FLIGHT;
		return true;
	}
	if (mv_plan[me].stage1 && ent->groundentity) {
		// up on the box by the first plan: the move's jump from here
		mv_plan[me].stage1 = false;
		if (fabsf(ent->s.origin[2] - m->a[2]) > 24) {
			mv_end(me);         // not up there
			return false;
		}
		if (getenv("DN_POS"))   // PLAN temporary
			gi.dprintf("BOXUP %d c%d move %d\n", (int)level.framenum, me, (int)(m - mv.moves));
		if (mv_plan_make(ent, me, m, d, 0)) {
			mv_bot[me].phase = MV_FLIGHT;
			return true;
		}
		// none from standing: the run-up as before, on the box
		mv_bot[me].phase = MV_APPROACH;
		mv_bot[me].tries = 0;
		mv_plan[me].tried = true;
	}
	if (mv_bot[me].track_state == 1 && ent->groundentity && !mv_plan[me].on) {
		// up on the box by the track's first jump: its next from here
		mv_bot[me].track_state = 0;
		mv_bot[me].phase = MV_APPROACH;
		mv_plan[me].tried = false;
	}
	// the players' track through it: joined, and the plan run along it
	if (mv.tracks && mv.tracks[m - mv.moves].n && mv_bot[me].track_state < 2 && mv_bot[me].phase != MV_FLIGHT && BOTLIB_RealKeys(ent) && ent->groundentity && !BOTLIB_DrillPads() &&
		gi.cvar("bot_tracks", "1", 0)->value > 0 && gi.cvar("bot_jumpplan", "1", 0)->value > 0 && ent->client->ps.pmove.pm_type == PM_NORMAL && !lights_camera_action) {
		const mv_track_t *tk = &mv.tracks[m - mv.moves];
		float jd;
		if (!mv_bot[me].track_t0)
			mv_bot[me].track_t0 = level.framenum;
		int at = mv_track_at(ent, tk, 40, &jd);
		if (at >= 0 && level.framenum - mv_bot[me].track_at >= 2) {
			mv_bot[me].track_at = level.framenum;
			mv_bot[me].track_tries++;
			qboolean staged;
			if (mv_track_plan_staged(ent, me, tk, m->b, (int)(m - mv.moves), &staged)) {
				mv_bot[me].phase = MV_FLIGHT;
				mv_plan[me].tried = true;
				if (staged) {
					// up on the box: the rest from there, afresh
					mv_bot[me].track_state = 1;
					mv_bot[me].track_tries = 0;
					mv_bot[me].track_t0 = level.framenum;
				}
				return true;
			}
		}
		if (mv_bot[me].track_tries >= (int)gi.cvar("bot_track_tries", "4", 0)->value || level.framenum - mv_bot[me].track_t0 > 3 * HZ) {
			mv_bot[me].track_state = 2;     // none: as before
		} else {
			// to the track: its point about a second before the landing, or
			// the nearest before that on the bot's floor
			int join = -1;
			float bd = 1e9f;
			for (int k = 0; k <= tk->n - 8; k++) {
				if (fabsf(tk->p[k][2] - ent->s.origin[2]) > 24)
					continue;
				float d = mv_dist_xy(ent->s.origin, tk->p[k]) + (tk->n - 8 - k) * 12;
				if (d < bd) {
					bd = d;
					join = k;
				}
			}
			if (join < 0) {
				mv_bot[me].track_state = 2;
			} else {
				VectorSubtract(tk->p[join], ent->s.origin, wish);
				wish[2] = 0;
				if (VectorNormalize(wish) < 1)
					VectorCopy(d, wish);
				mv_jump_view(ent, m, bi, ucmd, RAD2DEG(atan2f(wish[1], wish[0])));
				mv_keys(bi->viewangles[YAW], wish, ucmd);
				return true;
			}
		}
	}
	ucmd->upmove = 0;
	qboolean down_jump = m->b[2] < m->a[2] - 8;
	qboolean hops = mv_hops(ent, m);
	if (!ent->groundentity && mv_bot[me].hop && mv_bot[me].phase != MV_FLIGHT) {
		// up on a hop of the run-up
		if (mv_bot[me].final && along > -64 && ent->velocity[2] > 100) {
			// it came down on the takeoff and jumped again: the jump itself
			mv_bot[me].hop = mv_bot[me].final = false;
			mv_bot[me].phase = MV_FLIGHT;
		} else {
			// strafing for speed toward the takeoff; where it comes down: on
			// the takeoff, it jumps again as it lands (BOTLIB_MoveJumpHold)
			float g = sv_gravity ? sv_gravity->value : 800, vz = ent->velocity[2], hz = ent->s.origin[2] - m->a[2];
			float tl = (vz + sqrtf(max(vz * vz + 2 * g * hz, 0.0f))) / g;
			float land = along + v_along * tl;
			mv_bot[me].final = lat < MV_TAKEOFF_LAT && land >= -56 && land <= 24;
			vec3_t target;
			VectorMA(m->a, 24, d, target);
			mv_strafe(ent, target, wish);
			mv_jump_view(ent, m, bi, ucmd, RAD2DEG(atan2f(ent->velocity[1], ent->velocity[0])));
			mv_keys(bi->viewangles[YAW], wish, ucmd);
			return true;
		}
	}
	if (ent->groundentity)
		mv_bot[me].hop = mv_bot[me].final = false;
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
		mv_jump_view(ent, m, bi, ucmd, RAD2DEG(atan2f(to[1], to[0])));
		mv_keys(bi->viewangles[YAW], to, ucmd);
		return true;
	}
	if (ent->groundentity)
		mv_bot[me].air = 0;
	if (!ent->groundentity && mv_bot[me].phase == MV_FLIGHT) {
		if (mv_bot[me].was_air && ent->velocity[2] > mv_bot[me].last_vz + 150)
			mv_bot[me].kicked = true;
		mv_bot[me].was_air = true;
		mv_bot[me].last_vz = ent->velocity[2];
	} else if (ent->groundentity) {
		mv_bot[me].was_air = false;
	}
	// a double jump with the players' second press on record: flown at
	// where they touched until its own second jump, then at the landing
	// (the bots' arcs passed beside the ledge the players kick off)
	qboolean to_kick = BOTLIB_RealKeys(ent) && m->kick_frac > 0 && !mv_bot[me].kicked && !mv_bot[me].launched &&
		(m->kick[0] - m->a[0]) * d[0] + (m->kick[1] - m->a[1]) * d[1] > along - 16;
	if (!ent->groundentity) {
		// in the air: strafe toward the landing, gaining speed
		if (mv_bot[me].phase == MV_APPROACH || mv_bot[me].phase == MV_BACKUP_RUN)
			mv_bot[me].phase = MV_FLIGHT;       // went off the edge: make what we can of it
		mv_jump_view(ent, m, bi, ucmd, RAD2DEG(atan2f(ent->velocity[1], ent->velocity[0])));
		// coming down over the landing: the landing's speed already - at
		// the arc's 400-500 u/s the bots bounced off its edge, back up and
		// over the far side, never touching down (10 Dec 2026)
		if (ent->velocity[2] < 0 && mv_dist_xy(ent->s.origin, m->b) < 48 &&
			ent->s.origin[2] > m->b[2] - 4 && ent->s.origin[2] < m->b[2] + 32) {
			float sp = sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]);
			float cap = gi.cvar("bot_dj_landspeed", "160", 0)->value;
			ucmd->forwardmove = ucmd->sidemove = 0;
			if (cap > 0 && sp > cap) {
				if (BOTLIB_RealKeys(ent)) {
					// back against it with the keys, all the air gives
					vec3_t back = { -ent->velocity[0] / sp, -ent->velocity[1] / sp, 0 };
					mv_keys(bi->viewangles[YAW], back, ucmd);
				} else {
					ent->velocity[0] *= cap / sp;
					ent->velocity[1] *= cap / sp;
				}
			}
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
		if (to_kick && gi.cvar("bot_kicksteer", "0", 0)->value > 0) {
			mv_flight(ent, m->kick, wish);
			mv_keys(bi->viewangles[YAW], wish, ucmd);
			return true;
		}
		if (gi.cvar("bot_jumpbrake", "1", 0)->value > 0) {
			float g = sv_gravity->value, vz = ent->velocity[2], hz = ent->s.origin[2] - (m->b[2] + 2);
			if (hz + (vz > 0 ? vz * vz / (2 * g) : 0) >= 0) {
				float T = (vz + sqrtf(max(vz * vz + 2 * g * hz, 0.0f))) / g;
				vec3_t to = { m->b[0] - ent->s.origin[0], m->b[1] - ent->s.origin[1], 0 };
				float sp = sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]);
				float need = VectorLength(to) / max(T, 0.05f);
				if (sp > need && DotProduct(to, ent->velocity) > 0) {
					ucmd->forwardmove = ucmd->sidemove = 0;
					if (BOTLIB_RealKeys(ent)) {
						if (sp > need + 30) {   // back against it with the keys
							vec3_t back = { -ent->velocity[0] / sp, -ent->velocity[1] / sp, 0 };
							mv_keys(bi->viewangles[YAW], back, ucmd);
						}
					} else {
						ent->velocity[0] *= need / sp;
						ent->velocity[1] *= need / sp;
					}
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
		if (!ent->client->leg_damage && !BOTLIB_RealKeys(ent) && (mv_arc(ent, m->b, 24) || mv_arc(ent, m->b, DJ_CLEAR) || mv_arc(ent, m->b, 96))) {
			ucmd->upmove = 0;
			mv_view_ent(ent, bi, ucmd, mv_yaw_to(ent->s.origin, m->b), 0);
			return true;
		}
	}
	if (mv_bot[me].phase == MV_FLIGHT) {
		if (mv_bot[me].launched || (mv_dist_xy(ent->s.origin, m->b) < 96 && ent->s.origin[2] > m->b[2] - 8)) {
			// down from a launch (or any jump, on its landing): a player lands and stops on the roof;
			// at the launch's speed the bots ran on off the far side
			float sp = sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]);
			float cap = gi.cvar("bot_dj_landspeed", "160", 0)->value;
			if (cap > 0 && sp > cap && !BOTLIB_RealKeys(ent)) {    // (keys: the ground's friction)
				ent->velocity[0] *= cap / sp;
				ent->velocity[1] *= cap / sp;
			}
		}
		mv_end(me);         // down again: done, made or not
		return false;
	}

	// wandered off it, or on another floor over or under the takeoff: let
	// it go, no failure of the jump's (they ran out the 6 s, 10 Dec 2026)
	if (mv_dist_xy(ent->s.origin, m->a) > (hops ? MV_HOP_BACK + 120 : MV_WANDER) || fabsf(ent->s.origin[2] - m->a[2]) > MV_FLOOR_Z) {
		mv_drop(me);
		return false;
	}
	// near the takeoff, an arc clear from here: off from where it stands -
	// a double jump at once, a jump once the run-up has failed (a takeoff
	// up a ledge, say, the run-up never reached)
	if (mv_dist_xy(ent->s.origin, m->a) < MV_LAUNCH_NEAR && (m->z2 > 0 || mv_bot[me].tries >= 1) && mv_dj_launch(ent, m)) {
		ucmd->upmove = 0;
		mv_bot[me].phase = MV_FLIGHT;
		mv_view_ent(ent, bi, ucmd, mv_yaw_to(ent->s.origin, m->b), 0);
		// no keys on the launch: the air acceleration added a fifth to the
		// arc's speed (143 u/s aimed, 172 flown) and carried the bots past
		// the landing and off the far side of the boxes
		ucmd->forwardmove = ucmd->sidemove = 0;
		return true;
	}

	// the takeoff up on a box or a ledge over the floor it stands on: the
	// old launch put it up there from below; by the keys it is a jump of
	// its own first, not this one's run-up. Failed (three, and the bots
	// take another way: mv_end unlinks it)
	// (once a run-up has been tried: a bot on the stairs up to it is on its way)
	// its launch pad: there, stopped, and the pad's commands tried
	if (mv.pads && mv.pads[m - mv.moves].n && mv_bot[me].pad_state < 2 && BOTLIB_RealKeys(ent) && ent->groundentity && !BOTLIB_DrillPads() &&
		gi.cvar("bot_pads", "0", 0)->value > 0 && ent->client->ps.pmove.pm_type == PM_NORMAL && !lights_camera_action) {
		const mv_pad_t *pad = &mv.pads[m - mv.moves];
		float dist = mv_dist_xy(ent->s.origin, pad->o), sp = sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]);
		if (!mv_bot[me].pad_t0)
			mv_bot[me].pad_t0 = level.framenum;
		if (fabsf(ent->s.origin[2] - pad->o[2]) > 24 || dist > 400 || level.framenum - mv_bot[me].pad_t0 > 4 * HZ) {
			mv_bot[me].pad_state = 2;       // not to be had: as before
			if (getenv("DN_POS"))   // PAD temporary
				gi.dprintf("PADOUT %d c%d move %d dist %.0f dz %.0f age %d\n", (int)level.framenum, me, (int)(m - mv.moves), dist, ent->s.origin[2] - pad->o[2], (int)level.framenum - mv_bot[me].pad_t0);
		} else if (dist <= gi.cvar("bot_pad_near", "10", 0)->value && sp < 20) {
			mv_bot[me].pad_state = 2;
			mv_plan[me].tried = true;
			if (mv_pad_try(ent, me, m, pad)) {
				mv_bot[me].phase = MV_FLIGHT;
				return true;
			}
			mv_plan[me].tried = false;
		} else {
			// to it: flat out, then coasting, then steps
			VectorSubtract(pad->o, ent->s.origin, wish);
			wish[2] = 0;
			VectorNormalize(wish);
			mv_jump_view(ent, m, bi, ucmd, mv_yaw_to(ent->s.origin, m->a));
			float stop = sp * sp / 2400 + sp * 0.1f;    // about what friction takes to stand
			if (dist > stop + 6 && !(dist < 40 && sp > 140))
				mv_keys(bi->viewangles[YAW], wish, ucmd);
			else
				ucmd->forwardmove = ucmd->sidemove = 0;
			return true;
		}
	}
	/*
	 * A takeoff up on a box, come to by the players in mid-rise off the
	 * floor below ("bot_boxleg", 1; m->pre, an/pretake.py: a median 75
	 * away and 45 under it, left at 304 u/s 0.3 s before): the climb is
	 * one motion of theirs, floor - box - ledge, and from a stand on the
	 * box its landing (a median 98 over it where no plan was found) is out
	 * of a jump's reach. Planned from where the bot happened to stand
	 * under it, 44% of the searches found one. So: to behind their floor
	 * takeoff on their line, a run at it, and the plan from there.
	 */
	if (BOTLIB_RealKeys(ent) && ent->groundentity && m->pre_n > 0 && mv_bot[me].boxleg < 2 && m->a[2] - ent->s.origin[2] > 24 &&
		fabsf(ent->s.origin[2] - m->pre[2]) < 24 && gi.cvar("bot_boxleg", "1", 0)->value > 0 && gi.cvar("bot_jumpplan", "1", 0)->value > 0 &&
		!mv_plan[me].tried && ent->client->ps.pmove.pm_type == PM_NORMAL && !lights_camera_action) {
		vec3_t dp = { m->a[0] - m->pre[0], m->a[1] - m->pre[1], 0 }, start;
		VectorNormalize(dp);
		float ap = (ent->s.origin[0] - m->pre[0]) * dp[0] + (ent->s.origin[1] - m->pre[1]) * dp[1];
		float lp = fabsf((ent->s.origin[0] - m->pre[0]) * dp[1] - (ent->s.origin[1] - m->pre[1]) * dp[0]);
		float vp = ent->velocity[0] * dp[0] + ent->velocity[1] * dp[1];
		float sp = sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]);
		float back = gi.cvar("bot_boxleg_back", "110", 0)->value;
		VectorMA(m->pre, -back, dp, start);
		start[2] = ent->s.origin[2];
		if (mv_bot[me].boxleg == 0) {
			mv_bot[me].stall = sp < 40 ? mv_bot[me].stall + 1 : 0;
			if ((ap < -back + 30 && lp < 24) || mv_bot[me].stall > 5) {
				mv_bot[me].boxleg = 1;
				mv_bot[me].stall = 0;
			} else {
				VectorCopy(start, target0);
				goto steer0;
			}
		}
		// at it: planned a step or two short of where they left the floor
		if (lp < 24 && vp >= 180 && ap > -(vp / HZ) - 50 && ap <= 8) {
			mv_plan[me].tried = true;
			mv_bot[me].boxleg = 2;
			qboolean ok = mv_plan_make(ent, me, m, d, 4);
			if (getenv("DN_POS"))   // BOXLEG temporary
				gi.dprintf("BOXLEG %d c%d move %d found %d ap %.0f lp %.0f v %.0f\n", (int)level.framenum, me, (int)(m - mv.moves), ok, ap, lp, vp);
			if (ok) {
				mv_bot[me].phase = MV_FLIGHT;
				return true;
			}
			mv_plan[me].tried = false;      // none: as before, from here
		} else if (ap > 8 || (lp > 40 && ap > -40)) {
			mv_bot[me].boxleg = 2;          // past it, or beside it: as before
			if (getenv("DN_POS"))   // BOXLEG temporary
				gi.dprintf("BOXLEG %d c%d move %d missed ap %.0f lp %.0f v %.0f\n", (int)level.framenum, me, (int)(m - mv.moves), ap, lp, vp);
		} else {
			VectorMA(m->pre, 24, dp, target0);
			goto steer0;
		}
	}
	if (0) {
steer0:
		VectorSubtract(target0, ent->s.origin, wish);
		wish[2] = 0;
		if (VectorNormalize(wish) < 1)
			VectorCopy(d, wish);
		mv_jump_view(ent, m, bi, ucmd, RAD2DEG(atan2f(wish[1], wish[0])));
		mv_keys(bi->viewangles[YAW], wish, ucmd);
		return true;
	}
	if (BOTLIB_RealKeys(ent) && ent->groundentity && m->a[2] - ent->s.origin[2] > 24 && mv_dist_xy(ent->s.origin, m->a) < 260) {
		// planned as two jumps, from far enough back for a run-up to the first
		if (gi.cvar("bot_jumpplan", "1", 0)->value > 0 && !mv_plan[me].tried && ent->client->ps.pmove.pm_type == PM_NORMAL &&
			!lights_camera_action && mv_dist_xy(ent->s.origin, m->a) > 40) {
			mv_plan[me].tried = true;
			if (mv_plan_make(ent, me, m, d, 1)) {
				mv_bot[me].phase = MV_FLIGHT;
				return true;
			}
			if (gi.cvar("bot_boxstage", "1", 0)->value > 0 && mv_plan_make(ent, me, m, d, 2)) {
				mv_plan[me].stage1 = true;
				mv_bot[me].phase = MV_FLIGHT;
				return true;
			}
		}
		if (mv_bot[me].tries >= 1 || mv_plan[me].tried) {
			mv_end(me);
			return false;
		}
	}
	vec3_t target;
	float back = hops ? MV_HOP_BACK : MV_BACKUP;
	/*
	 * The players' curve in ("bot_runup" 2), in place of the straight
	 * run-up backed up to behind the takeoff: from the point of it the bot
	 * is at already, or its start (no further than "bot_runup_far", 220,
	 * from the takeoff), point by point to the last, and from there the
	 * run through the takeoff as before - the plan, the jump.
	 */
	qboolean curved = !hops && m->curve_n == 5 && m->run_n > 0 && gi.cvar("bot_runup", "0", 0)->value >= 2 && BOTLIB_RealKeys(ent);
	if (curved) {
		int s0 = 0;
		while (s0 < 4 && mv_dist_xy(m->curve[s0], m->a) > gi.cvar("bot_runup_far", "220", 0)->value)
			s0++;
		if (mv_bot[me].cidx < 0) {
			// at it already: on from there
			int near = -1;
			float nd = 56;
			for (int k = s0; k < 5; k++) {
				float dk = mv_dist_xy(ent->s.origin, m->curve[k]);
				if (dk < nd && along < -24) {
					nd = dk;
					near = k;
				}
			}
			mv_bot[me].cidx = near >= 0 ? near + 1 : s0;
			mv_bot[me].phase = near >= 0 ? MV_APPROACH : MV_BACKUP_RUN;
			if (getenv("DN_POS"))   // CURVE temporary
				gi.dprintf("CURVE %d c%d move %d join %d of %d dist %.0f\n", (int)level.framenum, me, (int)(m - mv.moves), near, s0, mv_dist_xy(ent->s.origin, m->a));
		}
		if (mv_bot[me].phase == MV_BACKUP_RUN) {
			// to its start (stood still on the way, a wall: from here)
			float sp = sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]);
			mv_bot[me].stall = sp < 40 ? mv_bot[me].stall + 1 : 0;
			if (mv_dist_xy(ent->s.origin, m->curve[s0]) < 28 || mv_bot[me].stall > 5) {
				mv_bot[me].phase = MV_APPROACH;
				mv_bot[me].stall = 0;
				mv_bot[me].cidx = s0 + 1;
			} else {
				VectorCopy(m->curve[s0], target);
				goto steer;
			}
		}
		// along it: a point is passed within 36, or once it is behind
		while (mv_bot[me].phase == MV_APPROACH && mv_bot[me].cidx < 5) {
			const float *c = m->curve[mv_bot[me].cidx], *n = mv_bot[me].cidx < 4 ? m->curve[mv_bot[me].cidx + 1] : m->a;
			float ahead = (c[0] - ent->s.origin[0]) * (n[0] - c[0]) + (c[1] - ent->s.origin[1]) * (n[1] - c[1]);
			if (mv_dist_xy(ent->s.origin, c) < 36 || ahead < 0)
				mv_bot[me].cidx++;
			else
				break;
		}
		if (mv_bot[me].phase == MV_APPROACH && mv_bot[me].cidx < 5 && along < -24) {
			VectorCopy(m->curve[mv_bot[me].cidx], target);
			goto steer;
		}
	}
	if (mv_bot[me].phase == MV_BACKUP_RUN) {
		VectorMA(m->a, -back, d, target);
		// stood still backing up (a wall behind): the run from here
		float sp = sqrtf(ent->velocity[0] * ent->velocity[0] + ent->velocity[1] * ent->velocity[1]);
		mv_bot[me].stall = sp < 40 ? mv_bot[me].stall + 1 : 0;
		if ((along < -back + 24 && lat < MV_TAKEOFF_LAT) || mv_bot[me].stall > 5) {
			mv_bot[me].phase = MV_APPROACH;
			mv_bot[me].stall = 0;
			VectorCopy(m->a, target);
		}
	} else if (hops && along <= -24 && lat < MV_TAKEOFF_LAT && v_along >= 200 && along + v_along * MV_HOP_TIME <= 16) {
		// faster than it runs: a hop on toward the takeoff, strafed for speed
		ucmd->upmove = SPEED_RUN;
		mv_bot[me].hop = true;
		mv_view_ent(ent, bi, ucmd, mv_yaw_to(ent->s.origin, m->a), 0);
		mv_keys(bi->viewangles[YAW], d, ucmd);
		return true;
	} else if (BOTLIB_RealKeys(ent) && gi.cvar("bot_jumpplan", "1", 0)->value > 0 && !mv_plan[me].tried && ent->groundentity &&
			   ent->client->ps.pmove.pm_type == PM_NORMAL && !lights_camera_action &&
			   lat < MV_TAKEOFF_LAT && v_along >= 150 && along <= 24 && along > -(v_along / HZ) - 60 &&
			   // one plan a run-up: a search that fails is the whole budget
			   // (8000 steps of the player movement, 16-40 ms on the server),
			   // and run again each frame of the run-up it was two or three
			   // such frames on end for one found in 22 (bot_planretry 1)
			   (mv_plan[me].tried = gi.cvar("bot_planretry", "0", 0)->value <= 0, mv_plan_make(ent, me, m, d, 0))) {
		mv_bot[me].phase = MV_FLIGHT;
		return true;
	} else if (along > -24) {
		if (BOTLIB_RealKeys(ent))
			mv_plan[me].tried = true;   // one plan a run-up; none found: as before
		qboolean launched = lat < MV_TAKEOFF_LAT && m->z2 > 0 && mv_dj_launch(ent, m);
		if (launched || (lat < MV_TAKEOFF_LAT && v_along >= m->speed * 0.92f)) {
			// on the line and fast enough: jump (a launched one is off already:
			// a jump pressed on top would add the game's 270 to the arc)
			ucmd->upmove = launched ? 0 : SPEED_RUN;
			mv_bot[me].phase = MV_FLIGHT;
			mv_view_ent(ent, bi, ucmd, mv_yaw_to(m->a, m->b), 0);
			if (launched)
				ucmd->forwardmove = ucmd->sidemove = 0;     // (as above)
			else
				mv_keys(bi->viewangles[YAW], d, ucmd);
			return true;
		}
		if (getenv("DN_POS"))   // RUNUP temporary: why the run-up was no jump
			gi.dprintf("RUNUP %d c%d move %d z2 %.0f try %d lat %.0f along %.0f v %.0f need %.0f age %d planned %d\n", (int)level.framenum, me, (int)(m - mv.moves), m->z2,
				mv_bot[me].tries, lat, along, v_along, m->speed * 0.92f, (int)level.framenum - mv_bot[me].started, mv_plan[me].tried);
		if (++mv_bot[me].tries > MV_TRIES) {
			mv_end(me);
			return false;
		}
		mv_bot[me].phase = MV_BACKUP_RUN;
		mv_plan[me].tried = false;
		VectorMA(m->a, -back, d, target);
		if (curved) {
			int s0 = 0;
			while (s0 < 4 && mv_dist_xy(m->curve[s0], m->a) > gi.cvar("bot_runup_far", "220", 0)->value)
				s0++;
			VectorCopy(m->curve[s0], target);
			mv_bot[me].cidx = s0;
		}
	} else if (lat > MV_TAKEOFF_LAT && along > -back) {
		VectorMA(m->a, -back, d, target);      // line up behind it
	} else {
		VectorMA(m->a, 24, d, target);              // run through the takeoff
	}
steer:
	VectorSubtract(target, ent->s.origin, wish);
	wish[2] = 0;
	if (VectorNormalize(wish) < 1)
		VectorCopy(d, wish);
	mv_jump_view(ent, m, bi, ucmd, RAD2DEG(atan2f(wish[1], wish[0])));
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
			mv_bot[me].reach = false;
			return true;
		}
	}
	// over the head: the facing, and a jump to catch it
	if (ent->groundentity && gi.cvar("bot_ladderjump", "1", 0)->value > 0)
		for (float dz = 16; dz <= 48; dz += 16)
			for (int k = 0; k < n; k++)
				if (mv_on_ladder_at(ent, tries[k], dz)) {
					mv_bot[me].yaw = tries[k];
					mv_bot[me].reach = true;
					return false;
				}
	return false;
}

// forward into the ladder, in keys for the view the bot has this frame: it
// turns 45 degrees a frame at most, and "forward" pressed before it had
// come round pushed the bot off the ladder, or along it
static void mv_press(edict_t *ent, float yaw, bot_input_t *bi, usercmd_t *ucmd)
{
	ucmd->forwardmove = SPEED_RUN;
	ucmd->sidemove = 0;
	if (gi.cvar("bot_ladderkeys", "1", 0)->value > 0) {
		vec3_t in = { cosf(DEG2RAD(yaw)), sinf(DEG2RAD(yaw)), 0 };
		mv_keys(bi->viewangles[YAW], in, ucmd);
	}
}

// a body at (x, y) over the landing's height comes down on floor there
static qboolean mv_floor_at(edict_t *ent, float x, float y, float z)
{
	vec3_t from = { x, y, z + 4 }, to = { x, y, z - 12 };
	// (a foothold, not the edge of it just touched: a narrower body)
	static const vec3_t mins = { -10, -10, -24 }, maxs = { 10, 10, 32 };
	trace_t whole = gi.trace(from, ent->mins, ent->maxs, from, ent, MASK_PLAYERSOLID);
	trace_t tr = gi.trace(from, (float *)mins, (float *)maxs, to, ent, MASK_PLAYERSOLID);
	return !whole.startsolid && !tr.startsolid && tr.fraction < 1 && tr.plane.normal[2] >= 0.7f;
}

// where to come down off the top: where the players got off - or, with no
// floor under that (the spot over the ladder itself, as they went on over
// its edge), on over the edge the way the bot climbs, or toward the node
// they went to. Steered at a spot in the air, the bots dropped back down
static void mv_ladder_off(edict_t *ent, int me, const bot_move_t *m, vec3_t out)
{
	VectorCopy(m->b, out);
	if (gi.cvar("bot_laddertop", "1", 0)->value <= 0 || mv_floor_at(ent, m->b[0], m->b[1], m->b[2]))
		return;
	float yaws[2] = { mv_bot[me].yaw, mv_bot[me].yaw };
	if (m->to >= 0 && m->to < numnodes)
		yaws[1] = mv_yaw_to(m->b, nodes[m->to].origin);
	for (int k = 0; k < 2; k++)
		for (float d = 12; d <= 36; d += 12) {
			float x = m->b[0] + cosf(DEG2RAD(yaws[k])) * d, y = m->b[1] + sinf(DEG2RAD(yaws[k])) * d;
			if (mv_floor_at(ent, x, y, m->b[2])) {
				out[0] = x;
				out[1] = y;
				return;
			}
		}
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
	// (from any side of it: across a pole from where the players held on is
	// 40 off that spot, and the bot pushed at the pole from there for good)
	if (!on && dist < 56 && !at_top)
		on = mv_find_facing(ent, me, m);

	if (getenv("DN_POS") && up && dist < 64 && 1)    // LAD temporary
		gi.dprintf("LAD %d c%d move %d at %.0f %.0f %.0f a %.0f %.0f %.0f dist %.0f on %d found %d reach %d gnd %d vel %.0f %.0f %.0f yaw %.0f view %.0f fwd %d up %d\n", (int)level.framenum, me, mv_bot[me].move,
			ent->s.origin[0], ent->s.origin[1], ent->s.origin[2], m->a[0], m->a[1], m->a[2], dist, on, mv_bot[me].found, mv_bot[me].reach, ent->groundentity != NULL,
			ent->velocity[0], ent->velocity[1], ent->velocity[2], mv_bot[me].yaw, bi->viewangles[YAW], ucmd->forwardmove, ucmd->upmove);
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
			vec3_t offat;
			mv_ladder_off(ent, me, m, offat);
			mv_flight(ent, offat, wish);
			float to_yaw = mv_yaw_to(ent->s.origin, offat);
			if (gi.cvar("bot_ladderoff", "1", 0)->value > 0) {
				// the player movement holds a body to the ladder for as long
				// as its view has one ahead: a landing part way up, off to
				// the side, had the bots look along the ladder at it and
				// hang there till the move timed out. The nearest way to
				// look that lets go of it, and the keys for the view it has
				for (int k = 0; k <= 12; k++) {
					float d = (k + 1) / 2 * 15 * (k & 1 ? 1 : -1);
					if (!mv_on_ladder(ent, to_yaw + d)) {
						to_yaw += d;
						break;
					}
				}
				mv_view_ent(ent, bi, ucmd, to_yaw, 0);
				mv_keys(bi->viewangles[YAW], wish, ucmd);
				ucmd->upmove = 0;
				return true;
			}
			mv_view_ent(ent, bi, ucmd, to_yaw, 0);
			mv_keys(to_yaw, wish, ucmd);
			ucmd->upmove = 0;
			return true;
		}
		if (!on && mv_bot[me].reach && dist < 56) {
			// jump to it, pushing in: caught in the air, the climb starts
			mv_view_ent(ent, bi, ucmd, mv_bot[me].yaw, -30);
			mv_press(ent, mv_bot[me].yaw, bi, ucmd);
			ucmd->upmove = ent->groundentity ? SPEED_RUN : 0;
			if (ent->groundentity && ent->velocity[2] <= 0)
				mv_bot[me].reach = false;   // looked for again next frame
			else if (!ent->groundentity && mv_on_ladder(ent, mv_bot[me].yaw))
				mv_bot[me].found = true;
			return true;
		}
		if (!on) {
			// to the pole, facing it; slow near it, not to slide past
			VectorSubtract(pole, ent->s.origin, wish);
			wish[2] = 0;
			VectorNormalize(wish);
			mv_view_ent(ent, bi, ucmd, RAD2DEG(atan2f(wish[1], wish[0])), 0);
			mv_keys(bi->viewangles[YAW], wish, ucmd);
			if (dist < 48) {
				ucmd->forwardmove *= 0.3f;
				ucmd->sidemove *= 0.3f;
			}
			return true;
		}
		// a body just over its head on the ladder: down a little and let
		// him get off it. Pushed up into his feet neither of the two could
		// move, and both hung there till their moves timed out
		if (gi.cvar("bot_ladderwait", "1", 0)->value > 0) {
			vec3_t over = { ent->s.origin[0], ent->s.origin[1], ent->s.origin[2] + 24 };
			trace_t tr = gi.trace(ent->s.origin, ent->mins, ent->maxs, over, ent, MASK_PLAYERSOLID);
			if (tr.fraction < 1 && tr.ent && tr.ent->client) {
				mv_view_ent(ent, bi, ucmd, mv_bot[me].yaw, 30);
				mv_press(ent, mv_bot[me].yaw, bi, ucmd);
				if (ent->groundentity)
					ucmd->forwardmove = ucmd->sidemove = 0;
				ucmd->upmove = 0;
				return true;
			}
		}
		// on it: look up and push into it - the player movement climbs a
		// ladder ahead with the view 15 up or more (holding jump instead
		// would jump off the ground first)
		mv_view_ent(ent, bi, ucmd, mv_bot[me].yaw, -30);
		mv_press(ent, mv_bot[me].yaw, bi, ucmd);
		ucmd->upmove = 0;
		return true;
	}

	// down: off the edge at the ladder, facing it, then down it
	// (the landing's height, not where they held on: the floor up there can
	// be under that, and the climb down was over before it began)
	if (ent->groundentity && ent->s.origin[2] < m->b[2] + 24) {
		mv_end(me);             // at the bottom
		return false;
	}
	VectorSubtract(pole, ent->s.origin, wish);
	wish[2] = 0;
	VectorNormalize(wish);
	if (on) {
		// on it: look down and push into it to go down
		mv_view_ent(ent, bi, ucmd, mv_bot[me].yaw, 30);
		mv_press(ent, mv_bot[me].yaw, bi, ucmd);
		return true;
	}
	if (ent->groundentity && dist < 24) {
		// on the ledge at the ladder, and none to hold on to from there:
		// off it toward the landing
		VectorSubtract(m->b, ent->s.origin, wish);
		wish[2] = 0;
		VectorNormalize(wish);
	}
	float yaw = RAD2DEG(atan2f(wish[1], wish[0]));
	mv_view_ent(ent, bi, ucmd, yaw, 0);
	mv_keys(gi.cvar("bot_ladderkeys", "1", 0)->value > 0 ? bi->viewangles[YAW] : yaw, wish, ucmd);
	return true;
}

/*
 * A ladder in a round's opening played back (botlib_opening.c): the same
 * climb, with the recorded player's place on it and off it in place of a
 * nav move's. No move of the nav's: nothing counted, no link at stake.
 */
static struct {
	qboolean    on;
	bot_move_t  m;
} mv_own[MAX_CLIENTS + 1];

void BOTLIB_LadderBegin(edict_t *ent, const vec3_t a, const vec3_t b, float z2, float yaw)
{
	int me = ent - g_edicts;
	memset(&mv_bot[me], 0, sizeof(mv_bot[me]));
	mv_bot[me].move = -1;
	mv_plan[me].on = false;
	memset(&mv_own[me].m, 0, sizeof(mv_own[me].m));
	mv_own[me].m.kind = BOT_MOVE_LADDER_UP;
	mv_own[me].m.from = mv_own[me].m.to = INVALID;
	VectorCopy(a, mv_own[me].m.a);
	VectorCopy(b, mv_own[me].m.b);
	mv_own[me].m.z2 = z2;
	mv_own[me].m.yaw = yaw;
	mv_own[me].on = true;
}

// false: up, and off it
qboolean BOTLIB_LadderRun(edict_t *ent, bot_input_t *bi, usercmd_t *ucmd)
{
	int me = ent - g_edicts;
	if (!mv_own[me].on)
		return false;
	if (mv_ladder(ent, me, &mv_own[me].m, bi, ucmd))
		return true;
	mv_own[me].on = false;
	return false;
}

void BOTLIB_LadderEnd(edict_t *ent)
{
	mv_own[ent - g_edicts].on = false;
}

qboolean BOTLIB_LadderOn(edict_t *ent)
{
	int me = ent - g_edicts;
	return me >= 1 && me <= MAX_CLIENTS && mv_own[me].on;
}

// may the view be anywhere: not on a ladder or stepping on to it (it is
// climbed by the view on it)
qboolean BOTLIB_MoveViewFree(edict_t *ent)
{
	int me = ent - g_edicts;
	if (BOTLIB_LadderOn(ent))
		return false;
	if (me < 1 || me > MAX_CLIENTS || !mv.count || mv_bot[me].move < 0 || mv_bot[me].move >= mv.count)
		return true;
	const bot_move_t *m = &mv.moves[mv_bot[me].move];
	return m->kind == BOT_MOVE_JUMP || (ent->groundentity && mv_dist_xy(ent->s.origin, m->a) > 72);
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

// Whether the feet touch something to jump off within the next frame and
// a bit (0.125 s): ground under the flight, or a ledge's top the movement
// steps up onto - what a player's second press is timed to
static qboolean mv_touch_soon(edict_t *ent, vec3_t at)
{
	float g = sv_gravity ? sv_gravity->value : 800;
	vec3_t pos, vel, next;
	VectorCopy(ent->s.origin, pos);
	VectorCopy(ent->velocity, vel);
	for (int i = 0; i < 5; i++) {
		const float dt = 0.025f;
		vel[2] -= g * dt;
		VectorMA(pos, dt, vel, next);
		trace_t tr = gi.trace(pos, ent->mins, ent->maxs, next, ent, MASK_PLAYERSOLID);
		if (tr.startsolid)
			return false;
		if (tr.fraction < 1) {
			VectorCopy(tr.endpos, at);
			if (tr.plane.normal[2] >= 0.7f)
				return true;
			// a wall: a top within a step of the feet is stepped onto
			vec3_t up = { pos[0], pos[1], pos[2] + STEPSIZE }, upnext = { next[0], next[1], next[2] + STEPSIZE }, down;
			trace_t tu = gi.trace(up, ent->mins, ent->maxs, upnext, ent, MASK_PLAYERSOLID);
			if (!tu.startsolid && tu.fraction == 1) {
				VectorSet(down, upnext[0], upnext[1], upnext[2] - STEPSIZE - 1);
				trace_t td = gi.trace(upnext, ent->mins, ent->maxs, down, ent, MASK_PLAYERSOLID);
				if (td.fraction < 1 && td.plane.normal[2] >= 0.7f) {
					VectorCopy(td.endpos, at);
					return true;
				}
			}
			return false;
		}
		VectorCopy(next, pos);
	}
	return false;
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
	if (m->kind == BOT_MOVE_JUMP && mv_bot[me].final && mv_bot[me].phase != MV_FLIGHT)
		return true;    // the run-up's last hop: off again as it lands on the takeoff
	if (m->kind != BOT_MOVE_JUMP || m->z2 <= 0 || mv_bot[me].phase != MV_FLIGHT || mv_bot[me].launched)
		return false;
	if (BOTLIB_RealKeys(ent)) {
		// the players' double jump is a second press the moment the feet
		// touch on the way - a ledge's top while rising, or the floor
		// midway (two thirds of theirs, at the takeoff's height, a third
		// of the way over): held, the step that touches jumps again at
		// once. Let go only over the landing itself
		// over the landing, or along the line no further than 64 short of it
		vec3_t d = { m->b[0] - m->a[0], m->b[1] - m->a[1], 0 };
		float len = VectorNormalize(d);
		float along = (ent->s.origin[0] - m->a[0]) * d[0] + (ent->s.origin[1] - m->a[1]) * d[1];
		if (gi.cvar("bot_jumptap", "1", 0)->value <= 0)
			return along < len - 64 && !(mv_dist_xy(ent->s.origin, m->b) < 72 && ent->s.origin[2] > m->b[2] - 8);
		// key up through the air; down for the frame the feet will touch
		// in - unless that touch is the landing itself (its floor, near
		// it): one short of it, on the floor below a higher landing, is
		// jumped on from as the players do
		vec3_t at;
		if (!mv_touch_soon(ent, at))
			return false;
		(void)along;
		return !(at[2] > m->b[2] - 12 && mv_dist_xy(at, m->b) < 96);
	}
	return ent->velocity[2] > -50 && ent->s.origin[2] < m->b[2] - 8;
}

// a jump move let go before its takeoff (a fight comes first): true if
// one was, on the ground still and not yet off
qboolean BOTLIB_MoveYield(edict_t *ent)
{
	int me = ent - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || !mv.count || mv_bot[me].move < 0 || !ent->groundentity)
		return false;
	if (mv_plan[me].on && mv_plan[me].idx > 0)
		return false;   // a planned run-up under way: its takeoff is close
	if (mv_bot[me].phase == MV_FLIGHT)
		return false;
	mv_plan[me].on = false;
	mv_drop(me);
	return true;
}

qboolean BOTLIB_MoveBusy(edict_t *ent)
{
	int me = ent - g_edicts;
	return me >= 1 && me <= MAX_CLIENTS && mv.count > 0 && mv_bot[me].move >= 0 && mv_bot[me].move < mv.count;
}

/*
 * The jump drill ("bot_jumpdrill" 1; 2: every jump, not the double ones
 * alone), for the record of what the bots make of the players' jumps: no
 * fights, no pieces of the players' - each bot is put on a node 250-600
 * from a jump's takeoff on its floor, given the landing's node for a
 * goal over the jump's link, and the jump's end (or 14 s) is written as
 * a DRILL line; then the next jump of the list. Nothing is unlinked.
 */
static struct { int move, start, until, node; float dist; qboolean began; } drill[MAX_CLIENTS + 1];
static int drill_next;
static struct { int move, cand, stage, at; vec3_t spot; int box; } dpad[MAX_CLIENTS + 1];
static qboolean dpad_tick(edict_t *ent, int me);

qboolean BOTLIB_DrillOn(void)
{
	static cvar_t *cv;
	if (!cv)
		cv = gi.cvar("bot_jumpdrill", "0", 0);
	return cv->value > 0;
}

static void drill_note(int me, int i, qboolean made, int age)
{
	if (me < 1 || me > MAX_CLIENTS || drill[me].move != i || drill[me].until <= 0)
		return;
	const bot_move_t *m = &mv.moves[i];
	gi.dprintf("DRILL %d c%d move %d z2 %.0f made %d age %d total %d startdist %.0f rise %.0f across %.0f players %d pre %d run %d\n", (int)level.framenum, me, i, m->z2, made, age,
		(int)level.framenum - drill[me].start, drill[me].dist, m->b[2] - m->a[2], mv_dist_xy(m->a, m->b), m->count, m->pre_n, m->run_n);
	drill[me].until = 0;
}

qboolean BOTLIB_DrillTick(edict_t *ent)
{
	int me = ent - g_edicts;
	if (!BOTLIB_DrillOn() || me < 1 || me > MAX_CLIENTS)
		return false;
	mv_load();
	if (!mv.count || ent->health <= 0 || ent->solid == SOLID_NOT || lights_camera_action || !team_round_going) {
		drill[me].until = 0;
		if (dpad[me].stage)
			dpad[me].stage = 0;
		return true;
	}
	if (BOTLIB_DrillPads())
		return dpad_tick(ent, me);
	if (drill[me].until > 0) {
		const bot_move_t *m = &mv.moves[drill[me].move];
		if (mv_bot[me].move == drill[me].move)
			drill[me].began = true;
		if (level.framenum > drill[me].until) {
			gi.dprintf("DRILL %d c%d move %d z2 %.0f made -1 age 0 total %d startdist %.0f rise %.0f across %.0f players %d pre %d run %d began %d\n", (int)level.framenum, me, drill[me].move, m->z2,
				(int)level.framenum - drill[me].start, drill[me].dist, m->b[2] - m->a[2], mv_dist_xy(m->a, m->b), m->count, m->pre_n, m->run_n, drill[me].began);
			drill[me].until = 0;
			mv_drop(me);
		} else {
			// kept on its way (the bot library picks goals of its own)
			if (mv_bot[me].move < 0 && !mv_plan[me].on && ent->bot.goal_node != m->to && ent->groundentity) {
				if (BOTLIB_CanGotoNode(ent, m->to, false)) {
					ent->bot.goal_node = m->to;
					ent->bot.state = BOT_MOVE_STATE_MOVE;
				}
			}
			return true;
		}
	}
	if (!ent->groundentity || mv_bot[me].move >= 0 || mv_plan[me].on)
		return true;
	// the next jump, and a node to start from
	float all = gi.cvar("bot_jumpdrill", "0", 0)->value;
	for (int tries = 0; tries < 6; tries++) {
		int i = drill_next++ % mv.count;
		const bot_move_t *m = &mv.moves[i];
		if (m->kind != BOT_MOVE_JUMP || (all < 2 && m->z2 <= 0) || mv_find(m->from, m->to) != i)
			continue;
		for (int k = 0; k < 12; k++) {
			int n = rand() % numnodes;
			float dn = mv_dist_xy(nodes[n].origin, m->a);
			if (dn < 250 || dn > 600 || fabsf(nodes[n].origin[2] - m->a[2]) > 48 || nodes[n].num_links <= 0)
				continue;
			vec3_t at = { nodes[n].origin[0], nodes[n].origin[1], nodes[n].origin[2] + 2 };
			trace_t tr = gi.trace(at, ent->mins, ent->maxs, at, ent, MASK_PLAYERSOLID);
			if (tr.startsolid || tr.allsolid)
				continue;
			vec3_t old;
			VectorCopy(ent->s.origin, old);
			int oc = ent->bot.current_node;
			VectorCopy(at, ent->s.origin);
			ent->bot.current_node = n;
			qboolean ok = BOTLIB_CanGotoNode(ent, m->to, false);
			// over the jump's link, and not by another on the way
			qboolean via = false;
			for (int j = 0; ok && j + 1 < ent->bot.node_list_count && j + 1 < MAX_NODELIST; j++) {
				if (ent->bot.node_list[j] == m->from && ent->bot.node_list[j + 1] == m->to) {
					via = true;
					break;
				}
				int o = mv_find(ent->bot.node_list[j], ent->bot.node_list[j + 1]);
				if (o >= 0 && mv.moves[o].kind == BOT_MOVE_JUMP)
					break;
			}
			if (!via) {
				VectorCopy(old, ent->s.origin);
				ent->bot.current_node = oc;
				continue;
			}
			VectorClear(ent->velocity);
			VectorCopy(ent->s.origin, ent->s.old_origin);
			for (int a = 0; a < 3; a++)
				ent->client->ps.pmove.origin[a] = COORD2SHORT(ent->s.origin[a]);
			ent->s.event = EV_PLAYER_TELEPORT;
			gi.linkentity(ent);
			ent->bot.goal_node = m->to;
			ent->bot.state = BOT_MOVE_STATE_MOVE;
			drill[me].move = i;
			drill[me].start = level.framenum;
			drill[me].until = level.framenum + 14 * HZ;
			drill[me].node = n;
			drill[me].dist = dn;
			drill[me].began = false;
			return true;
		}
	}
	return true;
}

/*
 * The drill's pad finder ("bot_jumpdrill" 3; "bot_drill_mod"/"bot_drill_rem"
 * share the jumps out over several servers; "bot_padout" is the file the
 * pads are appended to): each jump in turn, each candidate spot in turn -
 * 130, 180 and 90 back from the takeoff along the line to the landing,
 * and along the players' own line in, or for a box climb 110 and 160
 * behind their floor takeoff. The bot is stood on the spot, the plan is
 * searched for from that stand with a budget no game has ("bot_planbudget"),
 * flown, and one that is made to its end is written with its commands.
 */
static byte *dpad_done;
static int dpad_next;

qboolean BOTLIB_DrillPads(void)
{
	return BOTLIB_DrillOn() && gi.cvar("bot_jumpdrill", "0", 0)->value >= 3;
}

// candidate `cand` of a jump's pad: 1 and the spot, 0 no ground to stand on there, -1 past the last
static int dpad_spot(const bot_move_t *m, int cand, vec3_t spot, vec3_t dir, int *box)
{
	static const float back[4] = { 130, 180, 90, 240 }, turn[5] = { 0, 30, -30, 60, -60 };
	vec3_t from;
	float L, ang;
	*box = 0;
	if (m->pre_n > 0) {
		// a box climb: behind the players' floor takeoff, on their line and beside it
		if (cand >= 12)
			return -1;
		VectorSet(dir, m->a[0] - m->pre[0], m->a[1] - m->pre[1], 0);
		VectorCopy(m->pre, from);
		L = back[cand % 4] - 20;
		ang = turn[cand / 4];
		*box = 4;
	} else if (cand == 0) {
		// where the players were 0.6 s before it
		if (m->run_n <= 0)
			return 0;
		VectorSet(dir, m->a[0] - m->run[0], m->a[1] - m->run[1], 0);
		VectorCopy(m->a, from);
		L = VectorNormalize(dir);
		ang = 0;
		if (L < 60)
			return 0;
	} else {
		if (cand > 20)
			return -1;
		VectorSet(dir, m->b[0] - m->a[0], m->b[1] - m->a[1], 0);
		VectorCopy(m->a, from);
		L = back[(cand - 1) % 4];
		ang = turn[(cand - 1) / 4];
	}
	VectorNormalize(dir);
	if (ang) {
		float c = cosf(DEG2RAD(ang)), sn = sinf(DEG2RAD(ang)), x = dir[0], y = dir[1];
		dir[0] = x * c - y * sn;
		dir[1] = x * sn + y * c;
	}
	vec3_t top = { from[0] - dir[0] * L, from[1] - dir[1] * L, from[2] + 24 }, bot = { top[0], top[1], from[2] - 48 };
	static const vec3_t mins = { -16, -16, -24 }, maxs = { 16, 16, 32 };
	trace_t tr = gi.trace(top, mins, maxs, bot, NULL, MASK_PLAYERSOLID);
	if (tr.startsolid || tr.allsolid || tr.fraction >= 1 || tr.plane.normal[2] < 0.7f || fabsf(tr.endpos[2] - from[2]) > 24)
		return 0;
	// and the way from it to the takeoff open (a wall between: not a run-up)
	vec3_t s1 = { tr.endpos[0], tr.endpos[1], tr.endpos[2] + 18 }, e1 = { from[0], from[1], from[2] + 18 };
	trace_t t2 = gi.trace(s1, mins, maxs, e1, NULL, MASK_PLAYERSOLID);
	if (t2.fraction < 0.8f)
		return 0;
	VectorCopy(tr.endpos, spot);
	spot[2] += 0.25f;
	return 1;
}

static void dpad_write(int me, const bot_move_t *m)
{
	cvar_t *out = gi.cvar("bot_padout", "", 0);
	FILE *f = out->string[0] ? fopen(out->string, "a") : NULL;
	if (!f)
		return;
	fprintf(f, "%d %d %d %.2f %.2f %.2f %d", m->from, m->to, dpad[me].box, dpad[me].spot[0], dpad[me].spot[1], dpad[me].spot[2], mv_plan[me].n);
	for (int i = 0; i < mv_plan[me].n; i++)
		fprintf(f, " %d %d %d %d %d", mv_plan[me].c[i].fwd, mv_plan[me].c[i].side, mv_plan[me].c[i].up, mv_plan[me].c[i].yaw, mv_plan[me].c[i].msec);
	fprintf(f, "\n");
	fclose(f);
}

// a drilled pad's jump has ended
static void dpad_note(int me, int i, qboolean made)
{
	if (dpad[me].stage != 2 || dpad[me].move != i)
		return;         // (not its drilled jump)
	const bot_move_t *m = &mv.moves[i];
	qboolean flown = mv_plan[me].idx >= mv_plan[me].n && mv_plan[me].n > 0;
	gi.dprintf("PADEND %d c%d move %d cand %d made %d flown %d z2 %.0f\n", (int)level.framenum, me, i, dpad[me].cand, made, flown, m->z2);
	// (made and not flown to the plan's last step: down on the landing before its last, standing steps)
	if (made && dpad_done && !dpad_done[i]) {
		dpad_done[i] = 1;
		dpad_write(me, m);
	}
	dpad[me].stage = 0;
	dpad[me].cand++;
}

static qboolean dpad_tick(edict_t *ent, int me)
{
	if (!dpad_done)
		dpad_done = calloc(mv.count, 1);
	if (!dpad_done)
		return true;
	if (dpad[me].stage == 2) {
		// flying it (its end comes by mv_end); cut off after 8 s
		if (level.framenum - dpad[me].at > 8 * HZ) {
			mv_drop(me);
			mv_plan[me].on = false;
			dpad[me].stage = 0;
			dpad[me].cand++;
		}
		return true;
	}
	if (dpad[me].stage == 1) {
		// stood on the spot - put back on it each frame, the bot library
		// walks - and the search from exactly there
		VectorCopy(dpad[me].spot, ent->s.origin);
		VectorClear(ent->velocity);
		for (int a = 0; a < 3; a++) {
			ent->client->ps.pmove.origin[a] = COORD2SHORT(ent->s.origin[a]);
			ent->client->ps.pmove.velocity[a] = 0;
		}
		gi.linkentity(ent);
		if (level.framenum - dpad[me].at > 20) {
			dpad[me].stage = 0;     // never on the ground there
			dpad[me].cand++;
			return true;
		}
		if (!ent->groundentity || level.framenum - dpad[me].at < 3)
			return true;
		const bot_move_t *m = &mv.moves[dpad[me].move];
		vec3_t spot, dir;
		int box;
		dpad_spot(m, dpad[me].cand, spot, dir, &box);
		vec3_t d;
		mv_line(m, d);
		mv_plan_lo = -220;
		qboolean found = !dpad_done[dpad[me].move] && mv_plan_make(ent, me, m, box ? d : dir, box);
		mv_plan_lo = -48;
		if (!found) {
			dpad[me].stage = 0;
			dpad[me].cand++;
			return true;
		}
		mv_bot[me].move = dpad[me].move;
		mv_bot[me].phase = MV_FLIGHT;
		mv_bot[me].started = level.framenum;
		mv_bot[me].tries = 0;
		mv_bot[me].via = mv_bot[me].launched = false;
		mv_bot[me].kick_at = 0;
		mv_bot[me].air = 0;
		mv_bot[me].hop = mv_bot[me].final = false;
		mv_bot[me].stall = 0;
		mv_bot[me].kicked = mv_bot[me].was_air = false;
		mv_bot[me].pad_state = 2;
		mv_bot[me].boxleg = 2;
		mv_bot[me].cidx = 5;
		dpad[me].stage = 2;
		dpad[me].at = level.framenum;
		dpad[me].box = box;
		return true;
	}
	if (mv_bot[me].move >= 0 || mv_plan[me].on)
		return true;
	// the next candidate of its jump, or the next jump
	int mod = max((int)gi.cvar("bot_drill_mod", "1", 0)->value, 1), rem = (int)gi.cvar("bot_drill_rem", "0", 0)->value;
	for (int guard = 0; guard < 4000; guard++) {
		vec3_t spot, dir;
		int box, sp = 0;
		if (dpad[me].move < 0 || dpad[me].move >= mv.count || dpad_done[dpad[me].move] ||
			(sp = dpad_spot(&mv.moves[dpad[me].move], dpad[me].cand, spot, dir, &box)) < 0) {
			if (dpad_next >= mv.count)
				return true;        // through the list: done
			dpad[me].move = dpad_next++ % mv.count;
			dpad[me].cand = 0;
			sp = 0;
			const bot_move_t *m = &mv.moves[dpad[me].move];
			if (m->kind != BOT_MOVE_JUMP || dpad[me].move % mod != rem || dpad_done[dpad[me].move]) {
				dpad[me].move = -1;
				continue;
			}
		}
		if (sp <= 0 && (sp = dpad_spot(&mv.moves[dpad[me].move], dpad[me].cand, spot, dir, &box)) <= 0) {
			if (sp < 0)
				dpad[me].move = -1;
			else
				dpad[me].cand++;
			continue;
		}
		trace_t tr = gi.trace(spot, ent->mins, ent->maxs, spot, ent, MASK_PLAYERSOLID);
		if (tr.startsolid || tr.allsolid) {
			dpad[me].cand++;        // (another bot on it, too: the next one)
			continue;
		}
		VectorCopy(spot, ent->s.origin);
		VectorCopy(spot, ent->s.old_origin);
		VectorCopy(spot, dpad[me].spot);
		VectorClear(ent->velocity);
		for (int a = 0; a < 3; a++) {
			ent->client->ps.pmove.origin[a] = COORD2SHORT(ent->s.origin[a]);
			ent->client->ps.pmove.velocity[a] = 0;
		}
		ent->s.event = EV_PLAYER_TELEPORT;
		ent->groundentity = NULL;
		gi.linkentity(ent);
		ent->bot.goal_node = INVALID;
		dpad[me].stage = 1;
		dpad[me].at = level.framenum;
		return true;
	}
	return true;
}
