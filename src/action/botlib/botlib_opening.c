/*
 * Openings: a bot plays back a player's round opening from the demos.
 *
 * sv nav_routes writes bots/nav/<map>.openings: what each player did from
 * LIGHTS until his first shot (8 s after ACTION! at most), a tenth of a
 * second a frame - where he was, where he looked, on the ground or not,
 * crouched or not. A bot that spawns on the spot one of those started
 * from takes one in the countdown and plays it back: the same view, and
 * the keys that put it where the player was the next frame - run, jump
 * where he jumped, strafe in the air for his speed, crouch where he did.
 * It is let go to the bot library when the run ends, it sees an enemy,
 * or it is held up (another bot in the way: the run does not wait).
 *
 *   bot_openings    the chance a bot that can takes one (1)
 */

#include "../g_local.h"
#include "botlib.h"

#define OP_MAX_RUNS     4096
#define OP_START_XY     24      // a run is this bot's if it started this near
#define OP_START_Z      40
#define OP_CATCH_UP     4.0f    // per second: how fast it closes on where the player was
#define OP_CATCH_MAX    150     // u/s at most of it
#define OP_LOST         96      // this far from the player's track...
#define OP_LOST_FRAMES  5       // ...this many frames running: let go
#define OP_GONE         200     // this far at once: let go

enum { OPF_GROUND = 1, OPF_CROUCH = 2 };

typedef struct {
	short   o[3];
	short   yaw, pitch;     // tenths of a degree
	byte    flags;
} op_frame_t;

typedef struct {
	int         n;
	op_frame_t  *f;
	float       diff;       // how hard: the share of the map's pieces easier than it (op_rate_all)
	byte        dj, jumps;  // double jumps, jumps
	byte        fast;       // longest run at DF_FAST or more, frames
	byte        wc;         // the weapon class the player carried (botlib_demonav.c's dn_wclass), 0 unknown
} op_run_t;

static struct {
	char        map[MAX_QPATH];
	qboolean    loaded;
	op_run_t    *runs;
	int         count;      // openings first, then the flows' pieces
	int         nopen;
	int         *cell_key, *cell_head, *next;   // the pieces by where they start
} op;

#define FL_CELL         96      // as botlib_demonav.c files them
#define FL_HASH         65536
#define FL_START_XY     64      // a piece is the bot's if it starts this near
#define FL_START_Z      32
#define FL_RETRY        5       // frames (1/10 s) to wait when none is
#define FL_RETRY_LOST   20      // ...or after losing one
#define FL_NEAR_XY      160     // stood about, or backing off: a piece starting this near will do, walked to
#define FL_NEAR_Z       40
#define FL_SLOW         5       // frames stood about before that
#define FL_HOLD_MAX     50      // frames stood about before the next piece must go somewhere
#define FL_HOLD_GO      128     // ...this far at least

static struct {
	int     run;            // -1 none
	int     t0;             // level.framenum of LIGHTS, or of a piece's start
	int     lost;
	int     round_tried;    // the LIGHTS frame of the round it last chose in
	int     retry_at;       // no piece of the flows before this frame
	int     slow;           // frames running it has stood about (under 50 u/s, nobody in sight)
	qboolean approach;      // on its way to the start of a piece a little off
	int     approach_until;
	int     view_run, view_t0;  // the piece the view offset was taken for
	int     shift_run, shift_t0;  // the piece its start offset was taken for
	vec3_t  shift;          // where the bot was against his start (xy)
	float   view_dyaw, view_dpitch; // the bot's view less his at the piece's start, fading
	int     plan[8];        // a chain of pieces to play (a flank), and where in it
	int     plan_n, plan_i;
	edict_t *plan_enemy;
	vec3_t  plan_look;      // his place when the plan was made: the last piece looks there
	int     plan_until;
	int     hp, hurt_at;      // its health last frame, and when it last went down
	int     seen_at;        // when it first played on with an enemy in sight (0: none)
	int     kick_at;        // a launched double jump: the frame of its second jump
	int     bad_until;      // a launch it could not make: pieces from there barred till then
	vec3_t  bad_at;         // where it stood
	float   kick_top;       // and the height it makes for
} op_bot[MAX_CLIENTS + 1];
static void op_shift(edict_t *self, int me, int t, vec3_t out);


static int op_taken_at[OP_MAX_RUNS];
static int op_pulse_at[MAX_CLIENTS + 1];

static void OP_Free(void)
{
	for (int i = 0; i < op.count; i++)
		free(op.runs[i].f);
	free(op.runs);
	free(op.cell_key);
	free(op.cell_head);
	free(op.next);
	op.runs = NULL;
	op.cell_key = op.cell_head = op.next = NULL;
	op.count = op.nopen = 0;
}

static int fl_key(float x, float y, float z)
{
	int cx = (int)floorf(x / FL_CELL) & 1023, cy = (int)floorf(y / FL_CELL) & 1023, cz = (int)floorf(z / FL_CELL) & 1023;
	return (cx << 20) | (cy << 10) | cz;
}

static int fl_slot(int key, qboolean add)
{
	unsigned h = ((unsigned)key * 2654435761u) & (FL_HASH - 1);
	for (int i = 0; i < FL_HASH; i++, h = (h + 1) & (FL_HASH - 1)) {
		if (op.cell_key[h] == key)
			return h;
		if (op.cell_key[h] == -1) {
			if (!add)
				return -1;
			op.cell_key[h] = key;
			return h;
		}
	}
	return -1;
}

// bots/nav/<map>.flows: the players' movement in 3 s pieces, filed by where
// each starts
static void FL_Load(const char *dir)
{
	char path[MAX_OSPATH];
	int head[3];

	Q_snprintf(path, sizeof(path), "%s/%s.flows", dir, level.mapname);
	FILE *f = fopen(path, "rb");
	if (!f)
		return;
	if (fread(head, sizeof(head), 1, f) != 1 || (head[0] != 0x31574c46 && head[0] != 0x32574c46) || head[1] <= 0 || head[1] > 1000000 || head[2] < 2 || head[2] > 600) {
		fclose(f);
		return;
	}
	int n = head[1], frames = head[2];
	qboolean tagged = head[0] == 0x32574c46;    // FLW2: a weapon class byte before each piece
	op_run_t *runs = realloc(op.runs, sizeof(*runs) * (op.count + n));
	if (!runs) {
		fclose(f);
		return;
	}
	op.runs = runs;
	op.cell_key = malloc(sizeof(int) * FL_HASH);
	op.cell_head = malloc(sizeof(int) * FL_HASH);
	op.next = malloc(sizeof(int) * (op.count + n));
	if (!op.cell_key || !op.cell_head || !op.next) {
		fclose(f);
		return;
	}
	for (int i = 0; i < FL_HASH; i++)
		op.cell_key[i] = op.cell_head[i] = -1;
	int got = 0;
	for (int i = 0; i < n; i++) {
		byte wc = 0;
		if (tagged && fread(&wc, 1, 1, f) != 1)
			break;
		op_frame_t *fr = malloc(sizeof(*fr) * frames);
		if (!fr)
			break;
		qboolean bad = false;
		for (int k = 0; k < frames && !bad; k++) {
			short v[5];
			if (fread(v, sizeof(v), 1, f) != 1 || fread(&fr[k].flags, 1, 1, f) != 1) {
				bad = true;
				break;
			}
			fr[k].o[0] = v[0];
			fr[k].o[1] = v[1];
			fr[k].o[2] = v[2];
			fr[k].yaw = v[3];
			fr[k].pitch = v[4];
		}
		if (bad) {
			free(fr);
			break;
		}
		int idx = op.count;
		memset(&op.runs[idx], 0, sizeof(op.runs[idx]));
		op.runs[idx].n = frames;
		op.runs[idx].f = fr;
		op.runs[idx].wc = wc;
		int h = fl_slot(fl_key(fr[0].o[0], fr[0].o[1], fr[0].o[2]), true);
		if (h < 0) {
			free(fr);
			continue;
		}
		op.next[idx] = op.cell_head[h];
		op.cell_head[h] = idx;
		op.count++;
		got++;
	}
	fclose(f);
	gi.dprintf("%s: %d pieces of the players' movement for %s\n", __func__, got, level.mapname);
}

static void OP_Load(void)
{
	char path[MAX_OSPATH];
	cvar_t *botdir = gi.cvar("botdir", "bots", 0);
	cvar_t *game = gi.cvar("game", "action", 0);
	FILE *f;

	if (op.loaded && !strcmp(op.map, level.mapname))
		return;
	OP_Free();
	Q_strlcpy(op.map, level.mapname, sizeof(op.map));
	op.loaded = true;
	for (int i = 0; i <= MAX_CLIENTS; i++) {
		op_bot[i].run = -1;
		op_bot[i].bad_until = op_bot[i].kick_at = 0;
	}
	memset(op_taken_at, 0, sizeof(op_taken_at));

	Q_snprintf(path, sizeof(path), "./%s/%s/nav/%s.openings", *game->string ? game->string : "action", botdir->string, level.mapname);
	if (!(f = fopen(path, "r")))
		return;
	if (!(op.runs = calloc(OP_MAX_RUNS, sizeof(*op.runs)))) {
		fclose(f);
		return;
	}

	size_t cap = 1 << 16;
	char *line = malloc(cap);
	while (line && op.count < OP_MAX_RUNS) {
		// a line is long: read it whole
		size_t len = 0;
		int c;
		while ((c = fgetc(f)) != EOF && c != '\n') {
			if (len + 1 >= cap) {
				char *bigger = realloc(line, cap * 2);
				if (!bigger)
					break;
				line = bigger;
				cap *= 2;
			}
			line[len++] = (char)c;
		}
		line[len] = 0;
		if (c == EOF && !len)
			break;
		if (line[0] == '/' || !line[0])
			continue;

		char *p = line, *e;
		long wc = 0;
		if (*p == 'w') {    // the weapon class first, in a file that has them
			wc = strtol(p + 1, &e, 10);
			p = e;
		}
		long n = strtol(p, &e, 10);
		if (e == p || n < 2 || n > 1000)
			continue;
		p = e;
		op_frame_t *fr = malloc(sizeof(*fr) * n);
		if (!fr)
			break;
		qboolean bad = false;
		for (int k = 0; k < n && !bad; k++) {
			long v[6];
			for (int j = 0; j < 6; j++) {
				v[j] = strtol(p, &e, 10);
				if (e == p) {
					bad = true;
					break;
				}
				p = e;
			}
			if (bad)
				break;
			fr[k].o[0] = v[0];
			fr[k].o[1] = v[1];
			fr[k].o[2] = v[2];
			fr[k].yaw = v[3];
			fr[k].pitch = v[4];
			fr[k].flags = v[5];
		}
		if (bad) {
			free(fr);
			continue;
		}
		op.runs[op.count].n = n;
		op.runs[op.count].f = fr;
		op.runs[op.count].wc = (byte)(wc & 255);
		op.count++;
	}
	free(line);
	fclose(f);
	gi.dprintf("%s: %d openings for %s\n", __func__, op.count, level.mapname);
}

/*
 * The players' movement in fights (botlib_demonav.c writes it): 3 s pieces,
 * each frame's velocity along his aim, to its right and up. A bot in a
 * fight plays one against its own aim - botlib aims and fires, the feet
 * are a player's. Picked by the weapon in hand and the range, and only
 * where the bot has the room for it.
 */
static int op_time(int t0);
static void op_origin(const op_frame_t *f, vec3_t o);

#define FG_FRAMES       30
#define FG_CHECK        6       // frames ahead the room is checked for
#define FG_TRIES        12

typedef struct {
	byte    weapon, range;
	short   v[FG_FRAMES][3];
	byte    flags[FG_FRAMES];
} fg_piece_t;

static struct {
	fg_piece_t *p;
	int     n;
	int     *by[256][3];    // pieces per weapon and range
	int     nby[256][3];
} fg;

static struct {
	int     piece;          // -1: none
	int     t0;
	int     check_at;
	int     pulse_at;
	float   side;           // 1, or -1: the piece mirrored
	int     fight_at;       // the last frame of the fight, +1
	qboolean crouched;      // this engagement fought crouched
} fg_bot[MAX_CLIENTS + 1];

static void FG_Load(const char *dir)
{
	char path[MAX_OSPATH * 2];
	for (int w = 0; w < 256; w++)
		for (int r = 0; r < 3; r++) {
			free(fg.by[w][r]);
			fg.by[w][r] = NULL;
			fg.nby[w][r] = 0;
		}
	free(fg.p);
	fg.p = NULL;
	fg.n = 0;
	for (int i = 0; i <= MAX_CLIENTS; i++)
		fg_bot[i].piece = -1;

	Q_snprintf(path, sizeof(path), "%s/%s.fights", dir, level.mapname);
	FILE *f = fopen(path, "rb");
	if (!f)
		return;
	int head[3];
	if (fread(head, sizeof(head), 1, f) != 1 || head[0] != 0x31544746 || head[2] != FG_FRAMES || head[1] <= 0 || head[1] > 1000000) {
		fclose(f);
		return;
	}
	fg.p = malloc(sizeof(*fg.p) * head[1]);
	for (int i = 0; fg.p && i < head[1]; i++) {
		fg_piece_t *pc = &fg.p[fg.n];
		if (fread(&pc->weapon, 1, 1, f) != 1 || fread(&pc->range, 1, 1, f) != 1 || fread(pc->v, sizeof(pc->v), 1, f) != 1 ||
			fread(pc->flags, sizeof(pc->flags), 1, f) != 1)
			break;
		if (pc->range < 3) {
			fg.nby[pc->weapon][pc->range]++;
			fg.n++;
		}
	}
	fclose(f);
	for (int w = 0; w < 256; w++)
		for (int r = 0; r < 3; r++)
			if (fg.nby[w][r]) {
				fg.by[w][r] = malloc(sizeof(int) * fg.nby[w][r]);
				fg.nby[w][r] = 0;
			}
	for (int i = 0; i < fg.n; i++) {
		int w = fg.p[i].weapon, r = fg.p[i].range;
		if (fg.by[w][r])
			fg.by[w][r][fg.nby[w][r]++] = i;
	}
	gi.dprintf("bot fights: %d pieces of the players' fighting\n", fg.n);
}

// the piece's velocity at frame k against an aim of yaw
static void fg_vel(const fg_piece_t *pc, int k, float yaw, float side, vec3_t v)
{
	float a = DEG2RAD(yaw), fx = cosf(a), fy = sinf(a), r = pc->v[k][1] * side;
	// forward (fx, fy), right (fy, -fx)
	v[0] = pc->v[k][0] * fx + r * fy;
	v[1] = pc->v[k][0] * fy - r * fx;
	v[2] = pc->v[k][2];
}

// is there the room for frames t.. of the piece from here: the hull goes
// where his did, with floor under it where he was on the ground
static qboolean fg_room(edict_t *self, const fg_piece_t *pc, int t, float yaw, float side)
{
	vec3_t at, v, to, down;
	VectorCopy(self->s.origin, at);
	for (int k = t; k < FG_FRAMES && k < t + FG_CHECK; k++) {
		fg_vel(pc, k, yaw, side, v);
		v[2] = 0;
		VectorMA(at, 0.1f, v, to);
		trace_t tr = gi.trace(at, self->mins, self->maxs, to, self, MASK_PLAYERSOLID);
		if (tr.startsolid)
			return false;
		if (tr.fraction < 1) {
			// a step up, as the movement takes it
			vec3_t up = { at[0], at[1], at[2] + STEPSIZE }, to2 = { to[0], to[1], to[2] + STEPSIZE };
			trace_t t2 = gi.trace(up, self->mins, self->maxs, to2, self, MASK_PLAYERSOLID);
			if (t2.fraction < 1 || t2.startsolid)
				return false;
			VectorCopy(t2.endpos, to);
		}
		if (pc->flags[k] & OPF_GROUND) {
			VectorSet(down, to[0], to[1], to[2] - 2 * STEPSIZE - 8);
			trace_t t3 = gi.trace(to, self->mins, self->maxs, down, self, MASK_PLAYERSOLID);
			if (t3.fraction == 1)
				return false;   // he had floor there, the bot would not
			VectorCopy(t3.endpos, to);
		} else if (gi.cvar("bot_fightledge", "0", 0)->value > 0) {
			// in the air in his piece: a hop - with floor under it, not off a
			// walkway's edge (fights took the bots down off the upper floor:
			// upstairs 15% of fight time, players 37% of all)
			VectorSet(down, to[0], to[1], to[2] - 96);
			trace_t t3 = gi.trace(to, self->mins, self->maxs, down, self, MASK_PLAYERSOLID);
			if (t3.fraction == 1)
				return false;
		}
		VectorCopy(to, at);
	}
	return true;
}

static int fg_weapon(edict_t *self)
{
	// the weapon in hand, as the demos' view weapon numbers it (its type
	// number): the entity's own vwep is often blank on a bot - 14452 of
	// 19,500 fight piece choices read weapon 0, which no piece has, and fell
	// back to the bot library's feet
	if (self->client && self->client->weapon)
		return self->client->weapon->typeNum & 255;
	return self->s.modelindex2 == 255 ? (self->s.skinnum >> 8) & 255 : 0;
}

static int fg_choose(edict_t *self, float yaw, float *side)
{
	int w = fg_weapon(self);
	float d = self->enemy ? Distance(self->s.origin, self->enemy->s.origin) : 500;
	int range = d < 300 ? 0 : d < 800 ? 1 : 2;
	// a gun that does not reach him from here (the bot library holds the
	// hand cannon's fire past 264, the shotgun's past 500): only a piece
	// that closes on him - a player with one walks in, and the bots stood
	// off for minutes at 300-400 units, ending rounds on the clock
	float need = 0;
	if (self->client->weapon && self->enemy) {
		int tn = self->client->weapon->typeNum;
		float reach = tn == HC_NUM ? 240 : tn == M3_NUM ? 500 : tn == KNIFE_NUM ? 300 : 1e9f;
		if (d > reach)
			need = min(d - reach + 50, 250);
	}
	// his weapon at his range, then his weapon at any, then any weapon at
	// the range; the last pass whether he was on the ground or not
	for (int pass = 0; pass < 4; pass++) {
		int tries = 0;
		for (int t = 0; t < FG_TRIES; t++) {
			int ww = w, rr = range;
			if (pass == 3)
				ww = fg.nby[w][range] ? w : -1;
			if (ww < 0)
				break;
			if (pass == 1)
				rr = rand() % 3;
			else if (pass == 2) {
				int start = rand() % 256;
				ww = -1;
				for (int j = 0; j < 256; j++)
					if (fg.nby[(start + j) % 256][range]) {
						ww = (start + j) % 256;
						break;
					}
				if (ww < 0)
					break;
			}
			if (!fg.nby[ww][rr])
				continue;
			tries++;
			int pick = fg.by[ww][rr][rand() % fg.nby[ww][rr]];
			// starting as the bot is: on the ground or not
			if (pass < 3 && !(fg.p[pick].flags[0] & OPF_GROUND) != !self->groundentity)
				continue;
			if (need > 0 && pass < 3) {
				float adv = 0;
				for (int k = 0; k < FG_FRAMES; k++)
					adv += fg.p[pick].v[k][0] * 0.1f;
				if (adv < need)
					continue;
			}
			// as he moved, or mirrored
			float s0 = (rand() & 1) ? 1 : -1;
			if (fg_room(self, &fg.p[pick], 0, yaw, s0)) {
				*side = s0;
				return pick;
			}
			if (fg_room(self, &fg.p[pick], 0, yaw, -s0)) {
				*side = -s0;
				return pick;
			}
		}
		(void)tries;
	}
	return -1;
}

// In a fight, with botlib aiming: the feet a player's. false: no piece fits
// floor ahead to rush on: a straight run at him went off the roofs - the
// bots plummeted (the falls of 10 Dec 2026 were rushes). Ground under the
// way 40 and 96 units on, no more than a step-down below
static qboolean fg_rush_floor(edict_t *self, const vec3_t dir)
{
	if (!self->groundentity)
		return true;        // (in the air the rush only steers)
	static const float ahead[] = { 40, 96 };
	for (int k = 0; k < 2; k++) {
		vec3_t a, b;
		VectorMA(self->s.origin, ahead[k], dir, a);
		trace_t tr = gi.trace(self->s.origin, self->mins, self->maxs, a, self, MASK_PLAYERSOLID);
		if (tr.fraction < 1)
			return true;    // a wall first: nothing to fall off
		VectorCopy(a, b);
		b[2] -= 72;
		tr = gi.trace(a, self->mins, self->maxs, b, self, MASK_PLAYERSOLID);
		if (tr.startsolid || tr.fraction >= 1)
			return false;
	}
	return true;
}

qboolean BOTLIB_FightRun(edict_t *self, bot_input_t *bi, usercmd_t *ucmd)
{
	static cvar_t *bot_fightmoves;
	int me = self - g_edicts;
	if (!bot_fightmoves)
		bot_fightmoves = gi.cvar("bot_fightmoves", "1", 0);
	if (me < 1 || me > MAX_CLIENTS || bot_fightmoves->value <= 0 || !fg.n || self->waterlevel > 1 || self->client->leg_damage ||
		self->solid == SOLID_NOT || !self->client->weapon)
		return false;       // (a spectating bot "sees" too)
	float yaw = bi->viewangles[YAW];
	int tn = self->client->weapon->typeNum;
	qboolean close_gun = tn == HC_NUM || tn == M3_NUM || tn == KNIFE_NUM;
	if (close_gun && self->enemy && gi.cvar("bot_closerush", "1", 0)->value > 0) {
		// a gun that does not reach him from here: a player with one runs
		// at him, weaving, upright - the bots crouched and sat at range not
		// firing (botlib holds the hand cannon past 264), fight pieces of
		// it too few to walk them in (2 for the hand cannon on gangsta)
		float reach = tn == HC_NUM ? 220 : tn == M3_NUM ? 420 : 260;
		vec3_t to = { self->enemy->s.origin[0] - self->s.origin[0], self->enemy->s.origin[1] - self->s.origin[1], 0 };
		float d = VectorNormalize(to);
		if (d > reach && fg_rush_floor(self, to)) {
			fg_bot[me].piece = -1;
			fg_bot[me].crouched = false;
			fg_bot[me].fight_at = level.framenum;
			vec3_t side = { -to[1], to[0], 0 }, vd, v = { self->velocity[0], self->velocity[1], 0 }, wish;
			float weave = sinf((level.framenum + me * 7) * 0.45f) * 0.45f;     // ~1.4 s a side to side
			for (int i = 0; i < 2; i++)
				vd[i] = (to[i] + side[i] * weave) * 400;
			vd[2] = 0;
			float keys = BOTLIB_BestPush(v, vd, self->groundentity != NULL, wish);
			vec3_t angles = { 0, yaw, 0 }, forward, right;
			AngleVectors(angles, forward, right, NULL);
			ucmd->upmove = 0;
			ucmd->forwardmove = keys * DotProduct(wish, forward);
			ucmd->sidemove = keys * DotProduct(wish, right);
			if (getenv("DN_SEE"))   // SEE temporary
				gi.dprintf("RUSH %d c%d w%d d %.0f\n", (int)level.framenum, me, tn, d);
			return true;
		}
	}
	int t = fg_bot[me].piece >= 0 ? op_time(fg_bot[me].t0) : 0;
	if (fg_bot[me].piece >= 0 && (t + 1 >= FG_FRAMES ||
		(level.framenum >= fg_bot[me].check_at && !fg_room(self, &fg.p[fg_bot[me].piece], t, yaw, fg_bot[me].side))))
		fg_bot[me].piece = -1;
	if (fg_bot[me].piece < 0) {
		fg_bot[me].piece = fg_choose(self, yaw, &fg_bot[me].side);
		if (getenv("DN_SEE"))   // SEE temporary
			gi.dprintf("FIGHTP %d c%d w%d %s %d %s %d %d\n", (int)level.framenum, me, fg_weapon(self), fg_bot[me].piece >= 0 ? "piece" : "none", fg_bot[me].piece,
				self->client->weapon ? self->client->weapon->classname : "null", self->health, self->solid);
		if (fg_bot[me].piece < 0)
			return false;
		fg_bot[me].t0 = level.framenum;
		t = 0;
	}
	if (level.framenum >= fg_bot[me].check_at)
		fg_bot[me].check_at = level.framenum + HZ / 2;
	const fg_piece_t *pc = &fg.p[fg_bot[me].piece];
	int k = t + 1 < FG_FRAMES ? t + 1 : t;
	vec3_t vd, v = { self->velocity[0], self->velocity[1], 0 }, wish;
	fg_vel(pc, t, yaw, fg_bot[me].side, vd);
	vd[2] = 0;
	float keys = BOTLIB_BestPush(v, vd, self->groundentity != NULL, wish);
	// a new engagement: fought crouched, as a player drops into a crouch
	// for a duel, or not ("bot_fightcrouch": the chance; players are
	// crouched a quarter of the time round their shots)
	if (level.framenum - fg_bot[me].fight_at > 2 * HZ)
		fg_bot[me].crouched = !close_gun && tn != SNIPER_NUM && random() < gi.cvar("bot_fightcrouch", "0.4", 0)->value;
	fg_bot[me].fight_at = level.framenum;
	ucmd->upmove = 0;
	if (self->groundentity && (pc->flags[t] & OPF_GROUND) && !(pc->flags[k] & OPF_GROUND) && pc->v[t][2] > 50 && !fg_bot[me].crouched)
		ucmd->upmove = SPEED_RUN;       // he jumped
	else if (((pc->flags[k] & OPF_CROUCH) && tn != SNIPER_NUM) || fg_bot[me].crouched)     // (a sniper upright: scoped, no need)
		ucmd->upmove = -SPEED_RUN;
	vec3_t angles = { 0, yaw, 0 }, forward, right;
	AngleVectors(angles, forward, right, NULL);
	ucmd->forwardmove = keys * DotProduct(wish, forward);
	ucmd->sidemove = keys * DotProduct(wish, right);
	return true;
}

qboolean BOTLIB_FightActive(edict_t *self)
{
	int me = self - g_edicts;
	return me >= 1 && me <= MAX_CLIENTS && fg_bot[me].piece >= 0;
}

void BOTLIB_FightDone(edict_t *self)
{
	int me = self - g_edicts;
	if (me >= 1 && me <= MAX_CLIENTS)
		fg_bot[me].piece = -1;
}

/*
 * Where the players look: for each place (a FL_CELL cube) and each way of
 * moving through it (eight headings, and stood), the mean of their view
 * directions in the openings and flows. A bot the bot library is moving,
 * with nobody in sight, turns its view to that - as a mouse turns - and
 * its keys are turned the other way, so its path is the same.
 */
#define LF_HASH         (1 << 19)
#define LF_STILL        8

typedef struct {
	long long key;          // -1 free
	float   v[3];
	int     n;
	int     crouched;       // of the n, frames he was crouched
} lf_cell_t;

static lf_cell_t *lf;

static long long lf_key(const vec3_t o, int oct)
{
	return (long long)fl_key(o[0], o[1], o[2]) * 16 + oct;
}

static lf_cell_t *lf_find(long long key, qboolean add)
{
	unsigned h = (unsigned)((unsigned long long)key * 11400714819323198485ull >> 45) & (LF_HASH - 1);
	for (int i = 0; i < LF_HASH; i++, h = (h + 1) & (LF_HASH - 1)) {
		if (lf[h].key == key)
			return &lf[h];
		if (lf[h].key == -1) {
			if (!add)
				return NULL;
			lf[h].key = key;
			return &lf[h];
		}
	}
	return NULL;
}

static int lf_oct(float vx, float vy)
{
	if (vx * vx + vy * vy < 50 * 50)
		return LF_STILL;
	float a = atan2f(vy, vx);
	return ((int)floorf(a / (M_PI / 4) + 8.5f)) & 7;
}

static void LF_Build(void)
{
	if (!lf && !(lf = malloc(sizeof(*lf) * LF_HASH)))
		return;
	for (int i = 0; i < LF_HASH; i++)
		lf[i].key = -1;
	int frames = 0;
	for (int r = 0; r < op.count; r++) {
		const op_run_t *run = &op.runs[r];
		for (int k = 0; k + 1 < run->n; k++) {
			const op_frame_t *a = &run->f[k], *b = &run->f[k + 1];
			vec3_t o, ang, fwd;
			op_origin(a, o);
			int oct = lf_oct((b->o[0] - a->o[0]) * 10.0f, (b->o[1] - a->o[1]) * 10.0f);
			lf_cell_t *c = lf_find(lf_key(o, oct), true);
			if (!c)
				continue;
			if (!c->n) {
				VectorClear(c->v);
				c->crouched = 0;
			}
			c->crouched += (a->flags & OPF_CROUCH) != 0;
			VectorSet(ang, a->pitch * 0.1f, a->yaw * 0.1f, 0);
			AngleVectors(ang, fwd, NULL, NULL);
			VectorAdd(c->v, fwd, c->v);
			c->n++;
			frames++;
		}
	}
	gi.dprintf("bot look field: %d frames of the players' views\n", frames);
}

// the players' view here, moving this way: false if they never were
static qboolean lf_view(const vec3_t o, int oct, vec3_t ang)
{
	vec3_t sum = { 0, 0, 0 };
	int n = 0;
	for (int dx = -1; dx <= 1; dx++)
		for (int dy = -1; dy <= 1; dy++) {
			vec3_t p = { o[0] + dx * FL_CELL, o[1] + dy * FL_CELL, o[2] };
			lf_cell_t *c = lf_find(lf_key(p, oct), false);
			if (!c || !c->n)
				continue;
			float w = (dx || dy) ? 1 : 3;
			VectorMA(sum, w, c->v, sum);
			n += c->n;
		}
	if (n < 3 || VectorLength(sum) < 1e-3f)
		return false;
	vectoangles(sum, ang);
	if (ang[PITCH] > 180)
		ang[PITCH] -= 360;
	return true;
}

static struct {
	int     at;             // the frame the view was last set, +1
	float   yaw, pitch;
	int     crouch_until;   // crouched (or not) till this frame, as decided
	qboolean crouch;
	qboolean turning;       // on its way to the players' view; else held
} lf_bot[MAX_CLIENTS + 1];

// how often the players were crouched here, moving this way
static float lf_crouch_rate(const vec3_t o, int oct)
{
	int n = 0, c = 0;
	for (int dx = -1; dx <= 1; dx++)
		for (int dy = -1; dy <= 1; dy++) {
			vec3_t p = { o[0] + dx * FL_CELL, o[1] + dy * FL_CELL, o[2] };
			lf_cell_t *cell = lf_find(lf_key(p, oct), false);
			if (cell && cell->n) {
				n += cell->n;
				c += cell->crouched;
			}
		}
	return n >= 5 ? (float)c / n : -1;
}

// The bot library moving it: crouched as often as the players were there
void BOTLIB_CrouchField(edict_t *self, usercmd_t *ucmd)
{
	int me = self - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || !lf || gi.cvar("bot_crouchfield", "1", 0)->value <= 0)
		return;
	if (ucmd->upmove > 0 || !self->groundentity)
		return;         // a jump, or up already
	if (level.framenum >= lf_bot[me].crouch_until) {
		float rate = lf_crouch_rate(self->s.origin, lf_oct(self->velocity[0], self->velocity[1]));
		lf_bot[me].crouch = rate > 0 && random() < rate;
		lf_bot[me].crouch_until = level.framenum + (int)((0.6f + random()) * HZ);
	}
	if (lf_bot[me].crouch)
		ucmd->upmove = -SPEED_RUN;
}

// The enemy it hears, with none in sight: the nearest one running without
// slippers ("bot_hear_steps", 1000 units) or firing without a silencer
// ("bot_hear_shots", 2000), where the sound reaches (the PHS) - over skill
// "bot_hearskill" (5). Its view is turned there, as a player aims where
// the steps are: the bots' first sighting of a round was a median 28
// degrees off their aim, 55% of them gone again within 0.3 s, and they
// fired first 2-3 s after players do (10 Dec 2026). *ang: the view to him
static qboolean op_heard(edict_t *self, vec3_t ang)
{
	if (self->bot.see_enemies || !self->client || !BOTLIB_FireAB(self) || BOTLIB_SkillLevel(self) <= gi.cvar("bot_hearskill", "5", 0)->value)
		return false;
	float steps = gi.cvar("bot_hear_steps", "1000", 0)->value, shots = gi.cvar("bot_hear_shots", "2000", 0)->value;
	edict_t *best = NULL;
	float best_d = 1e9f;
	for (int i = 1; i <= game.maxclients; i++) {
		edict_t *e = g_edicts + i;
		if (e == self || !e->inuse || !e->client || e->health <= 0 || e->solid != SOLID_BBOX || OnSameTeam(self, e))
			continue;
		float d = Distance(self->s.origin, e->s.origin);
		if (d >= best_d)
			continue;
		qboolean noisy = false;
		float sp = sqrtf(e->velocity[0] * e->velocity[0] + e->velocity[1] * e->velocity[1]);
		if (d < steps && e->groundentity && sp > 150 && !INV_AMMO(e, SLIP_NUM))
			noisy = true;
		if (d < shots && (e->client->weaponstate == WEAPON_FIRING || e->client->weaponstate == WEAPON_BURSTING) && !INV_AMMO(e, SIL_NUM))
			noisy = true;
		if (!noisy || !gi.inPHS(self->s.origin, e->s.origin))
			continue;
		best = e;
		best_d = d;
	}
	if (!best)
		return false;
	// not at him through the wall - at where he will come into view: on
	// along his way ("bot_hear_lead", 1.5 s), the first point its eyes reach
	// (aimed at him behind the wall the bots looked away from the corners
	// the players' views had them on, and fired later: 4.6 s after ACTION)
	vec3_t eyes = { self->s.origin[0], self->s.origin[1], self->s.origin[2] + self->viewheight }, p, dir;
	float lead = gi.cvar("bot_hear_lead", "1.5", 0)->value;
	qboolean found = false;
	for (float t = 0; t <= lead && !found; t += 0.1f) {
		VectorMA(best->s.origin, t, best->velocity, p);
		p[2] = best->s.origin[2] + best->viewheight;
		trace_t tr = gi.trace(eyes, NULL, NULL, p, self, MASK_SOLID);
		if (tr.fraction >= 1) {
			// and his way there is open (not through the wall he runs at)
			trace_t tw = gi.trace(best->s.origin, best->mins, best->maxs, (vec3_t){ p[0], p[1], best->s.origin[2] }, best, MASK_PLAYERSOLID);
			found = tw.fraction >= 1;
			break;
		}
	}
	if (!found)
		return false;
	VectorSubtract(p, eyes, dir);
	vectoangles(dir, ang);
	if (ang[PITCH] > 180)
		ang[PITCH] -= 360;
	if (getenv("DN_POS"))   // HEAR temporary
		gi.dprintf("HEAR %d c%d c%d dist %.0f\n", (int)level.framenum, (int)(self - g_edicts), (int)(best - g_edicts), best_d);
	return true;
}

void BOTLIB_LookField(edict_t *self, bot_input_t *bi, usercmd_t *ucmd)
{
	static cvar_t *bot_lookfield;
	int me = self - g_edicts;
	if (!bot_lookfield)
		bot_lookfield = gi.cvar("bot_lookfield", "1", 0);
	if (me < 1 || me > MAX_CLIENTS || !lf || bot_lookfield->value <= 0 || self->bot.see_enemies)
		return;
	vec3_t ang;
	qboolean heard = op_heard(self, ang);
	if (!heard && !lf_view(self->s.origin, lf_oct(self->velocity[0], self->velocity[1]), ang))
		return;
	// from the view it had: the bot library's own may have jumped
	float yaw = bi->viewangles[YAW], pitch = bi->viewangles[PITCH];
	if (lf_bot[me].at == level.framenum) {
		yaw = lf_bot[me].yaw;
		pitch = lf_bot[me].pitch;
	}
	if (pitch > 180)
		pitch -= 360;
	float dy = anglemod(ang[YAW] - yaw + 180) - 180, dp = ang[PITCH] - pitch;
	// "bot_lookhold": players turn, then hold - nothing till it is 20
	// degrees off, then round to it and held again once within 4 (it cost
	// fights: a held view notices fewer men; off)
	if (heard)
		;       // on to the steps, no holding
	else if (gi.cvar("bot_lookhold", "0", 0)->value > 0 && !lf_bot[me].turning && fabsf(dy) < 20 && fabsf(dp) < 12)
		dy = dp = 0;
	else
		lf_bot[me].turning = fabsf(dy) > 4 || fabsf(dp) > 4;
	dy *= heard ? 0.5f : bot_lookfield->value * 0.5f;
	dp *= 0.5f;
	dy = dy > 30 ? 30 : dy < -30 ? -30 : dy;
	dp = dp > 10 ? 10 : dp < -10 ? -10 : dp;
	float new_yaw = anglemod(yaw + dy), new_pitch = pitch + dp;

	// the keys turned back by as much: the same push in the world
	vec3_t a0 = { 0, bi->viewangles[YAW], 0 }, a1 = { 0, new_yaw, 0 }, f0, r0, f1, r1, wish;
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
	bi->viewangles[YAW] = new_yaw;
	bi->viewangles[PITCH] = new_pitch;
	ucmd->angles[YAW] = ANGLE2SHORT(new_yaw);
	ucmd->angles[PITCH] = ANGLE2SHORT(new_pitch);
	lf_bot[me].at = level.framenum + 1;
	lf_bot[me].yaw = new_yaw;
	lf_bot[me].pitch = new_pitch;
}

/*
 * Difficulty, for bots of a skill: each piece of the players' movement
 * (openings and flows) is rated by what it asks of the body - double
 * jumps (a second jump off a ledge while still rising: the climb rate
 * up 150 or more in the air), jumps, and speed held: the longest stretch
 * at DF_FAST u/s or more. The rating is the share of the map's pieces
 * with a lower raw score, so 0 is plain running and 1 the map's hardest
 * whatever the map. A bot takes up pieces rated at most
 * bot_pathskill_base + skill * bot_pathskill_step (0.3 + 0.07 a point:
 * the bot_skill 7 default leaves out the hardest fifth, 10 takes all);
 * bot_pathskill 0 takes everything.
 */
#define DF_FAST     400

static float op_raw(op_run_t *r)
{
	int dj = 0, jumps = 0, run = 0, best = 0;
	for (int k = 1; k < r->n; k++) {
		const op_frame_t *a = &r->f[k - 1], *b = &r->f[k];
		float sp = sqrtf((float)(b->o[0] - a->o[0]) * (b->o[0] - a->o[0]) + (float)(b->o[1] - a->o[1]) * (b->o[1] - a->o[1])) * 10;
		run = sp >= DF_FAST && sp < 1200 ? run + 1 : 0;
		if (run > best)
			best = run;
		if ((a->flags & OPF_GROUND) && !(b->flags & OPF_GROUND) && b->o[2] > a->o[2])
			jumps++;
		if (k >= 2 && !(a->flags & OPF_GROUND) && !(b->flags & OPF_GROUND)) {
			float rt = (a->o[2] - r->f[k - 2].o[2]) * 10, rk = (b->o[2] - a->o[2]) * 10;
			if (rk - rt >= 150 && rt <= 180 && rt >= -100)
				dj++;
		}
	}
	r->dj = (byte)min(dj, 255);
	r->jumps = (byte)min(jumps, 255);
	r->fast = (byte)min(best, 255);
	// a double jump weighs as much as two seconds flat out, a jump half a second
	return dj * 2.0f + jumps * 0.5f + best / 10.0f;
}

static int op_cmp_float(const void *a, const void *b)
{
	float x = *(const float *)a, y = *(const float *)b;
	return x < y ? -1 : x > y;
}

static void op_rate_all(void)
{
	if (op.count <= 0)
		return;
	float *raw = malloc(sizeof(float) * op.count), *sorted = malloc(sizeof(float) * op.count);
	if (!raw || !sorted) {
		free(raw);
		free(sorted);
		return;
	}
	int withdj = 0, fast2 = 0;
	for (int i = 0; i < op.count; i++) {
		raw[i] = sorted[i] = op_raw(&op.runs[i]);
		withdj += op.runs[i].dj > 0;
		fast2 += op.runs[i].fast >= 20;
	}
	qsort(sorted, op.count, sizeof(float), op_cmp_float);
	for (int i = 0; i < op.count; i++) {
		int lo = 0, hi = op.count;      // pieces scoring lower than it
		while (lo < hi) {
			int mid = (lo + hi) / 2;
			if (sorted[mid] < raw[i])
				lo = mid + 1;
			else
				hi = mid;
		}
		op.runs[i].diff = (float)lo / op.count;
	}
	int plain = 0;
	while (plain < op.count && sorted[plain] <= 0)
		plain++;
	gi.dprintf("op_rate: %d pieces rated for %s: %d with a double jump, %d with 2 s or more at %d u/s, %d plain (rated 0)\n",
		op.count, level.mapname, withdj, fast2, DF_FAST, plain);
	char spread[256];
	BOTLIB_SkillSpread(&op.runs[0].diff, sizeof(op.runs[0]), op.count, spread, sizeof(spread));
	gi.dprintf("op_rate: by the least bot skill that takes them -%s\n", spread);
	free(raw);
	free(sorted);
}

// the bot's skill, 0-10: its own (set by !botskill or the dynamic
// adjustment), bot_skill until it has one
float BOTLIB_SkillLevel(edict_t *self)
{
	float skill = self->bot.skill.overall > 0 ? self->bot.skill.overall : bot_skill ? bot_skill->value : MAX_BOTSKILL;
	if (getenv("DN_SKILL1") && self->client && self->client->resp.team == TEAM1)    // SKILLTEST temporary
		skill = atof(getenv("DN_SKILL1"));
	if (getenv("DN_SKILL2") && self->client && self->client->resp.team == TEAM2)    // SKILLTEST temporary
		skill = atof(getenv("DN_SKILL2"));
	return Q_clipf(skill, 0, MAX_BOTSKILL);
}

// the hardest rating a bot of its skill takes up (2: any)
// how many of n ratings (diff, stride bytes apart) each bot skill 0-10 is the
// least that takes, as BOTLIB_PathSkillCap allows them; "none" past 10
void BOTLIB_SkillSpread(const float *diff, size_t stride, int n, char *out, size_t size)
{
	float base = gi.cvar("bot_pathskill_base", "0.3", 0)->value, step = gi.cvar("bot_pathskill_step", "0.07", 0)->value;
	int by[12] = { 0 };
	for (int i = 0; i < n; i++) {
		float d = *(const float *)((const byte *)diff + i * stride);
		int k = 0;
		while (k <= 10 && d > base + k * step)
			k++;
		by[k]++;
	}
	*out = 0;
	for (int k = 0; k <= 11; k++)
		Q_strlcat(out, k <= 10 ? va(" %d:%d", k, by[k]) : va(" none:%d", by[k]), size);
}

float BOTLIB_PathSkillCap(edict_t *self)
{
	static cvar_t *on, *base, *step;
	if (!on) {
		on = gi.cvar("bot_pathskill", "1", 0);
		base = gi.cvar("bot_pathskill_base", "0.3", 0);
		step = gi.cvar("bot_pathskill_step", "0.07", 0);
	}
	if (on->value <= 0)
		return 2;
	return base->value + BOTLIB_SkillLevel(self) * step->value;
}

// may this bot take up the piece, at its skill
static qboolean op_allowed(edict_t *self, int i)
{
	return op.runs[i].diff <= BOTLIB_PathSkillCap(self);
}

/*
 * The bot's weapon class, as dn_wclass files the players': the primary it
 * chose for the round, else the one in hand. Snipers and M4 players take
 * very different ways; a bot plays the ways of the players who carried
 * what it carries, where there are any (bot_wpaths, the chance it insists).
 */
static int op_wclass_of(int w)
{
	switch (w) {
	case SNIPER_NUM: return 1;
	case MP5_NUM: case M4_NUM: return 2;
	case M3_NUM: case HC_NUM: return 3;
	case MK23_NUM: case DUAL_NUM: case KNIFE_NUM: return 4;
	}
	return 0;
}

static int op_wclass(edict_t *self)
{
	if (!self->client)
		return 0;
	if (self->client->pers.chosenWeapon) {
		int c = op_wclass_of(self->client->pers.chosenWeapon->typeNum);
		if (c)
			return c;
	}
	return self->client->weapon ? op_wclass_of(self->client->weapon->typeNum) : 0;
}

// keep only the pieces of its weapon class, if any of them are, and their
// distances alongside (dist may be NULL): how many are left
static int op_by_weapon(edict_t *self, int *list, float *dist, int n)
{
	static cvar_t *bot_wpaths;
	if (!bot_wpaths)
		bot_wpaths = gi.cvar("bot_wpaths", "1", 0);
	int wc = op_wclass(self);
	if (!wc || n < 2 || bot_wpaths->value <= 0 || random() >= bot_wpaths->value)
		return n;
	int m = 0;
	for (int c = 0; c < n; c++)
		if (op.runs[list[c]].wc == wc)
			m++;
	if (!m)
		return n;
	m = 0;
	for (int c = 0; c < n; c++)
		if (op.runs[list[c]].wc == wc) {
			if (dist)
				dist[m] = dist[c];
			list[m++] = list[c];
		}
	return m;
}

// The skilled go the hard way: above skill 5, with a chance rising to
// "bot_hardbias" (1: always) at 10, keep only the harder half of the pieces that
// fit (by their rating) - the cap lets a skilled bot take the hard jumps,
// this makes it want them
static int op_by_skill(edict_t *self, int *list, float *dist, int n)
{
	static cvar_t *bias;
	if (!bias)
		bias = gi.cvar("bot_hardbias", "1", 0);
	float p = bias->value * Q_clipf((BOTLIB_SkillLevel(self) - 5) / 5, 0, 1);
	if (n < 2 || p <= 0 || random() >= p)
		return n;
	float lo = 1e9f, hi = -1e9f;
	for (int c = 0; c < n; c++) {
		lo = min(lo, op.runs[list[c]].diff);
		hi = max(hi, op.runs[list[c]].diff);
	}
	if (hi - lo < 0.05f)
		return n;
	float mid = (lo + hi) / 2;
	int m = 0;
	for (int c = 0; c < n; c++)
		if (op.runs[list[c]].diff >= mid) {
			if (dist)
				dist[m] = dist[c];
			list[m++] = list[c];
		}
	return m;
}

static void OP_LoadAll(void)
{
	char dir[MAX_OSPATH];
	cvar_t *botdir = gi.cvar("botdir", "bots", 0);
	cvar_t *game = gi.cvar("game", "action", 0);

	if (op.loaded && !strcmp(op.map, level.mapname))
		return;
	OP_Load();
	op.nopen = op.count;
	Q_snprintf(dir, sizeof(dir), "./%s/%s/nav", *game->string ? game->string : "action", botdir->string);
	FL_Load(dir);
	op_rate_all();
	FG_Load(dir);
	LF_Build();
}

static void op_origin(const op_frame_t *f, vec3_t o)
{
	VectorSet(o, f->o[0], f->o[1], f->o[2]);
}

// frames of 1/10 s since this round's LIGHTS
static int op_time(int t0)
{
	return (level.framenum - t0) * 10 / HZ;
}

static void pl_end(edict_t *self, int me, const char *why);

// An enemy in sight: does the bot play its piece on? A player finishes
// the jump he is in, or about to take (and does not stop in the air), and a
// good one finishes his move unless the man is on him: close
// ("bot_keepnear", 384), aiming at him, or hurting him. Above skill 5 the
// bot plays on through a sighting like that, for up to "bot_keepmax" (1.5 s)
// at 10 (none at 5); below, it lets go at once, as before. The bots let go
// of 40% of their pieces on a sighting, most a quarter of the way in
static qboolean op_play_on(edict_t *self, int me, const op_run_t *r, int t)
{
	if (self->health < op_bot[me].hp)
		op_bot[me].hurt_at = level.framenum;
	op_bot[me].hp = self->health;
	if (!self->bot.see_enemies) {
		op_bot[me].seen_at = 0;
		return true;
	}
	if (!op_bot[me].seen_at)
		op_bot[me].seen_at = level.framenum;
	if (!self->groundentity)
		return true;            // in the air: the jump is finished
	for (int j = max(t, 0); j <= t + 3 && j < r->n; j++)
		if (!(r->f[j].flags & OPF_GROUND))
			return true;        // his jump is a moment off: taken
	float k = Q_clipf((BOTLIB_SkillLevel(self) - 5) / 5, 0, 1);
	if (k <= 0 || level.framenum - op_bot[me].seen_at > k * gi.cvar("bot_keepmax", "1.5", 0)->value * HZ)
		return false;
	if (level.framenum - op_bot[me].hurt_at < HZ)
		return false;           // hit: fight
	edict_t *e = self->enemy;
	if (!e || !e->inuse || !e->client)
		return false;
	vec3_t d;
	VectorSubtract(self->s.origin, e->s.origin, d);
	float dist = VectorNormalize(d);
	if (dist < gi.cvar("bot_keepnear", "384", 0)->value)
		return false;           // on him
	vec3_t fwd;
	AngleVectors(e->client->v_angle, fwd, NULL, NULL);
	if (DotProduct(fwd, d) > 0.97f)
		return false;           // aimed at him (within 14 degrees)
	return true;
}

static void op_let_go(edict_t *self, int me, const char *why)
{
	if (getenv("DN_OP"))    // OP temporary
		gi.dprintf("OPEND %d c%d run %d t %d of %d why %s flow %d\n", (int)level.framenum, me, op_bot[me].run, op_time(op_bot[me].t0), op.runs[op_bot[me].run].n, why, op_bot[me].run >= op.nopen);
	qboolean was_flow = op_bot[me].run >= op.nopen;
	if (!strcmp(why, "nolaunch")) {
		// none from here again for a while: a bot stood on a start took its
		// pieces up and let them go every frame, 550-750 times, frozen
		// (10 Dec 2026)
		VectorCopy(self->s.origin, op_bot[me].bad_at);
		op_bot[me].bad_until = level.framenum + 3 * HZ;
	}
	pl_end(self, me, why);
	op_bot[me].run = -1;
	op_bot[me].lost = 0;
	// players' movement first: the next piece at once (the bot library's
	// paths are only for where there is none)
	op_bot[me].retry_at = level.framenum + (was_flow ? 1 : FL_RETRY * HZ / 10);
	// a fresh path from where it is now
	self->bot.state = BOT_MOVE_STATE_NAV;
	self->bot.goal_node = INVALID;
	self->bot.node_list_count = 0;
}

// In the countdown, on a spawn a player left from: take one of his runs
static void op_choose(edict_t *self, int me)
{
	static cvar_t *bot_openings;
	if (!bot_openings)
		bot_openings = gi.cvar("bot_openings", "1", 0);

	int since = 43 - lights_camera_action;     // frames since LIGHTS, as the routes count them
	int t0 = level.framenum - since * HZ / 10;
	if (op_bot[me].round_tried && abs(op_bot[me].round_tried - t0) < 2 * HZ)
		return;             // chose (or not) this round already
	op_bot[me].round_tried = t0;
	if (bot_openings->value <= 0 || random() >= bot_openings->value)
		return;

	OP_LoadAll();
	if (!op.nopen)
		return;

	static int cand[OP_MAX_RUNS];
	int nc = 0;
	for (int i = 0; i < op.nopen && i < OP_MAX_RUNS; i++) {
		const op_frame_t *f0 = &op.runs[i].f[0];
		if (fabsf(f0->o[0] - self->s.origin[0]) > OP_START_XY || fabsf(f0->o[1] - self->s.origin[1]) > OP_START_XY ||
			fabsf(f0->o[2] - self->s.origin[2]) > OP_START_Z)
			continue;
		if (op.runs[i].n <= since + 2)
			continue;
		if (abs(op_taken_at[i] - t0) < 2 * HZ)
			continue;       // a teammate on the same spot took this one
		if (!op_allowed(self, i))
			continue;       // too hard a one for its skill
		cand[nc++] = i;
	}
	if (!nc)
		return;
	nc = op_by_weapon(self, cand, NULL, nc);
	nc = op_by_skill(self, cand, NULL, nc);
	int pick = cand[rand() % nc];
	op_taken_at[pick] = t0;
	op_bot[me].run = pick;
	if (getenv("DN_OP"))    // DIFF temporary
		gi.dprintf("DIFF %d c%d %.2f dj %d fast %d skill %.1f wc %d/%d\n", (int)level.framenum, me, op.runs[pick].diff, op.runs[pick].dj, op.runs[pick].fast, self->bot.skill.overall, op.runs[pick].wc, op_wclass(self));
	op_bot[me].t0 = t0;
	op_bot[me].lost = 0;
}

// may a body walk straight from here to there
static qboolean fl_walkable(edict_t *self, const vec3_t to)
{
	static const vec3_t mins = { -16, -16, -24 + STEPSIZE }, maxs = { 16, 16, 32 };
	trace_t tr = gi.trace(self->s.origin, (float *)mins, (float *)maxs, to, self, MASK_PLAYERSOLID);
	return tr.fraction == 1 && !tr.startsolid;
}

// In the round, on the ground with nobody in sight: a piece of the players'
// movement that starts where the bot is, going about the way it is going.
// Stood about (or backing off from someone) a piece starting a little off
// will do as well, in any heading: it walks to it first.
// Place balance: where the bots have been, against where the players were
// (their recorded runs). A piece is picked weighted by how much more the
// players were where it ends than the bots have been - the bots kept to the
// ground floor (players are upstairs 37% of the time, the bots 19%)
#define PB_CELLS 8192
static float pb_player[PB_CELLS], pb_bot[PB_CELLS], pb_ptotal, pb_btotal;
static int pb_built_for = -1;

static int pb_cell(const vec3_t o)
{
	unsigned x = (unsigned)(int)floorf(o[0] / 192), y = (unsigned)(int)floorf(o[1] / 192), z = (unsigned)(int)floorf(o[2] / 96);
	return (int)((x * 73856093u) ^ (y * 19349663u) ^ (z * 83492791u)) & (PB_CELLS - 1);
}

static qboolean pb_on(void)
{
	static cvar_t *bot_placebalance;
	if (!bot_placebalance)
		bot_placebalance = gi.cvar("bot_placebalance", "0", 0);
	if (bot_placebalance->value <= 0 || !op.count)
		return false;
	if (pb_built_for != op.count) {
		memset(pb_player, 0, sizeof(pb_player));
		memset(pb_bot, 0, sizeof(pb_bot));
		pb_ptotal = pb_btotal = 0;
		for (int i = 0; i < op.count; i++)
			for (int k = 0; k < op.runs[i].n; k++) {
				vec3_t o;
				op_origin(&op.runs[i].f[k], o);
				pb_player[pb_cell(o)]++;
				pb_ptotal++;
			}
		pb_built_for = op.count;
	}
	return pb_ptotal > 0;
}

// a bot's frame, alive and in the round
void BOTLIB_PlaceTick(edict_t *self)
{
	if (pb_built_for < 0 || self->health <= 0 || self->solid == SOLID_NOT)
		return;
	pb_bot[pb_cell(self->s.origin)]++;
	pb_btotal++;
}

static int pb_pick(const int *cand, int nc)
{
	static float w[4096];
	float sum = 0;
	for (int c = 0; c < nc; c++) {
		const op_run_t *r = &op.runs[cand[c]];
		vec3_t e;
		op_origin(&r->f[r->n - 1], e);
		int cell = pb_cell(e);
		float ps = pb_player[cell] / pb_ptotal, bs = (pb_bot[cell] + 1) / (pb_btotal + 1);
		w[c] = Q_clipf(sqrtf(ps / max(bs, 1e-6f)), 0.1f, 10);
		sum += w[c];
	}
	float x = random() * sum;
	for (int c = 0; c < nc; c++) {
		x -= w[c];
		if (x <= 0)
			return cand[c];
	}
	return cand[nc - 1];
}

static qboolean fl_choose(edict_t *self, int me)
{
	static cvar_t *bot_flows;
	if (!bot_flows)
		bot_flows = gi.cvar("bot_flows", "1", 0);
	if (bot_flows->value <= 0 || !op.cell_key || op.count <= op.nopen)
		return false;
	if (!team_round_going || lights_camera_action > 0 || self->bot.see_enemies ||
		BOTLIB_MoveBusy(self) || op_bot[me].retry_at > level.framenum) {
		if (getenv("DN_OP") && op_bot[me].slow >= FL_SLOW && op_bot[me].slow % 10 == 0)   // OP temporary
			gi.dprintf("FLNO %d c%d %s\n", (int)level.framenum, me, !team_round_going ? "noround" : lights_camera_action > 0 ? "lca" : !self->groundentity ? "air" :
				self->bot.see_enemies ? "enemy" : BOTLIB_MoveBusy(self) ? "move" : "retry");
		(void)0;
		return false;
	}

	vec3_t v = { self->velocity[0], self->velocity[1], 0 };
	float speed = VectorLength(v);
	vec3_t flee;
	qboolean fleeing = BOTLIB_FleeFrom(self, flee);
	qboolean stood = op_bot[me].slow >= FL_SLOW;
	qboolean must_go = op_bot[me].slow >= FL_HOLD_MAX;
	static int cand[4096], near[4096];
	static float near_d[4096];
	int nc = 0, nn = 0;
	for (int dx = -2; dx <= 2; dx++)
		for (int dy = -2; dy <= 2; dy++)
			for (int dz = -1; dz <= 1; dz++) {
				int h = fl_slot(fl_key(self->s.origin[0] + dx * FL_CELL, self->s.origin[1] + dy * FL_CELL, self->s.origin[2] + dz * FL_CELL), false);
				if (h < 0)
					continue;
				for (int i = op.cell_head[h]; i >= 0 && nc < 4096 && nn < 4096; i = op.next[i]) {
					if (!op_allowed(self, i))
						continue;       // too hard a one for its skill
					const op_frame_t *f = op.runs[i].f;
					if (level.framenum < op_bot[me].bad_until && fabsf(f[0].o[0] - op_bot[me].bad_at[0]) < 48 &&
						fabsf(f[0].o[1] - op_bot[me].bad_at[1]) < 48 && fabsf(f[0].o[2] - op_bot[me].bad_at[2]) < 48)
						continue;       // a launch just failed from here
					const op_frame_t *fe = &f[op.runs[i].n - 1];
					float ax = fabsf(f[0].o[0] - self->s.origin[0]), ay = fabsf(f[0].o[1] - self->s.origin[1]), az = fabsf(f[0].o[2] - self->s.origin[2]);
					if (ax > FL_NEAR_XY || ay > FL_NEAR_XY || az > FL_NEAR_Z)
						continue;
					vec3_t a0 = { f[0].o[0], f[0].o[1], f[0].o[2] }, a1 = { fe->o[0], fe->o[1], fe->o[2] };
					if (!self->groundentity) {
						// in the air: only his pieces in the air too, going as it goes
						if (f[0].flags & OPF_GROUND || ax > FL_START_XY || ay > FL_START_XY || az > FL_START_Z)
							continue;
						float dvx = (f[1].o[0] - f[0].o[0]) * 10.0f - self->velocity[0], dvy = (f[1].o[1] - f[0].o[1]) * 10.0f - self->velocity[1];
						if (dvx * dvx + dvy * dvy > 150 * 150)
							continue;
						cand[nc++] = i;
						continue;
					}
					if (!(f[0].flags & OPF_GROUND))
						continue;       // on the ground: one he took up on the ground
					if (must_go && Distance(a0, a1) < FL_HOLD_GO)
						continue;       // stood long enough: somewhere else now
					if (fleeing && Distance(a1, flee) < Distance(a0, flee) + 128)
						continue;       // going away from the one it let be
					qboolean here = ax <= FL_START_XY && ay <= FL_START_XY && az <= FL_START_Z;
					// his velocity as the piece starts, against the bot's
					vec3_t pv = { (f[1].o[0] - f[0].o[0]) * 10.0f, (f[1].o[1] - f[0].o[1]) * 10.0f, 0 };
					float ps = VectorLength(pv);
					qboolean heading = fleeing || (speed > 150 ? (ps >= 100 && DotProduct(pv, v) >= 0.5f * ps * speed) : ps <= 300);
					if (here && heading)
						cand[nc++] = i;
					else {      // a piece a little off, walked to: rather that than the bot library's way
						near_d[nn] = Distance(a0, self->s.origin);
						near[nn++] = i;
					}
				}
			}
	nc = op_by_weapon(self, cand, NULL, nc);
	nn = op_by_weapon(self, near, near_d, nn);
	nc = op_by_skill(self, cand, NULL, nc);
	nn = op_by_skill(self, near, near_d, nn);
	int pick = -1;
	qboolean walk = false;
	static cvar_t *bot_hunt;
	if (!bot_hunt)
		bot_hunt = gi.cvar("bot_hunt", "0.7", 0);
	// late in the round the players go looking: certain from 20 s on
	float hunt = bot_hunt->value;
	qboolean late = current_round_length > gi.cvar("bot_huntlate", "8", 0)->value * HZ;
	if (late && hunt > 0)
		hunt = 1;
	if (late && !fleeing && nn > 0) {
		// none of the pieces here gets it nearer him: one a little off that does
		float now = 1e9f, best_here = 1e9f, best_near = 1e9f;
		int bn = -1;
		for (int i = 0; i <= num_players; i++) {
			edict_t *o = players[i];
			if (!o || o == self || !o->inuse || o->solid == SOLID_NOT || o->health <= 0 || OnSameTeam(self, o))
				continue;
			now = min(now, Distance(self->s.origin, o->s.origin));
		}
		for (int pass = 0; pass < 2; pass++) {
			int cnt = pass ? nn : nc, *list = pass ? near : cand;
			for (int c = 0; c < cnt; c++) {
				const op_run_t *r = &op.runs[list[c]];
				vec3_t e;
				op_origin(&r->f[r->n - 1], e);
				float d = 1e9f;
				for (int i = 0; i <= num_players; i++) {
					edict_t *o = players[i];
					if (!o || o == self || !o->inuse || o->solid == SOLID_NOT || o->health <= 0 || OnSameTeam(self, o))
						continue;
					d = min(d, Distance(e, o->s.origin));
				}
				if (!pass)
					best_here = min(best_here, d);
				else if (d < best_near) {
					vec3_t a0;
					op_origin(&r->f[0], a0);
					if (fl_walkable(self, a0)) {
						best_near = d;
						bn = list[c];
					}
				}
			}
		}
		if (now < 1e8f && best_here > now - 50 && bn >= 0 && best_near < best_here - 100) {
			pick = bn;
			walk = true;
			nc = 0;
		}
	}
	if (pick < 0 && nc > 1 && !fleeing && random() < hunt) {
		// players go to the fight: of the pieces that fit, one of those
		// ending nearest an enemy (the quarter nearest)
		static float d_end[4096];
		for (int c = 0; c < nc; c++) {
			const op_run_t *r = &op.runs[cand[c]];
			vec3_t e;
			op_origin(&r->f[r->n - 1], e);
			float best = 1e9f;
			for (int i = 0; i <= num_players; i++) {
				edict_t *o = players[i];
				if (!o || o == self || !o->inuse || o->solid == SOLID_NOT || o->health <= 0 || OnSameTeam(self, o))
					continue;
				float d = Distance(e, o->s.origin);
				if (d < best)
					best = d;
			}
			d_end[c] = best;
		}
		// the quarter nearest: partial selection by a threshold
		float lo = 1e9f, hi = 0;
		for (int c = 0; c < nc; c++) {
			lo = min(lo, d_end[c]);
			hi = max(hi, d_end[c]);
		}
		float cut = lo + (hi - lo) * 0.25f;
		int m = 0;
		for (int c = 0; c < nc; c++)
			if (d_end[c] <= cut)
				cand[m++] = cand[c];
		nc = m > 0 ? m : nc;
	}
	if (pick >= 0)
		;
	else if (nc > 1 && pb_on())
		pick = pb_pick(cand, nc);
	else if (nc)
		pick = cand[rand() % nc];
	else if (nn) {
		// the nearest few that can be walked to in a straight line
		for (int tries = 0; tries < 6 && pick < 0; tries++) {
			int best = -1;
			for (int k = 0; k < nn; k++)
				if (near[k] >= 0 && (best < 0 || near_d[k] < near_d[best]))
					best = k;
			if (best < 0)
				break;
			vec3_t a0;
			op_origin(&op.runs[near[best]].f[0], a0);
			if (fl_walkable(self, a0)) {
				pick = near[best];
				walk = true;
			}
			near[best] = -1;
		}
	}
	if (pick < 0) {
		if (getenv("DN_OP") && stood)   // OP temporary
			gi.dprintf("FLNO %d c%d nopiece here %d near %d\n", (int)level.framenum, me, nc, nn);
		op_bot[me].retry_at = level.framenum + FL_RETRY * HZ / 10;
		return false;
	}
	op_bot[me].run = pick;
	if (getenv("DN_OP"))    // DIFF temporary
		gi.dprintf("DIFF %d c%d %.2f dj %d fast %d skill %.1f wc %d/%d\n", (int)level.framenum, me, op.runs[pick].diff, op.runs[pick].dj, op.runs[pick].fast, self->bot.skill.overall, op.runs[pick].wc, op_wclass(self));
	op_bot[me].t0 = level.framenum;
	op_bot[me].lost = 0;
	op_bot[me].approach = walk;
	op_bot[me].approach_until = level.framenum + 2 * HZ;
	return true;
}

/*
 * Routes made of the players' own movement: a piece ends where others
 * start, so the pieces are a graph, and a search over it finds a chain of
 * them to a goal. A flank: a place that sees where the enemy was, from
 * well round to his side (PL_FLANK_ANGLE off the line between them),
 * PL_NEAR to PL_FAR from him, reached keeping out of his sight where it
 * can - a piece ending in his view costs extra.
 */
#define PL_LINK_XY      64      // a piece follows another that ends this near its start
#define PL_LINK_Z       32
#define PL_MAX_EXPAND   1500
#define PL_MAX_PIECES   6
#define PL_NEAR         200
#define PL_FAR          900
#define PL_FLANK_ANGLE  60
#define PL_SEEN_COST    2.0f    // pieces' worth, for one ending in his sight

static float *pl_cost;
static int *pl_parent, *pl_depth, *pl_stamp, pl_round;

typedef struct { float c; int i; } pl_item_t;

static void pl_push(pl_item_t *h, int *n, float c, int i)
{
	int k = (*n)++;
	while (k > 0 && h[(k - 1) / 2].c > c) {
		h[k] = h[(k - 1) / 2];
		k = (k - 1) / 2;
	}
	h[k].c = c;
	h[k].i = i;
}

static pl_item_t pl_pop(pl_item_t *h, int *n)
{
	pl_item_t top = h[0], last = h[--(*n)];
	int k = 0;
	for (;;) {
		int c = 2 * k + 1;
		if (c >= *n)
			break;
		if (c + 1 < *n && h[c + 1].c < h[c].c)
			c++;
		if (h[c].c >= last.c)
			break;
		h[k] = h[c];
		k = c;
	}
	h[k] = last;
	return top;
}

static qboolean pl_sees(const vec3_t from, const vec3_t to)
{
	vec3_t a, b;
	VectorCopy(from, a);
	VectorCopy(to, b);
	a[2] += 22;
	b[2] += 22;
	trace_t tr = gi.trace(a, NULL, NULL, b, NULL, MASK_SOLID);
	return tr.fraction == 1;
}

qboolean BOTLIB_PlanFlank(edict_t *self, edict_t *enemy)
{
	int me = self - g_edicts;
	if (me < 1 || me > MAX_CLIENTS || !op.cell_key || op.count <= op.nopen || !enemy)
		return false;
	static int pl_alloc;
	if (pl_alloc < op.count) {
		free(pl_cost);
		free(pl_parent);
		free(pl_depth);
		free(pl_stamp);
		pl_cost = NULL;
		pl_alloc = op.count;
	}
	if (!pl_cost) {
		pl_cost = malloc(sizeof(float) * op.count);
		pl_parent = malloc(sizeof(int) * op.count);
		pl_depth = malloc(sizeof(int) * op.count);
		pl_stamp = calloc(op.count, sizeof(int));
		if (!pl_cost || !pl_parent || !pl_depth || !pl_stamp)
			return false;
	}
	pl_round++;

	vec3_t e, side;
	VectorCopy(enemy->s.origin, e);
	VectorSubtract(self->s.origin, e, side);
	side[2] = 0;
	VectorNormalize(side);
	float cos_flank = cosf(DEG2RAD(PL_FLANK_ANGLE));

	static pl_item_t heap[PL_MAX_EXPAND * 8];
	int hn = 0;
	// first pieces: those starting near the bot, walked to in a straight line
	for (int dx = -1; dx <= 1; dx++)
		for (int dy = -1; dy <= 1; dy++)
			for (int dz = -1; dz <= 1; dz++) {
				int h = fl_slot(fl_key(self->s.origin[0] + dx * FL_CELL, self->s.origin[1] + dy * FL_CELL, self->s.origin[2] + dz * FL_CELL), false);
				for (int i = h >= 0 ? op.cell_head[h] : -1; i >= 0; i = op.next[i]) {
					vec3_t a0;
					op_origin(&op.runs[i].f[0], a0);
					if (fabsf(a0[0] - self->s.origin[0]) > FL_START_XY * 1.5f || fabsf(a0[1] - self->s.origin[1]) > FL_START_XY * 1.5f ||
						fabsf(a0[2] - self->s.origin[2]) > FL_NEAR_Z)
						continue;
					if (hn >= (int)q_countof(heap) - 1)
						break;
					pl_stamp[i] = pl_round;
					pl_cost[i] = 1;
					pl_parent[i] = -1;
					pl_depth[i] = 1;
					pl_push(heap, &hn, 1, i);
				}
			}

	int goal = -1, expanded = 0;
	while (hn && expanded < PL_MAX_EXPAND) {
		pl_item_t it = pl_pop(heap, &hn);
		int a = it.i;
		if (it.c > pl_cost[a])
			continue;
		expanded++;
		const op_run_t *r = &op.runs[a];
		vec3_t end, d;
		op_origin(&r->f[r->n - 1], end);
		VectorSubtract(end, e, d);
		float dz = d[2];
		d[2] = 0;
		float dist = VectorNormalize(d);
		if (dist >= PL_NEAR && dist <= PL_FAR && fabsf(dz) < 200 && DotProduct(d, side) <= cos_flank && pl_sees(end, e)) {
			goal = a;
			break;
		}
		if (pl_depth[a] >= PL_MAX_PIECES)
			continue;
		// the pieces that start where this one ends
		for (int dx = -1; dx <= 1; dx++)
			for (int dy = -1; dy <= 1; dy++) {
				int h = fl_slot(fl_key(end[0] + dx * FL_CELL, end[1] + dy * FL_CELL, end[2]), false);
				for (int b = h >= 0 ? op.cell_head[h] : -1; b >= 0; b = op.next[b]) {
					const op_frame_t *s0 = &op.runs[b].f[0];
					if (fabsf(s0->o[0] - end[0]) > PL_LINK_XY || fabsf(s0->o[1] - end[1]) > PL_LINK_XY || fabsf(s0->o[2] - end[2]) > PL_LINK_Z)
						continue;
					vec3_t bend;
					op_origin(&op.runs[b].f[op.runs[b].n - 1], bend);
					float c = it.c + 1 + (pl_sees(bend, e) ? PL_SEEN_COST : 0);
					if (pl_stamp[b] == pl_round && pl_cost[b] <= c)
						continue;
					if (hn >= (int)q_countof(heap) - 1)
						continue;
					pl_stamp[b] = pl_round;
					pl_cost[b] = c;
					pl_parent[b] = a;
					pl_depth[b] = pl_depth[a] + 1;
					pl_push(heap, &hn, c, b);
				}
			}
	}
	if (goal < 0) {
		if (getenv("DN_SEE"))   // SEE temporary
			gi.dprintf("FLANK c%d none (%d expanded)\n", me, expanded);
		return false;
	}
	int chain[PL_MAX_PIECES + 1], n = 0;
	for (int a = goal; a >= 0 && n <= PL_MAX_PIECES; a = pl_parent[a])
		chain[n++] = a;
	op_bot[me].plan_n = 0;
	for (int k = n - 1; k >= 0; k--)
		op_bot[me].plan[op_bot[me].plan_n++] = chain[k];
	op_bot[me].plan_i = 0;
	op_bot[me].plan_enemy = enemy;
	VectorCopy(e, op_bot[me].plan_look);
	op_bot[me].plan_until = level.framenum + (n * 4 + 3) * HZ;
	// start it: the first piece, walked to if a little off
	vec3_t a0;
	op_origin(&op.runs[op_bot[me].plan[0]].f[0], a0);
	op_bot[me].run = op_bot[me].plan[0];
	op_bot[me].t0 = level.framenum;
	op_bot[me].lost = 0;
	op_bot[me].approach = fabsf(a0[0] - self->s.origin[0]) > FL_START_XY / 2 || fabsf(a0[1] - self->s.origin[1]) > FL_START_XY / 2;
	op_bot[me].approach_until = level.framenum + 2 * HZ;
	if (getenv("DN_SEE"))   // SEE temporary
		gi.dprintf("FLANK c%d %d pieces (%d expanded) to %d %d %d\n", me, n, expanded, op.runs[goal].f[op.runs[goal].n - 1].o[0], op.runs[goal].f[op.runs[goal].n - 1].o[1], op.runs[goal].f[op.runs[goal].n - 1].o[2]);
	return true;
}

static void pl_end(edict_t *self, int me, const char *why)
{
	if (!op_bot[me].plan_n)
		return;
	if (getenv("DN_SEE"))   // SEE temporary
		gi.dprintf("FLANKEND %d c%d %s at piece %d of %d\n", (int)level.framenum, me, why, op_bot[me].plan_i + 1, op_bot[me].plan_n);
	if (op_bot[me].plan_enemy)
		BOTLIB_SenseClearAvoid(self, op_bot[me].plan_enemy);
	op_bot[me].plan_n = 0;
	op_bot[me].plan_enemy = NULL;
}

// Is a bot playing an opening back this frame?
static qboolean op_active(edict_t *self, int me);

// once a frame: asked from the think and from the input
qboolean BOTLIB_OpeningActive(edict_t *self)
{
	static int asked_at[MAX_CLIENTS + 1];
	static qboolean answer[MAX_CLIENTS + 1];
	int me = self - g_edicts;

	if (me < 1 || me > MAX_CLIENTS)
		return false;
	if (asked_at[me] != level.framenum + 1) {
		asked_at[me] = level.framenum + 1;
		answer[me] = op_active(self, me);
	}
	return answer[me];
}

static qboolean op_active(edict_t *self, int me)
{

	if (!teamplay->value)
		return false;
	if (strcmp(op.map, level.mapname)) {
		op.loaded = false;
		OP_LoadAll();
	}
	if (self->health <= 0 || self->solid == SOLID_NOT) {
		op_bot[me].run = -1;
		op_bot[me].slow = 0;
		return false;
	}
	if (self->velocity[0] * self->velocity[0] + self->velocity[1] * self->velocity[1] < 50 * 50 && !self->bot.see_enemies)
		op_bot[me].slow++;
	else
		op_bot[me].slow = 0;
	if (op_bot[me].run < 0) {
		if (lights_camera_action > 0)
			op_choose(self, me);
		else
			fl_choose(self, me);
		if (op_bot[me].run < 0)
			return false;
	}

	const op_run_t *r = &op.runs[op_bot[me].run];
	if (op_bot[me].approach) {
		// walking to the piece's start: there, it begins; held up, given up
		vec3_t a0;
		op_origin(&r->f[0], a0);
		qboolean on = op_play_on(self, me, r, -100);
		if (!on || level.framenum > op_bot[me].approach_until) {
			op_let_go(self, me, !on ? "enemy" : "approach");
			return false;
		}
		if (fabsf(a0[0] - self->s.origin[0]) <= FL_START_XY / 2 && fabsf(a0[1] - self->s.origin[1]) <= FL_START_XY / 2) {
			op_bot[me].approach = false;
			op_bot[me].t0 = level.framenum;
		} else
			return true;
	}
	int t = op_time(op_bot[me].t0);
	if (t + 1 >= r->n && op_bot[me].run >= op.nopen && !self->bot.see_enemies) {
		// a piece played out: the next from where it is now, or the bot
		// library's way on
		op_bot[me].run = -1;
		op_bot[me].retry_at = 0;
		if (op_bot[me].plan_n && ++op_bot[me].plan_i < op_bot[me].plan_n && level.framenum < op_bot[me].plan_until) {
			// the plan's next piece
			int nx = op_bot[me].plan[op_bot[me].plan_i];
			vec3_t a0;
			op_origin(&op.runs[nx].f[0], a0);
			op_bot[me].run = nx;
			op_bot[me].t0 = level.framenum;
			op_bot[me].lost = 0;
			op_bot[me].approach = fabsf(a0[0] - self->s.origin[0]) > FL_START_XY / 2 || fabsf(a0[1] - self->s.origin[1]) > FL_START_XY / 2;
			op_bot[me].approach_until = level.framenum + 2 * HZ;
			return true;
		}
		if (op_bot[me].plan_n)
			pl_end(self, me, op_bot[me].plan_i >= op_bot[me].plan_n ? "there" : "late");
		if (!fl_choose(self, me)) {
			op_bot[me].run = op.nopen;      // for the let-go's note
			op_let_go(self, me, "end");
			op_bot[me].retry_at = level.framenum + FL_RETRY * HZ / 10;
			return false;
		}
		r = &op.runs[op_bot[me].run];
		t = 0;
	}
	// an opening is played on through an enemy in sight ("bot_openkeep"):
	// the players' openings have their reaction to him in them, and the
	// bot library's aim fires over it - let go, the bots ran their fights
	// off the walkways players hold (spawned upstairs, 76% of players were
	// still up 2 s on, the bots 45%)
	qboolean keep = op_bot[me].run < op.nopen && gi.cvar("bot_openkeep", "0", 0)->value > 0;
	if (t < 0 || t + 1 >= r->n || (!keep && !op_play_on(self, me, r, t))) {
		op_let_go(self, me, t + 1 >= r->n ? "end" : "enemy");
		return false;
	}
	vec3_t at;
	op_origin(&r->f[t], at);
	{
		vec3_t sh;
		op_shift(self, me, t, sh);
		VectorAdd(at, sh, at);
	}
	float off = Distance(at, self->s.origin);
	if (getenv("DN_OP"))    // OP temporary
		gi.dprintf("OPF %d c%d run %d t %d off %.0f gnd %d rgnd %d speed %.0f\n", (int)level.framenum, me, op_bot[me].run, t, off, self->groundentity != NULL, r->f[t].flags & 1, VectorLength(tv(self->velocity[0], self->velocity[1], 0)));
	if (off > OP_GONE) {
		op_let_go(self, me, "gone");
		return false;
	}
	op_bot[me].lost = off > OP_LOST ? op_bot[me].lost + 1 : 0;
	if (op_bot[me].lost >= OP_LOST_FRAMES) {
		op_let_go(self, me, "lost");
		return false;
	}
	return true;
}

// The way to push (and how hard) whose velocity at the end of the frame is
// nearest vd: the player movement stepped as the frame's commands are -
// on the ground friction, then 3000 u/s^2 toward the keys up to their
// speed; in the air 300 u/s^2, none past 300 along the keys. Strafing at
// the angle that gains most, in the air or on the ground (where at a
// fine enough step it beats the friction - players run 370 that way),
// falls out of it.
float BOTLIB_BestPush(const vec3_t v, const vec3_t vd, qboolean ground, vec3_t wish)
{
	cvar_t *subs = gi.cvar("bot_substeps", "8", 0);
	int steps = subs->value >= 1 ? (int)subs->value : 1;
	float dt = 1.0f / HZ / steps;
	float best = 1e18f, keys = 0;
	float want = sqrtf(vd[0] * vd[0] + vd[1] * vd[1]);
	float mags[2] = { 300, want < 300 ? want : 300 };

	VectorClear(wish);
	for (int m = 0; m < (ground && want < 300 ? 2 : 1); m++) {
		for (int a = -1; a < 144; a++) {
			vec3_t w = { 0, 0, 0 }, nv;
			if (a >= 0)
				VectorSet(w, cosf(DEG2RAD(a * 2.5f)), sinf(DEG2RAD(a * 2.5f)), 0);
			float wishspeed = a >= 0 ? mags[m] : 0;
			VectorSet(nv, v[0], v[1], 0);
			for (int st = 0; st < steps; st++) {
				if (ground) {
					float sp = sqrtf(nv[0] * nv[0] + nv[1] * nv[1]);
					if (sp > 0) {
						float drop = (sp < 100 ? 100 : sp) * 6 * dt;
						float ns = sp - drop;
						if (ns < 0)
							ns = 0;
						VectorScale(nv, ns / sp, nv);
					}
				}
				if (a < 0)
					continue;
				float add = wishspeed - DotProduct(nv, w);
				if (add <= 0)
					continue;
				float acc = (ground ? 10 : 1) * dt * wishspeed;
				if (acc > add)
					acc = add;
				VectorMA(nv, acc, w, nv);
			}
			float d = (nv[0] - vd[0]) * (nv[0] - vd[0]) + (nv[1] - vd[1]) * (nv[1] - vd[1]);
			if (d < best) {
				best = d;
				VectorCopy(w, wish);
				keys = wishspeed;
			}
		}
	}
	return keys;
}

// The keys for this frame of the run: what puts the bot where the player
// was the next frame, looking where he looked
/*
 * Where the keys cannot keep up with him - a jump higher or further than
 * a bot's own makes, a speed it has not built up, a push off course -
 * the bot is carried along his track: its velocity set to arrive where
 * he was a frame on (the movement still runs it, so no wall is passed).
 * "bot_track" 0: never; 1: only off his track or in his jumps; 2 (the
 * default, scored best): always.
 */
#define TRACK_OFF_XY    24      // this far beside him: back on
#define TRACK_OFF_Z     6       // in his jump, this far above or below

// A piece is played from where the bot took it up: his track shifted by
// how far off his start the bot was, the shift fading out over a second
// and a half ("bot_trackshift"). Pulled onto his exact line at once, the
// bots lurched sideways at every piece's start - toward a recorded point
#define SHIFT_FADE      15.0f   // frames

static void op_shift(edict_t *self, int me, int t, vec3_t out)
{
	VectorClear(out);
	if (gi.cvar("bot_trackshift", "1", 0)->value <= 0 || op_bot[me].run < 0)
		return;
	const op_run_t *r = &op.runs[op_bot[me].run];
	if (op_bot[me].shift_run != op_bot[me].run || op_bot[me].shift_t0 != op_bot[me].t0) {
		vec3_t a;
		int t0 = t < 0 ? 0 : t >= r->n ? r->n - 1 : t;
		op_origin(&r->f[t0], a);
		op_bot[me].shift_run = op_bot[me].run;
		op_bot[me].shift_t0 = op_bot[me].t0;
		VectorSet(op_bot[me].shift, self->s.origin[0] - a[0], self->s.origin[1] - a[1], 0);
		op_bot[me].shift[2] = (float)t0;      // the frame it was taken at
	}
	float age = t - op_bot[me].shift[2];
	if (age < 0)
		age = 0;
	float k = expf(-age / SHIFT_FADE);
	out[0] = op_bot[me].shift[0] * k;
	out[1] = op_bot[me].shift[1] * k;
}

#define TRACK_CORR_MAX  150     // u/s at most of pull back onto his track

static void op_track(edict_t *self, const op_run_t *r, int t, int k, const vec3_t pt, const vec3_t pk)
{
	static cvar_t *bot_track;
	if (!bot_track)
		bot_track = gi.cvar("bot_track", "2", 0);
	if (bot_track->value <= 0 || k == t)
		return;
	const op_frame_t *ft = &r->f[t], *fk = &r->f[k];
	float g = sv_gravity ? sv_gravity->value : 800;
	float off_xy = sqrtf((pt[0] - self->s.origin[0]) * (pt[0] - self->s.origin[0]) + (pt[1] - self->s.origin[1]) * (pt[1] - self->s.origin[1]));
	qboolean he_air = !(fk->flags & OPF_GROUND);
	qboolean jump = he_air && (pk[2] > pt[2] + 4 || !(ft->flags & OPF_GROUND));
	float off_z = pt[2] - self->s.origin[2];
	qboolean always = bot_track->value >= 2;
	if (self->groundentity)
		op_bot[self - g_edicts].kick_at = 0;      // down: no second jump pending
	// "bot_airphysics": up in the air the bot flies as a player does -
	// gravity and the air control of its keys, nothing set. The launch
	// (velocity set as it leaves the ground with him) is the one
	// correction; mid-air only his own second jump off a ledge is given,
	// should the bot not make it itself. Set each frame in the air, the
	// arcs kicked and dipped
	// (none of it with leg damage: a player so hit cannot jump at all)
	if (!self->groundentity && !self->client->leg_damage && gi.cvar("bot_airphysics", "1", 0)->value > 0) {
		float rk = (pk[2] - pt[2]) * 10, rt = rk;
		if (t > 0) {
			vec3_t pp;
			op_origin(&r->f[t - 1], pp);
			rt = (pt[2] - pp[2]) * 10;
		}
		{
			int me = self - g_edicts;
			if (op_bot[me].kick_at && level.framenum >= op_bot[me].kick_at) {
				// its own double jump's second jump, as the launch planned it
				float vz = min(sqrtf(2 * g * max(op_bot[me].kick_top - self->s.origin[2], 0.0f)), self->velocity[2] + 270);
				if (vz > self->velocity[2])
					self->velocity[2] = vz;
				op_bot[me].kick_at = 0;
			}
		}
		if (rk - rt >= 150 && self->velocity[2] < rk && (rt <= 180 && rt >= -100)) {
			// he jumped again in the air: as the movement would, +270
			self->velocity[2] = max(self->velocity[2], 0) + 270;
		}
		// sideways, what air control could give a player: toward his
		// velocity and track, 30 u/s a frame at most
		float gain = gi.cvar("bot_track_gain", "3", 0)->value;
		float wx = (pk[0] - pt[0]) * 10 + (pt[0] - self->s.origin[0]) * gain, wy = (pk[1] - pt[1]) * 10 + (pt[1] - self->s.origin[1]) * gain;
		float dx = wx - self->velocity[0], dy = wy - self->velocity[1], dl = sqrtf(dx * dx + dy * dy);
		if (dl > 30) {
			dx *= 30 / dl;
			dy *= 30 / dl;
		}
		self->velocity[0] += dx;
		self->velocity[1] += dy;
		return;
	}
	qboolean fix_xy = always || off_xy > TRACK_OFF_XY || jump;
	qboolean fix_z = he_air && (always || (jump && fabsf(off_z) > TRACK_OFF_Z) || (self->groundentity && pk[2] > self->s.origin[2] + 10));
	// he is down, the bot still up from his jump: down to where he landed
	qboolean land = !he_air && !self->groundentity && (always || jump || off_z < -TRACK_OFF_Z);
	// the launch, aimed: as he leaves the ground (or the bot, still down,
	// is late for it) the velocity that lands where he landed, when he did,
	// under gravity alone - the flight after is the player movement's
	if (self->groundentity && he_air && !self->client->leg_damage && gi.cvar("bot_airphysics", "1", 0)->value > 0) {
		int L = k;
		while (L + 1 < r->n && !(r->f[L].flags & OPF_GROUND))
			L++;
		// a jump - he went up - and a jump's flight; a walk off a ledge, a
		// fall or a ladder is the movement's own (2 s "jumps" launched
		// the bots skyward at 800 u/s)
		if (r->f[L].flags & OPF_GROUND && L > t && L - t <= 12 && pk[2] > pt[2] + 4) {
			vec3_t pl;
			op_origin(&r->f[L], pl);
			{
				vec3_t sh;
				op_shift(self, (int)(self - g_edicts), L, sh);
				VectorAdd(pl, sh, pl);
			}
			// up to his apex - as high as he went, no higher - then down to
			// where he landed: the flight time follows. Timed from his frames
			// (a tenth late on the landing, often) the bots went 60-110 up
			float apex = pt[2];
			for (int j = t; j <= L; j++)
				apex = max(apex, (float)r->f[j].o[2]);
			float up = max(apex - self->s.origin[2], 8.0f);
			float vz0 = sqrtf(2 * g * up);
			float down = max(apex - pl[2], 0.0f) + (self->s.origin[2] + up - apex);
			float T = vz0 / g + sqrtf(2 * max(down, 0.0f) / g);
			if (T < 0.1f)
				T = 0.1f;
			(void)T;
			// enough to clear his landing by the margin below: a climb, where
			// his landing is his apex, never cleared it (68 of 99 refusals);
			// up to 480 for the double jumps' 130-up (420 fell short)
			float need = pl[2] + 6 + 4 - self->s.origin[2];
			float vz = Q_clipf(sqrtf(2 * g * max(up, need)), 150, 480);
			// no higher than a player's jump ("bot_launch_vz", 300) unless
			// his was: players leave the ground under 300 up in 97% of their
			// jumps, the bots launched over it in 15% (to 480, a leap no
			// player makes); his own second jump in the air is given above
			float his_vz = (pk[2] - pt[2]) * 10 + g * 0.05f, his_xy = sqrtf((pk[0] - pt[0]) * (pk[0] - pt[0]) + (pk[1] - pt[1]) * (pk[1] - pt[1])) * 10;
			float vz_cap = max(gi.cvar("bot_launch_vz", "280", 0)->value, his_vz + 30);
			// higher than that: a double jump, as players make them - off at
			// 270, the second jump a frame on adding up to 270 more
			qboolean dbl = vz_cap > 0 && vz > vz_cap;
			float t1 = (float)max(1, (int)(0.1f * HZ + 0.5f)) / HZ, z1 = 0, v1 = vz;
			if (dbl) {
				z1 = 270 * t1 - 0.5f * g * t1 * t1;
				v1 = min(sqrtf(2 * g * max(vz * vz / (2 * g) - z1, 0.0f)), 540 - g * t1);
				vz = 270;
			}
			// the flight that gives, onto a little over his landing (the
			// physics runs a few units under an exact arc): if it does not
			// get up there, or hits anything on the way, or there is no
			// floor where he landed (shifted to the bot), no launch - the
			// bots went off roofs on short, clipped arcs (10 Dec 2026)
			float top = dbl ? self->s.origin[2] + z1 + v1 * v1 / (2 * g) : self->s.origin[2] + vz * vz / (2 * g), land_z = pl[2] + 6;
			qboolean ok = top >= land_z;
			const char *why = ok ? NULL : "low";
			float T2 = !ok ? 0 : dbl ? t1 + v1 / g + sqrtf(2 * (top - land_z) / g) : vz / g + sqrtf(2 * (top - land_z) / g);
			vec3_t lv = { 0, 0, vz };
			float hl = 0;
			if (ok) {
				lv[0] = (pl[0] - self->s.origin[0]) / T2;
				lv[1] = (pl[1] - self->s.origin[1]) / T2;
				hl = sqrtf(lv[0] * lv[0] + lv[1] * lv[1]);
				ok = hl <= 1000;
				if (!ok)
					why = "fast";
			}
			// across, about as fast as it or he runs ("bot_launch_slack" 60
			// over the faster): a bot late on his track lunged at 400-1000
			// u/s for his landing (66% of launches over 400, players' 4%).
			// It lands short on the same floor instead, and runs on from
			// there; only where that has no floor is the full reach taken
			float cur = sqrtf(self->velocity[0] * self->velocity[0] + self->velocity[1] * self->velocity[1]);
			float xy_cap = max(max(cur, his_xy), 200) + gi.cvar("bot_launch_slack", "60", 0)->value;
			int tries = ok && gi.cvar("bot_launch_slack", "60", 0)->value >= 0 && hl > xy_cap ? 2 : 1;
			for (int at = 0; at < tries; at++) {
			if (tries == 2) {
				if (at == 0) {
					VectorScale(lv, xy_cap / hl, lv);
					lv[2] = vz;
				} else {
					lv[0] *= hl / xy_cap;
					lv[1] *= hl / xy_cap;
					ok = true;
					why = NULL;
				}
			}
			if (ok) {
				vec3_t prev, pos;
				VectorCopy(self->s.origin, prev);
				for (int j = 1; j <= 10 && ok; j++) {
					float tt = T2 * j / 10;
					pos[0] = self->s.origin[0] + lv[0] * tt;
					pos[1] = self->s.origin[1] + lv[1] * tt;
					pos[2] = self->s.origin[2] + (dbl && tt > t1 ? z1 + v1 * (tt - t1) - 0.5f * g * (tt - t1) * (tt - t1) : vz * tt - 0.5f * g * tt * tt) + (j == 10 ? 2 : 0);
					trace_t tr = gi.trace(prev, self->mins, self->maxs, pos, self, MASK_PLAYERSOLID);
					if (tr.startsolid || tr.fraction < 1) {
						ok = false;
						why = tr.startsolid ? va("solid%d", j) : va("hit%d", j);
					}
					VectorCopy(pos, prev);
				}
				if (ok) {
					vec3_t below = { pos[0], pos[1], pos[2] - 32 };
					trace_t tr = gi.trace(pos, self->mins, self->maxs, below, self, MASK_PLAYERSOLID);
					ok = !tr.startsolid && tr.fraction < 1 && tr.plane.normal[2] >= 0.7f;
					if (!ok)
						why = "nofloor";
				}
			}
			if (ok)
				break;
			}
			if (!ok) {
				if (getenv("DN_OP"))    // OP temporary
					gi.dprintf("NOLAUNCH %d c%d %s up %.0f vz %.0f dz %.0f dxy %.0f\n", (int)level.framenum, (int)(self - g_edicts), why ? why : "?", up, vz0, pl[2] - self->s.origin[2], sqrtf((pl[0] - self->s.origin[0]) * (pl[0] - self->s.origin[0]) + (pl[1] - self->s.origin[1]) * (pl[1] - self->s.origin[1])));
				op_let_go(self, (int)(self - g_edicts), "nolaunch");
				return;
			}
			VectorCopy(lv, self->velocity);
			self->groundentity = NULL;
			op_bot[self - g_edicts].kick_at = dbl ? (int)level.framenum + (int)(t1 * HZ + 0.5f) : 0;
			op_bot[self - g_edicts].kick_top = top;
			if (getenv("DN_OP"))    // OP temporary
				gi.dprintf("LAUNCH %d c%d T %.1f v %.0f %.0f his %.0f %.0f%s\n", (int)level.framenum, (int)(self - g_edicts), T, sqrtf(lv[0] * lv[0] + lv[1] * lv[1]), lv[2], his_xy, his_vz, dbl ? " double" : "");
			return;
		}
	}
	// "bot_groundphysics": on the ground nothing is set either - the keys
	// drive it as a player's do (BOTLIB_OpeningRun pushes toward his
	// velocity and back onto his track). Set each frame, the velocity
	// jolted 150-300 u/s every few frames toward his recorded spot
	if (self->groundentity && gi.cvar("bot_groundphysics", "1", 0)->value > 0)
		return;
	if (!fix_xy && !fix_z && !land)
		return;
	// "bot_track_smooth": the velocity changes a frame at most as much as
	// his did (and as the player movement can: 300 u/s a frame on the
	// ground, less in the air), and the pull back onto his track is capped
	// - set outright, the bots warped and jerked (2.75% of frames changed
	// speed by over 300 u/s, players' 1.3%; 4.4% of frames in a piece)
	qboolean smooth = gi.cvar("bot_track_smooth", "1", 0)->value > 0;
	if (land) {
		float vz = (pk[2] - self->s.origin[2]) * 10 + g * 0.05f;
		if (smooth && vz < self->velocity[2] - 150)
			vz = self->velocity[2] - 150;
		if (vz < self->velocity[2])
			self->velocity[2] = vz;
	}
	if (fix_xy) {
		// his velocity, and of the way back to him "bot_track_gain"/10 a frame
		float gain = gi.cvar("bot_track_gain", "3", 0)->value;
		vec3_t c = { (pt[0] - self->s.origin[0]) * gain, (pt[1] - self->s.origin[1]) * gain, 0 };
		if (smooth) {
			float cl = VectorLength(c);
			if (cl > TRACK_CORR_MAX)
				VectorScale(c, TRACK_CORR_MAX / cl, c);
		}
		vec3_t v = { (pk[0] - pt[0]) * 10 + c[0], (pk[1] - pt[1]) * 10 + c[1], 0 };
		float l = VectorLength(v);
		if (l > 1000)
			VectorScale(v, 1000 / l, v);
		if (smooth) {
			// his own change of velocity into this frame
			float rd = 0;
			if (t > 0) {
				vec3_t pp;
				op_origin(&r->f[t - 1], pp);
				float ax = (pk[0] - pt[0]) - (pt[0] - pp[0]), ay = (pk[1] - pt[1]) - (pt[1] - pp[1]);
				rd = sqrtf(ax * ax + ay * ay) * 10;
			}
			float lim = max(rd + 60, self->groundentity ? 300 : 80);
			float dx = v[0] - self->velocity[0], dy = v[1] - self->velocity[1], dl = sqrtf(dx * dx + dy * dy);
			if (dl > lim) {
				v[0] = self->velocity[0] + dx * lim / dl;
				v[1] = self->velocity[1] + dy * lim / dl;
			}
		}
		self->velocity[0] = v[0];
		self->velocity[1] = v[1];
	}
	if (fix_z) {
		// to his height a frame on, under gravity: dz = v T - g T^2 / 2
		float vz = (pk[2] - self->s.origin[2]) * 10 + g * 0.05f;
		if (self->groundentity && vz < 150)
			vz = self->velocity[2];     // a lip or a step, not a jump: the ground move has it
		else if (self->groundentity && vz < 200)
			vz = 200;       // off the ground: the movement holds a body under 180 up to it
		if (vz > 800)
			vz = 800;
		if (smooth && !self->groundentity) {
			// up already: gravity flies it, nudged 40 u/s a frame at most -
			// set outright each frame the arc kicked and dipped mid-air.
			// His own kick up (a second jump off a ledge) is taken whole
			float rk = (pk[2] - pt[2]) * 10, rt = rk;
			if (t > 0) {
				vec3_t pp;
				op_origin(&r->f[t - 1], pp);
				rt = (pt[2] - pp[2]) * 10;
			}
			if (rk - rt < 150) {
				float lo = self->velocity[2] - 40, hi = self->velocity[2] + 40;
				vz = vz < lo ? lo : vz > hi ? hi : vz;
			}
		}
		self->velocity[2] = vz;
		if (vz > 0)
			self->groundentity = NULL;
	}
	if (getenv("DN_OP"))    // OP temporary
		gi.dprintf("TRACK %d c%d xy %.0f z %.0f %s%s\n", (int)level.framenum, (int)(self - g_edicts), off_xy, off_z, fix_xy ? "xy" : "", fix_z ? " z" : "");
}

void BOTLIB_OpeningRun(edict_t *self, bot_input_t *bi, usercmd_t *ucmd)
{
	int me = self - g_edicts;
	const op_run_t *r = &op.runs[op_bot[me].run];
	int t = op_time(op_bot[me].t0);
	int k = t + 1 < r->n ? t + 1 : t;
	const op_frame_t *ft = &r->f[t], *fk = &r->f[k];
	vec3_t pt, pk, vd, v, wish;
	float keys = SPEED_RUN;         // how hard: a walk is a walk

	op_origin(ft, pt);
	op_origin(fk, pk);
	if (!op_bot[me].approach) {
		vec3_t st, sk;
		op_shift(self, me, t, st);
		op_shift(self, me, k, sk);
		VectorAdd(pt, st, pt);
		VectorAdd(pk, sk, pk);
	}

	if (op_bot[me].approach) {
		// on the way to where the piece starts: run at it, looking the way
		// it goes, turned as a mouse turns
		vec3_t to = { pt[0] - self->s.origin[0], pt[1] - self->s.origin[1], 0 }, vd, v = { self->velocity[0], self->velocity[1], 0 };
		float dist = VectorNormalize(to);
		VectorScale(to, dist < 64 ? 150 : 300, vd);
		float keys = BOTLIB_BestPush(v, vd, self->groundentity != NULL, wish);
		float want = RAD2DEG(atan2f(to[1], to[0]));
		float turn = anglemod(want - bi->viewangles[YAW] + 180) - 180;
		turn = turn > 40 ? 40 : turn < -40 ? -40 : turn;
		bi->viewangles[YAW] = anglemod(bi->viewangles[YAW] + turn);
		bi->viewangles[PITCH] = 0;
		ucmd->angles[YAW] = ANGLE2SHORT(bi->viewangles[YAW]);
		ucmd->angles[PITCH] = 0;
		vec3_t angles = { 0, bi->viewangles[YAW], 0 }, forward, right;
		AngleVectors(angles, forward, right, NULL);
		ucmd->forwardmove = keys * DotProduct(wish, forward);
		ucmd->sidemove = keys * DotProduct(wish, right);
		ucmd->upmove = 0;
		return;
	}

	// the view, as his - but the last piece of a flank looks where the
	// enemy was, turned to as a mouse turns
	vec3_t hear_ang;
	if (self->bot.see_enemies && self->enemy) {
		// an opening kept through a fight: the bot library's aim stays,
		// the feet are his (the keys are worked out from the view below)
		op_bot[me].view_run = -1;
	} else if (op_bot[me].plan_n && op_bot[me].plan_i == op_bot[me].plan_n - 1) {
		vec3_t d, ang;
		VectorSubtract(op_bot[me].plan_look, self->s.origin, d);
		vectoangles(d, ang);
		float turn = anglemod(ang[YAW] - bi->viewangles[YAW] + 180) - 180;
		turn = turn > 40 ? 40 : turn < -40 ? -40 : turn;
		bi->viewangles[YAW] = anglemod(bi->viewangles[YAW] + turn);
		bi->viewangles[PITCH] = ang[PITCH] > 180 ? ang[PITCH] - 360 : ang[PITCH];
	} else if (op_heard(self, hear_ang)) {
		// his feet, but its eyes on the steps it hears (op_heard); his view
		// blended back in after
		float turn = anglemod(hear_ang[YAW] - bi->viewangles[YAW] + 180) - 180;
		turn = turn > 30 ? 30 : turn < -30 ? -30 : turn;
		bi->viewangles[YAW] = anglemod(bi->viewangles[YAW] + turn * 0.5f);
		float p0 = bi->viewangles[PITCH] > 180 ? bi->viewangles[PITCH] - 360 : bi->viewangles[PITCH];
		bi->viewangles[PITCH] = p0 + (hear_ang[PITCH] - p0) * 0.5f;
		op_bot[me].view_run = -1;
	} else {
		// his view - from the bot's own, blended in: a piece taken up
		// does not snap the view round to where he looked
		if (op_bot[me].view_run != op_bot[me].run || op_bot[me].view_t0 != op_bot[me].t0) {
			op_bot[me].view_run = op_bot[me].run;
			op_bot[me].view_t0 = op_bot[me].t0;
			float p0 = bi->viewangles[PITCH] > 180 ? bi->viewangles[PITCH] - 360 : bi->viewangles[PITCH];
			op_bot[me].view_dyaw = anglemod(bi->viewangles[YAW] - fk->yaw * 0.1f + 180) - 180;
			op_bot[me].view_dpitch = p0 - fk->pitch * 0.1f;
		}
		op_bot[me].view_dyaw *= 0.55f;
		op_bot[me].view_dpitch *= 0.55f;
		bi->viewangles[YAW] = anglemod(fk->yaw * 0.1f + op_bot[me].view_dyaw);
		bi->viewangles[PITCH] = fk->pitch * 0.1f + op_bot[me].view_dpitch;
	}
	ucmd->angles[YAW] = ANGLE2SHORT(bi->viewangles[YAW]);
	ucmd->angles[PITCH] = ANGLE2SHORT(bi->viewangles[PITCH]);

	// the velocity he had over the next frame, and the way back onto his track
	vec3_t back = { (pt[0] - self->s.origin[0]) * OP_CATCH_UP, (pt[1] - self->s.origin[1]) * OP_CATCH_UP, 0 };
	// with the tracking on, it puts the bot back on his track already: the
	// keys pulling back as well overshot, and the bot shook (acceleration
	// turning about in 46% of frames in a piece, players' 25%)
	if (gi.cvar("bot_track", "2", 0)->value >= 2 && gi.cvar("bot_track_smooth", "1", 0)->value > 0 &&
		!(self->groundentity && gi.cvar("bot_groundphysics", "1", 0)->value > 0))
		VectorClear(back);
	float bl = VectorLength(back);
	if (bl > OP_CATCH_MAX)
		VectorScale(back, OP_CATCH_MAX / bl, back);
	for (int i = 0; i < 2; i++)
		vd[i] = (pk[i] - pt[i]) * 10 + back[i];
	vd[2] = 0;
	// the tracking first: the keys then go from the velocity it set (worked
	// out from the one before, they pushed on past it and the bot shook)
	op_track(self, r, t, k, pt, pk);
	if (op_bot[me].run < 0) {
		// let go of it there (a jump of his it cannot make): no keys of his,
		// least of all his jump
		ucmd->forwardmove = ucmd->sidemove = ucmd->upmove = 0;
		return;
	}
	VectorSet(v, self->velocity[0], self->velocity[1], 0);
	float want = VectorLength(vd);

	ucmd->forwardmove = ucmd->sidemove = ucmd->upmove = 0;
	if (self->groundentity) {
		if (want < 15)
			VectorClear(wish);
		else
			keys = BOTLIB_BestPush(v, vd, true, wish);
		// he jumped here: off the ground the next frame, and up
		if (ft->flags & OPF_GROUND && !(fk->flags & OPF_GROUND) && pk[2] > pt[2] + 4)
			ucmd->upmove = SPEED_RUN;
		else if (!(ft->flags & OPF_GROUND) && pk[2] > pt[2] + 4 && pk[2] - self->s.origin[2] > 4)
			ucmd->upmove = SPEED_RUN;   // he was up in a hop already: catch it
	} else {
		// in the air: the push nearest his velocity
		keys = BOTLIB_BestPush(v, vd, false, wish);
	}
	// in the air with a hop of his coming: on the ground a frame (or
	// near enough), then up again
	if (!self->groundentity) {
		if (!(fk->flags & OPF_GROUND) && k + 1 < r->n && !(r->f[k + 1].flags & OPF_GROUND))
			op_pulse_at[me] = level.framenum + 1;   // he is up a while yet: down early, up again
		for (int j = t; j + 1 < r->n && j <= t + 2; j++)
			if ((r->f[j].flags & OPF_GROUND) && !(r->f[j + 1].flags & OPF_GROUND) && r->f[j + 1].o[2] > r->f[j].o[2] + 4) {
				op_pulse_at[me] = level.framenum + 1;
				break;
			}
	}
	if (fk->flags & OPF_CROUCH && !ucmd->upmove)
		ucmd->upmove = -SPEED_RUN;

	vec3_t angles = { 0, bi->viewangles[YAW], 0 }, forward, right;
	AngleVectors(angles, forward, right, NULL);
	ucmd->forwardmove = keys * DotProduct(wish, forward);
	ucmd->sidemove = keys * DotProduct(wish, right);
}

// should this frame's steps press the jump afresh, to hop through a landing?
qboolean BOTLIB_OpeningPulse(edict_t *self)
{
	int me = self - g_edicts;
	return me >= 1 && me <= MAX_CLIENTS && op_pulse_at[me] == level.framenum + 1 && BOTLIB_OpeningActive(self);
}
